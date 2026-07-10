#pragma once
#include <string>
#include <vector>
#include "engine/module/IModule.h"
#include "engine/types/SceneGraph.h"
#include "engine/types/Arrangement.h"

namespace engine {

struct RearrangeRequest { SceneGraph scene; std::string prompt; int n_candidates = 3; };

class RearrangeModule : public IModule<RearrangeRequest, std::vector<Arrangement>> {
public:
    std::string name() const override { return "rearrange"; }
    Result<std::vector<Arrangement>> run(const RearrangeRequest& in, const Context& ctx) override;
};

}  // namespace engine
