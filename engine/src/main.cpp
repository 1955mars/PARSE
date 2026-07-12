// PARSE engine CLI (headless).
//   M0 drop-to-rest:  parse --scene scene.ply --cameras cameras.json --object mug --out out.png
//   Rearrange (M1-6): add --prompt "move the mug ..." [--result result.json] to run the
//                     prompt-driven relocation and emit a RearrangeResult JSON for the gateway.
#include <cstring>
#include <iostream>
#include <string>
#include "engine/pipeline/Orchestrator.h"

static std::string arg(int argc, char** argv, const char* flag, const std::string& def = "") {
    for (int i = 1; i + 1 < argc; ++i)
        if (std::strcmp(argv[i], flag) == 0) return argv[i + 1];
    return def;
}

int main(int argc, char** argv) {
    engine::PipelineRequest req;
    req.ply_path          = arg(argc, argv, "--scene");
    req.cameras_json_path = arg(argc, argv, "--cameras");
    req.target_label      = arg(argc, argv, "--object", "mug");
    req.out_png           = arg(argc, argv, "--out", "out.png");
    req.prompt            = arg(argc, argv, "--prompt");
    req.result_json_path  = arg(argc, argv, "--result");

    if (req.ply_path.empty()) {
        std::cerr << "usage: parse --scene <scene.ply> --cameras <cameras.json> "
                     "--object <label> --out <out.png>\n"
                     "            [--prompt \"<rearrangement>\" --result <result.json>]\n";
        return 2;
    }

    engine::Context ctx;
    ctx.work_dir = ".";
    ctx.log = [](const std::string& m) { std::cerr << "[parse] " << m << "\n"; };

    engine::Orchestrator orch;
    // A prompt (or a requested result JSON) selects the rearrangement path; otherwise the M0 drop.
    const bool rearrange = !req.prompt.empty() || !req.result_json_path.empty();
    auto r = rearrange ? orch.runRearrange(req, ctx) : orch.runM0(req, ctx);
    if (!r) {
        std::cerr << "error [" << r.error().module << "]: " << r.error().message << "\n";
        return 1;
    }
    std::cout << r.value() << "\n";
    return 0;
}
