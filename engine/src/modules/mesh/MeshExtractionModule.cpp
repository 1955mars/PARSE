#include "engine/modules/mesh/MeshExtractionModule.h"
namespace engine {
Result<Mesh> MeshExtractionModule::run(const MeshRequest& in, const Context& ctx) {
    (void)in; (void)ctx;
    // TODO(mesh): voxel grid + marching cubes (SPIKE-1 geometry stack). M0-6.
    return Result<Mesh>::err("mesh", "not implemented");
}
}  // namespace engine
