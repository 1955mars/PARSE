#pragma once
#include <functional>
#include <string>
#include "engine/module/Result.h"
#include "engine/module/Context.h"
#include "engine/types/Material.h"
#include "engine/modules/material/MaterialModule.h"   // MaterialRequest

namespace engine {

// The inference seam. Real inference is a vision-LLM; tests inject a mock; the offline
// default is a geometry heuristic. Kept separate from MaterialModule so the network call
// is swappable and engine-core stays deterministic + network-free.
struct MaterialClassifier {
    virtual ~MaterialClassifier() = default;
    virtual Result<MaterialProps> classify(const MaterialRequest& in, const Context& ctx) const = 0;
};

// Named material -> physical props (SI). Deterministic; the shared source of "sensible" values.
MaterialProps material_preset(const std::string& name);

// Offline, deterministic fallback: guesses a material from the mesh AABB (size + flatness).
// Coarse by design — the real signal is the VLM; this only guarantees usable props with no network.
class HeuristicMaterialClassifier : public MaterialClassifier {
public:
    Result<MaterialProps> classify(const MaterialRequest& in, const Context& ctx) const override;
};

// The real seam: a vision-LLM call. The transport (prompt + image path -> raw JSON reply) is
// injected, so engine-core needs no HTTP client and tests can supply a canned response. Any
// transport/parse failure falls back to the heuristic so the pipeline always yields props.
class VlmMaterialClassifier : public MaterialClassifier {
public:
    using Transport = std::function<Result<std::string>(const std::string& prompt,
                                                        const std::string& image_path)>;
    explicit VlmMaterialClassifier(Transport transport) : transport_(std::move(transport)) {}
    Result<MaterialProps> classify(const MaterialRequest& in, const Context& ctx) const override;

    static std::string build_prompt(const MaterialRequest& in);
    static Result<MaterialProps> parse_response(const std::string& json);   // flat JSON -> props

private:
    Transport transport_;
    HeuristicMaterialClassifier fallback_;
};

}  // namespace engine
