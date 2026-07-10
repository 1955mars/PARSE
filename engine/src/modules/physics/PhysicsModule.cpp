#include "engine/modules/physics/PhysicsModule.h"
namespace engine {
Result<PhysicsResult> PhysicsModule::run(const PhysicsRequest& in, const Context& ctx) {
    (void)in; (void)ctx;
    // TODO(physics): Bullet adapter — load meshes, step to rest, report settle. M0-7.
    return Result<PhysicsResult>::err("physics", "not implemented");
}
}  // namespace engine
