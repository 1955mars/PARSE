"""On-device material classifier: run a local vision-LLM (MLX, Metal — permissive weights) on an
object crop and return flat JSON physical props. This is the engine's injected material `Transport`:
it receives a prompt (built by the C++ MaterialModule) + an image, and prints the reply the C++
flat-JSON parser reads. Normalization guarantees a valid `density_kg_m3` so the VLM path succeeds
instead of always falling back to the geometry heuristic.

CLI (what the engine subprocess calls):
    python -m parse_ml.material --image crop.png            # prompt on stdin
    python -m parse_ml.material --image crop.png --prompt "Identify the material ..."
"""
from __future__ import annotations

import argparse
import json
import os
import re
import sys
from typing import Any, Dict, Optional

from .presets import PRESETS, canonical

DEFAULT_MODEL = os.environ.get("PARSE_VLM_MODEL", "mlx-community/Qwen3-VL-4B-Instruct-4bit")
# Qwen2.5-VL degenerates on very large images (too many vision tokens) and starves on tiny ones;
# ~768px is the reliable middle. Override with PARSE_VLM_MAX_PX.
MAX_IMAGE_PX = int(os.environ.get("PARSE_VLM_MAX_PX", "768"))

_MODEL_CACHE: Dict[str, Any] = {}


def _load(model_id: str):
    """Lazily load + cache the MLX model/processor (import is deferred so tests need no mlx)."""
    if model_id not in _MODEL_CACHE:
        from mlx_vlm import load
        from mlx_vlm.utils import load_config
        model, processor = load(model_id)
        _MODEL_CACHE[model_id] = (model, processor, load_config(model_id))
    return _MODEL_CACHE[model_id]


def _prep_image(image_path: str) -> str:
    """Downscale to MAX_IMAGE_PX (a Qwen-VL-friendly size) into a temp file; return the path used."""
    try:
        from PIL import Image
    except ImportError:
        return image_path
    im = Image.open(image_path).convert("RGB")
    if max(im.size) <= MAX_IMAGE_PX:
        return image_path
    im.thumbnail((MAX_IMAGE_PX, MAX_IMAGE_PX))
    import tempfile
    fd, path = tempfile.mkstemp(suffix=".jpg", prefix="parse_vlm_")
    os.close(fd)
    im.save(path, quality=90)
    return path


def run_vlm(image_path: str, prompt: str, model_id: str = DEFAULT_MODEL, max_tokens: int = 256) -> str:
    """Run the VLM on (prompt, image) and return its raw text reply."""
    from mlx_vlm import generate
    from mlx_vlm.prompt_utils import apply_chat_template
    model, processor, config = _load(model_id)
    formatted = apply_chat_template(processor, config, prompt, num_images=1)
    result = generate(model, processor, formatted, image=_prep_image(image_path),
                      max_tokens=max_tokens, temperature=0.0, verbose=False)
    return getattr(result, "text", str(result))


_NUM_RE = re.compile(r"-?\d+(?:\.\d+)?")


def _extract_json(text: str) -> Dict[str, Any]:
    """Return the last valid JSON object in the text. Robust to models that prepend junk or a stray
    '{' before the real object (e.g. Qwen3-VL sometimes emits '{ <noise> {\"material\":...}')."""
    decoder = json.JSONDecoder()
    best: Dict[str, Any] = {}
    for i, ch in enumerate(text):
        if ch != "{":
            continue
        try:
            obj, _ = decoder.raw_decode(text, i)
        except json.JSONDecodeError:
            continue
        if isinstance(obj, dict):
            best = obj  # keep the last one that parses
    return best


def _num(value: Any) -> Optional[float]:
    if isinstance(value, bool):
        return None
    if isinstance(value, (int, float)):
        return float(value)
    if isinstance(value, str):
        m = _NUM_RE.search(value)
        if m:
            return float(m.group())
    return None


def normalize(reply: str) -> Dict[str, Any]:
    """Turn a (possibly messy) VLM reply into a complete flat JSON dict the C++ parser accepts.
    Missing/implausible fields are filled from the material preset; density is always present."""
    obj = _extract_json(reply or "")

    raw_name = obj.get("material") or obj.get("material_name") or obj.get("label") or ""
    key = canonical(str(raw_name) if raw_name else reply)  # fall back to sniffing the whole reply
    preset = PRESETS[key]

    density = _num(obj.get("density_kg_m3")) or _num(obj.get("density"))
    if not density or density <= 0:
        density = preset["density_kg_m3"]
    friction = _num(obj.get("friction"))
    friction = preset["friction"] if friction is None else max(0.0, min(2.0, friction))
    restitution = _num(obj.get("restitution"))
    restitution = preset["restitution"] if restitution is None else max(0.0, min(1.0, restitution))

    is_static = obj.get("is_static")
    if not isinstance(is_static, bool):
        is_static = False
    confidence = _num(obj.get("confidence"))
    confidence = 0.7 if confidence is None else max(0.0, min(1.0, confidence))

    return {
        "material": key,
        "density_kg_m3": round(density, 3),
        "friction": round(friction, 3),
        "restitution": round(restitution, 3),
        "is_static": bool(is_static),
        "confidence": round(confidence, 3),
    }


def classify(image_path: str, prompt: str, model_id: str = DEFAULT_MODEL) -> Dict[str, Any]:
    return normalize(run_vlm(image_path, prompt, model_id=model_id))


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="Local VLM material classifier (MLX).")
    ap.add_argument("--image", required=True, help="path to the object crop")
    ap.add_argument("--prompt", help="prompt (default: read from stdin)")
    ap.add_argument("--model", default=DEFAULT_MODEL)
    ap.add_argument("--max-tokens", type=int, default=200)
    args = ap.parse_args(argv)
    prompt = args.prompt if args.prompt is not None else sys.stdin.read()
    try:
        result = classify(args.image, prompt, model_id=args.model)
    except Exception as e:  # never emit half a JSON object; let the engine fall back cleanly
        print(f"material-vlm error: {e}", file=sys.stderr)
        return 1
    print(json.dumps(result))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
