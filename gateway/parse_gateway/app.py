"""PARSE gateway — thin FastAPI service. Accepts a capture, runs recon → engine asynchronously,
and serves the RearrangeResult + rendered image + reconstructed splat.

  POST /v1/scenes            multipart: prompt, object?, and one of:
                               video  → COLMAP path, or
                               bundle → ARKit/LiDAR fast path (frames+poses+points zip, no SfM)
                             → 202 {scene_id, status}
  GET  /v1/scenes/{id}       → {status, result?, render_url?, scene_url?, error?}
  GET  /v1/scenes/{id}/render.png
  GET  /v1/scenes/{id}/scene.ply
  GET  /healthz

Reconstruction is minutes-long, so work runs on a background executor and clients poll the status.
The pipeline and executor are injectable (create_app) so the API is testable without the toolchain.
"""
from __future__ import annotations

import shutil
import uuid
from concurrent.futures import Executor, ThreadPoolExecutor
from pathlib import Path
from typing import Callable, Optional

from fastapi import FastAPI, File, Form, HTTPException, UploadFile
from fastapi.responses import FileResponse

from .config import Settings
from .jobs import Job, JobStore, Status
from .pipeline import PipelineError, run_pipeline, run_pipeline_bundle

Pipeline = Callable[[Job, Settings, Path], dict]


def create_app(settings: Optional[Settings] = None,
               pipeline: Pipeline = run_pipeline,
               bundle_pipeline: Pipeline = run_pipeline_bundle,
               executor: Optional[Executor] = None) -> FastAPI:
    settings = settings or Settings.from_env()
    settings.jobs_dir.mkdir(parents=True, exist_ok=True)
    store = JobStore()
    # recon is heavy — serialize jobs on a single worker by default.
    pool = executor or ThreadPoolExecutor(max_workers=1)

    app = FastAPI(title="PARSE gateway", version="0.1.0")

    def _process(job: Job, input_path: Path, is_bundle: bool) -> None:
        try:
            fn = bundle_pipeline if is_bundle else pipeline
            result = fn(job, settings, input_path)
            job.touch(status=Status.DONE, result=result)
        except PipelineError as e:
            job.touch(status=Status.ERROR, error=str(e))
        except Exception as e:  # never let a worker die silently
            job.touch(status=Status.ERROR, error=f"unexpected: {e}")

    @app.get("/healthz")
    def healthz() -> dict:
        return {"ok": True}

    @app.post("/v1/scenes", status_code=202)
    async def create_scene(prompt: str = Form(...),
                           object: str = Form(""),
                           video: Optional[UploadFile] = File(None),
                           bundle: Optional[UploadFile] = File(None)) -> dict:
        # `bundle` is the ARKit/LiDAR fast path (frames + poses + points, no SfM); `video` is the
        # COLMAP fallback. Exactly one must be supplied.
        if not prompt.strip():
            raise HTTPException(422, "prompt must not be empty")
        if (video is None) == (bundle is None):
            raise HTTPException(422, "provide exactly one of `video` or `bundle`")
        upload = bundle or video
        is_bundle = bundle is not None
        scene_id = uuid.uuid4().hex[:12]
        wd = settings.jobs_dir / scene_id
        wd.mkdir(parents=True, exist_ok=True)
        suffix = ".zip" if is_bundle else (Path(video.filename or "").suffix or ".mp4")
        input_path = wd / ("upload" + suffix)
        with input_path.open("wb") as f:
            shutil.copyfileobj(upload.file, f)

        job = Job(scene_id=scene_id, prompt=prompt, target_label=object, workdir=wd)
        store.add(job)
        pool.submit(_process, job, input_path, is_bundle)
        return {"scene_id": scene_id, "status": job.status.value}

    @app.get("/v1/scenes/{scene_id}")
    def get_scene(scene_id: str) -> dict:
        job = store.get(scene_id)
        if job is None:
            raise HTTPException(404, "unknown scene")
        body: dict = {"scene_id": job.scene_id, "status": job.status.value,
                      "prompt": job.prompt, "object": job.target_label}
        if job.status is Status.DONE:
            body["result"] = job.result
            body["render_url"] = f"/v1/scenes/{scene_id}/render.png"
            body["scene_url"] = f"/v1/scenes/{scene_id}/scene.ply"
        elif job.status is Status.ERROR:
            body["error"] = job.error
        return body

    @app.get("/v1/scenes/{scene_id}/render.png")
    def get_render(scene_id: str) -> FileResponse:
        job = _require(store, scene_id)
        p = job.workdir / "render.png"
        if not p.exists():
            raise HTTPException(404, "render not ready")
        return FileResponse(p, media_type="image/png")

    @app.get("/v1/scenes/{scene_id}/scene.ply")
    def get_scene_ply(scene_id: str) -> FileResponse:
        job = _require(store, scene_id)
        p = job.workdir / "recon" / "scene.ply"
        if not p.exists():
            raise HTTPException(404, "scene not ready")
        return FileResponse(p, media_type="application/octet-stream", filename="scene.ply")

    app.state.store = store
    app.state.settings = settings
    return app


def _require(store: JobStore, scene_id: str) -> Job:
    job = store.get(scene_id)
    if job is None:
        raise HTTPException(404, "unknown scene")
    return job


# Default ASGI app for `uvicorn parse_gateway.app:app`.
app = create_app()
