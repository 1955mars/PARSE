# data/sample — M0 fixture

**Synthetic** stand-in for the M0-0 reconstruction artifact (a table with a single mug),
so the engine's M0 slice can run before a real GPU capture exists. Generated deterministically
by [`recon/tools/make_synthetic_scene.py`](../../recon/tools/make_synthetic_scene.py)
(fixed seed) — regenerate with `python3 recon/tools/make_synthetic_scene.py`.

> This is not from real gsplat/COLMAP, so it does not fully exercise SPIKE-3 (real gsplat PLY
> field encoding). A real capture should replace it — tracked in `TASKS.md` (M1 backlog).

## Files
- `scene.ply` — binary_little_endian, **standard 3DGS property layout**:
  `x y z  nx ny nz  f_dc_0..2  f_rest_0..44  opacity  scale_0..2  rot_0..3`
  (SH degree 3 → 3 DC + 45 rest = 48 coeffs, matching `engine::Gaussian::sh`).
  `opacity` is a logit (pre-sigmoid), `scale_*` are log-scale, `rot_*` is `(w,x,y,z)`.
- `cameras.json` — a `SceneArtifact` conforming to
  [`contracts/schemas/scene_artifact.schema.json`](../../contracts/schemas/scene_artifact.schema.json);
  `pose.R` is world→camera, **row-major** (9), `pose.t = -R·center` (3).

## Golden values (for Ingest / Segmentation tests)
- gaussian count: **4040**
- bounds min: **[-0.5000, 0.0000, -0.3000]**, max: **[0.5000, 0.8549, 0.3000]** (meters, y-up)
- table top surface: **y = 0.75**; mug sits 5 mm above (drops to rest in physics)
- mug cluster bbox: min **[0.155, 0.755, 0.055]**, max **[0.280, 0.855, 0.145]** (≈1600 splats)
- 3 cameras, 800×800, orbiting the table at radius 1.676 m
