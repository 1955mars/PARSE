# data/sample — M0 fixture (git-lfs)

M0-0 (one-time, needs a GPU): reconstruct a simple scene (table + single mug) with gsplat and
commit here:
- `scene.ply`      — trained 3DGS point cloud
- `cameras.json`   — conforms to ../../contracts/schemas/scene_artifact.schema.json

Until then the engine CLI has no input and the M0 integration test is skipped.
Track large binaries with git-lfs (`.ply`/`.png` are gitignored by default).
