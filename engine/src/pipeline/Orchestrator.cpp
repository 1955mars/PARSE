#include "engine/pipeline/Orchestrator.h"
#include "engine/modules/ingest/IngestModule.h"
#include "engine/modules/segmentation/SegmentationModule.h"
#include "engine/modules/mesh/MeshExtractionModule.h"
#include "engine/modules/physics/PhysicsModule.h"
#include "engine/modules/render/RenderModule.h"

namespace engine {

Result<std::string> Orchestrator::runM0(const PipelineRequest& req, const Context& ctx) {
    // TODO(orchestrator M0-9): thread modules together once each lane is implemented.
    // Sketch of the intended flow (kept as a stub until dependencies land):
    //
    //   IngestModule ingest;
    //   auto ir = ingest.run({req.ply_path, req.cameras_json_path}, ctx);
    //   if (!ir) return Result<std::string>::err(ir.error());
    //   SegmentationModule seg;
    //   auto os = seg.run(ir.value().cloud, ctx);
    //   ... pick target cluster by label -> MeshExtractionModule -> build SceneGraph
    //   ... hand-set MaterialProps in M0 (skip MaterialModule) -> PhysicsModule (drop to rest)
    //   ... RenderModule -> req.out_png
    //
    (void)req; (void)ctx;
    return Result<std::string>::err("orchestrator", "M0 pipeline not wired yet");
}

}  // namespace engine
