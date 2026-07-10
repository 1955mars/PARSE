#pragma once
#include <map>
#include <string>
#include <vector>
#include <Eigen/Geometry>

namespace engine {

struct Arrangement {
    std::vector<Eigen::Isometry3f> transforms;   // indexed by SceneObject order
    bool physically_valid = false;
    std::map<std::string, float> scores;          // e.g. {"openness":.., "flow":..}
};

}  // namespace engine
