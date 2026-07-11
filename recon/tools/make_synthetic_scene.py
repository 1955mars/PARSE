#!/usr/bin/env python3
"""Generate a SYNTHETIC gsplat-style scene: a table with a single mug.

This is a stand-in for the real reconstruction service (COLMAP + gsplat, SPIKE-4)
so the C++ engine's M0 slice (ingest -> segment -> mesh -> physics -> render) has a
deterministic fixture to run against before a real capture exists (task M0-0).

Output (into --out-dir, default data/sample/):
  scene.ply     binary_little_endian, standard 3D Gaussian Splatting property layout:
                x y z  nx ny nz  f_dc_0..2  f_rest_0..44  opacity  scale_0..2  rot_0..3
                (SH degree 3 -> 3 DC + 45 rest = 48 coeffs, matching engine Gaussian::sh)
  cameras.json  list of pinhole cameras (3DGS convention: world position + cam->world
                rotation, COLMAP-style +z forward / +y down), orbiting the table.

Determinism: fixed seed, so splat count and bounds are stable for golden tests.
Units: SI (meters). Table top surface at y = TABLE_TOP; mug rests just above it.

Regenerate with:  python3 recon/tools/make_synthetic_scene.py
"""
from __future__ import annotations
import argparse
import json
import math
import struct
from pathlib import Path

import numpy as np

SEED = 20260710
C0 = 0.28209479177387814          # SH degree-0 basis constant (3DGS color convention)
N_REST = 45                       # SH deg-3 rest coeffs (15 per channel * 3)

TABLE_TOP = 0.75                  # m, height of the table's top surface
TABLE_X, TABLE_Z = 1.0, 0.6       # tabletop footprint (m)
TABLE_THICK = 0.05                # tabletop slab thickness (m)
LEG = 0.05                        # square leg cross-section (m)
MUG_R, MUG_H = 0.045, 0.10        # mug radius / height (m)
MUG_CENTER_XZ = (0.20, 0.10)      # where the mug sits on the table (x, z)
MUG_GAP = 0.005                   # start the mug 5 mm above the table (physics drops it to rest)

COLOR_TABLE = (0.55, 0.35, 0.18)  # wood brown
COLOR_MUG = (0.80, 0.15, 0.15)    # red


def _inv_sigmoid(p: float) -> float:
    return math.log(p / (1.0 - p))


def _rgb_to_fdc(rgb):
    # 3DGS stores base color as SH DC: color = 0.5 + C0 * f_dc  ->  f_dc = (color-0.5)/C0
    return [(c - 0.5) / C0 for c in rgb]


def _box_surface(rng, cx, cy, cz, sx, sy, sz, n):
    """Sample n points on the surface of an axis-aligned box (center, full sizes)."""
    # area-weight the 6 faces so density is roughly uniform
    ax, ay, az = sy * sz, sx * sz, sx * sy
    faces = np.array([ax, ax, ay, ay, az, az], dtype=np.float64)
    counts = rng.multinomial(n, faces / faces.sum())
    pts = []
    half = np.array([sx, sy, sz]) / 2.0
    for face, cnt in enumerate(counts):
        axis, sign = face // 2, (1.0 if face % 2 == 0 else -1.0)
        u = rng.uniform(-0.5, 0.5, size=(cnt, 3))
        u[:, axis] = 0.5 * sign
        pts.append(u * np.array([sx, sy, sz]) + np.array([cx, cy, cz]))
    return np.vstack(pts) if pts else np.empty((0, 3))


def _mug_surface(rng, cx, cy, cz, r, h, n):
    """Open-top mug: cylindrical wall + closed bottom disc + a small handle."""
    wall_n = int(n * 0.7)
    bot_n = int(n * 0.2)
    handle_n = n - wall_n - bot_n
    # wall
    th = rng.uniform(0, 2 * math.pi, wall_n)
    yy = rng.uniform(0, h, wall_n)
    wall = np.stack([cx + r * np.cos(th), cy + yy, cz + r * np.sin(th)], axis=1)
    # bottom disc
    rr = r * np.sqrt(rng.uniform(0, 1, bot_n))
    tb = rng.uniform(0, 2 * math.pi, bot_n)
    bot = np.stack([cx + rr * np.cos(tb), np.full(bot_n, cy), cz + rr * np.sin(tb)], axis=1)
    # C-shaped handle on +x side (a partial torus)
    ph = rng.uniform(-math.pi / 2, math.pi / 2, handle_n)
    hr = 0.035
    handle = np.stack([cx + r + hr * np.cos(ph),
                       cy + h / 2 + hr * np.sin(ph),
                       cz + np.zeros(handle_n)], axis=1)
    return np.vstack([wall, bot, handle])


def build_scene(rng):
    """Return (points Nx3 float, colors Nx3 float). Table+legs share a color; mug its own."""
    top_y = TABLE_TOP - TABLE_THICK / 2.0
    parts = []
    # tabletop slab
    parts.append((_box_surface(rng, 0.0, top_y, 0.0, TABLE_X, TABLE_THICK, TABLE_Z, 1400),
                  COLOR_TABLE))
    # four legs, from floor (y=0) to just under the tabletop
    leg_h = TABLE_TOP - TABLE_THICK
    hx, hz = TABLE_X / 2 - LEG, TABLE_Z / 2 - LEG
    for sx in (-hx, hx):
        for sz in (-hz, hz):
            parts.append((_box_surface(rng, sx, leg_h / 2.0, sz, LEG, leg_h, LEG, 260),
                          COLOR_TABLE))
    # mug, resting just above the table surface (small gap -> drops to rest in physics)
    mx, mz = MUG_CENTER_XZ
    parts.append((_mug_surface(rng, mx, TABLE_TOP + MUG_GAP, mz, MUG_R, MUG_H, 1600),
                  COLOR_MUG))

    pts = np.vstack([p for p, _ in parts])
    cols = np.vstack([np.tile(c, (len(p), 1)) for p, c in parts])
    return pts.astype(np.float64), cols.astype(np.float64)


def write_ply(path: Path, pts, cols, rng):
    n = len(pts)
    fdc = np.array([_rgb_to_fdc(c) for c in cols], dtype=np.float32)          # (n,3)
    frest = np.zeros((n, N_REST), dtype=np.float32)                           # no view-dependence
    opacity = np.full((n, 1), _inv_sigmoid(0.99), dtype=np.float32)           # logit space
    # small isotropic splats with slight jitter, stored as log-scale
    scale = np.log(rng.uniform(0.006, 0.010, size=(n, 3))).astype(np.float32)
    rot = np.tile(np.array([1.0, 0.0, 0.0, 0.0], dtype=np.float32), (n, 1))   # identity wxyz
    normals = np.zeros((n, 3), dtype=np.float32)

    props = (["x", "y", "z", "nx", "ny", "nz", "f_dc_0", "f_dc_1", "f_dc_2"]
             + [f"f_rest_{i}" for i in range(N_REST)]
             + ["opacity", "scale_0", "scale_1", "scale_2",
                "rot_0", "rot_1", "rot_2", "rot_3"])
    header = ("ply\nformat binary_little_endian 1.0\n"
              f"element vertex {n}\n"
              + "".join(f"property float {p}\n" for p in props)
              + "end_header\n")

    rows = np.hstack([pts.astype(np.float32), normals, fdc, frest,
                      opacity, scale, rot]).astype("<f4")
    assert rows.shape[1] == len(props), (rows.shape[1], len(props))
    with open(path, "wb") as f:
        f.write(header.encode("ascii"))
        f.write(rows.tobytes())
    return n


def _look_at_c2w(eye, target, up=(0.0, 1.0, 0.0)):
    eye, target, up = map(lambda v: np.array(v, dtype=np.float64), (eye, target, up))
    z = target - eye
    z /= np.linalg.norm(z)                 # camera +z looks toward the scene (COLMAP)
    x = np.cross(up, z); x /= np.linalg.norm(x)
    y = np.cross(x, z)                     # camera +y points DOWN (COLMAP; cross(z,x) would be up)
    return np.stack([x, y, z], axis=1)     # columns are world-space camera axes (cam->world)


def write_cameras(path: Path, n_cams=3, width=800, height=800, fov_x_deg=55.0):
    """Write a SceneArtifact conforming to contracts/schemas/scene_artifact.schema.json.

    pose.R is the world->camera rotation, row-major flattened to 9 numbers;
    pose.t is the world->camera translation (t = -R_w2c @ camera_center).
    """
    fx = fy = 0.5 * width / math.tan(math.radians(fov_x_deg) / 2.0)
    cx, cy = width / 2.0, height / 2.0
    target = np.array([0.0, TABLE_TOP, MUG_CENTER_XZ[1]])
    cams = []
    for i in range(n_cams):
        az = 2 * math.pi * i / n_cams
        eye = target + np.array([1.6 * math.cos(az), 0.5, 1.6 * math.sin(az)])
        c2w = _look_at_c2w(eye, target)
        w2c = c2w.T                      # orthonormal -> inverse is transpose
        t = -w2c @ eye
        cams.append({
            "id": f"frame_{i:03d}",
            "intrinsics": {"fx": float(fx), "fy": float(fy),
                           "cx": float(cx), "cy": float(cy),
                           "width": width, "height": height},
            "pose": {"R": [float(v) for v in w2c.reshape(-1)],   # row-major, world->cam
                     "t": [float(v) for v in t]},
        })
    artifact = {
        "scene_ply": "scene.ply",
        "world_scale_m_per_unit": 1.0,
        "cameras": cams,
    }
    path.write_text(json.dumps(artifact, indent=2) + "\n")
    return len(cams)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out-dir", default="data/sample", type=Path)
    args = ap.parse_args()
    args.out_dir.mkdir(parents=True, exist_ok=True)
    rng = np.random.default_rng(SEED)

    pts, cols = build_scene(rng)
    n = write_ply(args.out_dir / "scene.ply", pts, cols, rng)
    ncam = write_cameras(args.out_dir / "cameras.json")

    lo, hi = pts.min(axis=0), pts.max(axis=0)
    print(f"wrote {n} gaussians -> {args.out_dir/'scene.ply'}")
    print(f"  bounds min = [{lo[0]:.4f}, {lo[1]:.4f}, {lo[2]:.4f}]")
    print(f"  bounds max = [{hi[0]:.4f}, {hi[1]:.4f}, {hi[2]:.4f}]")
    print(f"wrote {ncam} cameras -> {args.out_dir/'cameras.json'}")


if __name__ == "__main__":
    main()
