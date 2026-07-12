# gateway — PARSE API gateway

The **gateway lane** of M1-6. A thin FastAPI service that ties the pipeline end to end:

```
video ──ffmpeg──▶ frames ──recon (COLMAP + msplat)──▶ scene.ply + cameras.json
                                                         │
                                              engine `parse --prompt --result`
                                                         ▼
                                       RearrangeResult (result.schema.json) + render.png
```

The gateway carries **no heavy dependencies** — every step shells out to a configured command, so
the API layer stays decoupled from (and testable without) COLMAP/msplat/the C++ engine.

## API

| Method | Path | Purpose |
|---|---|---|
| `POST` | `/v1/scenes` | multipart `video`, `prompt`, `object?` → `202 {scene_id, status}` |
| `GET`  | `/v1/scenes/{id}` | `{status, result?, render_url?, scene_url?, error?}` |
| `GET`  | `/v1/scenes/{id}/render.png` | the rearranged render |
| `GET`  | `/v1/scenes/{id}/scene.ply` | the reconstructed splat (for the web viewer) |
| `GET`  | `/healthz` | liveness |

Reconstruction is minutes-long, so `POST` returns `202` immediately and work runs on a background
executor; clients **poll** `GET /v1/scenes/{id}` until `status` is `done` (or `error`). The
`result` is a `RearrangeResult` (`contracts/schemas/result.schema.json`) — the same shape the web
viewer consumes; `scene_url` feeds the viewer's `?scene=` loader.

## Run

```bash
pip install -e gateway            # fastapi + uvicorn + python-multipart
export PARSE_ENGINE_BIN=build/engine-core/engine/parse   # the built engine CLI
export PARSE_RECON_PYTHON=recon/.venv/bin/python          # a python that can `import recon`
# optional: on-device material VLM (else the engine uses its geometry heuristic)
export PARSE_MATERIAL_VLM="$(pwd)/ml/.venv/bin/python -m parse_ml.material"
parse-gateway                     # or: python -m parse_gateway   (127.0.0.1:8000)
```

Config (env): `PARSE_JOBS_DIR`, `PARSE_ENGINE_BIN`, `PARSE_RECON_PYTHON`, `PARSE_FFMPEG`,
`PARSE_FRAME_FPS`, `PARSE_RECON_ITERATIONS`, `PARSE_RECON_DOWNSCALES`, `PARSE_GATEWAY_HOST/PORT`,
`PARSE_MATERIAL_VLM`, `PARSE_SPLAT_RENDER`.

### Material VLM (auto-crop)
When `PARSE_MATERIAL_VLM` is set, the pipeline renders a splat view of the reconstructed scene
(`recon/tools/splat_render.py`, via `PARSE_RECON_PYTHON` — needs numpy + Pillow) and passes it to the
engine as `--object-crop`, so the on-device material VLM classifies from real imagery instead of a
geometry guess. Best-effort: if the render fails, the engine falls back to the heuristic. (A *tight
per-object* crop needs Phase-B segmentation; this framed scene view fires the VLM today.)

## Test

```bash
pip install -e "gateway[dev]" && pytest gateway/tests
```

Tests inject a stub pipeline + an inline executor, so the full request→result→artifact contract is
covered without the recon/engine toolchain installed.

## Scope / notes

- In-memory job store (fine for a single-node M1 demo); a durable store/queue is a later concern.
- The engine's `--prompt`/`--result` path (added alongside this lane) is what produces the real
  `RearrangeResult`; without a prompt the engine still does the M0 drop-to-rest.
- Remaining M1-6 lane: **iOS** capture/upload (posts to `POST /v1/scenes`).
