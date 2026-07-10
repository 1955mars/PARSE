// M0-2: shared types construct with the documented defaults, round-trip by value,
// and Result<T> behaves. Golden-file tests per lane grow from here.
#include <gtest/gtest.h>
#include "engine/module/Result.h"
#include "engine/types/Arrangement.h"
#include "engine/types/Camera.h"
#include "engine/types/GaussianCloud.h"
#include "engine/types/Material.h"
#include "engine/types/Mesh.h"
#include "engine/types/ObjectSet.h"
#include "engine/types/SceneGraph.h"

using namespace engine;

TEST(Result, OkAndErr) {
    auto ok = Result<int>::ok(42);
    ASSERT_TRUE(bool(ok));
    EXPECT_EQ(ok.value(), 42);

    auto e = Result<int>::err("m", "boom", 7);
    ASSERT_FALSE(bool(e));
    EXPECT_EQ(e.error().module, "m");
    EXPECT_EQ(e.error().message, "boom");
    EXPECT_EQ(e.error().code, 7);
}

TEST(Result, ErrDefaultCode) {
    auto e = Result<int>::err("m", "boom");
    ASSERT_FALSE(bool(e));
    EXPECT_EQ(e.error().code, 1);  // documented default
}

TEST(Types, GaussianDefaults) {
    Gaussian g;
    EXPECT_EQ(g.object_id, -1);       // -1 = unassigned until Segmentation runs
    EXPECT_FLOAT_EQ(g.opacity, 1.0f);
    EXPECT_EQ(g.sh.size(), 48u);      // SH deg 3, RGB
    EXPECT_FLOAT_EQ(g.sh[0], 0.0f);   // value-initialized
}

TEST(Types, GaussianCloudConstructs) {
    GaussianCloud c;
    Gaussian g;
    g.mean = Eigen::Vector3f(1.f, 2.f, 3.f);
    c.splats.push_back(g);
    c.bounds.extend(g.mean);

    GaussianCloud copy = c;  // round-trip by value
    ASSERT_EQ(copy.splats.size(), 1u);
    EXPECT_EQ(copy.splats[0].object_id, -1);
    EXPECT_TRUE(copy.splats[0].mean.isApprox(Eigen::Vector3f(1.f, 2.f, 3.f)));
    EXPECT_TRUE(copy.bounds.contains(Eigen::Vector3f(1.f, 2.f, 3.f)));
}

TEST(Types, CameraHoldsIntrinsicsAndPose) {
    Camera cam;
    cam.id = "cam0";
    cam.K = CameraIntrinsics{500.f, 500.f, 320.f, 240.f, 640, 480};
    cam.pose.R = Eigen::Matrix3f::Identity();
    cam.pose.t = Eigen::Vector3f(0.f, 0.f, -5.f);

    Camera copy = cam;
    EXPECT_EQ(copy.id, "cam0");
    EXPECT_FLOAT_EQ(copy.K.fx, 500.f);
    EXPECT_EQ(copy.K.width, 640);
    EXPECT_EQ(copy.K.height, 480);
    EXPECT_TRUE(copy.pose.R.isApprox(Eigen::Matrix3f::Identity()));
    EXPECT_TRUE(copy.pose.t.isApprox(Eigen::Vector3f(0.f, 0.f, -5.f)));
}

TEST(Types, MeshDefaultsAndRoundTrip) {
    Mesh m;
    EXPECT_TRUE(m.verts.empty());
    EXPECT_TRUE(m.tris.empty());
    EXPECT_TRUE(m.centroid.isApprox(Eigen::Vector3f::Zero()));

    m.verts = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    m.tris = {{0, 1, 2}};
    m.centroid = Eigen::Vector3f(1.f / 3, 1.f / 3, 0.f);

    Mesh copy = m;
    ASSERT_EQ(copy.verts.size(), 3u);
    ASSERT_EQ(copy.tris.size(), 1u);
    EXPECT_EQ(copy.tris[0], Eigen::Vector3i(0, 1, 2));
    EXPECT_TRUE(copy.centroid.isApprox(m.centroid));
}

TEST(Types, ObjectSetBackgroundIdAndClusters) {
    EXPECT_EQ(ObjectSet::kBackgroundId, 0);

    ObjectSet os;
    ObjectCluster bg{ObjectSet::kBackgroundId, {0u, 1u}, {}, "background"};
    ObjectCluster mug{1, {2u, 3u, 4u}, {}, "mug"};
    mug.bounds.extend(Eigen::Vector3f(0.1f, 0.2f, 0.3f));
    os.objects = {bg, mug};

    ObjectSet copy = os;
    ASSERT_EQ(copy.objects.size(), 2u);
    EXPECT_EQ(copy.objects[0].id, ObjectSet::kBackgroundId);
    EXPECT_EQ(copy.objects[1].semantic_label, "mug");
    EXPECT_EQ(copy.objects[1].splat_indices.size(), 3u);
    EXPECT_TRUE(copy.objects[1].bounds.contains(Eigen::Vector3f(0.1f, 0.2f, 0.3f)));
}

TEST(Types, MaterialDefaults) {
    MaterialProps m;  // documented hand-set defaults used in M0 physics
    EXPECT_FLOAT_EQ(m.density_kg_m3, 1000.0f);
    EXPECT_FLOAT_EQ(m.friction, 0.5f);
    EXPECT_FLOAT_EQ(m.restitution, 0.1f);
    EXPECT_FALSE(m.is_static);
    EXPECT_EQ(m.material_name, "unknown");
    EXPECT_FLOAT_EQ(m.confidence, 0.0f);
}

TEST(Types, SceneGraphDefaults) {
    SceneGraph g;
    EXPECT_TRUE(g.objects.empty());
    EXPECT_FLOAT_EQ(g.gravity.x(), 0.0f);
    EXPECT_FLOAT_EQ(g.gravity.y(), -9.81f);  // SI, y-up
    EXPECT_FLOAT_EQ(g.gravity.z(), 0.0f);
    EXPECT_FLOAT_EQ(g.world_scale, 1.0f);    // COLMAP scale recorded here
}

TEST(Types, SceneObjectDefaultTransformIsIdentity) {
    SceneObject o;
    o.id = 7;
    o.label = "table";
    o.material.is_static = true;
    EXPECT_TRUE(o.transform.isApprox(Eigen::Isometry3f::Identity()));

    SceneGraph g;
    g.objects.push_back(o);
    SceneGraph copy = g;
    ASSERT_EQ(copy.objects.size(), 1u);
    EXPECT_EQ(copy.objects[0].id, 7);
    EXPECT_TRUE(copy.objects[0].material.is_static);
}

TEST(Types, ArrangementDefaultsAndScores) {
    Arrangement a;
    EXPECT_FALSE(a.physically_valid);  // must be validated by Physics before trusting
    EXPECT_TRUE(a.transforms.empty());
    EXPECT_TRUE(a.scores.empty());

    a.transforms.push_back(Eigen::Isometry3f::Identity());
    a.scores["openness"] = 0.8f;
    a.physically_valid = true;

    Arrangement copy = a;
    EXPECT_TRUE(copy.physically_valid);
    ASSERT_EQ(copy.transforms.size(), 1u);
    EXPECT_TRUE(copy.transforms[0].isApprox(Eigen::Isometry3f::Identity()));
    EXPECT_FLOAT_EQ(copy.scores.at("openness"), 0.8f);
}
