# clients/web — PARSE digital-twin viewer

A self-contained web viewer for the reconstructed twin + the rearrangement result. WebGL2 **EWA splat**
renderer (projected 3D covariance, depth-sorted, alpha-composited) with orbit controls — **no runtime
dependencies** (matches the project's permissive, self-contained ethos). One file: `index.html`.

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
Consumes `contracts/schemas/result.schema.json` (`RearrangeResult`). The demo build embeds the 4-angle
before/after rearrangement + the winning arrangement's `physically_valid` flag and `scores`. In the app
these come from the gateway (M1-6 gateway lane) alongside the scene.

## Controls
Drag to orbit (held near the captured viewpoints) · scroll to zoom · the slider compares before/after.

## Demo build
`window.__PARSE_EMBEDDED__` lets a build inline a downsampled splat cloud + the rearrangement for a
zero-config demo; it's absent (null) in this repo copy, which loads via drop / `?scene=`. The generator
lives in [`preview/`](preview/README.md) — it renders the "move an object + heal the gap" result from a
`scene.ply` and assembles a self-contained page. See that README for how whole-object segmentation is
done (select the object's footprint **column**, not its top skin, and heal a generous footprint).

## Notes
- The hero orbit is clamped to the captured viewpoints, where a downsampled splat looks its best; the
  4 gallery angles are full-res renders from `recon/tools/splat_render.py`.
