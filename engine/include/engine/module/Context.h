#pragma once
// Shared per-run context handed to every module. Modules never reach into each other;
// anything cross-cutting (paths, config, logging) flows through here.
#include <functional>
#include <string>

namespace engine {

struct Context {
    std::string work_dir;                 // scratch space for this run
    std::function<void(const std::string&)> log = [](const std::string&) {};
};

}  // namespace engine
