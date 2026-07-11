#include <gtest/gtest.h>

#include <cstdint>
#include <fstream>
#include <vector>

#include "engine/modules/render/RenderModule.h"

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
    return m;
}

// Camera on +Z looking down -Z toward the origin (world->cam: 180° about Y, pushed back).
Camera lookAtOrigin(int w, int h, float dist) {
    Camera c;
    c.K = {float(w), float(w), w / 2.f, h / 2.f, w, h};
    c.pose.R << -1, 0, 0, 0, 1, 0, 0, 0, -1;  // flips X and Z so world -Z maps to cam +Z
    c.pose.t = Eigen::Vector3f(0, 0, dist);
    c.id = "test";
    return c;
}

// A box resting on a wide slab, both in front of the camera.
SceneGraph boxOnSlab() {
    SceneGraph g;
    SceneObject slab; slab.id = 0; slab.mesh = makeBox(0.5f, 0.02f, 0.5f);
    slab.transform = Eigen::Isometry3f(Eigen::Translation3f(0, -0.1f, 0));
    SceneObject box; box.id = 1; box.mesh = makeBox(0.06f, 0.06f, 0.06f);
    box.transform = Eigen::Isometry3f(Eigen::Translation3f(0, -0.02f, 0));
    g.objects = {slab, box};
    return g;
}

std::vector<std::uint8_t> readAll(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

std::string tmp(const char* name) { return std::string(PARSE_TMP_DIR) + "/" + name; }

}  // namespace

TEST(Render, WritesNonEmptyPngWithForeground) {
    RenderModule mod;
    RenderRequest req{boxOnSlab(), lookAtOrigin(128, 128, 1.5f), tmp("render_fg.png")};
    auto r = mod.run(req, {});
    ASSERT_TRUE(r) << r.error().message;

    auto bytes = readAll(r.value());
    ASSERT_GT(bytes.size(), 100u);
    const std::uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};  // valid PNG signature
    for (int i = 0; i < 8; ++i) EXPECT_EQ(bytes[i], sig[i]);
    // IHDR + IDAT + IEND chunk types present.
    auto has = [&](const char* t) {
        for (std::size_t i = 0; i + 4 <= bytes.size(); ++i)
            if (bytes[i] == t[0] && bytes[i+1] == t[1] && bytes[i+2] == t[2] && bytes[i+3] == t[3])
                return true;
        return false;
    };
    EXPECT_TRUE(has("IHDR"));
    EXPECT_TRUE(has("IDAT"));
    EXPECT_TRUE(has("IEND"));
}

// Foreground actually drawn: an empty scene is pure background; the box-on-slab is not.
TEST(Render, ForegroundDiffersFromEmptyScene) {
    RenderModule::Config cfg; cfg.width = 96; cfg.height = 96;
    RenderModule mod(cfg);
    auto cam = lookAtOrigin(96, 96, 1.5f);

    auto empty = mod.run({SceneGraph{}, cam, tmp("render_empty.png")}, {});
    auto full  = mod.run({boxOnSlab(), cam, tmp("render_full.png")}, {});
    ASSERT_TRUE(empty) << empty.error().message;
    ASSERT_TRUE(full)  << full.error().message;
    EXPECT_NE(readAll(empty.value()), readAll(full.value()));
}

TEST(Render, Deterministic) {
    RenderModule mod;
    auto cam = lookAtOrigin(64, 64, 1.5f);
    auto a = mod.run({boxOnSlab(), cam, tmp("render_a.png")}, {});
    auto b = mod.run({boxOnSlab(), cam, tmp("render_b.png")}, {});
    ASSERT_TRUE(a);
    ASSERT_TRUE(b);
    EXPECT_EQ(readAll(a.value()), readAll(b.value()));
}

TEST(Render, RejectsMissingCameraSize) {
    RenderModule mod;
    Camera cam = lookAtOrigin(0, 0, 1.5f);  // zero intrinsics + no Config override
    cam.K.width = 0; cam.K.height = 0;
    auto r = mod.run({boxOnSlab(), cam, tmp("render_bad.png")}, {});
    EXPECT_FALSE(r);
}

TEST(Render, RejectsEmptyOutPath) {
    RenderModule mod;
    auto r = mod.run({boxOnSlab(), lookAtOrigin(32, 32, 1.5f), ""}, {});
    EXPECT_FALSE(r);
}
