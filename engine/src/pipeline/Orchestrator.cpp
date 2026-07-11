#include "engine/pipeline/Orchestrator.h"

#include <algorithm>
#include <limits>

#include "engine/modules/ingest/IngestModule.h"
#include "engine/modules/segmentation/SegmentationModule.h"
#include "engine/modules/mesh/MeshExtractionModule.h"
#include "engine/modules/physics/PhysicsModule.h"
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

}  // namespace

Result<std::string> Orchestrator::runM0(const PipelineRequest& req, const Context& ctx) {
    using R = Result<std::string>;

    IngestModule ingest;
    auto ir = ingest.run({req.ply_path, req.cameras_json_path}, ctx);
    if (!ir) return R::err(ir.error());
    if (ir.value().cameras.empty())
        return R::err("orchestrator", "no cameras to render from");

    SegmentationModule seg;
    auto os = seg.run(ir.value().cloud, ctx);
    if (!os) return R::err(os.error());

    const ObjectCluster* target = pickTarget(os.value(), req.target_label);
    const ObjectCluster* bg = background(os.value());
    if (!target) return R::err("orchestrator", "no target object found (only background)");
    if (!bg) return R::err("orchestrator", "no background/support cluster");

    MeshExtractionModule mesher;
    auto mr = mesher.run({&ir.value().cloud, *target, 0.005f}, ctx);
    if (!mr) return R::err(mr.error());
    const Mesh& targetMesh = mr.value();

    // Static support: box from the background bounds. Dynamic target: its extracted mesh,
    // lifted so its lowest point starts a small gap above the support, then dropped to rest.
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

    SceneGraph scene;
    scene.objects = {table, obj};

    PhysicsRequest preq;
    preq.scene = scene;
    preq.arrangement.transforms = {table.transform, obj.transform};
    preq.max_steps = 1200;
    PhysicsModule physics;
    auto pr = physics.run(preq, ctx);
    if (!pr) return R::err(pr.error());
    if (!pr.value().settled) ctx.log("orchestrator: target did not settle within max_steps");

    for (std::size_t i = 0; i < scene.objects.size(); ++i)
        scene.objects[i].transform = pr.value().resolved.transforms[i];

    RenderModule render;
    RenderRequest rreq{scene, ir.value().cameras.front(), req.out_png};
    auto rr = render.run(rreq, ctx);
    if (!rr) return R::err(rr.error());
    return R::ok(rr.value());
}

}  // namespace engine
