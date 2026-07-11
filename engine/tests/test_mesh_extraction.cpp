// M0-6: MeshExtraction golden/behavior test. Ingests + segments the synthetic fixture, meshes
// the mug cluster, and asserts the acceptance criteria: watertight + manifold (every edge shared
// by exactly two triangles), > 100 triangles, sane placement, and determinism.
#include <gtest/gtest.h>

#include <map>
#include <utility>

#include "engine/modules/ingest/IngestModule.h"
#include "engine/modules/segmentation/SegmentationModule.h"
#include "engine/modules/mesh/MeshExtractionModule.h"

using namespace engine;

namespace {
std::string sample(const char* name) { return std::string(PARSE_SAMPLE_DIR) + "/" + name; }

GaussianCloud load_cloud() {
    IngestModule ing;
    Context ctx;
    auto r = ing.run(IngestRequest{sample("scene.ply"), ""}, ctx);
    EXPECT_TRUE(bool(r)) << (r ? "" : r.error().message);
    return r.value().cloud;
}

// The one non-background cluster on the sample scene is the mug.
ObjectCluster mug_cluster(const GaussianCloud& cloud) {
    SegmentationModule seg;
    Context ctx;
    auto os = seg.run(cloud, ctx).value();
    for (const auto& o : os.objects)
        if (o.id != ObjectSet::kBackgroundId) return o;
    ADD_FAILURE() << "no non-background cluster";
    return os.objects.front();
}

std::map<std::pair<int, int>, int> edge_use(const Mesh& m) {
    std::map<std::pair<int, int>, int> uses;
    auto bump = [&](int a, int b) {
        if (a > b) std::swap(a, b);
        uses[{a, b}]++;
    };
    for (const auto& t : m.tris) {
        bump(t.x(), t.y());
        bump(t.y(), t.z());
        bump(t.z(), t.x());
    }
    return uses;
}

Mesh mesh_mug(float voxel = 0.005f) {
    const GaussianCloud cloud = load_cloud();
    MeshExtractionModule mod;
    Context ctx;
    MeshRequest req{&cloud, mug_cluster(cloud), voxel};
    auto r = mod.run(req, ctx);
    EXPECT_TRUE(bool(r)) << (r ? "" : r.error().message);
    return r ? r.value() : Mesh{};
}
}  // namespace

TEST(MeshExtraction, WatertightManifoldOverHundredTris) {
    const Mesh mesh = mesh_mug();
    ASSERT_GT(mesh.verts.size(), 0u);
    EXPECT_GT(mesh.tris.size(), 100u);  // M0-6 acceptance

    // Manifold + watertight: every undirected edge is shared by exactly two triangles.
    for (const auto& [edge, count] : edge_use(mesh))
        EXPECT_EQ(count, 2) << "edge (" << edge.first << "," << edge.second << ") used "
                            << count << " times";

    // Euler characteristic is even (chi = 2 - 2*genus) for any closed orientable surface.
    const long V = long(mesh.verts.size());
    const long E = long(edge_use(mesh).size());
    const long F = long(mesh.tris.size());
    EXPECT_EQ((V - E + F) % 2, 0) << "V=" << V << " E=" << E << " F=" << F;
}

TEST(MeshExtraction, MeshLandsInMugRegion) {
    const Mesh mesh = mesh_mug();
    // Golden mug bbox from data/sample/README.md, padded by the ellipsoid/voxel margin.
    Eigen::AlignedBox3f expect(Eigen::Vector3f(0.155f, 0.755f, 0.055f),
                               Eigen::Vector3f(0.280f, 0.855f, 0.145f));
    expect.min().array() -= 0.05f;
    expect.max().array() += 0.05f;
    EXPECT_TRUE(expect.contains(mesh.centroid)) << mesh.centroid.transpose();
    for (const auto& v : mesh.verts) EXPECT_TRUE(expect.contains(v)) << v.transpose();
}

TEST(MeshExtraction, Deterministic) {
    const Mesh a = mesh_mug();
    const Mesh b = mesh_mug();
    ASSERT_EQ(a.verts.size(), b.verts.size());
    ASSERT_EQ(a.tris.size(), b.tris.size());
    for (std::size_t i = 0; i < a.verts.size(); ++i)
        EXPECT_TRUE(a.verts[i] == b.verts[i]) << "vertex " << i << " differs";
    for (std::size_t i = 0; i < a.tris.size(); ++i)
        EXPECT_TRUE(a.tris[i] == b.tris[i]) << "triangle " << i << " differs";
}

TEST(MeshExtraction, RejectsBadRequests) {
    const GaussianCloud cloud = load_cloud();
    MeshExtractionModule mod;
    Context ctx;
    EXPECT_FALSE(bool(mod.run(MeshRequest{nullptr, {}, 0.01f}, ctx)));
    EXPECT_FALSE(bool(mod.run(MeshRequest{&cloud, {}, 0.01f}, ctx)));  // empty cluster
    EXPECT_FALSE(bool(mod.run(MeshRequest{&cloud, mug_cluster(cloud), 0.0f}, ctx)));
}
