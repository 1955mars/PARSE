// M0-2 seed: shared types construct and Result<T> behaves. Grow with golden-file tests per lane.
#include <gtest/gtest.h>
#include "engine/module/Result.h"
#include "engine/types/GaussianCloud.h"
#include "engine/types/SceneGraph.h"

using namespace engine;

TEST(Result, OkAndErr) {
    auto ok = Result<int>::ok(42);
    ASSERT_TRUE(bool(ok));
    EXPECT_EQ(ok.value(), 42);

    auto e = Result<int>::err("m", "boom", 7);
    ASSERT_FALSE(bool(e));
    EXPECT_EQ(e.error().module, "m");
    EXPECT_EQ(e.error().code, 7);
}

TEST(Types, GaussianCloudConstructs) {
    GaussianCloud c;
    c.splats.push_back(Gaussian{});
    EXPECT_EQ(c.splats.size(), 1u);
    EXPECT_EQ(c.splats[0].object_id, -1);
}

TEST(Types, SceneGraphDefaults) {
    SceneGraph g;
    EXPECT_FLOAT_EQ(g.gravity.y(), -9.81f);
    EXPECT_FLOAT_EQ(g.world_scale, 1.0f);
}
