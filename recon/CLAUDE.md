# recon/ — reconstruction service (Python)

Turns a folder of frames into the engine's input artifact: `scene.ply` (trained Gaussians)
+ `cameras.json`. Pipeline: **COLMAP** (poses/SfM) → **msplat** (Apache-2.0, Metal on Apple Silicon)
training. Runs on this Mac — no CUDA (SPIKE-4 validated; see `../docs/M1_PLAN.md`). `pipeline.py` is the
wrapper; needs Python 3.12+.

- **Never called from C++.** The C++ engine consumes the files only (hard language boundary).
- Output MUST conform to `../contracts/schemas/scene_artifact.schema.json`.
- **Permissive-only:** msplat / Brush (Apache-2.0). Do NOT use graphdeco 3DGS, OpenSplat, or
  gsplat-mps (non-commercial / AGPL). CUDA gsplat stays an option on an NVIDIA box for scale.
