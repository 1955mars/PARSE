#include "engine/pipeline/Orchestrator.h"

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <limits>
#include <memory>
#include <sstream>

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
    const ObjectCluster* best = nullptr;
    for (const auto& o : os.objects) {
        if (o.id == ObjectSet::kBackgroundId) continue;
        if (!label.empty() && o.semantic_label == label) return &o;
        if (!best || o.splat_indices.size() > best->splat_indices.size()) best = &o;
    }
    return best;
}

const ObjectCluster* background(const ObjectSet& os) {
    for (const auto& o : os.objects)
        if (o.id == ObjectSet::kBackgroundId) return &o;
    return nullptr;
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

Result<BuiltScene> buildScene(const PipelineRequest& req, const Context& ctx) {
    using R = Result<BuiltScene>;

    IngestModule ingest;
    auto ir = ingest.run({req.ply_path, req.cameras_json_path}, ctx);
    if (!ir) return R::err(ir.error());
    if (ir.value().cameras.empty())
        return R::err("orchestrator", "no cameras to render from");

    const float world_scale = req.normalize_scale ? normalizeScale(ir.value()) : 1.0f;

    SegmentationModule seg;
    auto os = seg.run(ir.value().cloud, ctx);
    if (!os) return R::err(os.error());

    const ObjectCluster* target = pickTarget(os.value(), req.target_label);
    const ObjectCluster* bg = background(os.value());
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

    const float tableTop = bg->bounds.max().y();
    float targetMinY = std::numeric_limits<float>::infinity();
    for (const auto& v : targetMesh.verts) targetMinY = std::min(targetMinY, v.y());
    constexpr float kDropGap = 5e-3f;  // m
    const float lift = (tableTop + kDropGap) - targetMinY;

    SceneObject table;
    table.id = ObjectSet::kBackgroundId;
    table.mesh = boxMesh(bg->bounds.min(), bg->bounds.max());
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
