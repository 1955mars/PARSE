# clients/web — PARSE digital-twin viewer

A self-contained web viewer for the reconstructed twin + the rearrangement result. Raw WebGL
point-cloud renderer with orbit controls — **no dependencies, no build step** (matches the project's
permissive, self-contained ethos). One file: `index.html`.

## Run
Open `index.html` directly, or serve the folder:
```bash
python3 -m http.server -d clients/web 8080   # then open http://localhost:8080
```

## Load a scene
- **Drag & drop** a 3DGS `scene.ply` (from the recon service) onto the page, or
- pass `?scene=<url>` (e.g. `index.html?scene=/data/sample/scene.ply`).

The `.ply` is parsed in-browser (binary little-endian 3DGS): Gaussian means → points, `f_dc` → color,
`opacity` filters floaters. Clouds over ~400k points are stride-downsampled for smooth orbit. Y is
flipped on load (recon output is COLMAP y-down).

## Result panel
Consumes `contracts/schemas/result.schema.json` (`RearrangeResult`). A preview build can embed the
before/after render + the winning arrangement's `physically_valid` flag and `scores`. In the app these
come from the gateway (M1-6 gateway lane) alongside the scene.

## Controls
Drag to orbit · scroll to zoom · the slider sets point size.

## Notes
- Renders Gaussian **means as points** — a fast, dependency-free twin preview, not a full splat raster
  (that's the engine's `recon/tools/splat_render.py`). A WebGL splat pass is a later enhancement.
- `window.__PARSE_EMBEDDED__` lets a preview build inline a downsampled cloud + result for a zero-config
  demo; it's absent (null) in the repo copy, which loads via drop / `?scene=`.
