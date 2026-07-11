#!/usr/bin/env python3
"""Visualize SegmentationModule output on data/sample/scene.ply.

Faithful Python port of engine/src/modules/segmentation/SegmentationModule.cpp
(color-gated overlap-edge union-find) — renders splats coloured by cluster id.
Regenerate: python3 tools/viz_segmentation.py
"""
from pathlib import Path
import numpy as np
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

C0 = 0.28209479177387814
LINK_R, COLOR_D, MIN_SPLATS = 0.06, 0.15, 20   # SegmentationModule::Config defaults
ROOT = Path(__file__).resolve().parents[1]

def load_ply(path):
    raw = path.read_bytes()
    end = raw.index(b"end_header\n") + len(b"end_header\n")
    props = [l.split()[-1] for l in raw[:end].decode().splitlines() if l.startswith("property float")]
    n = int([l for l in raw[:end].decode().splitlines() if l.startswith("element vertex")][0].split()[-1])
    data = np.frombuffer(raw[end:], "<f4").reshape(n, len(props))
    idx = {p: i for i, p in enumerate(props)}
    xyz = data[:, [idx["x"], idx["y"], idx["z"]]].astype(np.float64)
    rgb = 0.5 + C0 * data[:, [idx["f_dc_0"], idx["f_dc_1"], idx["f_dc_2"]]].astype(np.float64)
    return xyz, np.clip(rgb, 0, 1)

def segment(xyz, rgb):
    n = len(xyz)
    parent = np.arange(n)
    def find(x):
        while parent[x] != x:
            parent[x] = parent[parent[x]]; x = parent[x]
        return x
    def unite(a, b):
        a, b = find(a), find(b)
        if a != b: parent[b] = a
    cell = {}
    for i, p in enumerate(xyz):
        cell.setdefault(tuple(np.floor(p / LINK_R).astype(int)), []).append(i)
    for i, p in enumerate(xyz):
        ci = tuple(np.floor(p / LINK_R).astype(int))
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                for dz in (-1, 0, 1):
                    for j in cell.get((ci[0]+dx, ci[1]+dy, ci[2]+dz), ()):
                        if j <= i: continue
                        if np.sum((xyz[i]-xyz[j])**2) > LINK_R**2: continue
                        if np.sum((rgb[i]-rgb[j])**2) > COLOR_D**2: continue
                        unite(i, j)
    roots = np.array([find(i) for i in range(n)])
    comps = [np.where(roots == r)[0] for r in np.unique(roots)]
    comps = sorted([c for c in comps if len(c) >= MIN_SPLATS], key=lambda c: (-len(c), c[0]))
    labels = np.full(n, -1)
    for cid, c in enumerate(comps):     # 0 = largest = background
        labels[c] = cid
    return labels, comps

def main():
    xyz, rgb = load_ply(ROOT / "data/sample/scene.ply")
    labels, comps = segment(xyz, rgb)
    names = {0: "background / table", 1: "mug"}
    palette = np.array([[0.80, 0.60, 0.30], [0.85, 0.15, 0.15], [0.2, 0.4, 0.9], [0.3, 0.7, 0.3]])

    fig = plt.figure(figsize=(11, 5))
    for si, (elev, azim, title) in enumerate([(18, -60, "perspective"), (89, -90, "top-down")]):
        ax = fig.add_subplot(1, 2, si + 1, projection="3d")
        for cid in range(len(comps)):
            m = labels == cid
            ax.scatter(xyz[m, 0], xyz[m, 2], xyz[m, 1], s=3, depthshade=True,
                       color=palette[cid % len(palette)],
                       label=f"{names.get(cid, f'obj {cid}')}  ({m.sum()})")
        ax.view_init(elev=elev, azim=azim)
        ax.set_title(title); ax.set_xlabel("x"); ax.set_ylabel("z"); ax.set_zlabel("y")
        ax.set_box_aspect((1, 1, 0.9))
        if si == 0: ax.legend(loc="upper left", fontsize=8, markerscale=3)
    fig.suptitle(f"M0-5 Segmentation — {len(comps)} clusters "
                 f"(link {LINK_R} m, color {COLOR_D}); 0=background, 1=mug", fontsize=11)
    out = ROOT / "docs/images/m0-5-segmentation.png"
    out.parent.mkdir(parents=True, exist_ok=True)
    fig.tight_layout()
    fig.savefig(out, dpi=110, bbox_inches="tight")

    # validation vs golden mug bbox
    mug = xyz[labels == 1]
    print(f"clusters: {len(comps)}  sizes: {[len(c) for c in comps]}")
    print(f"mug bbox min {np.round(mug.min(0),3).tolist()} max {np.round(mug.max(0),3).tolist()}")
    print(f"wrote {out}  ({out.stat().st_size//1024} KB)")

if __name__ == "__main__":
    main()
