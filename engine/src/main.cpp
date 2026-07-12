// PARSE engine CLI (headless).
//   M0 drop-to-rest:  parse --scene scene.ply --cameras cameras.json --object mug --out out.png
//   Rearrange (M1-6): add --prompt "move the mug ..." [--result result.json] to run the
//                     prompt-driven relocation and emit a RearrangeResult JSON for the gateway.
//   Material VLM:     add --material-vlm "<cmd>" [--object-crop crop.png] to infer the target's
//                     physical props from a local vision-LLM (cmd is invoked as a subprocess:
//                     <cmd> --image <crop> --prompt <built-prompt>, reply = flat material JSON).
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <sys/wait.h>
#include <unistd.h>

#include "engine/modules/material/MaterialClassifier.h"
#include "engine/pipeline/Orchestrator.h"

static std::string arg(int argc, char** argv, const char* flag, const std::string& def = "") {
    for (int i = 1; i + 1 < argc; ++i)
        if (std::strcmp(argv[i], flag) == 0) return argv[i + 1];
    return def;
}

static bool has_flag(int argc, char** argv, const char* flag) {
    for (int i = 1; i < argc; ++i)
        if (std::strcmp(argv[i], flag) == 0) return true;
    return false;
}

namespace {

std::vector<std::string> split_ws(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == ' ' || c == '\t') { if (!cur.empty()) { out.push_back(cur); cur.clear(); } }
        else cur += c;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

// Run a command (argv, no shell), capture stdout. The material VLM lives in Python (MLX/Metal);
// this keeps the engine free of any ML/HTTP dependency — it just spawns a process and reads JSON.
engine::Result<std::string> run_subprocess(const std::vector<std::string>& args) {
    using R = engine::Result<std::string>;
    int fds[2];
    if (pipe(fds) != 0) return R::err("material-vlm", "pipe() failed");
    const pid_t pid = fork();
    if (pid < 0) { close(fds[0]); close(fds[1]); return R::err("material-vlm", "fork() failed"); }
    if (pid == 0) {                                   // child: stdout -> pipe, exec
        dup2(fds[1], STDOUT_FILENO);
        close(fds[0]); close(fds[1]);
        std::vector<char*> cargv;
        cargv.reserve(args.size() + 1);
        for (const auto& a : args) cargv.push_back(const_cast<char*>(a.c_str()));
        cargv.push_back(nullptr);
        execvp(cargv[0], cargv.data());
        _exit(127);                                   // exec failed
    }
    close(fds[1]);                                    // parent: read stdout to EOF
    std::string out;
    char buf[4096];
    ssize_t n;
    while ((n = read(fds[0], buf, sizeof buf)) > 0) out.append(buf, static_cast<std::size_t>(n));
    close(fds[0]);
    int status = 0;
    waitpid(pid, &status, 0);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        return R::err("material-vlm", "classifier subprocess exited non-zero");
    return R::ok(out);
}

}  // namespace

int main(int argc, char** argv) {
    engine::PipelineRequest req;
    req.ply_path          = arg(argc, argv, "--scene");
    req.cameras_json_path = arg(argc, argv, "--cameras");
    req.target_label      = arg(argc, argv, "--object", "mug");
    req.out_png           = arg(argc, argv, "--out", "out.png");
    req.prompt            = arg(argc, argv, "--prompt");
    req.result_json_path  = arg(argc, argv, "--result");
    req.object_crop_path  = arg(argc, argv, "--object-crop");
    req.normalize_scale   = has_flag(argc, argv, "--normalize-scale");
    req.instances_path    = arg(argc, argv, "--instances");
    req.instance_labels_path = arg(argc, argv, "--instance-labels");
    const std::string material_vlm = arg(argc, argv, "--material-vlm");

    if (req.ply_path.empty()) {
        std::cerr << "usage: parse --scene <scene.ply> --cameras <cameras.json> "
                     "--object <label> --out <out.png>\n"
                     "            [--prompt \"<rearrangement>\" --result <result.json>]\n"
                     "            [--material-vlm \"<cmd>\" --object-crop <crop.png>] [--normalize-scale]\n";
        return 2;
    }

    engine::Context ctx;
    ctx.work_dir = ".";
    ctx.log = [](const std::string& m) { std::cerr << "[parse] " << m << "\n"; };

    engine::Orchestrator orch;

    // Optional: infer the target's material with a local vision-LLM. The transport spawns the given
    // command per classification; VlmMaterialClassifier falls back to the geometry heuristic on any
    // failure, so this only ever improves the props.
    if (!material_vlm.empty()) {
        const std::vector<std::string> base = split_ws(material_vlm);
        engine::VlmMaterialClassifier::Transport transport =
            [base](const std::string& prompt, const std::string& image_path) {
                if (image_path.empty())
                    return engine::Result<std::string>::err("material-vlm", "no --object-crop provided");
                std::vector<std::string> args = base;
                args.push_back("--image");  args.push_back(image_path);
                args.push_back("--prompt"); args.push_back(prompt);
                return run_subprocess(args);
            };
        orch.set_material_classifier(
            std::make_shared<engine::VlmMaterialClassifier>(std::move(transport)));
        ctx.log("material: VLM classifier enabled");
    }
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
