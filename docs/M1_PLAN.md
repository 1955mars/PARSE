# M1 Plan — Real capture → twin → prompt rearrangement → splat re-render

*Extends `AGENT_BUILD_GUIDE.md` §10 (M1). Written after M0 proved the CPU vertical slice
(ingest→segment→mesh→physics→render on a synthetic fixture). M1 is the product demo on **real**
data with **prompt-driven rearrangement** and a **photorealistic splat render** of the result.*

**Status:** planning · **Starts after:** M0 green · **Updated:** July 2026

---

## Goal (the demo)
A real phone video → reconstructed twin → user prompt ("move the mug to the other side of the
table") → a physically-valid rearrangement → a **photorealistic splat render** of the new scene
from the original camera, that reads as the source image with the object moved.

## Gates / prerequisites
- **No CUDA box required — M1 runs on Apple Silicon.** Reconstruction *and* splat rendering can use
  **[msplat](https://github.com/rayanht/msplat) (Apache-2.0, pure Metal)** instead of CUDA gsplat.
  **Validated on this M4 Pro (SPIKE-4, below).** A cloud NVIDIA GPU is *optional* — only worth it for
  large scenes / faster batch training.
- **Real capture frames** (a phone video / photo set) to reconstruct — a data need, not hardware.
- **M0 merged and green.** ✅

### SPIKE-4 result — msplat on Apple Silicon (validated 2026-07-10)
Ran the full path on this M4 Pro: `pip install msplat` (654 KB prebuilt arm64 wheel, only numpy) →
trained the bundled Mip-NeRF 360 `garden` COLMAP scene **1200 iters in 4.7 s on Metal** (138,766 splats)
→ `export_ply` produced the **exact standard 3DGS layout** (62 props) → **our C++ engine ingested all
138,766 gaussians** unchanged → `render_from_pose` returned a photorealistic image. So msplat covers
**both M1-1 (train) and M1-4 (render)** locally, and its output is drop-in for our ingest.

**License filter (permissive shipping path):** ✅ **msplat** and ✅ **[Brush](https://github.com/ArthurBrussee/brush)**
are **Apache-2.0**. ✗ OpenSplat and gsplat-mps are **AGPLv3** — do not use in the product.

## Architecture delta from M0
The **recon service (Python, msplat — Metal on Apple Silicon; Apache-2.0)** comes online and does
double duty: it **reconstructs** (frames → splats via `train`/`export_ply`) *and* **renders splats**
(`render_from_pose`) — one library, so we don't build a splat renderer from scratch. (Brush is an
Apache-2.0 alternative; CUDA gsplat remains an option on an NVIDIA box for scale.) The **C++ engine**
still owns ingest→segment→mesh→physics→**rearrange** (CPU). The splat re-render is a Python step that
consumes the engine's rearrangement output (per-object transforms) + the segmented cloud.

> **Key render decision:** the rearrangement view is rendered **entirely as splats** — we move the
> moved object's *Gaussians* and rasterize the whole scene together. The mesh is only ever a
> **physics collision proxy**; it is never composited into the beauty render. This sidesteps the
> hard hybrid mesh+splat compositing problem (old SPIKE-5) completely.

---

## Tasks (sequenced; each has an acceptance check)

**M1-1 · Recon service** *(SPIKE-4 — msplat path validated, see above)* — `recon/` lane.
**COLMAP (Mac CPU) → msplat (Metal training) → `export_ply`**, wrapped to emit `scene.ply` +
`cameras.json` (the M0 artifact schema). ✅ real video → artifact the engine ingests. Runs on Apple
Silicon; an NVIDIA/gsplat path stays available for scale.

**M1-2 · Material adapter (LLM)** — `material` lane. *(dep: mesh)*
`Mesh + rendered crop → MaterialProps` (density/friction/restitution/is_static) via a vision LLM,
replacing M0's hand-set values. ✅ mocked in tests; real call behind an interface; sensible props on
the sample mug/table.

**M1-3 · Rearrange v1** — `rearrange` lane. *(dep: physics)*
`SceneGraph + prompt → vector<Arrangement>`: propose per-object rigid transforms, filter by
heuristics (no overlap, support, clear egress), and **validate each with the Physics module**
(drop-to-rest, stable, no fall-through). Score and rank. ✅ prompt "move the mug to the other side"
→ ≥1 physically-valid `Arrangement` placing the mug at a new, stable pose.

**M1-4 · Splat re-render** *(NEW — the photoreal render; uses msplat `render_from_pose`, Metal)* — `recon` lane. *(dep: M1-1, M1-3)*
Given an `Arrangement` (per-object rigid transform T=(R,t)) + the segmented `GaussianCloud`:
1. For each **moved** object's Gaussians: `μ' = R·μ + t`; compose `R` into the rotation quaternion
   (rotates the covariance); **rotate the SH coefficients by `R`** (Wigner-D) so view-dependent color
   follows the object — the easy-to-miss step (translation-only ⇒ SH unchanged); scale/opacity unchanged.
2. Concatenate moved-object + untouched-background Gaussians.
3. Rasterize with **msplat `render_from_pose`** (Metal) from the original capture camera.
✅ prompt → an image with the object visibly, correctly moved, from the source view. **v1 accepts
disocclusion holes** (see M1-5).

**M1-5 · Disocclusion inpainting** *(resolves [SPIKE-7], the hard gap)* — `recon` lane. ✅ **DONE (Tier-1).**
Moving an object reveals a **hole**: the background *under/behind* it was never observed. Resolution:
clean selection + on-device 2D fill, all permissive / no-CUDA.
- **Selection:** color+spatial region-growing (the engine's `SegmentationModule` rule) *fails* on a
  COLMAP-scaled splat — the density percolation window is razor-thin and wood ≈ stone in base color.
  Instead lift a **MobileSAM** (Apache-2.0) 2D mask to 3D by depth (`recon/tools/splat_segment.py`).
- **Fill:** repaint the vacated footprint with **LaMa** (Apache-2.0), ~12s on CPU
  (`recon/tools/splat_inpaint.py`). Most of the apparent hole is real background seen from other views;
  only the footprint under the object is truly unseen, so the fill stays small.
- **Result:** garden table relocated with no ground carried, origin healed (`docs/img/m1-5/`).
- **Tier-2 (GPU follow-up):** multi-view-consistent heal — 2D inpaint a reference view → lift to new
  Gaussians → cross-view refine (**AuraFusion360**-class, Apache-2.0, CUDA). Behind the recon Python
  boundary; for scale on an NVIDIA box.

**M1-6 · Gateway + clients** — `gateway` / `ios` / `web` lanes. *(dep: result schema)*
Thin API gateway; minimal iOS capture/upload; web Three.js viewer for the twin + result image.
✅ end-to-end from phone: capture → upload → prompt → view the rearranged render.

---

## New / changed spikes
- **[SPIKE-8] Local open-weight model for LLM logic** *(NEW, resolved-direction)* — run all LLM/VLM
  logic on-device (Apple Silicon, Metal, **no CUDA**), permissive-only. Runtime: **MLX** (`mlx-vlm` /
  `mlx-lm`; Ollama is also MLX-backed now). **Material VLM (M1-2):** **Qwen2.5-VL-3B** (Apache-2.0) or
  **SmolVLM2-2.2B** (Apache-2.0); Phi-3.5-vision (MIT) is an alt. **Rearrange text (future):**
  Qwen3-4B (Apache-2.0) or Phi-4-mini (MIT). Force valid JSON via grammar-constrained / schema-guided
  decoding so `VlmMaterialClassifier::parse_response` never sees malformed output. Avoid Gemma/Llama —
  custom acceptable-use licenses, not permissive. The model runs in a **Python sidecar in `recon/`**
  (respects the C++↔Python boundary); the engine's injected transport just POSTs the crop → gets JSON.
- **[SPIKE-7] Disocclusion inpainting** *(NEW)* — the real render gremlin (see M1-5). *Blocks v2 render.*
- **[SPIKE-5] Hybrid mesh+splat compositing — DROPPED.** The all-splats render decision above removes
  the need for it. Recorded for history.
- **[SPIKE-4] Recon invocation** — as build guide; resolved by M1-1.

## Sequencing (dependency DAG)
```
recon (M1-1) ──┬─→ Rearrange (M1-3) ─→ Splat re-render (M1-4) ─→ inpainting (M1-5)
               └─→ Material (M1-2)                       clients (M1-6, after gateway)
```

## Open decisions (defer, revisit at M1 kickoff)
- GPU / cloud provider.
- Prompt→transform strategy for Rearrange: geometric heuristics vs LLM-planned vs CSP/RL.
- How much of Rearrange is LLM vs pure geometry.
- Shadows/relighting after a move (the object's baked appearance + stale shadow) — likely M2.

## M0 carry-over cleanup
- **Fix the synthetic fixture camera orientation** (`recon/tools/make_synthetic_scene.py` writes y-*up*
  cameras; the render is correct COLMAP y-down, so the M0 render came out flipped). Regenerate
  `cameras.json`; `scene.ply` + golden values unaffected. Small PR.
