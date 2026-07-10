#pragma once
#include <string>
#include "engine/module/IModule.h"
#include "engine/types/SceneGraph.h"
#include "engine/types/Camera.h"

namespace engine {

struct RenderRequest { SceneGraph scene; Camera camera; std::string out_png; };

class RenderModule : public IModule<RenderRequest, std::string> {  // returns out path
public:
    std::string name() const override { return "render"; }
    Result<std::string> run(const RenderRequest& in, const Context& ctx) override;
};

}  // namespace engine
