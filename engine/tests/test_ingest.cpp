// M0-3: Ingest golden test. Loads the synthetic M0 fixture (data/sample) and asserts the
// splat count + cloud bounds match committed golden values, and that cameras.json parses.
// Golden values documented in data/sample/README.md.
#include <string>

#include <gtest/gtest.h>

#include "engine/modules/ingest/IngestModule.h"

using namespace engine;

namespace {
// PARSE_SAMPLE_DIR is injected by CMake (points at <repo>/data/sample).
std::string sample(const char* name) { return std::string(PARSE_SAMPLE_DIR) + "/" + name; }

IngestResult ingest_sample() {
    IngestModule m;
    Context ctx;
    IngestRequest req{sample("scene.ply"), sample("cameras.json")};
    auto r = m.run(req, ctx);
    EXPECT_TRUE(bool(r)) << (r ? "" : r.error().message);
    return r.value();
}
}  // namespace

TEST(Ingest, SplatCountGolden) {
    auto res = ingest_sample();
    EXPECT_EQ(res.cloud.splats.size(), 4040u);
}

TEST(Ingest, BoundsGolden) {
    auto res = ingest_sample();
    const auto& b = res.cloud.bounds;
    const float tol = 1e-3f;
    EXPECT_NEAR(b.min().x(), -0.5000f, tol);
    EXPECT_NEAR(b.min().y(), 0.0000f, tol);
    EXPECT_NEAR(b.min().z(), -0.3000f, tol);
    EXPECT_NEAR(b.max().x(), 0.5000f, tol);
    EXPECT_NEAR(b.max().y(), 0.8549f, 5e-3f);  // mug-handle top; looser tol
    EXPECT_NEAR(b.max().z(), 0.3000f, tol);
}

TEST(Ingest, DecodedFieldsAreInRange) {
    auto res = ingest_sample();
    ASSERT_FALSE(res.cloud.splats.empty());
    for (const auto& g : res.cloud.splats) {
        EXPECT_GE(g.opacity, 0.0f);   // sigmoid(logit) in [0,1]
        EXPECT_LE(g.opacity, 1.0f);
        EXPECT_GT(g.scale.x(), 0.0f);  // exp(log-scale) > 0
        EXPECT_NEAR(g.rot.norm(), 1.0f, 1e-4f);  // normalized quaternion
    }
}

TEST(Ingest, CamerasParsed) {
    auto res = ingest_sample();
    ASSERT_EQ(res.cameras.size(), 3u);
    const auto& c0 = res.cameras[0];
    EXPECT_EQ(c0.id, "frame_000");
    EXPECT_EQ(c0.K.width, 800);
    EXPECT_EQ(c0.K.height, 800);
    EXPECT_NEAR(c0.K.fx, 768.3928f, 1e-2f);
    EXPECT_NEAR(c0.K.cx, 400.0f, 1e-3f);
    // pose.R row-major: first row is [0, -0, 1]; pose.t[0] = -0.1.
    EXPECT_NEAR(c0.pose.R(0, 2), 1.0f, 1e-4f);
    EXPECT_NEAR(c0.pose.t(0), -0.1f, 1e-4f);
}

TEST(Ingest, MissingPlyIsError) {
    IngestModule m;
    Context ctx;
    IngestRequest req{sample("does_not_exist.ply"), ""};
    auto r = m.run(req, ctx);
    EXPECT_FALSE(bool(r));
    EXPECT_EQ(r.error().module, "ingest");
}
