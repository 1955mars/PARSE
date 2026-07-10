#pragma once
#include <vector>
#include <Eigen/Core>

namespace engine {

struct Mesh {
    std::vector<Eigen::Vector3f> verts;
    std::vector<Eigen::Vector3i> tris;
    Eigen::Vector3f centroid = Eigen::Vector3f::Zero();
};

}  // namespace engine
