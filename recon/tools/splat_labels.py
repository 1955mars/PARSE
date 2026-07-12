"""Per-instance semantic labels (Phase B): render each instance in isolation and ask the on-device
vision-LLM (Qwen3-VL, the same runtime as the material classifier) what it is. Turns instance ids into
named objects so a prompt like "move the table" can pick the right instance.

  PYTHONPATH=ml python splat_labels.py scene.ply --instances instances.npy --out scene.labels.txt
  # -> lines: "<instance_id>\t<label>"   (consumed by the engine via --instance-labels)
"""
import argparse
import re
import sys
import tempfile
import numpy as np
from PIL import Image

sys.path.insert(0, "/Users/mansoor/Sim2Reals/PARSE/recon/tools")
from splat_render import load_ply, orbit_camera, render  # noqa: E402

_STOP = {"the", "a", "an", "this", "that", "is", "it", "object", "image", "in", "of", "appears",
         "to", "be", "shown", "picture", "there", "seems", "like", "some", "kind", "small", "large"}


def to_label(reply: str) -> str:
    """Extract a short object name from the VLM reply. Rejects junk (short fragments, vowel-less
    repeated-char loops like 'thththt') so an ambiguous instance yields 'unknown', not noise."""
    line = (reply or "").strip().splitlines()[0] if (reply or "").strip() else ""
    line = re.sub(r"[^a-zA-Z ]", " ", line).strip().lower()
    words = [w for w in line.split()
             if w not in _STOP and len(w) >= 3 and re.search(r"[aeiou]", w)]
    return words[0] if words else "unknown"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ply")
    ap.add_argument("--instances", required=True, help="per-Gaussian instance ids (.npy)")
    ap.add_argument("--out", required=True)
    ap.add_argument("--min-gaussians", type=int, default=300)
    ap.add_argument("--model", default=None)
    args = ap.parse_args()

    from parse_ml.material import run_vlm, DEFAULT_MODEL
    model = args.model or DEFAULT_MODEL

    g = load_ply(args.ply)
    inst = np.load(args.instances)
    prompt = ("What single object is shown, isolated on a plain background? Answer with just its common "
              "name in one or two words (e.g. table, chair, potted plant, bush, umbrella, wall, floor, "
              "sofa, lamp). Object:")

    ids = [i for i in range(int(inst.max()) + 1) if (inst == i).sum() >= args.min_gaussians]
    out = {}
    with tempfile.TemporaryDirectory() as td:
        for k, i in enumerate(ids):
            sel = inst == i
            gi = {key: val[sel] for key, val in g.items()}
            cam = orbit_camera(gi["xyz"], W=640, H=512, elev=1.0, azim=0.25, dist_mul=1.6)
            rgb = render(gi, cam, bg=(0.92, 0.92, 0.92))     # isolated object on a light ground
            crop = f"{td}/inst_{i}.png"
            Image.fromarray(rgb).save(crop)
            label = to_label(run_vlm(crop, prompt, model_id=model, max_tokens=24))
            out[i] = label
            print(f"[{k+1}/{len(ids)}] instance {i} ({int(sel.sum())} splats) -> {label}", flush=True)

    with open(args.out, "w") as f:
        for i, lab in out.items():
            f.write(f"{i}\t{lab}\n")
    print(f"wrote {len(out)} labels -> {args.out}", flush=True)


if __name__ == "__main__":
    main()
