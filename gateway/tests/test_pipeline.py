"""Pipeline command-construction tests — the material-VLM auto-crop wiring, verified without running
recon/engine (pure functions + a mocked subprocess)."""
from pathlib import Path

from parse_gateway.config import Settings
from parse_gateway.jobs import Job
from parse_gateway.pipeline import _engine_cmd, _render_object_crop


def _settings(tmp_path, vlm=""):
    return Settings(jobs_dir=Path(tmp_path), engine_bin="/bin/parse", recon_python="python3",
                    ffmpeg="ffmpeg", frame_fps=2, recon_iterations=7000, recon_num_downscales=1,
                    material_vlm_cmd=vlm, splat_render_py="/repo/recon/tools/splat_render.py")


def _job(tmp_path):
    return Job(scene_id="s1", prompt="move the mug", target_label="mug", workdir=Path(tmp_path))


def test_engine_cmd_default_has_no_vlm(tmp_path):
    s = _settings(tmp_path)  # VLM off
    cmd = _engine_cmd(s, _job(tmp_path), Path("/x/scene.ply"), Path("/x/cameras.json"),
                      Path("/x/r.png"), Path("/x/res.json"), crop=Path("/x/crop.png"))
    assert "--material-vlm" not in cmd and "--object-crop" not in cmd
    assert cmd[:3] == ["/bin/parse", "--scene", "/x/scene.ply"]
    assert "--prompt" in cmd and "--object" in cmd
    assert "--normalize-scale" in cmd  # recon output is always COLMAP-scaled


def test_engine_cmd_adds_vlm_when_configured_and_crop_present(tmp_path):
    s = _settings(tmp_path, vlm="python3 -m parse_ml.material")
    cmd = _engine_cmd(s, _job(tmp_path), Path("/x/scene.ply"), Path("/x/cameras.json"),
                      Path("/x/r.png"), Path("/x/res.json"), crop=Path("/x/crop.png"))
    assert cmd[cmd.index("--material-vlm") + 1] == "python3 -m parse_ml.material"
    assert cmd[cmd.index("--object-crop") + 1] == "/x/crop.png"


def test_engine_cmd_no_vlm_when_crop_missing(tmp_path):
    s = _settings(tmp_path, vlm="python3 -m parse_ml.material")
    cmd = _engine_cmd(s, _job(tmp_path), Path("/x/scene.ply"), Path("/x/cameras.json"),
                      Path("/x/r.png"), Path("/x/res.json"), crop=None)
    assert "--material-vlm" not in cmd  # no crop -> don't enable the VLM


def test_engine_cmd_omits_cameras_when_absent(tmp_path):
    s = _settings(tmp_path)
    cmd = _engine_cmd(s, _job(tmp_path), Path("/x/scene.ply"), Path("/x/nope.json"),
                      Path("/x/r.png"), Path("/x/res.json"), crop=None)
    assert "--cameras" not in cmd


def test_render_object_crop_is_best_effort(tmp_path, monkeypatch):
    # a render failure must return None, not raise (pipeline then uses the heuristic)
    import parse_gateway.pipeline as P

    def boom(*a, **k):
        raise FileNotFoundError("no splat_render.py")
    monkeypatch.setattr(P.subprocess, "run", boom)
    assert _render_object_crop(_settings(tmp_path), Path("/x/scene.ply"), tmp_path / "crop.png") is None
