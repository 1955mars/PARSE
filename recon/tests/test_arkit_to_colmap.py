"""Golden tests for the ARKit → COLMAP conversion. The camera-axis change of basis is the one thing
that's easy to get subtly wrong (a flipped sign silently mirrors the scene), so these pin it down:
identity, camera-center recovery, view-direction preservation, and a binary round-trip through the
exact readers recon.pipeline uses to build cameras.json."""
import tempfile
from pathlib import Path

import numpy as np

from recon.arkit_to_colmap import (
    arkit_c2w_to_colmap_w2c, build_model, rotmat_to_qvec,
)
from recon.pipeline import _quat_to_R, _read_cameras_bin, _read_images_bin


def _R_from_qvec(qvec):
    """recon.pipeline._quat_to_R returns a flat row-major world→camera R; reshape to 3x3."""
    return np.array(_quat_to_R(*qvec), float).reshape(3, 3)


def test_identity_maps_to_180_about_x():
    # ARKit camera at the origin, axes aligned with world. Converting to COLMAP camera axes is a
    # 180° rotation about X -> quaternion (0, 1, 0, 0), zero translation.
    qvec, tvec = arkit_c2w_to_colmap_w2c(np.eye(4))
    assert np.allclose(qvec, [0.0, 1.0, 0.0, 0.0], atol=1e-9)
    assert np.allclose(tvec, [0.0, 0.0, 0.0], atol=1e-9)
    assert np.allclose(_R_from_qvec(qvec), np.diag([1.0, -1.0, -1.0]), atol=1e-9)


def test_camera_center_and_view_direction():
    # A non-trivial pose: rotate the camera 90° about world-Y and place it at (1, 2, 3).
    Ry = np.array([[0, 0, 1], [0, 1, 0], [-1, 0, 0]], float)   # 90° about +Y
    center = np.array([1.0, 2.0, 3.0])
    T = np.eye(4)
    T[:3, :3] = Ry
    T[:3, 3] = center

    qvec, tvec = arkit_c2w_to_colmap_w2c(T)
    R_w2c = _R_from_qvec(qvec)

    # Camera center recovered from (R, t) as -R^T t must equal the input world position.
    recovered = -R_w2c.T @ np.asarray(tvec)
    assert np.allclose(recovered, center, atol=1e-9), recovered

    # View direction must be preserved: COLMAP's camera looks down +Z, ARKit's down -Z. Both should
    # point the same way in the world.
    colmap_forward_world = R_w2c.T @ np.array([0.0, 0.0, 1.0])
    arkit_forward_world = Ry @ np.array([0.0, 0.0, -1.0])
    assert np.allclose(colmap_forward_world, arkit_forward_world, atol=1e-9)

    # ...and "up" must stay up (no accidental roll flip): COLMAP camera up is -Y_cam.
    colmap_up_world = R_w2c.T @ np.array([0.0, -1.0, 0.0])
    arkit_up_world = Ry @ np.array([0.0, 1.0, 0.0])
    assert np.allclose(colmap_up_world, arkit_up_world, atol=1e-9)


def test_rotmat_to_qvec_roundtrips():
    # A general rotation (yaw+pitch+roll) must survive matrix -> quat -> matrix.
    def rot(axis, deg):
        a = np.deg2rad(deg)
        c, s = np.cos(a), np.sin(a)
        if axis == "x":
            return np.array([[1, 0, 0], [0, c, -s], [0, s, c]])
        if axis == "y":
            return np.array([[c, 0, s], [0, 1, 0], [-s, 0, c]])
        return np.array([[c, -s, 0], [s, c, 0], [0, 0, 1]])
    R = rot("z", 35) @ rot("y", -50) @ rot("x", 20)
    assert np.allclose(_R_from_qvec(rotmat_to_qvec(R)), R, atol=1e-9)


def test_binary_roundtrip_through_recon_readers():
    # Write a full model and read it back with the exact functions recon.pipeline uses. The poses and
    # intrinsics must survive the COLMAP binary round-trip.
    Ry = np.array([[0, 0, 1], [0, 1, 0], [-1, 0, 0]], float)
    T = np.eye(4); T[:3, :3] = Ry; T[:3, 3] = [1.0, 2.0, 3.0]
    export = {
        "intrinsics": {"fx": 1600.0, "fy": 1601.0, "cx": 960.0, "cy": 720.0, "width": 1920, "height": 1440},
        "frames": [
            {"name": "0001.jpg", "transform": np.eye(4).tolist()},
            {"name": "0002.jpg", "transform": T.tolist()},
        ],
        "points": [[0.1, 0.2, 0.3, 200, 100, 50], [1.0, 1.0, 1.0, 10, 20, 30]],
    }
    with tempfile.TemporaryDirectory() as td:
        out = Path(td) / "colmap"
        n = build_model(export, images_src=Path(td), out_dir=out)  # no image files present -> poses only
        assert n == 2

        sparse = out / "sparse" / "0"
        cams = _read_cameras_bin(sparse / "cameras.bin")
        assert cams[1]["fx"] == 1600.0 and cams[1]["fy"] == 1601.0
        assert cams[1]["width"] == 1920 and cams[1]["height"] == 1440

        imgs = _read_images_bin(sparse / "images.bin")
        assert [im["id"] for im in imgs] == ["0001.jpg", "0002.jpg"]

        # Frame 2's recovered center must match what we put in.
        im2 = next(im for im in imgs if im["id"] == "0002.jpg")
        R = np.array(im2["R"], float).reshape(3, 3)
        center = -R.T @ np.asarray(im2["t"])
        assert np.allclose(center, [1.0, 2.0, 3.0], atol=1e-6), center


if __name__ == "__main__":
    for name, fn in sorted(globals().items()):
        if name.startswith("test_") and callable(fn):
            fn()
            print(f"PASS {name}")
    print("all golden tests passed")
