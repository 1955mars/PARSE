// M0-9: end-to-end integration test. Runs the whole M0 slice through the Orchestrator on the
// committed fixture (ingest -> segment -> mesh -> physics -> render) and asserts the §7 CLI
// criterion: a valid, non-empty PNG is produced. Per-module correctness is covered elsewhere.
#include <gtest/gtest.h>

#include <cstdint>
#include <fstream>
#include <vector>

#include "engine/pipeline/Orchestrator.h"

using namespace engine;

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
