"""API-contract tests. A stub pipeline stands in for recon+engine so the surface is verified
without COLMAP/msplat; an inline executor makes background processing deterministic in-test."""
import io
import json
from concurrent.futures import Future
from pathlib import Path

import pytest
from fastapi.testclient import TestClient

from parse_gateway import Settings, Status, create_app
from parse_gateway.jobs import Job
from parse_gateway.pipeline import PipelineError

SAMPLE_RESULT = {
    "scene_id": "stub",
    "arrangements": [{
        "transforms": [[1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]],
        "physically_valid": True,
        "scores": {"goal_match": 0.9, "total": 0.88},
    }],
}


class InlineExecutor:
    """Runs submitted work synchronously so a job is DONE by the time the POST returns."""
    def submit(self, fn, *args):
        fut: Future = Future()
        try:
            fut.set_result(fn(*args))
        except Exception as e:  # pragma: no cover - _process swallows its own errors
            fut.set_exception(e)
        return fut


def stub_pipeline(job: Job, settings: Settings, video_path: Path) -> dict:
    assert video_path.exists()  # the upload was persisted before processing
    (job.workdir / "render.png").write_bytes(b"\x89PNG\r\n\x1a\n stub render")
    (job.workdir / "recon").mkdir(exist_ok=True)
    (job.workdir / "recon" / "scene.ply").write_bytes(b"ply\nformat binary_little_endian 1.0\n")
    result = dict(SAMPLE_RESULT, scene_id=job.scene_id)
    (job.workdir / "result.json").write_text(json.dumps(result))
    return result


def make_client(pipeline=stub_pipeline, bundle_pipeline=stub_pipeline, tmp_path=None):
    settings = Settings(jobs_dir=Path(tmp_path), engine_bin="parse", recon_python="python",
                        ffmpeg="ffmpeg", frame_fps=2, recon_iterations=7000, recon_num_downscales=1,
                        material_vlm_cmd="", splat_render_py="splat_render.py")
    return TestClient(create_app(settings=settings, pipeline=pipeline,
                                 bundle_pipeline=bundle_pipeline, executor=InlineExecutor()))


def _post(client, prompt="move the mug to the other side", obj="mug"):
    return client.post("/v1/scenes",
                       files={"video": ("capture.mp4", io.BytesIO(b"fake-video-bytes"), "video/mp4")},
                       data={"prompt": prompt, "object": obj})


def _post_bundle(client, prompt="move the table", obj="table"):
    return client.post("/v1/scenes",
                       files={"bundle": ("scan.zip", io.BytesIO(b"fake-zip-bytes"), "application/zip")},
                       data={"prompt": prompt, "object": obj})


def test_healthz(tmp_path):
    assert make_client(tmp_path=tmp_path).get("/healthz").json() == {"ok": True}


def test_full_flow_returns_result(tmp_path):
    client = make_client(tmp_path=tmp_path)
    r = _post(client)
    assert r.status_code == 202
    scene_id = r.json()["scene_id"]

    s = client.get(f"/v1/scenes/{scene_id}").json()
    assert s["status"] == Status.DONE.value
    assert s["result"]["scene_id"] == scene_id
    assert s["result"]["arrangements"][0]["physically_valid"] is True
    assert s["render_url"].endswith("/render.png")

    assert client.get(f"/v1/scenes/{scene_id}/render.png").status_code == 200
    assert client.get(f"/v1/scenes/{scene_id}/scene.ply").status_code == 200


def test_empty_prompt_rejected(tmp_path):
    r = _post(make_client(tmp_path=tmp_path), prompt="   ")
    assert r.status_code == 422


def test_bundle_routes_to_bundle_pipeline(tmp_path):
    seen = {}

    def bundle_pipe(job, settings, path):
        seen["path"] = path                       # the ARKit fast path ran, not the video one
        return stub_pipeline(job, settings, path)

    def video_pipe(job, settings, path):
        raise AssertionError("bundle upload must not hit the video pipeline")

    client = make_client(pipeline=video_pipe, bundle_pipeline=bundle_pipe, tmp_path=tmp_path)
    r = _post_bundle(client)
    assert r.status_code == 202
    scene_id = r.json()["scene_id"]
    assert client.get(f"/v1/scenes/{scene_id}").json()["status"] == Status.DONE.value
    assert seen["path"].suffix == ".zip"          # saved as a zip, routed by is_bundle


def test_requires_exactly_one_of_video_or_bundle(tmp_path):
    client = make_client(tmp_path=tmp_path)
    # neither
    assert client.post("/v1/scenes", data={"prompt": "x", "object": ""}).status_code == 422
    # both
    both = client.post("/v1/scenes",
                       files={"video": ("v.mp4", io.BytesIO(b"v"), "video/mp4"),
                              "bundle": ("s.zip", io.BytesIO(b"z"), "application/zip")},
                       data={"prompt": "x", "object": ""})
    assert both.status_code == 422


def test_unknown_scene_404(tmp_path):
    assert make_client(tmp_path=tmp_path).get("/v1/scenes/deadbeef").status_code == 404


def test_pipeline_error_surfaces(tmp_path):
    def boom(job, settings, video_path):
        raise PipelineError("recon (COLMAP + msplat) failed (exit 1): colmap: not found")
    client = make_client(pipeline=boom, tmp_path=tmp_path)
    scene_id = _post(client).json()["scene_id"]
    s = client.get(f"/v1/scenes/{scene_id}").json()
    assert s["status"] == Status.ERROR.value
    assert "colmap" in s["error"]
    assert client.get(f"/v1/scenes/{scene_id}/render.png").status_code == 404
