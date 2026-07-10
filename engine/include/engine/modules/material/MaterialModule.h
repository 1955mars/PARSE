#pragma once
#include "engine/module/IModule.h"
#include "engine/types/Mesh.h"
#include "engine/types/Material.h"

namespace engine {

struct MaterialRequest { Mesh mesh; std::string rendered_crop_path; };

class MaterialModule : public IModule<MaterialRequest, MaterialProps> {
public:
    std::string name() const override { return "material"; }
    Result<MaterialProps> run(const MaterialRequest& in, const Context& ctx) override;
};

}  // namespace engine
