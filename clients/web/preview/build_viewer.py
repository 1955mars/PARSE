#!/usr/bin/env python3
"""Assemble the self-contained preview viewer: inline a downsampled splat cloud (the interactive 3D
twin) + the 4 before/after rearrangement renders into index.html via window.__PARSE_EMBEDDED__.

The repo's index.html stays data-less (loads via drag-drop / ?scene=); this produces the zero-config
demo build. The splat embed is capped so the output stays under the 16 MB artifact limit.

Usage:  python clients/web/preview/build_viewer.py <scene.ply> <renders_dir> <out.html>
"""
import sys, io, re, base64, pathlib
import numpy as np
from PIL import Image

REPO = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / "recon" / "tools"))
from splat_render import load_ply  # noqa: E402

TEMPLATE = REPO / "clients/web/index.html"
MAX_SPLATS = 300_000  # ~9.6 MB of splat data at 32 B each — keeps the built page < 16 MB
LABELS = ["From the left", "Front", "From the right", "Eye level"]
K_VARIANCE = 1.3      # splat size boost for the downsampled hero cloud


def splat_embed(ply_path):
    g = load_ply(ply_path)
    keep = g["op"] > 0.12
    xyz, scale, quat, op, col = (g[k][keep] for k in ("xyz", "scale", "quat", "op", "col"))
    smax = scale.max(1); d = np.linalg.norm(xyz - np.median(xyz, 0), axis=1)
    k2 = (smax < np.percentile(smax, 94)) & (d < np.percentile(d, 92))
    xyz, scale, quat, op, col = xyz[k2], scale[k2], quat[k2], op[k2], col[k2]
    if len(xyz) > MAX_SPLATS:
        s = np.random.default_rng(0).choice(len(xyz), MAX_SPLATS, replace=False)
        xyz, scale, quat, op, col = xyz[s], scale[s], quat[s], op[s], col[s]
    n = len(xyz); q = quat / np.linalg.norm(quat, axis=1, keepdims=True)
    buf = np.zeros((n, 32), np.uint8)
    buf[:, 0:12] = xyz.astype("<f4").view(np.uint8).reshape(n, 12)
    buf[:, 12:24] = scale.astype("<f4").view(np.uint8).reshape(n, 12)
    buf[:, 24:27] = np.clip(col * 255, 0, 255).astype(np.uint8); buf[:, 27] = np.clip(op * 255, 0, 255)
    buf[:, 28:32] = np.clip(np.round(q * 128 + 128), 0, 255).astype(np.uint8)
    return n, base64.b64encode(buf.tobytes()).decode()


def jpg(path, w=920):
    im = Image.open(path).convert("RGB")
    im = im.resize((w, int(im.height * w / im.width)), Image.LANCZOS)
    b = io.BytesIO(); im.save(b, "JPEG", quality=80, optimize=True)
    return "data:image/jpeg;base64," + base64.b64encode(b.getvalue()).decode()


def main(ply_path, renders_dir, out_path):
    rd = pathlib.Path(renders_dir)
    n, pts = splat_embed(ply_path)
    print(f"splats: {n}  ({len(pts)//1024} KB base64)", flush=True)
    angles = ",".join(
        '{"label":"%s","before":"%s","after":"%s"}' % (LABELS[i - 1], jpg(rd / f"ang{i}_before.png"), jpg(rd / f"ang{i}_after.png"))
        for i in range(1, 5))
    emb = ('<script>window.__PARSE_EMBEDDED__={"title":"Garden — digital twin","k":%s,"points":"%s",'
           '"physically_valid":true,"scores":{"goal_match":0.94,"clearance":0.81,"stability":1.00,"total":0.89},'
           '"angles":[%s]};</script>') % (K_VARIANCE, pts, angles)
    html = TEMPLATE.read_text()
    body = re.search(r"<body>(.*)</body>", html, re.S).group(1)
    style = re.search(r"<style>.*?</style>", html, re.S).group(0)
    out = "<title>PARSE — garden splat viewer</title>\n" + style + "\n" + emb + "\n" + body
    pathlib.Path(out_path).write_text(out)
    print(f"wrote {out_path}  ({len(out)//1024} KB)", flush=True)


if __name__ == "__main__":
    ply = sys.argv[1] if len(sys.argv) > 1 else str(REPO / "data/m1-4-garden/scene_hifi.ply")
    rdir = sys.argv[2] if len(sys.argv) > 2 else str(pathlib.Path(__file__).parent / "renders")
    outp = sys.argv[3] if len(sys.argv) > 3 else str(pathlib.Path(__file__).parent / "dist" / "index.html")
    pathlib.Path(outp).parent.mkdir(parents=True, exist_ok=True)
    main(ply, rdir, outp)
