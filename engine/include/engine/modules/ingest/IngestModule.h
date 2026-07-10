#pragma once
#include <string>
#include <vector>
#include "engine/module/IModule.h"
#include "engine/types/GaussianCloud.h"
#include "engine/types/Camera.h"

namespace engine {

struct IngestRequest { std::string ply_path; std::string cameras_json_path; };
struct IngestResult  { GaussianCloud cloud; std::vector<Camera> cameras; };

class IngestModule : public IModule<IngestRequest, IngestResult> {
public:
    std::string name() const override { return "ingest"; }
    Result<IngestResult> run(const IngestRequest& in, const Context& ctx) override;
};

}  // namespace engine
