#include "engine/modules/render/RenderModule.h"
namespace engine {
Result<std::string> RenderModule::run(const RenderRequest& in, const Context& ctx) {
    (void)in; (void)ctx;
    // TODO(render): OpenGL mesh path, headless (SPIKE-2). Splat path later. M0-8.
    return Result<std::string>::err("render", "not implemented");
}
}  // namespace engine
