#pragma once
// Isosurface extraction over a regular scalar field — the geometry core of the mesh lane.
//
// SPIKE-1 (Open3D vs PCL+CGAL) is resolved in favour of a self-contained implementation;
// see docs/spikes/SPIKE-1-geometry-stack.md. Rationale in one line: Open3D has no vcpkg
// port and PCL/CGAL pull tens of Boost libs (plus gmp/mpfr/qhull) that would bloat the
// laptop-testable `engine-core` build, while M0 only needs voxel-grid + isosurfacing, which
// is a small deterministic algorithm we own (matches §6 "MeshExtraction … OURS (voxel+MC)").
//
// We march *tetrahedra* rather than cubes: each grid cell is split into 6 tetrahedra using the
// Kuhn/Freudenthal triangulation (a globally conforming simplicial complex), so the extracted
// surface is watertight and manifold with no ambiguous-face cases — exactly the property M0-6's
// acceptance test (Euler characteristic) needs. Output is deterministic given the same field.
#include <cstdint>
#include <vector>
#include <Eigen/Core>
#include "engine/types/Mesh.h"

namespace engine::mesh_geom {

// A scalar field sampled on a uniform axis-aligned grid. The isosurface `field(x)=iso` is
// extracted; by convention a corner is *inside* the surface when its value < iso (SDF sign:
// negative inside). Values are laid out x-fastest: index(x,y,z) = x + nx*(y + ny*z).
struct ScalarField {
    Eigen::Vector3i dims{0, 0, 0};                  // samples per axis (nx,ny,nz), each >= 2
    Eigen::Vector3f origin{0.0f, 0.0f, 0.0f};       // world position of sample (0,0,0)
    float spacing = 1.0f;                           // uniform voxel edge length (metres)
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

// Extract the iso=`iso` surface as a triangle mesh. Vertices are welded along shared grid
// edges (one vertex per crossed edge) so adjacent triangles reference identical indices,
// yielding a manifold, watertight surface where the field is fully sampled (i.e. the inside
// region does not touch the grid boundary). `mesh.centroid` is set to the vertex centroid.
// A field that is entirely inside or outside produces an empty mesh.
Mesh marching_tetrahedra(const ScalarField& field, float iso = 0.0f);

}  // namespace engine::mesh_geom
