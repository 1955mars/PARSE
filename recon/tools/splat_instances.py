"""SPIKE-9 — multi-instance segmentation of a Gaussian splat (segment EVERYTHING).

Training-free multi-view lift-and-vote (FlashSplat family, see docs/spikes/SPIKE-9-...md):
  render N views + depth  ->  SAM auto-masks per view  ->  project every Gaussian (depth-gated)
  ->  build a mask co-occurrence graph (masks sharing gaussians = same object)  ->  cluster into
  instances  ->  majority-vote a per-Gaussian instance id.

Output: <out>.npy (int32 instance id per Gaussian, -1 = unassigned) + <out>.png (coloured-by-instance
render for inspection). Permissive: MobileSAM (Apache-2.0) + numpy/scipy/Pillow.

  python splat_instances.py scene.ply --checkpoint mobile_sam.pt --out instances [--views 14 --width 1024]
"""
import argparse
import sys
import numpy as np
from PIL import Image
from scipy import sparse
from scipy.sparse.csgraph import connected_components

sys.path.insert(0, "/Users/mansoor/Sim2Reals/PARSE/recon/tools")
from splat_render import load_ply, orbit_camera, render  # noqa: E402

# A spread of orbit viewpoints (elev, azim, dist_mul) covering the scene from several sides + heights.
VIEWS = [(1.15, a, 1.9) for a in np.linspace(-1.2, 1.2, 7)] + \
        [(0.75, a, 1.7) for a in np.linspace(-1.0, 1.0, 5)] + \
        [(1.5, -0.4, 2.2), (1.5, 0.4, 2.2)]


def project(xyz, cam):
    Xc = xyz @ cam["R"].T + cam["t"]
    z = Xc[:, 2]
    u = cam["fx"] * Xc[:, 0] / np.where(z > 1e-6, z, 1e-6) + cam["cx"]
    v = cam["fy"] * Xc[:, 1] / np.where(z > 1e-6, z, 1e-6) + cam["cy"]
    return u, v, z


def label_image(masks, H, W):
    """Paint each pixel with the index of the SAM mask covering it (small masks last so a mug on a
    table wins over the table). -1 where no mask."""
    lab = -np.ones((H, W), np.int32)
    for i, m in sorted(enumerate(masks), key=lambda kv: -kv[1]["area"]):
        lab[m["segmentation"]] = i
    return lab


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ply")
    ap.add_argument("--checkpoint", required=True, help="mobile_sam.pt (Apache-2.0)")
    ap.add_argument("--out", required=True)
    ap.add_argument("--views", type=int, default=len(VIEWS))
    ap.add_argument("--width", type=int, default=1024)
    ap.add_argument("--depth-tol", type=float, default=0.03, help="fraction of median depth")
    ap.add_argument("--link-tau", type=float, default=0.10,
                    help="merge two masks if shared/max(size) >= this (tuned on the garden: 0.10 -> ~35 instances)")
    ap.add_argument("--min-gaussians", type=int, default=300, help="drop instances smaller than this")
    ap.add_argument("--use-cache", action="store_true", help="reuse cached per-view SAM membership")
    args = ap.parse_args()

    g = load_ply(args.ply)
    xyz = g["xyz"]
    n = len(xyz)
    print(f"loaded {n} gaussians", flush=True)

    import os
    cache = args.out + ".membership.npz"
    if args.use_cache and os.path.exists(cache):
        z = np.load(cache)
        rows, cols, n_nodes = z["rows"], z["cols"], int(z["n_nodes"])
        print(f"loaded membership cache ({n_nodes} masks)", flush=True)
    else:
        from mobile_sam import sam_model_registry, SamAutomaticMaskGenerator
        sam = sam_model_registry["vit_t"](checkpoint=args.checkpoint).to("cpu").eval()
        amg = SamAutomaticMaskGenerator(sam, points_per_side=32, pred_iou_thresh=0.86,
                                        stability_score_thresh=0.90, min_mask_region_area=400)
        views = VIEWS[:args.views]
        H = int(args.width * 0.66)
        rows_l, cols_l = [], []
        node_base = 0
        for vi, (elev, azim, dm) in enumerate(views):
            cam = orbit_camera(xyz, W=args.width, H=H, elev=elev, azim=azim, dist_mul=dm)
            rgb, depth, cover = render(g, cam, return_depth=True)
            masks = amg.generate(rgb)
            if not masks:
                continue
            W = int(cam["W"])
            lab = label_image(masks, H, W)
            u, v, zc = project(xyz, cam)
            px = np.round(u).astype(int); py = np.round(v).astype(int)
            inb = (zc > 0.2) & (px >= 0) & (px < W) & (py >= 0) & (py < H)
            gi = np.where(inb)[0]
            dz = depth[py[gi], px[gi]]
            tol = args.depth_tol * max(np.median(dz), 1e-3)
            vis = (np.abs(zc[gi] - dz) < tol) & (cover[py[gi], px[gi]] > 0.3)
            gi = gi[vis]
            mids = lab[py[gi], px[gi]]
            ok = mids >= 0
            gi, mids = gi[ok], mids[ok]
            rows_l.append(gi); cols_l.append(node_base + mids)
            node_base += len(masks)
            print(f"view {vi+1}/{len(views)}: {len(masks)} masks, {len(gi)} gaussian hits", flush=True)
        rows = np.concatenate(rows_l); cols = np.concatenate(cols_l); n_nodes = node_base
        np.savez(cache, rows=rows, cols=cols, n_nodes=n_nodes)
    M = sparse.csr_matrix((np.ones(len(rows), np.float32), (rows, cols)), shape=(n, n_nodes))

    # mask-mask co-occurrence (shared gaussians); link masks that share most of the smaller one.
    co = (M.T @ M).tocoo()
    node_size = np.asarray(M.sum(axis=0)).ravel()
    li, lj, ld = [], [], []
    for a, b, w in zip(co.row, co.col, co.data):
        if a >= b:
            continue
        # merge only if the two masks cover SUBSTANTIALLY THE SAME extent (relative to the larger):
        # min() lets a small object dissolve into a big ground mask; max() keeps them separate.
        denom = max(node_size[a], node_size[b])
        if denom > 0 and w / denom >= args.link_tau:
            li.append(a); lj.append(b); ld.append(1.0)
    graph = sparse.csr_matrix((ld + ld, (li + lj, lj + li)), shape=(n_nodes, n_nodes)) if li else \
        sparse.csr_matrix((n_nodes, n_nodes))
    n_inst, node_inst = connected_components(graph, directed=False)
    print(f"{n_nodes} masks -> {n_inst} raw instances", flush=True)

    # per-gaussian instance = the instance holding most of its mask hits
    node_inst = node_inst.astype(np.int32)
    hit_inst = node_inst[cols]                       # instance of each (gaussian,node) hit
    inst_of_gauss = -np.ones(n, np.int32)
    order = np.argsort(rows, kind="stable")
    r_sorted, h_sorted = rows[order], hit_inst[order]
    starts = np.searchsorted(r_sorted, np.arange(n))
    ends = np.searchsorted(r_sorted, np.arange(n) + 1)
    for gid in range(n):
        s, e = starts[gid], ends[gid]
        if e > s:
            vals = h_sorted[s:e]
            inst_of_gauss[gid] = np.bincount(vals).argmax()

    # drop tiny instances, then compact ids
    counts = np.bincount(inst_of_gauss[inst_of_gauss >= 0], minlength=n_inst)
    keep = counts >= args.min_gaussians
    remap = -np.ones(n_inst, np.int32)
    remap[keep] = np.arange(keep.sum())
    final = np.where(inst_of_gauss >= 0, remap[inst_of_gauss], -1)
    n_final = int(keep.sum())
    print(f"{n_final} instances after size filter (>= {args.min_gaussians} gaussians)", flush=True)

    np.save(args.out + ".npy", final)
    # engine-consumable sidecar: int32 count + int32[count] (PLY order) — read by parse --instances
    with open(args.out + ".bin", "wb") as fb:
        np.array([n], dtype="<i4").tofile(fb)
        final.astype("<i4").tofile(fb)

    # coloured-by-instance render for inspection
    rng = np.random.default_rng(1)
    palette = rng.uniform(0.15, 0.95, size=(max(n_final, 1), 3))
    gcol = g.copy()
    col = np.full((n, 3), 0.08, np.float32)
    m = final >= 0
    col[m] = palette[final[m]]
    gcol["col"] = col
    cam = orbit_camera(xyz, W=1400, H=920, elev=1.0, azim=0.1, dist_mul=1.9)
    Image.fromarray(render(gcol, cam, bg=(0.02, 0.02, 0.03))).save(args.out + ".png")
    print(f"wrote {args.out}.npy + {args.out}.png ({n_final} instances)", flush=True)


if __name__ == "__main__":
    main()
