#pragma once
// Reads a standard 3D Gaussian Splatting PLY into a GaussianCloud. Private to the ingest lane.
// Field layout (SPIKE-3, documented in data/sample/README.md):
//   x y z  nx ny nz  f_dc_0..2  f_rest_0..44  opacity  scale_0..2  rot_0..3
// PLY encodes opacity as a logit and scale as log; this reader converts them to the
// contract's representation (opacity post-sigmoid [0,1]; scale linear). rot is (w,x,y,z).
#include <string>
#include "engine/module/Result.h"
#include "engine/types/GaussianCloud.h"

namespace engine::ingest {

Result<GaussianCloud> read_gaussian_ply(const std::string& path);

}  // namespace engine::ingest
