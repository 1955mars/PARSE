#pragma once
#include <memory>
#include <string>
#include "engine/module/IModule.h"
#include "engine/types/Mesh.h"
#include "engine/types/Material.h"

namespace engine {

struct MaterialRequest { Mesh mesh; std::string rendered_crop_path; };

class MaterialClassifier;  // the inference seam (heuristic default / VLM / test mock)

// Infers physical MaterialProps for an object, replacing M0's hand-set values. The actual
// inference lives behind a MaterialClassifier so the real vision-LLM call is injectable and
// mockable; the default is a deterministic offline heuristic (no network in engine-core).
class MaterialModule : public IModule<MaterialRequest, MaterialProps> {
public:
    MaterialModule();                                              // default: heuristic classifier
    explicit MaterialModule(std::shared_ptr<const MaterialClassifier> classifier);
    ~MaterialModule() override;
    std::string name() const override { return "material"; }
    Result<MaterialProps> run(const MaterialRequest& in, const Context& ctx) override;

private:
    std::shared_ptr<const MaterialClassifier> classifier_;
};

}  // namespace engine
