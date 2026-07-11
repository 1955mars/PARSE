"""Object selection for splat editing: a 2D SAM mask lifted into 3D (the AuraFusion360-class
approach), replacing a hand-placed box so the cut follows the object, not the ground beneath it.

Why not color+spatial clustering (the engine's SegmentationModule rule)? On a COLMAP-scaled splat
the point density gives a razor-thin percolation window — below it nothing links, above it the whole
ground plane merges — and wood ≈ stone in base color, so the table won't separate. SAM segments the
table in the render by shape+appearance where raw color can't.

Pipeline: render RGB + surface depth → MobileSAM (Apache-2.0) mask from click points → lift Gaussians
that project into the mask AND sit at the front surface (depth gate excludes paving occluded *behind*
the tabletop). A single top-down mask can't see the occluded under-structure, so an optional geometric
closure fills the object's footprint+height hull. Requires the `segment` extra (see pyproject.toml).
"""
import numpy as np


def lift_mask_to_3d(g, cam, mask, depth, depth_tol=0.4):
    """Select Gaussians that project inside `mask` and lie within depth_tol of the front surface."""
    R, t = cam["R"], cam["t"]
    fx, fy, cx, cy = cam["fx"], cam["fy"], cam["cx"], cam["cy"]
    W, H = int(cam["W"]), int(cam["H"])
    Xc = g["xyz"] @ R.T + t
    z = Xc[:, 2]
    ui = np.round(fx * Xc[:, 0] / z + cx).astype(int)
    vi = np.round(fy * Xc[:, 1] / z + cy).astype(int)
    inb = (z > 0.2) & (ui >= 0) & (ui < W) & (vi >= 0) & (vi < H)
    idx = np.where(inb)[0]
    hit = mask[vi[idx], ui[idx]] & (np.abs(z[idx] - depth[vi[idx], ui[idx]]) < depth_tol)
    sel = np.zeros(len(z), bool)
    sel[idx[hit]] = True
    return sel


def geometric_closure(g, sel, radius_pct=96):
    """Add Gaussians inside the object's round footprint + height range — the occluded interior
    (lower stretcher, items beneath) a single top-down mask cannot observe.

    Note: this also sweeps in the ground slab *under* the object, so for a MOVE it drags the floor
    along. Prefer healing the vacated footprint (splat_inpaint) over closure for relocation; closure
    is useful when you want the whole solid volume (e.g. removal)."""
    b = g["xyz"][sel]
    cxz = b[:, [0, 2]].mean(0)
    rad = np.percentile(np.linalg.norm(b[:, [0, 2]] - cxz, axis=1), radius_pct)
    xz = g["xyz"][:, [0, 2]]
    inhull = ((np.linalg.norm(xz - cxz, axis=1) < rad)
              & (g["xyz"][:, 1] >= b[:, 1].min()) & (g["xyz"][:, 1] <= b[:, 1].max()))
    return sel | inhull


def sam_select(rgb, cam, depth, pos_pts, neg_pts, checkpoint, depth_tol=0.4, close=False, g=None):
    """Run MobileSAM on `rgb` with positive/negative click points (pixels), lift to 3D, close.

    pos_pts / neg_pts: arrays of [x, y] in pixels. Returns a boolean Gaussian mask.
    """
    from mobile_sam import sam_model_registry, SamPredictor
    sam = sam_model_registry["vit_t"](checkpoint=checkpoint).to("cpu").eval()
    pred = SamPredictor(sam)
    pred.set_image(rgb)
    pts = np.vstack([pos_pts, neg_pts]) if len(neg_pts) else np.asarray(pos_pts)
    lbl = np.array([1] * len(pos_pts) + [0] * len(neg_pts))
    masks, scores, _ = pred.predict(point_coords=pts, point_labels=lbl, multimask_output=True)
    mask = masks[int(np.argmax(scores))]
    sel = lift_mask_to_3d(g, cam, mask, depth, depth_tol)
    return geometric_closure(g, sel) if close else sel


if __name__ == "__main__":
    # Reference demo: segment the round table in the garden scene (points tuned for the demo view).
    import argparse, sys
    from pathlib import Path
    sys.path.insert(0, str(Path(__file__).parent))
    from splat_render import load_ply, orbit_camera, render
    from PIL import Image

    ap = argparse.ArgumentParser(description="SAM-lifted object selection for a splat .ply")
    ap.add_argument("ply")
    ap.add_argument("--checkpoint", required=True, help="path to mobile_sam.pt (Apache-2.0)")
    ap.add_argument("--out", default="selection.npy")
    ap.add_argument("--depth-tol", type=float, default=0.4)
    ap.add_argument("--close", action="store_true", help="add occluded interior (drags floor; for removal, not move)")
    a = ap.parse_args()

    g = load_ply(a.ply)
    cam = orbit_camera(g["xyz"], elev=1.0, azim=0.0, dist_mul=2.0)
    W, H = int(cam["W"]), int(cam["H"])
    rgb, depth, _ = render(g, cam, return_depth=True)
    pos = np.array([[W * 0.47, H * 0.505], [W * 0.465, H * 0.45]])          # table + vase
    neg = np.array([[W * 0.42, H * 0.57], [W * 0.55, H * 0.55], [W * 0.50, H * 0.605]])  # paving
    sel = sam_select(rgb, cam, depth, pos, neg, a.checkpoint, a.depth_tol, a.close, g)
    np.save(a.out, sel)
    Image.fromarray(render(g, cam, highlight=sel)).save(Path(a.out).with_suffix(".png"))
    print(f"selected {int(sel.sum())} Gaussians -> {a.out} (+ highlight .png)")
