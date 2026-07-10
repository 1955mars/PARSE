#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <Eigen/Geometry>
#include "engine/types/Mesh.h"
#include "engine/types/Material.h"

namespace engine {

struct SceneObject {
    std::int32_t id;
    Mesh mesh;
    MaterialProps material;
    Eigen::Isometry3f transform = Eigen::Isometry3f::Identity();
    std::string label;
};

struct SceneGraph {
    std::vector<SceneObject> objects;
    Eigen::Vector3f gravity{0.f, -9.81f, 0.f};
    float world_scale = 1.0f;       // COLMAP scale is ambiguous — record it here (meters/unit)
};

}  // namespace engine
