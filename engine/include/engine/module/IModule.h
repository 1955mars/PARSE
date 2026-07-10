#pragma once
// One uniform module interface. The Orchestrator feeds one module's Out as the next's In.
// Modules exchange ONLY the shared types in engine/types.
#include <string>
#include "engine/module/Result.h"
#include "engine/module/Context.h"

namespace engine {

template <class In, class Out>
class IModule {
public:
    virtual ~IModule() = default;
    virtual std::string name() const = 0;
    virtual Result<Out> run(const In& in, const Context& ctx) = 0;
};

}  // namespace engine
