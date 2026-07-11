"""Disocclusion fill (M1-5 / SPIKE-7): after moving an object, inpaint the residual hole it leaves.

Tier-1, on-device and permissive: the moved object's *original screen footprint* ∩ the now-background
pixels gives a tight mask; LaMa (Apache-2.0) inpaints just that residual on the CPU in ~12s. Most of
the apparent hole is real background already observed from other views — only the footprint directly
under the object is truly unseen, so the mask (and the fill) stays small. The full multi-view-consistent
heal (2D inpaint reference view → lift to new Gaussians → cross-view refine, AuraFusion360-class) is the
GPU-tier follow-up. Requires the `inpaint` extra (see pyproject.toml).
"""
import numpy as np


def hole_mask(g, cam, sel, render_fn, close=9, dilate=27):
    """Mask = the moved object's original screen footprint (its silhouette before the move).

    Repainting the whole vacated footprint (not just the dark hole) also covers any occluded stubs
    or nearby clutter left behind — cleaner than masking only background-coloured pixels. `dilate`
    is generous so small adjacent objects at the base are swallowed too.
    """
    import cv2
    gobj = {k: v[sel].copy() for k, v in g.items()}
    gobj["col"] = np.ones_like(gobj["col"])                      # white silhouette on black
    foot = (render_fn(gobj, cam, bg=(0, 0, 0)).max(2) > 40).astype(np.uint8) * 255
    foot = cv2.morphologyEx(foot, cv2.MORPH_CLOSE, np.ones((close, close), np.uint8))
    return cv2.dilate(foot, np.ones((dilate, dilate), np.uint8), iterations=1)


def lama_heal(after_rgb, mask):
    """Inpaint `mask` in `after_rgb` (both HxW) with LaMa. Returns an RGB uint8 array."""
    from simple_lama_inpainting import SimpleLama
    from PIL import Image
    img = Image.fromarray(after_rgb)
    out = SimpleLama()(img, Image.fromarray(mask)).resize(img.size)
    return np.asarray(out.convert("RGB"))


if __name__ == "__main__":
    # Reference demo: move a pre-segmented object and heal the hole (segment with splat_segment.py first).
    import argparse, sys
    from pathlib import Path
    sys.path.insert(0, str(Path(__file__).parent))
    from splat_render import load_ply, orbit_camera, render
    from PIL import Image

    ap = argparse.ArgumentParser(description="Move a segmented object and heal the disocclusion")
    ap.add_argument("ply")
    ap.add_argument("--selection", required=True, help=".npy boolean mask from splat_segment.py")
    ap.add_argument("--move", required=True, help="dx,dy,dz world translation (use = for negatives)")
    ap.add_argument("--out", default="healed.png")
    a = ap.parse_args()

    g = load_ply(a.ply)
    cam = orbit_camera(g["xyz"], elev=1.0, azim=0.0, dist_mul=2.0)
    sel = np.load(a.selection)
    g2 = {k: v.copy() for k, v in g.items()}
    g2["xyz"][sel] += np.array([float(x) for x in a.move.split(",")])
    after = render(g2, cam)
    mask = hole_mask(g, cam, sel, render)
    healed = lama_heal(after, mask)
    Image.fromarray(healed).save(a.out)
    print(f"moved {int(sel.sum())} Gaussians, healed {int((mask > 0).sum())} px -> {a.out}")
