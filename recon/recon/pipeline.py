"""frames -> scene.ply + cameras.json.

SPIKE-4: pin the minimal COLMAP + gsplat invocation (flags, VRAM, wall-clock), then
implement. Output must conform to contracts/schemas/scene_artifact.schema.json.
Do NOT import into the C++ engine; this runs as a separate service/subprocess.
"""
from pathlib import Path


def reconstruct(frames_dir: Path, out_dir: Path) -> dict:
    """Run COLMAP for poses, train Gaussians with gsplat, write artifact.

    Returns {"scene_ply": <path>, "cameras_json": <path>}.
    """
    raise NotImplementedError("SPIKE-4: implement COLMAP + gsplat frames->artifact")


if __name__ == "__main__":
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("--frames", required=True)
    ap.add_argument("--out", required=True)
    args = ap.parse_args()
    print(reconstruct(Path(args.frames), Path(args.out)))
