#include "engine/modules/material/MaterialModule.h"
namespace engine {
Result<MaterialProps> MaterialModule::run(const MaterialRequest& in, const Context& ctx) {
    (void)in; (void)ctx;
    // TODO(material): M1 — LLM/VLM inference. In M0, physics uses hand-set props instead.
    return Result<MaterialProps>::err("material", "not implemented (M1)");
}
}  // namespace engine
