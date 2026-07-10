#pragma once
#include "engine/module/IModule.h"
#include "engine/types/GaussianCloud.h"
#include "engine/types/ObjectSet.h"

namespace engine {

class SegmentationModule : public IModule<GaussianCloud, ObjectSet> {
public:
    std::string name() const override { return "segmentation"; }
    Result<ObjectSet> run(const GaussianCloud& in, const Context& ctx) override;
};

}  // namespace engine
