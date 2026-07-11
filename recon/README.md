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

## Splat re-render after rearrange (M1-4)
`tools/splat_render.py` rasterizes any 3DGS `.ply` on the CPU (permissive: numpy + Pillow, no CUDA).
Unlike a trainer, it renders an *edited* cloud — so we can move an object's Gaussians and re-render
the scene as splats from the same view (EWA projection → depth-sort → alpha composite).
```bash
# re-render the garden with the round table moved onto the lawn (before + after):
python tools/splat_render.py scene.ply --out before.png after.png \
  --select=0,0.25,0.5,-3,0.9 --move=-1.8,0,-0.3        # cx,cz,rxz,ylo,yhi  and  dx,dy,dz
```
`--select` is a world-space box (XZ cylinder + Y band) picking the object; `--tint` marks the moved
Gaussians red. Sample output: `../docs/img/m1-4/garden_{before,after,after_tinted}.jpg`. The dark
patch behind a moved object is disocclusion (un-observed geometry) — inpainting is M1-5 / SPIKE-7.
