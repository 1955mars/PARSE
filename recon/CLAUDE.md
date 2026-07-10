# recon/ — reconstruction service (Python + CUDA)

Turns a folder of frames into the engine's input artifact: `scene.ply` (trained Gaussians)
+ `cameras.json`. Pipeline: **COLMAP** (poses/SfM) → **gsplat** (Apache-2.0) training.

- **Never called from C++.** The C++ engine consumes the files only (hard language boundary).
- Output MUST conform to `../contracts/schemas/scene_artifact.schema.json`.
- Do NOT use graphdeco-inria/gaussian-splatting (non-commercial). Use gsplat.
- First job: **SPIKE-4** — minimal frames→artifact run; then produce the M0-0 sample fixture.
