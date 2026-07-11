// SPIKE-1 proof: the self-contained marching-tetrahedra geometry core (the resolved geometry
// "stack") meshes an analytic implicit blob into a watertight, manifold, deterministic surface.
// This exercises the exact properties M0-6's MeshExtraction acceptance test needs (Euler
// characteristic, manifold edges, >100 tris) without yet wiring to GaussianCloud/ObjectCluster.
#include <gtest/gtest.h>

#include <cmath>
#include <map>

#include "engine/modules/mesh/MarchingTetrahedra.h"

using engine::mesh_geom::ScalarField;
using engine::mesh_geom::marching_tetrahedra;

namespace {

// A signed-distance field for a sphere, sampled on an n^3 grid spanning [-half, +half] so the
// surface lies strictly inside the grid (guaranteeing a closed mesh).
ScalarField sphere_field(int n, float half, const Eigen::Vector3f& center, float radius) {
    ScalarField f;
    f.dims = {n, n, n};
    f.spacing = (2.0f * half) / float(n - 1);
    f.origin = {-half, -half, -half};
    f.values.resize(std::size_t(n) * n * n);
    for (int z = 0; z < n; ++z)
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x)
                f.values[f.index(x, y, z)] = (f.pos(x, y, z) - center).norm() - radius;
    return f;
}

// Count how many triangles reference each undirected edge.
std::map<std::pair<int, int>, int> edge_use(const engine::Mesh& m) {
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

}  // namespace

TEST(MarchingTetrahedra, MeshesSphereWatertightManifold) {
    const auto field = sphere_field(24, 1.0f, Eigen::Vector3f::Zero(), 0.6f);
    const engine::Mesh mesh = marching_tetrahedra(field, 0.0f);

    ASSERT_GT(mesh.verts.size(), 0u);
    EXPECT_GT(mesh.tris.size(), 100u);  // matches M0-6's >100-triangle criterion

    // Manifold + watertight: every edge is shared by exactly two triangles.
    const auto uses = edge_use(mesh);
    for (const auto& [edge, count] : uses) {
        EXPECT_EQ(count, 2) << "edge (" << edge.first << "," << edge.second
                            << ") shared by " << count << " triangles";
    }

    // Euler characteristic of a closed genus-0 surface: V - E + F == 2.
    const long V = long(mesh.verts.size());
    const long E = long(uses.size());
    const long F = long(mesh.tris.size());
    EXPECT_EQ(V - E + F, 2) << "V=" << V << " E=" << E << " F=" << F;
}

TEST(MarchingTetrahedra, VerticesLieOnSurface) {
    const Eigen::Vector3f center{0.1f, -0.05f, 0.2f};
    const float radius = 0.5f;
    const auto field = sphere_field(24, 1.0f, center, radius);
    const engine::Mesh mesh = marching_tetrahedra(field, 0.0f);

    ASSERT_GT(mesh.verts.size(), 0u);
    // Interpolated vertices sit on the true surface to within one voxel (linear interp error).
    for (const auto& v : mesh.verts) {
        const float d = (v - center).norm() - radius;
        EXPECT_LT(std::abs(d), field.spacing) << "vertex off-surface by " << d;
    }
    // Centroid of a centred-ish sphere lands near its centre.
    EXPECT_LT((mesh.centroid - center).norm(), field.spacing);
}

TEST(MarchingTetrahedra, Deterministic) {
    const auto field = sphere_field(20, 1.0f, Eigen::Vector3f::Zero(), 0.55f);
    const engine::Mesh a = marching_tetrahedra(field, 0.0f);
    const engine::Mesh b = marching_tetrahedra(field, 0.0f);

    ASSERT_EQ(a.verts.size(), b.verts.size());
    ASSERT_EQ(a.tris.size(), b.tris.size());
    for (std::size_t i = 0; i < a.verts.size(); ++i)
        EXPECT_TRUE(a.verts[i] == b.verts[i]) << "vertex " << i << " differs";
    for (std::size_t i = 0; i < a.tris.size(); ++i)
        EXPECT_TRUE(a.tris[i] == b.tris[i]) << "triangle " << i << " differs";
}

TEST(MarchingTetrahedra, EmptyWhenNoCrossing) {
    // Field entirely outside the surface (all positive) -> no isosurface.
    ScalarField f;
    f.dims = {8, 8, 8};
    f.spacing = 0.1f;
    f.values.assign(8 * 8 * 8, 1.0f);
    const engine::Mesh mesh = marching_tetrahedra(f, 0.0f);
    EXPECT_TRUE(mesh.verts.empty());
    EXPECT_TRUE(mesh.tris.empty());
}

TEST(MarchingTetrahedra, RejectsDegenerateField) {
    ScalarField f;  // default dims (0,0,0) -> invalid
    const engine::Mesh mesh = marching_tetrahedra(f, 0.0f);
    EXPECT_TRUE(mesh.verts.empty());
    EXPECT_TRUE(mesh.tris.empty());
}
