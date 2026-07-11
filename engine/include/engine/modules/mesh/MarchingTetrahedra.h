#pragma once
// Isosurface extraction over a regular scalar field (mesh lane geometry core).
// SPIKE-1 resolved self-contained (no Open3D/PCL/CGAL); see docs/spikes/SPIKE-1-geometry-stack.md.
// Marches tetrahedra (Kuhn/Freudenthal split) -> watertight, manifold, deterministic surface.
#include <cstdint>
#include <vector>
#include <Eigen/Core>
#include "engine/types/Mesh.h"

namespace engine::mesh_geom {

// Scalar field on a uniform grid; a corner is inside when value < iso. Layout x-fastest.
struct ScalarField {
    Eigen::Vector3i dims{0, 0, 0};                  // (nx,ny,nz), each >= 2
    Eigen::Vector3f origin{0.0f, 0.0f, 0.0f};
    float spacing = 1.0f;                           // voxel edge length (m)
    std::vector<float> values;                      // size == nx*ny*nz

    int index(int x, int y, int z) const { return x + dims.x() * (y + dims.y() * z); }
    float at(int x, int y, int z) const { return values[index(x, y, z)]; }
    Eigen::Vector3f pos(int x, int y, int z) const {
        return origin + spacing * Eigen::Vector3f(float(x), float(y), float(z));
    }
    bool valid() const {
        return dims.x() >= 2 && dims.y() >= 2 && dims.z() >= 2 &&
               values.size() == std::size_t(dims.x()) * dims.y() * dims.z();
    }
};

// Extract the iso surface as a watertight triangle mesh (vertices welded on shared edges).
// Empty if the field is entirely inside or outside. mesh.centroid = vertex centroid.
Mesh marching_tetrahedra(const ScalarField& field, float iso = 0.0f);

}  // namespace engine::mesh_geom
