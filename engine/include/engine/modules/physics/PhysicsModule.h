#pragma once
#include "engine/module/IModule.h"
#include "engine/types/SceneGraph.h"
#include "engine/types/Arrangement.h"

namespace engine {

struct PhysicsRequest { SceneGraph scene; Arrangement arrangement; int max_steps = 600; };
struct PhysicsResult  { bool settled; Arrangement resolved; };   // resolved has final transforms

class PhysicsModule : public IModule<PhysicsRequest, PhysicsResult> {
public:
    std::string name() const override { return "physics"; }
    Result<PhysicsResult> run(const PhysicsRequest& in, const Context& ctx) override;
};

}  // namespace engine
