"""The real processing pipeline: video → frames → recon (scene.ply + cameras.json) → engine
(prompt → render.png + RearrangeResult). Each step shells out to a configured command so the
gateway itself carries no heavy dependency. Injectable: app tests substitute a stub for this."""
from __future__ import annotations

import json
import subprocess
from pathlib import Path

from .config import Settings
from .jobs import Job, Status


class PipelineError(RuntimeError):
    """A pipeline step failed (missing tool, non-zero exit, or missing expected output)."""


def run_pipeline(job: Job, settings: Settings, video_path: Path) -> dict:
    """Run video → recon → engine for one job. Returns the RearrangeResult dict.
    Mutates job.status as it progresses; raises PipelineError on any failure."""
    wd = job.workdir
    frames = wd / "frames"
    recon_out = wd / "recon"
    frames.mkdir(parents=True, exist_ok=True)
    recon_out.mkdir(parents=True, exist_ok=True)

    # 1. sample frames from the video
    job.touch(status=Status.RECONSTRUCTING)
    _run([settings.ffmpeg, "-y", "-i", str(video_path), "-r", str(settings.frame_fps),
          "-qscale:v", "2", str(frames / "%04d.jpg")], "ffmpeg frame extraction")

    # 2. reconstruct: frames → scene.ply + cameras.json (COLMAP + msplat)
    _run([settings.recon_python, "-m", "recon.pipeline", "--frames", str(frames),
          "--out", str(recon_out), "--iterations", str(settings.recon_iterations),
          "--num-downscales", str(settings.recon_num_downscales)], "recon (COLMAP + msplat)")
    scene = recon_out / "scene.ply"
    cameras = recon_out / "cameras.json"
    if not scene.exists():
        raise PipelineError("recon did not produce scene.ply")

    # 3. rearrange in the engine → render.png + result.json (RearrangeResult)
    job.touch(status=Status.REARRANGING)
    render = wd / "render.png"
    result = wd / "result.json"
    # Feed the material VLM real imagery: render a splat view of the scene and pass it as the crop.
    # Best-effort — if it fails, the engine falls back to the geometry heuristic. (A tight per-object
    # crop needs Phase-B segmentation; this framed scene view is enough to fire the VLM.)
    crop = _render_object_crop(settings, scene, wd / "object_crop.png") if settings.material_vlm_cmd else None
    _run(_engine_cmd(settings, job, scene, cameras, render, result, crop), "engine rearrange")
    if not result.exists():
        raise PipelineError("engine did not produce result.json")
    return json.loads(result.read_text())


def _engine_cmd(settings: Settings, job: Job, scene: Path, cameras: Path,
                render: Path, result: Path, crop: "Path | None") -> list[str]:
    """Build the `parse` invocation. Adds the material-VLM flags only when a VLM is configured AND a
    crop was produced, so the default path is unchanged and the VLM only ever improves the props."""
    cmd = [settings.engine_bin, "--scene", str(scene), "--out", str(render),
           "--prompt", job.prompt, "--result", str(result),
           "--normalize-scale"]  # recon output is COLMAP-scaled (arbitrary) — normalize to metres
    if cameras.exists():
        cmd += ["--cameras", str(cameras)]
    if job.target_label:
        cmd += ["--object", job.target_label]
    if settings.material_vlm_cmd and crop is not None:
        cmd += ["--material-vlm", settings.material_vlm_cmd, "--object-crop", str(crop)]
    return cmd


def _render_object_crop(settings: Settings, scene: Path, out: Path) -> "Path | None":
    """Render a splat view of the scene for the material VLM. Best-effort: returns None on any failure
    (missing script/deps, render error) so the pipeline continues with the heuristic classifier."""
    try:
        subprocess.run([settings.recon_python, settings.splat_render_py, str(scene),
                        "--out", str(out), "--elev", "0.9", "--azim", "0", "--dist", "1.7"],
                       check=True, capture_output=True, text=True)
    except (FileNotFoundError, subprocess.CalledProcessError):
        return None
    return out if out.exists() else None


def _run(cmd: list[str], what: str) -> None:
    try:
        subprocess.run(cmd, check=True, capture_output=True, text=True)
    except FileNotFoundError as e:
        raise PipelineError(f"{what}: command not found: {cmd[0]}") from e
    except subprocess.CalledProcessError as e:
        tail = (e.stderr or "")[-500:]
        raise PipelineError(f"{what} failed (exit {e.returncode}): {tail}") from e
