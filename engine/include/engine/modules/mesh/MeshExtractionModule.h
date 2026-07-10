#pragma once
#include "engine/module/IModule.h"
#include "engine/types/GaussianCloud.h"
#include "engine/types/ObjectSet.h"
#include "engine/types/Mesh.h"

namespace engine {

struct MeshRequest { const GaussianCloud* cloud; ObjectCluster cluster; float voxel_size = 0.01f; };

class MeshExtractionModule : public IModule<MeshRequest, Mesh> {
public:
    std::string name() const override { return "mesh"; }
    Result<Mesh> run(const MeshRequest& in, const Context& ctx) override;
};

}  // namespace engine
