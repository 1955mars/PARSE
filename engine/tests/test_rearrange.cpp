#include <gtest/gtest.h>

#include "engine/modules/rearrange/RearrangeModule.h"

using namespace engine;

namespace {

Mesh makeBox(float hx, float hy, float hz) {
    Mesh m;
    for (int i = 0; i < 8; ++i)
        m.verts.emplace_back((i & 1 ? hx : -hx), (i & 2 ? hy : -hy), (i & 4 ? hz : -hz));
    const int f[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4},
                         {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    for (auto& q : f) {
        m.tris.emplace_back(q[0], q[1], q[2]);
        m.tris.emplace_back(q[0], q[2], q[3]);
    }
    m.centroid = Eigen::Vector3f::Zero();
    return m;
}

SceneObject boxObj(int id, float hx, float hy, float hz, bool is_static,
                   const Eigen::Vector3f& pos, std::string label) {
    SceneObject o;
    o.id = id;
    o.mesh = makeBox(hx, hy, hz);
    o.material.is_static = is_static;
    o.material.density_kg_m3 = 500.0f;
    o.material.friction = 0.6f;
    o.material.restitution = 0.0f;
    o.material.material_name = label;
    o.label = label;
    o.transform = Eigen::Isometry3f(Eigen::Translation3f(pos));
    return o;
}

// A 1x1 m static table (top at y=0) with a 10 cm mug resting on the left (-x) side.
SceneGraph tableAndMug() {
    SceneGraph s;
    s.objects = {boxObj(0, 0.5f, 0.02f, 0.5f, true, {0.f, -0.02f, 0.f}, "table"),
                 boxObj(1, 0.05f, 0.05f, 0.05f, false, {-0.3f, 0.05f, 0.f}, "mug")};
    return s;
}

}  // namespace

TEST(Rearrange, MoveMugToOtherSideProducesValidCandidate) {
    RearrangeModule mod;
    auto r = mod.run({tableAndMug(), "move the mug to the other side of the table", 3}, {});
    ASSERT_TRUE(r) << r.error().message;
    ASSERT_FALSE(r.value().empty());

    const Arrangement& best = r.value().front();
    EXPECT_TRUE(best.physically_valid);

    const Eigen::Vector3f p = best.transforms[1].translation();
    EXPECT_GT(p.x(), 0.1f);                 // moved from -0.3 to the far (+x) side
    EXPECT_NEAR(p.x(), 0.3f, 0.12f);        // near the reflected goal
    EXPECT_NEAR(p.y(), 0.05f, 0.02f);       // resting on the table top, not sunk/floating
    EXPECT_GT(best.scores.at("goal_match"), 0.8f);

    // Table (static) is untouched.
    EXPECT_TRUE(best.transforms[0].translation().isApprox(Eigen::Vector3f(0.f, -0.02f, 0.f)));
}

TEST(Rearrange, Deterministic) {
    RearrangeModule mod;
    auto a = mod.run({tableAndMug(), "move the mug to the other side", 3}, {});
    auto b = mod.run({tableAndMug(), "move the mug to the other side", 3}, {});
    ASSERT_TRUE(a);
    ASSERT_TRUE(b);
    ASSERT_EQ(a.value().size(), b.value().size());
    EXPECT_TRUE(a.value().front().transforms[1].translation().isApprox(
        b.value().front().transforms[1].translation(), 1e-5f));
}

TEST(Rearrange, CenterPromptPlacesMugNearSupportCentre) {
    RearrangeModule mod;
    auto r = mod.run({tableAndMug(), "put the mug in the middle", 1}, {});
    ASSERT_TRUE(r) << r.error().message;
    ASSERT_FALSE(r.value().empty());
    const Eigen::Vector3f p = r.value().front().transforms[1].translation();
    EXPECT_NEAR(p.x(), 0.f, 0.12f);
    EXPECT_NEAR(p.z(), 0.f, 0.12f);
}

TEST(Rearrange, FallbackToSoleMovableWhenPromptNamesNoObject) {
    RearrangeModule mod;
    auto r = mod.run({tableAndMug(), "tidy up over there", 1}, {});
    ASSERT_TRUE(r) << r.error().message;
    EXPECT_FALSE(r.value().empty());
}

TEST(Rearrange, ErrorsWhenNoMovableTarget) {
    SceneGraph s;
    s.objects = {boxObj(0, 0.5f, 0.02f, 0.5f, true, {0.f, -0.02f, 0.f}, "table")};
    RearrangeModule mod;
    auto r = mod.run({s, "move the mug", 1}, {});
    EXPECT_FALSE(r);
}

TEST(Rearrange, ErrorsWhenNoSupportSurface) {
    SceneGraph s;
    s.objects = {boxObj(1, 0.05f, 0.05f, 0.05f, false, {0.f, 0.05f, 0.f}, "mug")};
    RearrangeModule mod;
    auto r = mod.run({s, "move the mug to the other side", 1}, {});
    EXPECT_FALSE(r);
}

TEST(Rearrange, RanksValidCandidatesFirst) {
    RearrangeModule mod;
    auto r = mod.run({tableAndMug(), "move the mug across the table", 3}, {});
    ASSERT_TRUE(r) << r.error().message;
    for (std::size_t i = 1; i < r.value().size(); ++i)
        EXPECT_FALSE(!r.value()[i - 1].physically_valid && r.value()[i].physically_valid)
            << "invalid candidate ranked above a valid one";
}
