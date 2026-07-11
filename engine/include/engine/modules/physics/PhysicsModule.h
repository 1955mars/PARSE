#pragma once
#include "engine/module/IModule.h"
#include "engine/types/SceneGraph.h"
#include "engine/types/Arrangement.h"

namespace engine {

struct PhysicsRequest { SceneGraph scene; Arrangement arrangement; int max_steps = 600; };
struct PhysicsResult  { bool settled = false; Arrangement resolved; };  // resolved has final transforms

// Bullet rigid-body adapter. Static objects (MaterialProps::is_static) become concave
// triangle-mesh colliders; dynamic ones become convex-hull bodies with mass = density·volume.
// Starting poses come from the Arrangement (falling back to each SceneObject::transform), then
// the world steps under scene.gravity until every dynamic body's velocity stays below the rest
// thresholds for a short window, or max_steps is reached.
class PhysicsModule : public IModule<PhysicsRequest, PhysicsResult> {
public:
    struct Config {
        float timestep = 1.0f / 240.0f;   // fixed step (s); one substep/call for determinism
        float linear_rest = 1e-2f;        // m/s: below this a body counts as at rest
        float angular_rest = 5e-2f;       // rad/s
        int   rest_window = 24;           // consecutive at-rest steps required to settle
        float collision_margin = 1e-3f;   // m: small so cm-scale objects rest flush (Bullet default 0.04 is huge here)
        float min_mass = 1e-3f;           // kg: floor so degenerate-volume meshes stay dynamic
    };
    PhysicsModule() = default;
    explicit PhysicsModule(Config cfg) : cfg_(cfg) {}
    std::string name() const override { return "physics"; }
    Result<PhysicsResult> run(const PhysicsRequest& in, const Context& ctx) override;

private:
    Config cfg_;
};

}  // namespace engine
