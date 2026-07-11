# Third-party licenses (shipping path must be permissive)

Record each dependency + license here as it's added. Reconstruction: **gsplat (Apache-2.0)**,
COLMAP (BSD). Do NOT add graphdeco-inria/gaussian-splatting (non-commercial).

Engine geometry stack: **none added** — SPIKE-1 (M0-4) resolved isosurfacing to a self-contained
marching-tetrahedra implementation (Eigen-only, already a core dep). No Open3D/PCL/CGAL in the
shipping path. See `docs/spikes/SPIKE-1-geometry-stack.md`.

Physics (M0-7): **Bullet3 (Zlib)** — rigid-body drop-to-rest via vcpkg `bullet3`.
