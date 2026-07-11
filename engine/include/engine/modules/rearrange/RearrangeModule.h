#pragma once
#include <string>
#include <vector>
#include "engine/module/IModule.h"
#include "engine/types/SceneGraph.h"
#include "engine/types/Arrangement.h"

namespace engine {

struct RearrangeRequest { SceneGraph scene; std::string prompt; int n_candidates = 3; };

// Prompt-driven rigid rearrangement: heuristics → physics validation → scoring.
// Parses the prompt for a movable target and a coarse direction, proposes on-support goal
// positions, rejects any that hang off the support edge or overlap another object, then
// validates each by dropping it to rest with the Physics module. Candidates come back ranked
// physically-valid-first, then by score. Deterministic: a fixed candidate pattern, no RNG.
class RearrangeModule : public IModule<RearrangeRequest, std::vector<Arrangement>> {
public:
    struct Config {
        float drop_gap = 5e-3f;        // m: lift above the support before the drop
        float support_margin = 5e-3f;  // m: keep the footprint inside the support edge
        float clearance = 5e-3f;       // m: min egress gap to other objects
        float sink_tol = 2e-2f;        // m: allowed penetration below the support top
        int   max_steps = 1200;        // physics steps per candidate
        int   max_eval = 16;           // cap on candidate placements evaluated
    };
    RearrangeModule() = default;
    explicit RearrangeModule(Config cfg) : cfg_(cfg) {}
    std::string name() const override { return "rearrange"; }
    Result<std::vector<Arrangement>> run(const RearrangeRequest& in, const Context& ctx) override;

private:
    Config cfg_;
};

}  // namespace engine
