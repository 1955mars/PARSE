#pragma once
// Reconstruction artifact, loaded from scene.ply produced by the (Python) recon service.
#include <array>
#include <cstdint>
#include <vector>
#include <Eigen/Core>
#include <Eigen/Geometry>

namespace engine {

struct Gaussian {
    Eigen::Vector3f mean;
    Eigen::Vector3f scale;          // linear scale (PLY stores log; convert on ingest)
    Eigen::Quaternionf rot;         // covariance = R S S^T R^T
    float opacity = 1.0f;           // post-sigmoid [0,1]
    std::array<float, 48> sh{};     // SH coeffs (deg 3, RGB); band 0 = base color
    std::int32_t object_id = -1;    // set by Segmentation; -1 = unassigned
};

struct GaussianCloud {
    std::vector<Gaussian> splats;
    Eigen::AlignedBox3f bounds;
};

}  // namespace engine
