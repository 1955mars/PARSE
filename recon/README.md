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

## ARKit / LiDAR capture → skip SfM (`arkit_to_colmap`)
A LiDAR iPhone already computes a **metric, gravity-aligned camera pose per frame** and a depth point
cloud — the exact thing COLMAP's SfM re-derives (slowly, and it *fragments* on hard handheld captures:
"no good initial image pair"). `recon.arkit_to_colmap` writes ARKit's poses + points straight into a
COLMAP-format model, so msplat trains on it via the existing `--colmap` path — **no SfM run**.

```bash
# capture.json = on-device export {intrinsics, frames:[{name, transform(4x4 ARKit c2w)}], points}
python -m recon.arkit_to_colmap capture.json --images frames/ --out colmap/
python -m recon.pipeline --colmap colmap/ --out out/          # msplat, seconds, deterministic
```
Wins: seconds not minutes, never fails to initialize, **real metric scale** (drop `--normalize-scale`
guesswork) and **+Y-up gravity alignment** for free. The camera-axis change of basis (ARKit -Z-forward
→ COLMAP +Z-forward) is pinned by `tests/test_arkit_to_colmap.py`. Poses can drift on large captures —
optionally refine later with a COLMAP bundle-adjust *seeded* by these poses.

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
Gaussians red. Sample output: `../docs/img/m1-4/garden_{before,after,after_tinted}.jpg`.

## Segment cleanly + heal the disocclusion (M1-5)
A box can't tell an object from the ground it rests on. `tools/splat_segment.py` segments the object
in 2D with **MobileSAM** (Apache-2.0) and lifts the mask into 3D by depth, so the cut follows the
object. `tools/splat_inpaint.py` then moves it and fills the vacated footprint with **LaMa**
(Apache-2.0) — all CPU/Metal, no CUDA. Install the extras: `pip install -e ".[edit]"`.
```bash
# 1) segment (needs mobile_sam.pt): writes a boolean selection.npy + a highlight preview
python tools/splat_segment.py scene.ply --checkpoint mobile_sam.pt --out table.npy
# 2) move the selected object and heal the hole it leaves
python tools/splat_inpaint.py scene.ply --selection table.npy --move=-1.8,0,-0.3 --out healed.png
```
Sample output: `../docs/img/m1-5/garden_{box_vs_sam,before,after,healed}.jpg`. Why SAM and not the
engine's color+spatial clustering? On a COLMAP-scaled splat the density gives a razor-thin percolation
window and wood ≈ stone in color, so region-growing can't isolate the table (see `docs/M1_PLAN.md`).
This is the on-device **Tier-1**; the multi-view-consistent heal (AuraFusion360-class) is the GPU-tier
follow-up.
