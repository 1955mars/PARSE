#pragma once
#include <cstddef>
#include "engine/module/IModule.h"
#include "engine/types/GaussianCloud.h"
#include "engine/types/ObjectSet.h"

namespace engine {

// Clusters splats via an overlap-edge graph -> connected components. An edge links two
// splats when they are spatially near AND similar in base color; pure proximity would
// merge objects that rest on one another (a mug 5 mm above a sparsely sampled table).
class SegmentationModule : public IModule<GaussianCloud, ObjectSet> {
public:
    struct Config {
        float link_radius_m = 0.06f;      // max mean-to-mean distance for an edge (m)
        float color_dist = 0.15f;         // max RGB (base color) distance for an edge
        std::size_t min_cluster_splats = 20;  // drop specks below this size
    };

    SegmentationModule() = default;
    explicit SegmentationModule(Config cfg) : cfg_(cfg) {}
    std::string name() const override { return "segmentation"; }
    Result<ObjectSet> run(const GaussianCloud& in, const Context& ctx) override;

private:
    Config cfg_;
};

}  // namespace engine
