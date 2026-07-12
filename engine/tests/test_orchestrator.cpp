// M0-9: end-to-end integration test. Runs the whole M0 slice through the Orchestrator on the
// committed fixture (ingest -> segment -> mesh -> physics -> render) and asserts the §7 CLI
// criterion: a valid, non-empty PNG is produced. Per-module correctness is covered elsewhere.
#include <gtest/gtest.h>

#include <cstdint>
#include <fstream>
#include <memory>
#include <vector>

#include "engine/modules/material/MaterialClassifier.h"
#include "engine/pipeline/Orchestrator.h"

using namespace engine;

namespace {
// Records that the orchestrator asked it to classify, and returns a fixed material.
struct MockClassifier : MaterialClassifier {
    mutable int calls = 0;
    Result<MaterialProps> classify(const MaterialRequest&, const Context&) const override {
        ++calls;
        return Result<MaterialProps>::ok(material_preset("wood"));
    }
};
}  // namespace

namespace {
std::string sample(const char* name) { return std::string(PARSE_SAMPLE_DIR) + "/" + name; }
std::string tmp(const char* name) { return std::string(PARSE_TMP_DIR) + "/" + name; }

std::vector<std::uint8_t> readAll(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

PipelineRequest fixtureReq(const std::string& out) {
    return {sample("scene.ply"), sample("cameras.json"), "mug", out};
}
}  // namespace

TEST(Orchestrator, RunsM0SliceToPng) {
    Orchestrator orch;
    auto r = orch.runM0(fixtureReq(tmp("m0_slice.png")), {});
    ASSERT_TRUE(bool(r)) << (r ? "" : r.error().message);

    auto bytes = readAll(r.value());
    ASSERT_GT(bytes.size(), 100u);
    const std::uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    for (int i = 0; i < 8; ++i) EXPECT_EQ(bytes[i], sig[i]);
}

TEST(Orchestrator, Deterministic) {
    Orchestrator orch;
    auto a = orch.runM0(fixtureReq(tmp("m0_a.png")), {});
    auto b = orch.runM0(fixtureReq(tmp("m0_b.png")), {});
    ASSERT_TRUE(bool(a)) << (a ? "" : a.error().message);
    ASSERT_TRUE(bool(b)) << (b ? "" : b.error().message);
    EXPECT_EQ(readAll(a.value()), readAll(b.value()));
}

TEST(Orchestrator, MissingSceneErrors) {
    Orchestrator orch;
    auto r = orch.runM0({sample("does_not_exist.ply"), sample("cameras.json"), "mug",
                         tmp("m0_missing.png")}, {});
    EXPECT_FALSE(bool(r));
}

// M1-6 gateway path: prompt-driven rearrangement renders a PNG and emits a RearrangeResult JSON
// (contracts/schemas/result.schema.json) the gateway returns to clients.
TEST(Orchestrator, RearrangeEmitsResultJson) {
    PipelineRequest req;
    req.ply_path = sample("scene.ply");
    req.cameras_json_path = sample("cameras.json");
    req.target_label = "mug";
    req.out_png = tmp("rearr.png");
    req.prompt = "move the mug to the other side of the table";
    req.result_json_path = tmp("rearr_result.json");

    Orchestrator orch;
    auto r = orch.runRearrange(req, {});
    ASSERT_TRUE(bool(r)) << (r ? "" : r.error().message);

    // PNG produced.
    auto png = readAll(r.value());
    ASSERT_GT(png.size(), 100u);
    const std::uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    for (int i = 0; i < 8; ++i) EXPECT_EQ(png[i], sig[i]);

    // result.json exists, is a JSON object with the schema's required keys and the scene id.
    std::ifstream jf(req.result_json_path);
    std::string js{std::istreambuf_iterator<char>(jf), std::istreambuf_iterator<char>()};
    ASSERT_FALSE(js.empty());
    EXPECT_EQ(js.front(), '{');
    EXPECT_EQ(js.back(), '}');
    EXPECT_NE(js.find("\"scene_id\":\"scene\""), std::string::npos);
    EXPECT_NE(js.find("\"arrangements\":["), std::string::npos);
    EXPECT_NE(js.find("\"transforms\":"), std::string::npos);
    EXPECT_NE(js.find("\"physically_valid\":"), std::string::npos);
    EXPECT_NE(js.find("\"scores\":"), std::string::npos);
    EXPECT_NE(js.find("goal_match"), std::string::npos);
}

// An injected material classifier is invoked for the target and doesn't break the run.
TEST(Orchestrator, InjectedMaterialClassifierIsUsed) {
    PipelineRequest req;
    req.ply_path = sample("scene.ply");
    req.cameras_json_path = sample("cameras.json");
    req.target_label = "mug";
    req.out_png = tmp("mat_rearr.png");
    req.prompt = "move the mug to the other side of the table";

    auto mock = std::make_shared<MockClassifier>();
    Orchestrator orch;
    orch.set_material_classifier(mock);
    auto r = orch.runRearrange(req, {});
    ASSERT_TRUE(bool(r)) << (r ? "" : r.error().message);
    EXPECT_GT(mock->calls, 0);   // the target's material was inferred, not hand-set
}

// --normalize-scale rescales the scene to a canonical metric span (for COLMAP output); on the
// already-metric fixture it must still run end to end and produce a render.
TEST(Orchestrator, NormalizeScaleRunsEndToEnd) {
    PipelineRequest req;
    req.ply_path = sample("scene.ply");
    req.cameras_json_path = sample("cameras.json");
    req.target_label = "mug";
    req.out_png = tmp("norm.png");
    req.prompt = "move the mug to the other side of the table";
    req.normalize_scale = true;

    Orchestrator orch;
    auto r = orch.runRearrange(req, {});
    ASSERT_TRUE(bool(r)) << (r ? "" : r.error().message);
    ASSERT_GT(readAll(r.value()).size(), 100u);
}

// The support model (findSupportTop + slab) must keep the object resting on its support: the best
// candidate is physically valid after the move. Guards against the "dropped from the scene top" bug.
TEST(Orchestrator, RearrangeBestCandidateIsValid) {
    PipelineRequest req;
    req.ply_path = sample("scene.ply");
    req.cameras_json_path = sample("cameras.json");
    req.target_label = "mug";
    req.out_png = tmp("valid.png");
    req.prompt = "move the mug to the other side of the table";
    req.result_json_path = tmp("valid_result.json");

    Orchestrator orch;
    auto r = orch.runRearrange(req, {});
    ASSERT_TRUE(bool(r)) << (r ? "" : r.error().message);
    std::ifstream jf(req.result_json_path);
    std::string js{std::istreambuf_iterator<char>(jf), std::istreambuf_iterator<char>()};
    EXPECT_NE(js.find("\"physically_valid\":true"), std::string::npos);
}

// A per-Gaussian instances file whose count doesn't match the splat count is rejected (guards the
// index-alignment contract between recon's instance ids and the engine's splats).
TEST(Orchestrator, InstancesCountMismatchErrors) {
    const std::string p = tmp("bad.instances.bin");
    std::ofstream f(p, std::ios::binary);
    std::int32_t count = 5;
    f.write(reinterpret_cast<char*>(&count), 4);
    std::int32_t ids[5] = {0, 1, 0, 0, 0};
    f.write(reinterpret_cast<char*>(ids), sizeof(ids));
    f.close();

    PipelineRequest req;
    req.ply_path = sample("scene.ply");
    req.cameras_json_path = sample("cameras.json");
    req.out_png = tmp("inst_bad.png");
    req.prompt = "move the mug";
    req.instances_path = p;   // count 5 != the fixture's splat count -> error
    Orchestrator orch;
    EXPECT_FALSE(bool(orch.runRearrange(req, {})));
}

TEST(Orchestrator, RearrangeDeterministicResult) {
    auto run = [](const char* out, const char* res) {
        PipelineRequest req;
        req.ply_path = sample("scene.ply");
        req.cameras_json_path = sample("cameras.json");
        req.target_label = "mug";
        req.out_png = tmp(out);
        req.prompt = "move the mug to the other side of the table";
        req.result_json_path = tmp(res);
        Orchestrator o;
        auto r = o.runRearrange(req, {});
        EXPECT_TRUE(bool(r)) << (r ? "" : r.error().message);
        std::ifstream f(req.result_json_path);
        return std::string{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
    };
    EXPECT_EQ(run("rearr_a.png", "rearr_a.json"), run("rearr_b.png", "rearr_b.json"));
}
