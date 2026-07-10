#pragma once
// Wires the M0 vertical slice: ingest -> segment -> mesh(one object) -> physics -> render.
// Owns no algorithm; it only sequences modules and passes shared types between them.
#include <string>
#include "engine/module/Result.h"
#include "engine/module/Context.h"

namespace engine {

struct PipelineRequest {
    std::string ply_path;
    std::string cameras_json_path;
    std::string target_label;   // e.g. "mug"
    std::string out_png;
};

class Orchestrator {
public:
    Result<std::string> runM0(const PipelineRequest& req, const Context& ctx);  // returns out png
};

}  // namespace engine
