"""ARKit capture → COLMAP model, skipping SfM.

The iPhone (with LiDAR) already solves the expensive, failure-prone part of reconstruction: it gives a
metric, gravity-aligned camera pose per frame plus a dense depth point cloud. Instead of re-deriving
poses with COLMAP (feature match + incremental mapping — the step that stalls and fragments on hard
captures), we write ARKit's poses + LiDAR points straight into a COLMAP-format model that msplat trains
on unchanged (recon's `from_colmap` / `--colmap` path).

Wins vs COLMAP SfM: seconds instead of minutes, deterministic, never "no good initial pair", real-world
**metric scale**, and **gravity-aligned** (+Y up) — so downstream physics/support-surface code needs no
re-orientation and `world_scale` is known, not guessed.

The one subtle bit is the camera-axis convention. ARKit's camera looks down **-Z** with **+Y up**
(OpenGL-style); COLMAP/OpenCV cameras look down **+Z** with **+Y down**. The fixed change-of-basis is a
180° rotation about X, `diag(1, -1, -1)`. That conversion is what the golden test pins down.

Input (JSON, produced on-device):
    {
      "intrinsics": {"fx","fy","cx","cy","width","height"},   # matching the exported frame resolution
      "frames": [ {"name": "0001.jpg", "transform": [[4x4 row-major ARKit camera-to-world]]}, ... ],
      "points": [ [x,y,z, r,g,b], ... ]     # optional metric world points (LiDAR), colors 0-255
    }

Usage:
    python -m recon.arkit_to_colmap capture.json --images frames/ --out colmap/
    python -m recon.pipeline --colmap colmap/ --out recon/     # then msplat, no SfM
"""
from __future__ import annotations

import argparse
import json
import shutil
import struct
from pathlib import Path

import numpy as np

# ARKit camera axes (+X right, +Y up, -Z view) → COLMAP/OpenCV camera axes (+X right, +Y down, +Z view).
# Flipping Y and Z is a 180° rotation about the X axis; it is its own inverse.
_ARKIT_TO_CV = np.diag([1.0, -1.0, -1.0])

# COLMAP PINHOLE camera model: id 1, params (fx, fy, cx, cy). Matches recon.pipeline._read_cameras_bin.
_PINHOLE_MODEL_ID = 1


def rotmat_to_qvec(R: np.ndarray) -> np.ndarray:
    """Rotation matrix → quaternion (qw, qx, qy, qz), COLMAP's storage order. Trace-based with the
    largest-diagonal branch for numerical stability; sign-normalised to qw >= 0."""
    R = np.asarray(R, float)
    trace = R[0, 0] + R[1, 1] + R[2, 2]
    if trace > 0.0:
        s = 0.5 / np.sqrt(trace + 1.0)
        qw = 0.25 / s
        qx = (R[2, 1] - R[1, 2]) * s
        qy = (R[0, 2] - R[2, 0]) * s
        qz = (R[1, 0] - R[0, 1]) * s
    elif R[0, 0] > R[1, 1] and R[0, 0] > R[2, 2]:
        s = 2.0 * np.sqrt(1.0 + R[0, 0] - R[1, 1] - R[2, 2])
        qw = (R[2, 1] - R[1, 2]) / s
        qx = 0.25 * s
        qy = (R[0, 1] + R[1, 0]) / s
        qz = (R[0, 2] + R[2, 0]) / s
    elif R[1, 1] > R[2, 2]:
        s = 2.0 * np.sqrt(1.0 + R[1, 1] - R[0, 0] - R[2, 2])
        qw = (R[0, 2] - R[2, 0]) / s
        qx = (R[0, 1] + R[1, 0]) / s
        qy = 0.25 * s
        qz = (R[1, 2] + R[2, 1]) / s
    else:
        s = 2.0 * np.sqrt(1.0 + R[2, 2] - R[0, 0] - R[1, 1])
        qw = (R[1, 0] - R[0, 1]) / s
        qx = (R[0, 2] + R[2, 0]) / s
        qy = (R[1, 2] + R[2, 1]) / s
        qz = 0.25 * s
    q = np.array([qw, qx, qy, qz], float)
    if q[0] < 0:
        q = -q
    return q / np.linalg.norm(q)


def arkit_c2w_to_colmap_w2c(transform_c2w) -> tuple[np.ndarray, np.ndarray]:
    """ARKit 4x4 camera-to-world (row-major, ARKit camera convention) → COLMAP world-to-camera
    (qvec, tvec). The world frame is preserved (kept metric + gravity-aligned); only the camera's
    local axes are converted."""
    T = np.asarray(transform_c2w, float).reshape(4, 4)
    R_c2w = T[:3, :3]
    center = T[:3, 3]                       # camera position in world
    R_c2w_cv = R_c2w @ _ARKIT_TO_CV         # camera-to-world in COLMAP camera axes
    R_w2c = R_c2w_cv.T
    t_w2c = -R_w2c @ center
    return rotmat_to_qvec(R_w2c), t_w2c


# ---- COLMAP binary writers (little-endian; layouts per COLMAP src/base/reconstruction.cc) ----

def write_cameras_bin(path: Path, intr: dict) -> None:
    with open(path, "wb") as f:
        f.write(struct.pack("<Q", 1))       # one shared camera
        f.write(struct.pack("<iiQQ", 1, _PINHOLE_MODEL_ID, int(intr["width"]), int(intr["height"])))
        f.write(struct.pack("<4d", float(intr["fx"]), float(intr["fy"]),
                            float(intr["cx"]), float(intr["cy"])))


def write_images_bin(path: Path, images: list[dict]) -> None:
    with open(path, "wb") as f:
        f.write(struct.pack("<Q", len(images)))
        for im in images:
            f.write(struct.pack("<I", im["id"]))
            f.write(struct.pack("<7d", *im["qvec"], *im["tvec"]))
            f.write(struct.pack("<I", im["camera_id"]))
            f.write(im["name"].encode() + b"\x00")
            f.write(struct.pack("<Q", 0))   # num_points2D = 0 (msplat init needs poses + points3D, not tracks)


def write_points3D_bin(path: Path, points: np.ndarray) -> None:
    """points: (N, 6) = x, y, z, r, g, b (colors 0-255). Written with empty tracks."""
    with open(path, "wb") as f:
        f.write(struct.pack("<Q", len(points)))
        for i, p in enumerate(points):
            f.write(struct.pack("<Q", i + 1))                    # point3D_id
            f.write(struct.pack("<3d", float(p[0]), float(p[1]), float(p[2])))
            f.write(struct.pack("<3B", int(p[3]) & 255, int(p[4]) & 255, int(p[5]) & 255))
            f.write(struct.pack("<d", 0.0))                      # reprojection error
            f.write(struct.pack("<Q", 0))                        # track length = 0


def build_model(export: dict, images_src: Path, out_dir: Path, link_images: bool = False) -> int:
    """Write a COLMAP model (`sparse/0/*.bin` + `images/`) from an ARKit export. Returns image count."""
    out_dir = Path(out_dir)
    sparse = out_dir / "sparse" / "0"
    sparse.mkdir(parents=True, exist_ok=True)
    img_dir = out_dir / "images"
    img_dir.mkdir(parents=True, exist_ok=True)

    intr = export["intrinsics"]
    images = []
    for i, fr in enumerate(export["frames"]):
        qvec, tvec = arkit_c2w_to_colmap_w2c(fr["transform"])
        images.append({"id": i + 1, "camera_id": 1, "name": fr["name"], "qvec": qvec, "tvec": tvec})
        src = images_src / fr["name"]
        dst = img_dir / fr["name"]
        if src.exists() and not dst.exists():
            if link_images:
                dst.symlink_to(src.resolve())
            else:
                shutil.copy2(src, dst)

    pts = export.get("points") or []
    points = np.asarray(pts, float).reshape(-1, 6) if pts else np.zeros((0, 6))

    write_cameras_bin(sparse / "cameras.bin", intr)
    write_images_bin(sparse / "images.bin", images)
    write_points3D_bin(sparse / "points3D.bin", points)
    return len(images)


def main() -> None:
    ap = argparse.ArgumentParser(description="ARKit capture JSON → COLMAP model (skips SfM)")
    ap.add_argument("export", help="capture.json (ARKit poses + intrinsics + optional LiDAR points)")
    ap.add_argument("--images", required=True, help="folder of the exported frames")
    ap.add_argument("--out", required=True, help="output COLMAP dir (writes sparse/0 + images/)")
    ap.add_argument("--link-images", action="store_true", help="symlink frames instead of copying")
    a = ap.parse_args()
    export = json.loads(Path(a.export).read_text())
    n = build_model(export, Path(a.images), Path(a.out), link_images=a.link_images)
    pts = len(export.get("points") or [])
    print(f"wrote COLMAP model: {n} images, {pts} points -> {a.out}")


if __name__ == "__main__":
    main()
