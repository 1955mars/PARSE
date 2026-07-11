// M0-5: Segmentation golden test. Runs connected-components clustering on the synthetic
// M0 fixture and asserts >=2 clusters plus the mug cluster's bbox against committed golden
// values (data/sample/README.md). Also checks determinism across runs.
#include <gtest/gtest.h>

#include "engine/modules/ingest/IngestModule.h"
#include "engine/modules/segmentation/SegmentationModule.h"

using namespace engine;

namespace {
std::string sample(const char* name) { return std::string(PARSE_SAMPLE_DIR) + "/" + name; }

GaussianCloud load_cloud() {
    IngestModule ing;
    Context ctx;
    IngestRequest req{sample("scene.ply"), ""};
    auto r = ing.run(req, ctx);
    EXPECT_TRUE(bool(r)) << (r ? "" : r.error().message);
    return r.value().cloud;
}

// The one non-background cluster on the sample scene is the mug.
const ObjectCluster& mug(const ObjectSet& os) {
    for (const auto& o : os.objects)
        if (o.id != ObjectSet::kBackgroundId) return o;
    ADD_FAILURE() << "no non-background cluster";
    return os.objects.front();
}
}  // namespace

TEST(Segmentation, AtLeastTwoClusters) {
    auto cloud = load_cloud();
    SegmentationModule seg;
    Context ctx;
    auto r = seg.run(cloud, ctx);
    ASSERT_TRUE(bool(r)) << (r ? "" : r.error().message);
    EXPECT_GE(r.value().objects.size(), 2u);
}

TEST(Segmentation, BackgroundIsLargest) {
    auto cloud = load_cloud();
    SegmentationModule seg;
    Context ctx;
    auto os = seg.run(cloud, ctx).value();
    ASSERT_FALSE(os.objects.empty());
    EXPECT_EQ(os.objects.front().id, ObjectSet::kBackgroundId);
    for (const auto& o : os.objects)
        EXPECT_LE(o.splat_indices.size(), os.objects.front().splat_indices.size());
}

TEST(Segmentation, MugBboxGolden) {
    auto cloud = load_cloud();
    SegmentationModule seg;
    Context ctx;
    auto os = seg.run(cloud, ctx).value();
    const auto& b = mug(os).bounds;
    const float tol = 5e-3f;
    EXPECT_NEAR(b.min().x(), 0.155f, tol);
    EXPECT_NEAR(b.min().y(), 0.755f, tol);
    EXPECT_NEAR(b.min().z(), 0.055f, tol);
    EXPECT_NEAR(b.max().x(), 0.280f, tol);
    EXPECT_NEAR(b.max().y(), 0.855f, tol);
    EXPECT_NEAR(b.max().z(), 0.145f, tol);
    // Mug is ~1600 splats per the fixture.
    EXPECT_NEAR(static_cast<double>(mug(os).splat_indices.size()), 1600.0, 80.0);
}

TEST(Segmentation, PartitionsAllSplats) {
    auto cloud = load_cloud();
    SegmentationModule seg;
    Context ctx;
    auto os = seg.run(cloud, ctx).value();
    std::size_t total = 0;
    for (const auto& o : os.objects) total += o.splat_indices.size();
    EXPECT_EQ(total, cloud.splats.size());  // no splats dropped on this clean fixture
}

TEST(Segmentation, Deterministic) {
    auto cloud = load_cloud();
    SegmentationModule seg;
    Context ctx;
    auto a = seg.run(cloud, ctx).value();
    auto b = seg.run(cloud, ctx).value();
    ASSERT_EQ(a.objects.size(), b.objects.size());
    for (std::size_t i = 0; i < a.objects.size(); ++i) {
        EXPECT_EQ(a.objects[i].id, b.objects[i].id);
        EXPECT_EQ(a.objects[i].splat_indices, b.objects[i].splat_indices);
    }
}
