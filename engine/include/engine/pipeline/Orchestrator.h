#pragma once
// Wires the M0 vertical slice: ingest -> segment -> mesh(one object) -> physics -> render.
// Owns no algorithm; it only sequences modules and passes shared types between them.
#include <memory>
#include <string>
#include "engine/module/Result.h"
#include "engine/module/Context.h"

namespace engine {

class MaterialClassifier;  // injected material inference (heuristic / VLM); fwd-declared

struct PipelineRequest {
    std::string ply_path;
    std::string cameras_json_path;
    std::string target_label;    // e.g. "mug"
    std::string out_png;
    std::string prompt;          // rearrangement instruction; empty => M0 single drop-to-rest
    std::string result_json_path;// if set, runRearrange writes a RearrangeResult JSON here
    std::string object_crop_path;// photographic crop of the target for the material VLM (optional)
    bool normalize_scale = false;// rescale to a canonical metric span (for COLMAP output, whose scale
                                 // is arbitrary); leave off for already-metric scenes (e.g. fixtures)
    std::string instances_path;  // per-Gaussian instance ids (recon multi-instance seg); if set, the
                                 // ObjectSet comes from these instead of the geometric SegmentationModule
    std::string instance_labels_path;  // "<id>\t<label>" per line (VLM); tags instances so a prompt
                                       // ("move the table") selects the right one
};

class Orchestrator {
public:
    // Inject a material classifier (e.g. a VLM-backed one). When set, the target object's physical
    // props come from it instead of hand-set defaults. Unset => M0 behaviour (hand-set props).
    void set_material_classifier(std::shared_ptr<const MaterialClassifier> classifier) {
        material_classifier_ = std::move(classifier);
    }

    Result<std::string> runM0(const PipelineRequest& req, const Context& ctx);  // returns out png

    // Prompt-driven rearrangement (M1-6 gateway path): ingest -> segment -> build scene ->
    // Rearrange(prompt) -> render the top candidate to out_png. If result_json_path is set,
    // serialize the ranked candidates to a RearrangeResult (contracts/schemas/result.schema.json).
    // Returns the out png path.
    Result<std::string> runRearrange(const PipelineRequest& req, const Context& ctx);

private:
    std::shared_ptr<const MaterialClassifier> material_classifier_;
};

}  // namespace engine
