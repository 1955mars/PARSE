#include <gtest/gtest.h>

#include "engine/modules/physics/PhysicsModule.h"

using namespace engine;

namespace {

// Axis-aligned box centered at the local origin (centroid = 0), watertight, outward winding.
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

SceneObject box(int id, float hx, float hy, float hz, bool is_static) {
    SceneObject o;
    o.id = id;
    o.mesh = makeBox(hx, hy, hz);
    o.material.is_static = is_static;
    o.material.density_kg_m3 = 500.0f;
    o.material.friction = 0.6f;
    o.material.restitution = 0.0f;
    return o;
}

// Static table with its top surface at y = 0, plus a dynamic cube whose starting pose is set
// via the Arrangement `drop_y` metres above the table.
PhysicsRequest tableAndCube(float drop_y) {
    PhysicsRequest req;
    SceneObject table = box(0, 0.5f, 0.02f, 0.5f, true);
    table.transform = Eigen::Isometry3f(Eigen::Translation3f(0.f, -0.02f, 0.f));  // top at y=0
    SceneObject cube = box(1, 0.05f, 0.05f, 0.05f, false);
    req.scene.objects = {table, cube};
    req.arrangement.transforms = {table.transform,
                                  Eigen::Isometry3f(Eigen::Translation3f(0.f, drop_y, 0.f))};
    req.max_steps = 1200;
    return req;
}

}  // namespace

TEST(Physics, CubeSettlesOnTableNoFallThrough) {
    PhysicsModule mod;
    auto r = mod.run(tableAndCube(0.5f), {});
    ASSERT_TRUE(r) << r.error().message;
    EXPECT_TRUE(r.value().settled);

    const float y = r.value().resolved.transforms[1].translation().y();
    EXPECT_LT(y, 0.5f);       // it fell
    EXPECT_GT(y, 0.0f);       // did not pass through the table top (y=0)
    EXPECT_NEAR(y, 0.05f, 0.01f);  // rests on its half-height above the surface
    EXPECT_TRUE(r.value().resolved.physically_valid);
}

TEST(Physics, StaticOnlySceneSettlesImmediatelyUnchanged) {
    PhysicsRequest req;
    SceneObject table = box(0, 0.5f, 0.02f, 0.5f, true);
    table.transform = Eigen::Isometry3f(Eigen::Translation3f(1.f, 2.f, 3.f));
    req.scene.objects = {table};
    req.arrangement.transforms = {table.transform};

    PhysicsModule mod;
    auto r = mod.run(req, {});
    ASSERT_TRUE(r) << r.error().message;
    EXPECT_TRUE(r.value().settled);
    EXPECT_TRUE(r.value().resolved.transforms[0].translation().isApprox(Eigen::Vector3f(1, 2, 3)));
}

TEST(Physics, Deterministic) {
    PhysicsModule mod;
    auto a = mod.run(tableAndCube(0.4f), {});
    auto b = mod.run(tableAndCube(0.4f), {});
    ASSERT_TRUE(a);
    ASSERT_TRUE(b);
    EXPECT_TRUE(a.value().resolved.transforms[1].translation().isApprox(
        b.value().resolved.transforms[1].translation(), 1e-5f));
}

TEST(Physics, RejectsDegenerateDynamicMesh) {
    PhysicsRequest req;
    SceneObject bad;
    bad.id = 0;
    bad.material.is_static = false;
    bad.mesh.verts = {{0, 0, 0}, {1, 0, 0}};  // < 4 verts, no hull
    req.scene.objects = {bad};

    PhysicsModule mod;
    auto r = mod.run(req, {});
    EXPECT_FALSE(r);
}
