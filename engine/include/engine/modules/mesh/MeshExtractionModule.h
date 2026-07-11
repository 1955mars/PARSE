#pragma once
#include "engine/module/IModule.h"
#include "engine/types/GaussianCloud.h"
#include "engine/types/ObjectSet.h"
#include "engine/types/Mesh.h"

namespace engine {

// One object to mesh: the cloud plus the cluster (by splat index) selecting its splats.
struct MeshRequest {
    const GaussianCloud* cloud = nullptr;
    ObjectCluster cluster;
    float voxel_size = 0.01f;   // isosurface grid spacing (m)
};

// Voxelizes a cluster's splats into a union-of-ellipsoids occupancy field, then extracts a
// watertight/manifold surface via marching tetrahedra (see MarchingTetrahedra.h / SPIKE-1).
class MeshExtractionModule : public IModule<MeshRequest, Mesh> {
public:
    struct Config {
        float iso_std = 1.5f;       // surface at this Mahalanobis (std-dev) distance from a splat
        float opacity_floor = 0.1f; // ignore near-transparent splats (geometry noise)
        int max_cells = 8'000'000;  // guard against runaway grids
    };

    MeshExtractionModule() = default;
    explicit MeshExtractionModule(Config cfg) : cfg_(cfg) {}
    std::string name() const override { return "mesh"; }
    Result<Mesh> run(const MeshRequest& in, const Context& ctx) override;

private:
    Config cfg_;
};

}  // namespace engine
