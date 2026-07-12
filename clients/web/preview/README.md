# clients/web/preview — preview generator

Produces the **zero-config demo build** of the viewer: a self-contained `index.html` with a downsampled
splat cloud (the interactive 3D twin) and the 4-angle before/after **rearrangement** inlined via
`window.__PARSE_EMBEDDED__`. The tracked `clients/web/index.html` stays data-less; this is the tooling
that fills it for a demo. Generated `renders/` and `dist/` are gitignored (reproducible, not tracked).

## Two steps

```bash
# 1. Render the rearrangement: move one object, heal the space it left, from 4 angles
python clients/web/preview/render_rearrangement.py <scene.ply> clients/web/preview/renders

# 2. Assemble the self-contained viewer (splat embed + gallery), < 16 MB
python clients/web/preview/build_viewer.py <scene.ply> clients/web/preview/renders clients/web/preview/dist/index.html
```

Defaults target the garden sample (`data/m1-4-garden/scene_hifi.ply`, gitignored — a 1.27 M-Gaussian
splat trained with msplat). Needs `recon/tools` (splat_render) plus `simple-lama-inpainting`, `opencv`,
`numpy<2`, `pillow` (the recon venv).

## The fix this encodes: segmenting a *whole* movable object

Naively, you'd take a SAM mask of the object and lift it to 3D. From a top-down view SAM only sees the
object's **top skin** — a tabletop and whatever sits on it — because the legs/pedestal are occluded.
Move that and it looks like nothing moved (only the vase shifts).

`render_rearrangement.py` instead selects the whole vertical **column** of the object's ground
footprint (`object_column()`): top → *just above* the floor slab. Two rules make it clean:

- **Cut above the floor.** Stop the column above the paving so the ground never travels with the
  object (otherwise a disc of floor moves too — the recurring "it took the floor" bug).
- **Decouple move from heal.** The tight move-selection leaves a low cross-brace/leg stub behind. The
  inpaint mask is built from a *separate, generous* footprint (`heal_footprint()`, down to the floor),
  so LaMa erases the entire original area — no ghost legs.

Verify a new object's constants by highlighting the selection from a **low** angle (where legs are
visible), not just top-down.
