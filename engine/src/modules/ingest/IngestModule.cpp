#include "engine/modules/ingest/IngestModule.h"
namespace engine {
Result<IngestResult> IngestModule::run(const IngestRequest& in, const Context& ctx) {
    (void)in; (void)ctx;
    // TODO(ingest): parse scene.ply (SPIKE-3 field layout) + cameras.json. M0-3.
    return Result<IngestResult>::err("ingest", "not implemented");
}
}  // namespace engine
