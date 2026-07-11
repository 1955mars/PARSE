# SPIKE-1 — Geometry stack: Open3D vs PCL+CGAL

**Status:** RESOLVED (M0-4, mesh lane) · **Decision:** self-contained (neither) · **Date:** 2026-07-10

## Question (from AGENT_BUILD_GUIDE §8)

Which stack builds cleanly via vcpkg on the dev OS and gives **voxel-grid + marching-cubes +
PLY I/O** with the least friction? Blocks MeshExtraction (M0-6) and Ingest (already done).

## What M0 actually needs

- **PLY I/O** — already solved: the ingest lane wrote a self-contained binary-LE PLY reader
  (`engine/src/modules/ingest/PlyReader.*`) with **no new dependency** (M0-3). Not a factor here.
- **Voxel grid + isosurface** — a dense scalar field sampled on a regular grid and one
  marching pass. §6 already classifies MeshExtraction as **"OURS (voxel+MC)"**; the library was
  only ever a convenience for the isosurfacing step.

So the decision reduces to: is pulling a heavy geometry library worth it just for marching cubes?

## Evidence (measured on this box: macOS 26 / arm64, vcpkg 2026-05-27)

| Candidate | vcpkg availability | Dependency footprint | Fit for `engine-core` |
|---|---|---|---|
| **Open3D** | **No port** (`ports/open3d` absent) | n/a — cannot be acquired in manifest mode | ✗ unavailable |
| **PCL** | port present | eigen3, flann, qhull, libpng, nanoflann + **~18 Boost libs** | heavy |
| **CGAL** | port present | gmp, mpfr, zlib + **~45 Boost libs** | heavy (gmp/mpfr on arm64) |

Commands used: `vcpkg version`; presence of `ports/{open3d,pcl,cgal}`; dependency lists read
from each port's `vcpkg.json`.

Key facts:
1. **Open3D has no vcpkg port at all**, so it fails the spike's own "builds cleanly via vcpkg"
   criterion outright (§4 mandates vcpkg manifest mode). Vendoring it as a submodule contradicts
   "reproducible vcpkg builds" and its build is famously slow/fragile on macOS arm64.
2. **PCL and CGAL build**, but each pulls tens of Boost libraries (CGAL also gmp/mpfr). Adding
   either to `engine-core` turns a seconds-long, laptop-testable, CI-green build into a minutes-
   long one and adds macOS-arm64 fragility — directly against the "engine-core stays green and
   fast" golden rule — to obtain an algorithm that is a few hundred lines.

## Decision

**Neither. Implement the geometry core ourselves** (Eigen-only, already a core dep), matching the
precedent the ingest lane set for PLY I/O. Concretely, isosurfacing is done with **marching
tetrahedra** (Kuhn/Freudenthal 6-tet split of each cell), not classic marching cubes, because:

- It is a globally **conforming** triangulation → the extracted surface is **watertight and
  manifold** with **no ambiguous-face cases** — exactly the property M0-6's acceptance test
  (Euler characteristic, manifold edges) requires, and hard to guarantee with plain MC.
- No 256-entry ambiguity tables to transcribe → correct from scratch, easy to audit.
- Deterministic (fixed cell visitation + edge-keyed vertex welding) → stable golden tests (§9).

If a future task needs heavyweight geometry ops (Poisson reconstruction, robust boolean ops,
alpha shapes) that are not worth reimplementing, revisit and add **CGAL** (it builds via vcpkg and
is the most capable of the three) behind the `full` preset — not `engine-core`.

## Deliverable (this task, M0-4)

- `engine/include/engine/modules/mesh/MarchingTetrahedra.h` + `engine/src/modules/mesh/MarchingTetrahedra.cpp`
  — `ScalarField` (uniform grid) → `marching_tetrahedra()` → `Mesh`.
- `engine/tests/test_mesh_geometry.cpp` — meshes an analytic sphere SDF and asserts the exact
  M0-6-style checks: >100 triangles, every edge shared by exactly 2 triangles (manifold/watertight),
  Euler characteristic V−E+F = 2, vertices on-surface within one voxel, byte-identical on re-run,
  and empty output for a non-crossing / degenerate field.

**Left for M0-6** (deliberately not done here): building the occupancy/SDF field from a
`GaussianCloud` + `ObjectCluster`, target-object selection, and wiring `MeshExtractionModule`.
`marching_tetrahedra` is the reusable primitive M0-6 will call.
