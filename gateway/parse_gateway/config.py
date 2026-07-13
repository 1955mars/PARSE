"""Gateway settings — all external commands/paths are env-configurable so the thin API layer stays
decoupled from the heavy recon/engine toolchain (and testable without it)."""
from __future__ import annotations

import os
import sys
from dataclasses import dataclass
from pathlib import Path


_REPO = Path(__file__).resolve().parents[2]


@dataclass
class Settings:
    jobs_dir: Path            # per-scene work dirs (uploads, frames, recon out, render, result)
    engine_bin: str           # path to the built `parse` binary
    recon_python: str         # a python that can `import recon` (the recon venv)
    ffmpeg: str               # ffmpeg binary for frame extraction
    frame_fps: float          # frames/sec to sample from the uploaded video
    recon_iterations: int
    recon_num_downscales: int
    material_vlm_cmd: str      # command to run the material VLM; empty => VLM off (engine uses heuristic)
    splat_render_py: str       # recon/tools/splat_render.py, run to render the object crop for the VLM

    @classmethod
    def from_env(cls) -> "Settings":
        return cls(
            jobs_dir=Path(os.environ.get("PARSE_JOBS_DIR", "/tmp/parse-gateway-jobs")),
            engine_bin=os.environ.get("PARSE_ENGINE_BIN", "parse"),
            recon_python=os.environ.get("PARSE_RECON_PYTHON", sys.executable),
            ffmpeg=os.environ.get("PARSE_FFMPEG", "ffmpeg"),
            frame_fps=float(os.environ.get("PARSE_FRAME_FPS", "2")),
            recon_iterations=int(os.environ.get("PARSE_RECON_ITERATIONS", "30000")),
            recon_num_downscales=int(os.environ.get("PARSE_RECON_DOWNSCALES", "1")),
            material_vlm_cmd=os.environ.get("PARSE_MATERIAL_VLM", ""),
            splat_render_py=os.environ.get(
                "PARSE_SPLAT_RENDER", str(_REPO / "recon" / "tools" / "splat_render.py")),
        )
