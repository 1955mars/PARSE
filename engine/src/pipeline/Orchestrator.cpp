#include "engine/pipeline/Orchestrator.h"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <limits>
#include <memory>
#include <sstream>
#include <unordered_map>
#include <vector>

#include "engine/modules/ingest/IngestModule.h"
#include "engine/modules/segmentation/SegmentationModule.h"
#include "engine/modules/mesh/MeshExtractionModule.h"
#include "engine/modules/material/MaterialModule.h"
#include "engine/modules/material/MaterialClassifier.h"
#include "engine/modules/physics/PhysicsModule.h"
#include "engine/modules/rearrange/RearrangeModule.h"
#include "engine/modules/render/RenderModule.h"

namespace engine {
namespace {

// Axis-aligned solid box (outward winding) spanning [lo, hi]. Used for the static support
// surface: the background splats are too sparse to mesh into a watertight slab, but their
// bounding box is a robust collider whose top the target rests on.
Mesh boxMesh(const Eigen::Vector3f& lo, const Eigen::Vector3f& hi) {
    Mesh m;
    for (int i = 0; i < 8; ++i)
        m.verts.emplace_back(i & 1 ? hi.x() : lo.x(),
                             i & 2 ? hi.y() : lo.y(),
                             i & 4 ? hi.z() : lo.z());
    const int f[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4},
                         {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    for (auto& q : f) {
        m.tris.emplace_back(q[0], q[1], q[2]);
        m.tris.emplace_back(q[0], q[2], q[3]);
    }
    m.centroid = 0.5f * (lo + hi);
    return m;
}

const ObjectCluster* pickTarget(const ObjectSet& os, const std::string& label) {
    const ObjectCluster* match = nullptr;   // smallest label match (a named object, not a big surface)
    const ObjectCluster* biggest = nullptr;  // fallback when nothing matches the label
    for (const auto& o : os.objects) {
        if (o.id == ObjectSet::kBackgroundId) continue;
        // substring match so "table" hits an instance the VLM named "wooden table"; among several
        // matches prefer the smaller (a table, not the paving both got tagged "table"). Deterministic.
        if (!label.empty() && !o.semantic_label.empty() &&
            o.semantic_label.find(label) != std::string::npos &&
            (!match || o.splat_indices.size() < match->splat_indices.size()))
            match = &o;
        if (!biggest || o.splat_indices.size() > biggest->splat_indices.size()) biggest = &o;
    }
    return match ? match : biggest;
}

const ObjectCluster* background(const ObjectSet& os) {
    for (const auto& o : os.objects)
        if (o.id == ObjectSet::kBackgroundId) return &o;
    return nullptr;
}

// The surface the target actually rests on: the highest background splat within the target's XZ
// footprint, at or below its underside (+y is up). This is the real support — unlike the top of the
// whole background AABB, which on a real capture is the top of the *scene* (sky/ceiling), so the object
// gets dropped from above everything and falls through. Falls back to the AABB top (M0 behaviour) if
// nothing is found beneath the object.
float findSupportTop(const GaussianCloud& cloud, const ObjectCluster& target, const ObjectCluster& bg) {
    const Eigen::AlignedBox3f& tb = target.bounds;
    const Eigen::Vector3f sz = tb.sizes();
    const float mx = 0.15f * std::max(sz.x(), sz.z());          // expand the footprint a touch
    const float x0 = tb.min().x() - mx, x1 = tb.max().x() + mx;
    const float z0 = tb.min().z() - mx, z1 = tb.max().z() + mx;
    const float ceiling = tb.min().y() + 0.10f * sz.y();        // "beneath" = up to just above the underside
    bool found = false;
    float top = 0.f;
    for (std::uint32_t i : bg.splat_indices) {
        const Eigen::Vector3f& m = cloud.splats[i].mean;
        if (m.x() >= x0 && m.x() <= x1 && m.z() >= z0 && m.z() <= z1 && m.y() <= ceiling) {
            top = found ? std::max(top, m.y()) : m.y();
            found = true;
        }
    }
    // Fallback: no background beneath the object (segmentation was messy, or it's the ground itself).
    // Rest it at its own captured underside — it was already resting on something there — NOT at the top
    // of the scene, which drops it from the sky and it falls through everything.
    return found ? top : tb.min().y();
}

// The M0 scene: a static support box from the background bounds + the target's extracted mesh,
// lifted so its lowest point starts a small gap above the support. Shared by runM0 (drop-to-rest)
// and runRearrange (prompt-driven relocation), which differ only in what they do with this scene.
struct BuiltScene { SceneGraph scene; std::vector<Camera> cameras; };

// COLMAP's world scale is arbitrary, but the engine assumes SI metres (voxel sizes, gravity). Rescale
// the scene (splats + cameras) to a plausible canonical span so mesh/physics/render run at sane units;
// return the applied factor (metres per original unit) to record on the SceneGraph. Estimated — a real
// metric source (ARKit/LiDAR) would replace this later.
float normalizeScale(IngestResult& in) {
    auto& splats = in.cloud.splats;
    if (splats.size() < 8) return 1.0f;
    Eigen::Vector3f c = Eigen::Vector3f::Zero();
    for (const auto& g : splats) c += g.mean;
    c /= static_cast<float>(splats.size());
    std::vector<float> dist;
    dist.reserve(splats.size());
    for (const auto& g : splats) dist.push_back((g.mean - c).norm());
    const std::size_t k = static_cast<std::size_t>(0.95f * (dist.size() - 1));
    std::nth_element(dist.begin(), dist.begin() + k, dist.end());
    const float extent = 2.0f * dist[k];            // robust scene span (P95 diameter, floater-tolerant)
    if (extent < 1e-6f) return 1.0f;
    constexpr float kCanonicalExtentM = 4.0f;       // target span; estimated, not true-metric
    const float s = kCanonicalExtentM / extent;
    for (auto& g : splats) { g.mean *= s; g.scale *= s; }
    in.cloud.bounds = Eigen::AlignedBox3f(in.cloud.bounds.min() * s, in.cloud.bounds.max() * s);
    for (auto& cam : in.cameras) cam.pose.t *= s;
    return s;
}

// Read per-Gaussian instance ids (int32 count + int32[count], little-endian) written by recon's
// multi-instance segmentation. Aligns to splats by index (both readers keep PLY order).
Result<std::vector<std::int32_t>> loadInstances(const std::string& path, std::size_t n) {
    using R = Result<std::vector<std::int32_t>>;
    std::ifstream f(path, std::ios::binary);
    if (!f) return R::err("orchestrator", "cannot open instances: " + path);
    std::int32_t count = 0;
    f.read(reinterpret_cast<char*>(&count), 4);
    if (!f || count < 0 || static_cast<std::size_t>(count) != n)
        return R::err("orchestrator", "instances count " + std::to_string(count) +
                                      " != " + std::to_string(n) + " splats");
    std::vector<std::int32_t> ids(n);
    f.read(reinterpret_cast<char*>(ids.data()), static_cast<std::streamsize>(n) * 4);
    if (!f) return R::err("orchestrator", "instances file truncated");
    return R::ok(ids);
}

// Read per-instance semantic labels ("<id>\t<label>" per line) from the VLM labeler (splat_labels.py),
// keyed by original instance id. Best-effort: a missing/garbled file just leaves labels empty.
std::unordered_map<std::int32_t, std::string> loadLabels(const std::string& path) {
    std::unordered_map<std::int32_t, std::string> m;
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line)) {
        const std::size_t tab = line.find('\t');
        if (tab == std::string::npos) continue;
        try {
            m[std::stoi(line.substr(0, tab))] = line.substr(tab + 1);
        } catch (...) { /* skip malformed line */ }
    }
    return m;
}

// Build the ObjectSet straight from instance ids, bypassing the geometric SegmentationModule. The
// largest instance is the background/support (kBackgroundId); the rest are candidate objects, tagged
// with their VLM semantic label so a prompt ("move the table") can select the right one.
ObjectSet objectSetFromInstances(const GaussianCloud& cloud, const std::vector<std::int32_t>& ids,
                                 const std::unordered_map<std::int32_t, std::string>& labels) {
    std::unordered_map<std::int32_t, ObjectCluster> by_id;
    for (std::size_t i = 0; i < cloud.splats.size(); ++i) {
        const std::int32_t id = ids[i];
        if (id < 0) continue;
        auto& c = by_id[id];
        c.splat_indices.push_back(static_cast<std::uint32_t>(i));
        c.bounds.extend(cloud.splats[i].mean);
    }
    std::int32_t bg_id = -1;
    std::size_t best = 0;
    for (const auto& [id, c] : by_id)
        if (c.splat_indices.size() > best) { best = c.splat_indices.size(); bg_id = id; }
    ObjectSet os;
    for (auto& [id, c] : by_id) {
        c.id = (id == bg_id) ? ObjectSet::kBackgroundId : (id + 1);  // +1: keep non-bg ids off 0
        auto it = labels.find(id);
        if (it != labels.end()) c.semantic_label = it->second;
        os.objects.push_back(std::move(c));
    }
    return os;
}

Result<BuiltScene> buildScene(const PipelineRequest& req, const Context& ctx) {
    using R = Result<BuiltScene>;

    IngestModule ingest;
    auto ir = ingest.run({req.ply_path, req.cameras_json_path}, ctx);
    if (!ir) return R::err(ir.error());
    if (ir.value().cameras.empty())
        return R::err("orchestrator", "no cameras to render from");

    const float world_scale = req.normalize_scale ? normalizeScale(ir.value()) : 1.0f;

    ObjectSet objset;
    if (!req.instances_path.empty()) {
        auto ids = loadInstances(req.instances_path, ir.value().cloud.splats.size());
        if (!ids) return R::err(ids.error());
        const auto labels = req.instance_labels_path.empty()
                                ? std::unordered_map<std::int32_t, std::string>{}
                                : loadLabels(req.instance_labels_path);
        objset = objectSetFromInstances(ir.value().cloud, ids.value(), labels);
        ctx.log("segmentation: " + std::to_string(objset.objects.size()) + " instances (from file), " +
                std::to_string(labels.size()) + " labelled");
    } else {
        SegmentationModule seg;
        auto os = seg.run(ir.value().cloud, ctx);
        if (!os) return R::err(os.error());
        objset = std::move(os.value());
    }

    const ObjectCluster* target = pickTarget(objset, req.target_label);
    const ObjectCluster* bg = background(objset);
    if (!target) return R::err("orchestrator", "no target object found (only background)");
    if (!bg) return R::err("orchestrator", "no background/support cluster");

    MeshExtractionModule mesher;
    // Voxel spacing relative to the object's (now-metric) size — ~64 cells across its largest axis —
    // so the grid stays bounded at any reconstruction scale (a fixed 0.005 m blew up on real captures).
    const float targetExtent = target->bounds.sizes().maxCoeff();
    const float voxel = std::clamp(targetExtent / 64.0f, 1e-3f, 0.05f);
    auto mr = mesher.run({&ir.value().cloud, *target, voxel}, ctx);
    if (!mr) return R::err(mr.error());
    const Mesh& targetMesh = mr.value();

    const float tableTop = findSupportTop(ir.value().cloud, *target, *bg);
    ctx.log("orchestrator: target extent=" + std::to_string(target->bounds.sizes().maxCoeff()) +
            "m, support height=" + std::to_string(tableTop));
    float targetMinY = std::numeric_limits<float>::infinity();
    for (const auto& v : targetMesh.verts) targetMinY = std::min(targetMinY, v.y());
    constexpr float kDropGap = 5e-3f;  // m
    const float lift = (tableTop + kDropGap) - targetMinY;

    SceneObject table;
    table.id = ObjectSet::kBackgroundId;
    // Support collider = a horizontal slab across the background footprint whose TOP is the surface the
    // object rests on (tableTop). Capping at tableTop instead of the AABB top is the fix: the object
    // now sits on the real support plane and can be rearranged across it, instead of being dropped from
    // the top of the scene. Fixed thickness so it can't fall through and stays valid at any height.
    const float slabThickness = std::max(0.15f, 0.05f * bg->bounds.sizes().maxCoeff());
    const Eigen::Vector3f supMin(bg->bounds.min().x(), tableTop - slabThickness, bg->bounds.min().z());
    const Eigen::Vector3f supMax(bg->bounds.max().x(), tableTop, bg->bounds.max().z());
    table.mesh = boxMesh(supMin, supMax);
    table.material.is_static = true;
    table.material.friction = 0.6f;
    table.material.restitution = 0.0f;
    table.material.material_name = "table";
    table.label = "background";

    SceneObject obj;
    obj.id = target->id;
    obj.mesh = targetMesh;
    obj.material.is_static = false;
    obj.material.density_kg_m3 = 800.0f;
    obj.material.friction = 0.6f;
    obj.material.restitution = 0.0f;
    obj.material.material_name = "object";
    obj.transform = Eigen::Isometry3f(Eigen::Translation3f(0.f, lift, 0.f));
    obj.label = req.target_label;

    BuiltScene b;
    b.scene.objects = {table, obj};
    b.scene.world_scale = world_scale;   // record the COLMAP-normalization factor (metres/unit)
    b.cameras = ir.value().cameras;
    return R::ok(b);
}

std::string sceneIdFromPath(const std::string& ply_path) {
    std::size_t slash = ply_path.find_last_of("/\\");
    std::string base = slash == std::string::npos ? ply_path : ply_path.substr(slash + 1);
    std::size_t dot = base.find_last_of('.');
    return dot == std::string::npos ? base : base.substr(0, dot);
}

std::string jsonEscape(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    for (char c : s) {
        if (c == '"' || c == '\\') o += '\\';
        o += c;
    }
    return o;
}

// Serialize ranked candidates to a RearrangeResult (contracts/schemas/result.schema.json).
// Hand-rolled to keep engine-core dependency-light (Eigen + Bullet only). Transforms are 4x4
// row-major world matrices; scores are the module's per-candidate map.
Result<std::string> writeResultJson(const std::string& path, const std::string& scene_id,
                                    const std::vector<Arrangement>& arrangements) {
    using R = Result<std::string>;
    std::ostringstream o;
    o << std::setprecision(7);
    o << "{\"scene_id\":\"" << jsonEscape(scene_id) << "\",\"arrangements\":[";
    for (std::size_t a = 0; a < arrangements.size(); ++a) {
        if (a) o << ',';
        o << "{\"transforms\":[";
        for (std::size_t t = 0; t < arrangements[a].transforms.size(); ++t) {
            if (t) o << ',';
            const Eigen::Matrix4f m = arrangements[a].transforms[t].matrix();
            o << '[';
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c) {
                    if (r || c) o << ',';
                    o << m(r, c);
                }
            o << ']';
        }
        o << "],\"physically_valid\":" << (arrangements[a].physically_valid ? "true" : "false");
        o << ",\"scores\":{";
        std::size_t k = 0;
        for (const auto& kv : arrangements[a].scores) {
            if (k++) o << ',';
            o << '"' << jsonEscape(kv.first) << "\":" << kv.second;
        }
        o << "}}";
    }
    o << "]}";

    std::ofstream f(path, std::ios::binary);
    if (!f) return R::err("orchestrator", "cannot open result json for write: " + path);
    f << o.str();
    if (!f) return R::err("orchestrator", "failed writing result json: " + path);
    return R::ok(path);
}

// Replace the target's hand-set physical props with inferred ones when a classifier is injected
// (e.g. the VLM path). Best-effort: on any failure we keep the defaults so the pipeline still runs.
// is_static stays false — the target is the object being moved.
void applyMaterialToTarget(SceneGraph& scene, const std::string& crop_path,
                           const std::shared_ptr<const MaterialClassifier>& classifier,
                           const Context& ctx) {
    if (!classifier || scene.objects.size() < 2) return;
    MaterialModule material(classifier);
    MaterialRequest mreq{scene.objects[1].mesh, crop_path};
    auto mr = material.run(mreq, ctx);
    if (!mr) {
        ctx.log("orchestrator: material classify failed (" + mr.error().message + ") -> keeping defaults");
        return;
    }
    MaterialProps& m = scene.objects[1].material;
    m.density_kg_m3 = mr.value().density_kg_m3;
    m.friction = mr.value().friction;
    m.restitution = mr.value().restitution;
    m.material_name = mr.value().material_name;
    ctx.log("orchestrator: material -> " + m.material_name);
}

}  // namespace

Result<std::string> Orchestrator::runM0(const PipelineRequest& req, const Context& ctx) {
    using R = Result<std::string>;

    auto bs = buildScene(req, ctx);
    if (!bs) return R::err(bs.error());
    SceneGraph scene = bs.value().scene;
    applyMaterialToTarget(scene, req.object_crop_path, material_classifier_, ctx);

    // Drop the target to rest on the support.
    PhysicsRequest preq;
    preq.scene = scene;
    preq.arrangement.transforms = {scene.objects[0].transform, scene.objects[1].transform};
    preq.max_steps = 1200;
    PhysicsModule physics;
    auto pr = physics.run(preq, ctx);
    if (!pr) return R::err(pr.error());
    if (!pr.value().settled) ctx.log("orchestrator: target did not settle within max_steps");

    for (std::size_t i = 0; i < scene.objects.size(); ++i)
        scene.objects[i].transform = pr.value().resolved.transforms[i];

    RenderModule render;
    RenderRequest rreq{scene, bs.value().cameras.front(), req.out_png};
    auto rr = render.run(rreq, ctx);
    if (!rr) return R::err(rr.error());
    return R::ok(rr.value());
}

Result<std::string> Orchestrator::runRearrange(const PipelineRequest& req, const Context& ctx) {
    using R = Result<std::string>;

    auto bs = buildScene(req, ctx);
    if (!bs) return R::err(bs.error());
    SceneGraph scene = bs.value().scene;
    applyMaterialToTarget(scene, req.object_crop_path, material_classifier_, ctx);

    RearrangeModule rearrange;
    auto cand = rearrange.run({scene, req.prompt, 3}, ctx);
    if (!cand) return R::err(cand.error());
    if (cand.value().empty()) return R::err("orchestrator", "rearrange produced no candidates");
    const std::vector<Arrangement>& arrangements = cand.value();

    // Render the top-ranked candidate.
    SceneGraph best = scene;
    const Arrangement& top = arrangements.front();
    for (std::size_t i = 0; i < best.objects.size() && i < top.transforms.size(); ++i)
        best.objects[i].transform = top.transforms[i];

    RenderModule render;
    RenderRequest rreq{best, bs.value().cameras.front(), req.out_png};
    auto rr = render.run(rreq, ctx);
    if (!rr) return R::err(rr.error());

    if (!req.result_json_path.empty()) {
        auto w = writeResultJson(req.result_json_path, sceneIdFromPath(req.ply_path), arrangements);
        if (!w) return R::err(w.error());
    }
    return R::ok(rr.value());
}

}  // namespace engine
