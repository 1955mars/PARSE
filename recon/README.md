# recon
Python reconstruction service. Produces `scene.ply` + `cameras.json` (conforms to
`../contracts/schemas/scene_artifact.schema.json`; loads in the C++ engine).

Pipeline: **COLMAP** (poses/SfM) → **[msplat](https://github.com/rayanht/msplat)** (Apache-2.0, Metal
on Apple Silicon) trains the Gaussians. Validated end-to-end (SPIKE-4) on this machine; see `docs/M1_PLAN.md`.

## Setup (Python 3.12+)
```bash
python3.12 -m venv .venv && source .venv/bin/activate
pip install -e .        # pulls msplat + numpy
```

## Usage
```bash
# from an existing COLMAP model (msplat only):
python -m recon.pipeline --colmap /path/to/colmap --out out/ --iterations 7000
# or full path from images (needs the `colmap` CLI on PATH):
python -m recon.pipeline --frames /path/to/images --out out/
```
Writes `out/scene.ply` + `out/cameras.json`. `--num-downscales N` trades quality for speed.
