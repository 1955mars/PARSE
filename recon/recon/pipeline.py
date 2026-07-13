"""Recon pipeline (M1-1): frames → scene.ply + cameras.json.

COLMAP recovers camera poses/SfM; msplat (Metal, Apache-2.0) trains the Gaussians on Apple Silicon
(SPIKE-4). Output conforms to contracts/schemas/scene_artifact.schema.json and loads in the C++ engine.

- reconstruct(frames_dir): full path (needs the `colmap` CLI installed).
- from_colmap(colmap_dir): the testable core — trains + writes the artifact from an existing COLMAP model.

cameras.json is built by parsing COLMAP's cameras.bin + images.bin directly (msplat's Dataset doesn't
expose intrinsics). COLMAP stores world→camera pose as (quaternion qvec, translation tvec) — exactly
the schema's pose{R, t}.
"""
from __future__ import annotations
import json
import struct
import subprocess
from pathlib import Path

# camera model_id -> number of params (COLMAP src/base/camera_models.h)
_MODEL_NPARAMS = {0: 3, 1: 4, 2: 4, 3: 5, 4: 8, 5: 8, 6: 12, 7: 5, 8: 4, 9: 5, 10: 12}
_SINGLE_FOCAL = {0, 2, 7, 8, 9}   # SIMPLE_* models pack one focal length


def _read_cameras_bin(path: Path) -> dict:
    with open(path, "rb") as f:
        n = struct.unpack("<Q", f.read(8))[0]
        cams = {}
        for _ in range(n):
            cam_id, model_id, w, h = struct.unpack("<iiQQ", f.read(24))
            k = _MODEL_NPARAMS.get(model_id, 4)
            p = struct.unpack("<" + "d" * k, f.read(8 * k))
            if model_id in _SINGLE_FOCAL:
                fx = fy = p[0]; cx, cy = p[1], p[2]
            else:
                fx, fy, cx, cy = p[0], p[1], p[2], p[3]
            cams[cam_id] = {"fx": fx, "fy": fy, "cx": cx, "cy": cy, "width": int(w), "height": int(h)}
        return cams


def _quat_to_R(qw, qx, qy, qz):
    n = (qw * qw + qx * qx + qy * qy + qz * qz) ** 0.5 or 1.0
    qw, qx, qy, qz = qw / n, qx / n, qy / n, qz / n
    return [  # row-major world->camera rotation
        1 - 2 * (qy * qy + qz * qz), 2 * (qx * qy - qz * qw), 2 * (qx * qz + qy * qw),
        2 * (qx * qy + qz * qw), 1 - 2 * (qx * qx + qz * qz), 2 * (qy * qz - qx * qw),
        2 * (qx * qz - qy * qw), 2 * (qy * qz + qx * qw), 1 - 2 * (qx * qx + qy * qy),
    ]


def _read_images_bin(path: Path) -> list:
    with open(path, "rb") as f:
        n = struct.unpack("<Q", f.read(8))[0]
        imgs = []
        for _ in range(n):
            struct.unpack("<I", f.read(4))          # image_id (unused)
            qw, qx, qy, qz, tx, ty, tz = struct.unpack("<7d", f.read(56))
            cam_id = struct.unpack("<I", f.read(4))[0]
            name = b""
            while (c := f.read(1)) not in (b"\x00", b""):
                name += c
            n_pts = struct.unpack("<Q", f.read(8))[0]
            f.seek(24 * n_pts, 1)                    # skip 2D points (2*double + uint64 each)
            imgs.append({"id": name.decode(), "cam_id": cam_id,
                         "R": _quat_to_R(qw, qx, qy, qz), "t": [tx, ty, tz]})
        imgs.sort(key=lambda im: im["id"])
        return imgs


def write_cameras_json(colmap_sparse_dir: Path, out_path: Path, scene_ply: str = "scene.ply") -> int:
    """Emit a SceneArtifact (contracts/schemas/scene_artifact.schema.json) from a COLMAP model."""
    cams = _read_cameras_bin(colmap_sparse_dir / "cameras.bin")
    imgs = _read_images_bin(colmap_sparse_dir / "images.bin")
    artifact = {
        "scene_ply": scene_ply,
        "world_scale_m_per_unit": 1.0,             # COLMAP scale is arbitrary; recorded, not resolved
        "cameras": [{"id": im["id"], "intrinsics": cams[im["cam_id"]],
                     "pose": {"R": im["R"], "t": im["t"]}} for im in imgs],
    }
    out_path.write_text(json.dumps(artifact, indent=2) + "\n")
    return len(imgs)


def _find_sparse(colmap_dir: Path) -> Path:
    for c in (colmap_dir / "sparse" / "0", colmap_dir / "sparse", colmap_dir):
        if (c / "cameras.bin").exists():
            return c
    raise FileNotFoundError(f"no COLMAP cameras.bin under {colmap_dir}")


def from_colmap(colmap_dir, out_dir, iterations: int = 7000, num_downscales: int = 0):
    """Train msplat on an existing COLMAP model → scene.ply + cameras.json. Returns (ply, cameras)."""
    import msplat
    colmap_dir, out_dir = Path(colmap_dir), Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    ply, cams = out_dir / "scene.ply", out_dir / "cameras.json"

    ds = msplat.load_dataset(str(colmap_dir) + "/", eval_mode=True)
    trainer = msplat.GaussianTrainer(
        ds, msplat.TrainingConfig(iterations=iterations, num_downscales=num_downscales))
    trainer.train(lambda s: None, callback_every=max(1, iterations // 10))
    trainer.export_ply(str(ply))
    _render_preview(trainer, ds, out_dir)                 # real msplat renders + metrics (best-effort)
    write_cameras_json(_find_sparse(colmap_dir), cams, scene_ply="scene.ply")
    return ply, cams


def _render_preview(trainer, ds, out_dir: Path, n_views: int = 3) -> None:
    """Render a few real views of the reconstruction with msplat's OWN renderer (not the CPU rasterizer,
    which mis-renders trained splats), plus held-out quality metrics. Best-effort: any failure is
    swallowed so it never breaks the pipeline. Writes preview_*.png + metrics.json into out_dir."""
    try:
        import json
        import numpy as np
        from PIL import Image
        n = int(getattr(ds, "num_train", 0))
        if n <= 0:
            return
        idxs = sorted({0, n // 4, n // 2, (3 * n) // 4, n - 1})[:n_views + 2]
        for i in idxs:
            img = np.asarray(trainer.render(int(i), use_test=False), dtype=np.float32)   # (H,W,3) [0,1]
            Image.fromarray((np.clip(img, 0, 1) * 255).astype("uint8")).save(
                str(out_dir / f"preview_{int(i):04d}.png"))
        try:
            metrics = dict(trainer.evaluate())            # {psnr, ssim, l1}
            (out_dir / "metrics.json").write_text(json.dumps(metrics))
            print(f"preview: {len(idxs)} views, metrics={metrics}")
        except Exception as e:
            print(f"preview metrics skipped: {e}")
    except Exception as e:
        print(f"preview render skipped: {e}")


def _subsample_frames(frames_dir: Path, dest: Path, max_frames: int) -> Path:
    """If `frames_dir` holds more than `max_frames` images, uniformly pick `max_frames` of them into
    `dest` (symlinks) and return `dest`; otherwise return `frames_dir` unchanged. Keeps the temporal
    order so COLMAP still sees a coherent sweep."""
    imgs = sorted(p for p in frames_dir.iterdir() if p.suffix.lower() in (".jpg", ".jpeg", ".png"))
    if len(imgs) <= max_frames:
        return frames_dir
    stride = len(imgs) / max_frames
    keep = [imgs[int(i * stride)] for i in range(max_frames)]
    dest.mkdir(parents=True, exist_ok=True)
    for p in keep:
        link = dest / p.name
        if not link.exists():
            link.symlink_to(p.resolve())
    return dest


def reconstruct(frames_dir, out_dir, max_frames: int = 150, **train_kw):
    """Full path: frames → COLMAP SfM → msplat → artifact. Requires the `colmap` CLI on PATH.

    Handheld video oversamples: a 2-minute capture yields hundreds of near-duplicate frames. That
    makes exhaustive matching (O(n^2)) stall on CPU, but *sequential* matching only compares near
    neighbours (tiny baseline) and often fails to bootstrap SfM ("no good initial image pair"). So we
    uniformly subsample to ~`max_frames` and match them **exhaustively** — few enough pairs to be
    fast, yet exhaustive gives COLMAP the wide-baseline pairs it needs to initialise. (On a LiDAR
    iPhone this whole step is skipped; see recon.arkit_to_colmap.)"""
    frames_dir, out_dir = Path(frames_dir), Path(out_dir)
    work = out_dir / "colmap"; (work / "sparse").mkdir(parents=True, exist_ok=True)
    frames_dir = _subsample_frames(frames_dir, work / "frames", max_frames)
    db = work / "database.db"
    subprocess.run(["colmap", "feature_extractor", "--database_path", str(db),
                    "--image_path", str(frames_dir)], check=True)
    subprocess.run(["colmap", "exhaustive_matcher", "--database_path", str(db)], check=True)
    subprocess.run(["colmap", "mapper", "--database_path", str(db), "--image_path", str(frames_dir),
                    "--output_path", str(work / "sparse")], check=True)
    imgs = work / "images"
    if not imgs.exists():
        imgs.symlink_to(frames_dir.resolve(), target_is_directory=True)  # msplat loader wants images/ beside sparse/
    return from_colmap(work, out_dir, **train_kw)


if __name__ == "__main__":
    import argparse
    ap = argparse.ArgumentParser(description="Recon: frames or a COLMAP model → scene.ply + cameras.json")
    src = ap.add_mutually_exclusive_group(required=True)
    src.add_argument("--frames", help="folder of images (runs COLMAP + msplat)")
    src.add_argument("--colmap", help="existing COLMAP dir (msplat only)")
    ap.add_argument("--out", required=True)
    ap.add_argument("--iterations", type=int, default=7000)
    ap.add_argument("--num-downscales", type=int, default=0)
    a = ap.parse_args()
    kw = dict(iterations=a.iterations, num_downscales=a.num_downscales)
    ply, cams = (reconstruct(a.frames, a.out, **kw) if a.frames
                 else from_colmap(a.colmap, a.out, **kw))
    print(f"scene_ply={ply}\ncameras_json={cams}")
