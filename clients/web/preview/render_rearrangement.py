#!/usr/bin/env python3
"""Render the rearrangement preview: move ONE object out of a 3DGS scene and heal the space it left,
seen from 4 angles as before/after image pairs. Consumes recon/tools (splat_render) + LaMa for the heal.

The core fix this captures — segmenting a *whole* movable object out of a splat scene:
  A top-down SAM mask lifted to 3D grabs only the object's TOP SKIN (a tabletop + what sits on it);
  the legs/pedestal are occluded from above, so moving that skin looks like nothing moved. Instead we
  select the whole vertical COLUMN of the object's ground footprint, from its top down to just above
  the floor — capturing top + pedestal + legs as one rigid body — and cut above the floor slab so the
  ground never travels with it. See object_column() / heal_footprint() below.

Footprint/move/angle constants here are the garden-sample config (data/m1-4-garden/scene_hifi.ply).
Regenerate with:  python clients/web/preview/render_rearrangement.py <scene.ply> <out_dir>
"""
import sys, time, pathlib
import numpy as np, cv2
from PIL import Image

REPO = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / "recon" / "tools"))
from splat_render import load_ply, orbit_camera, render  # noqa: E402

# --- garden-sample object config (SAM localizes the footprint; these are its result) ---
CX, CZ = 0.05, 0.16          # object ground-footprint centre (world XZ, metres)
RXZ = 0.38                   # footprint radius; up-axis is -Y (smaller Y = higher)
Y_TOP, Y_FLOOR = 0.02, 0.70  # object column: top .. just ABOVE the paving slab (~0.85) so no floor travels
MOVE = np.array([-1.8, 0.0, -0.3])   # relocation vector (metres)
HEAL_RXZ, HEAL_Y = 0.46, 0.86        # generous footprint for the heal mask (down to the floor)
ANGLES = [(1.0, -0.5, 2.0), (1.0, 0.0, 2.0), (1.0, 0.5, 2.0), (0.92, -0.22, 1.45)]


def object_column(xyz, cx=CX, cz=CZ, rxz=RXZ, y_top=Y_TOP, y_floor=Y_FLOOR):
    """Whole rigid object = vertical column of its footprint, top→just-above-floor. Near the floor only
    the thin central legs belong to it, so shed wide+low gaussians (those are the floor slab)."""
    r = np.hypot(xyz[:, 0] - cx, xyz[:, 2] - cz)
    sel = (r < rxz) & (xyz[:, 1] > y_top) & (xyz[:, 1] < y_floor)
    sel &= ~((xyz[:, 1] > 0.55) & (r > 0.18))
    return sel


def heal_footprint(xyz, cx=CX, cz=CZ, rxz=HEAL_RXZ, y_top=Y_TOP, y_floor=HEAL_Y):
    """A GENEROUS column (wider, down to the floor) used only to build the inpaint mask — so the heal
    erases the object's entire original area including any low cross-brace/leg stubs the tight move
    selection leaves behind. Decoupling 'what moves' from 'what is healed' is what removes ghosts."""
    r = np.hypot(xyz[:, 0] - cx, xyz[:, 2] - cz)
    return (r < rxz) & (xyz[:, 1] > y_top) & (xyz[:, 1] < y_floor)


def main(ply_path, out_dir):
    out = pathlib.Path(out_dir); out.mkdir(parents=True, exist_ok=True)
    g = load_ply(ply_path)
    # light floater cull for cleaner renders (keeps the vast majority)
    smax = g["scale"].max(1); d = np.linalg.norm(g["xyz"] - np.median(g["xyz"], 0), axis=1)
    kp = (smax < np.percentile(smax, 97)) & (d < np.percentile(d, 96))
    g = {k: v[kp] for k, v in g.items()}

    sel = object_column(g["xyz"])
    print(f"object selection: {int(sel.sum())} gaussians", flush=True)
    g2 = {k: v.copy() for k, v in g.items()}; g2["xyz"][sel] += MOVE
    foot_sel = heal_footprint(g["xyz"])
    gobj = {k: v[foot_sel].copy() for k, v in g.items()}; gobj["col"] = np.ones_like(gobj["col"])

    from simple_lama_inpainting import SimpleLama
    lama = SimpleLama()
    for i, (elev, azim, dm) in enumerate(ANGLES, 1):
        t = time.time()
        cam = orbit_camera(g["xyz"], elev=elev, azim=azim, dist_mul=dm)
        Image.fromarray(render(g, cam)).save(out / f"ang{i}_before.png")
        after = render(g2, cam)
        foot = (render(gobj, cam, bg=(0, 0, 0)).max(2) > 40).astype(np.uint8) * 255
        hole = cv2.dilate(cv2.morphologyEx(foot, cv2.MORPH_CLOSE, np.ones((9, 9), np.uint8)),
                          np.ones((27, 27), np.uint8), 1)
        healed = lama(Image.fromarray(after), Image.fromarray(hole)).resize(Image.fromarray(after).size)
        healed.save(out / f"ang{i}_after.png")
        print(f"angle {i} (elev {elev}, azim {azim}) done in {time.time()-t:.0f}s", flush=True)
    print("all angles done", flush=True)


if __name__ == "__main__":
    ply = sys.argv[1] if len(sys.argv) > 1 else str(REPO / "data/m1-4-garden/scene_hifi.ply")
    odir = sys.argv[2] if len(sys.argv) > 2 else str(pathlib.Path(__file__).parent / "renders")
    main(ply, odir)
