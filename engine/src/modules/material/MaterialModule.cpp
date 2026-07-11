#include "engine/modules/material/MaterialModule.h"
#include "engine/modules/material/MaterialClassifier.h"

#include <memory>
#include <utility>

namespace engine {

MaterialModule::MaterialModule()
    : classifier_(std::make_shared<HeuristicMaterialClassifier>()) {}

MaterialModule::MaterialModule(std::shared_ptr<const MaterialClassifier> classifier)
    : classifier_(std::move(classifier)) {}

MaterialModule::~MaterialModule() = default;

Result<MaterialProps> MaterialModule::run(const MaterialRequest& in, const Context& ctx) {
    if (!classifier_) return Result<MaterialProps>::err("material", "no classifier", 1);
    return classifier_->classify(in, ctx);
}

}  // namespace engine
