#include "engine/modules/rearrange/RearrangeModule.h"
namespace engine {
Result<std::vector<Arrangement>> RearrangeModule::run(const RearrangeRequest& in, const Context& ctx) {
    (void)in; (void)ctx;
    // TODO(rearrange): M1 — heuristic layout gen + physics validation + scoring.
    return Result<std::vector<Arrangement>>::err("rearrange", "not implemented (M1)");
}
}  // namespace engine
