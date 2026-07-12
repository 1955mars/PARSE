# ml — on-device ML inference (`parse_ml`)

Local vision-LLM inference for PARSE, running on **Apple Silicon Metal via MLX** — permissive weights,
no CUDA, no cloud. First model: a **material classifier** that becomes the engine's injected material
`Transport`.

## How it fits

The C++ engine's `VlmMaterialClassifier` owns the prompt and parses the reply; the transport is just
`(prompt, image) → reply text`. `parse_ml.material` is that transport, run as a subprocess:

```
engine MaterialModule ──prompt+crop──▶ python -m parse_ml.material ──▶ MLX VLM ──▶ flat JSON ──▶ engine
                                       (--image, prompt on stdin)                   (physics props)
```

`normalize()` guarantees a complete, C++-parseable object (fills a missing `density_kg_m3` from a
material preset, clamps implausible values), so the VLM path actually succeeds instead of always
falling back to the geometry heuristic.

## Use

```bash
pip install -e ml                       # mlx-vlm (Apache-2.0) + pillow
echo "Identify the material. Reply JSON {material,density_kg_m3,friction,restitution,is_static}." \
  | python -m parse_ml.material --image crop.png
# → {"material": "wood", "density_kg_m3": 700.0, "friction": 0.5, ...}
```

Model via `PARSE_VLM_MODEL` (default `mlx-community/Qwen3-VL-4B-Instruct-4bit`, Apache-2.0). Weights
download once from the HF Hub (~2.5 GB, 4-bit) and cache under `~/.cache/huggingface`. Inference runs
at ~90 tok/s / ~3.9 GB peak on an M4 Pro.

### Model / version notes (hard-won)
- **Use Qwen3-VL-4B.** On `mlx-vlm 0.6.4` (transformers 5.x), **Qwen2.5-VL truncates** after `{`
  (emits a spurious EOS) and the **Qwen3-VL-2B** variant loops (`jsonjson…`). The **4B** is the one
  that emits clean, complete material JSON.
- Input images are downscaled to `PARSE_VLM_MAX_PX` (default **768**) — Qwen-VL degenerates to `!!!!`
  garbage on very large images and starves on tiny ones; ~768px is the reliable middle.
- `normalize()` scans for the **last valid JSON object** (`raw_decode`), so a model that prepends a
  stray `{`/noise before the real object still yields the model's own numbers, not just presets.

## Test

```bash
pip install -e "ml[dev]" && pytest ml/tests
```

Tests cover `normalize()` (messy replies → valid props) and never load a model — the `mlx` import is
deferred, so they run anywhere.

## Notes

- Permissive-only: Qwen2.5-VL / SmolVLM2 are Apache-2.0. Avoid non-commercial VLM weights.
- Next on-device model (same runtime): prompt understanding for Rearrange (`mlx-lm`, Qwen3/Phi-4-mini).
