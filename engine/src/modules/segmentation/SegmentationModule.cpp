#include "engine/modules/segmentation/SegmentationModule.h"

namespace engine {

Result<ObjectSet> SegmentationModule::run(const GaussianCloud& in, const Context& ctx) {
    (void)in; (void)ctx;
    // TODO(segmentation): implement — see docs/AGENT_BUILD_GUIDE.md. Stub until this lane's M0 task.
    return Result<ObjectSet>::err("segmentation", "not implemented");
}

}  // namespace engine
