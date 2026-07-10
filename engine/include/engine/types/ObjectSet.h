#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <Eigen/Geometry>

namespace engine {

struct ObjectCluster {
    std::int32_t id;
    std::vector<std::uint32_t> splat_indices;
    Eigen::AlignedBox3f bounds;
    std::string semantic_label;     // optional; filled by a later VLM pass
};

struct ObjectSet {
    std::vector<ObjectCluster> objects;   // background uses a reserved id (0)
    static constexpr std::int32_t kBackgroundId = 0;
};

}  // namespace engine
