"""Self-contained EWA Gaussian-splat rasterizer (permissive: numpy + Pillow only).

Why this exists (M1-4): after a rearrangement we need to re-render the scene *as splats*
with an object moved. Trainers like msplat can render their own trained Gaussians, but not
an arbitrarily *edited* cloud from an external .ply. This module rasterizes any 3DGS .ply,
so we can translate a subset of Gaussians and re-render from the same camera — no retraining.

Pipeline: project 3D Gaussians to screen, form the 2D EWA covariance via the projection
Jacobian, depth-sort front-to-back, and alpha-composite. CPU only; ~6s for 300k Gaussians.

CLI:
    python splat_render.py scene.ply --out before.png after.png \\
        --select cx,cz,rxz,ylo,yhi --move dx,dy,dz [--elev 1.0 --azim 0 --dist 2.0]
Given only --out with one path, renders a single framed view (no edit).
"""
import argparse
import numpy as np
from PIL import Image

C0 = 0.28209479177387814  # SH band-0 constant


def load_ply(path):
    """Read a 3DGS .ply → dict of decoded per-Gaussian arrays (means, scale, quat, opacity, color)."""
    raw = open(path, "rb").read()
    e = raw.index(b"end_header\n") + len(b"end_header\n")
    hdr = raw[:e].decode("latin1")
    props = [l.split()[-1] for l in hdr.splitlines() if l.startswith("property float")]
    n = int(next(l for l in hdr.splitlines() if l.startswith("element vertex")).split()[-1])
    d = np.frombuffer(raw[e:e + n * len(props) * 4], "<f4").reshape(n, len(props)).astype(np.float64)
    i = {p: k for k, p in enumerate(props)}
    return dict(
        xyz=d[:, [i["x"], i["y"], i["z"]]],
        scale=np.exp(d[:, [i["scale_0"], i["scale_1"], i["scale_2"]]]),   # log-scale -> metres
        quat=d[:, [i["rot_0"], i["rot_1"], i["rot_2"], i["rot_3"]]],       # wxyz
        op=1 / (1 + np.exp(-d[:, i["opacity"]])),                          # logit -> [0,1]
        col=np.clip(0.5 + C0 * d[:, [i["f_dc_0"], i["f_dc_1"], i["f_dc_2"]]], 0, 1))


def quats_to_R(q):
    q = q / np.linalg.norm(q, axis=1, keepdims=True)
    w, x, y, z = q[:, 0], q[:, 1], q[:, 2], q[:, 3]
    R = np.empty((len(q), 3, 3))
    R[:, 0, 0] = 1 - 2 * (y * y + z * z); R[:, 0, 1] = 2 * (x * y - z * w); R[:, 0, 2] = 2 * (x * z + y * w)
    R[:, 1, 0] = 2 * (x * y + z * w); R[:, 1, 1] = 1 - 2 * (x * x + z * z); R[:, 1, 2] = 2 * (y * z - x * w)
    R[:, 2, 0] = 2 * (x * z - y * w); R[:, 2, 1] = 2 * (y * z + x * w); R[:, 2, 2] = 1 - 2 * (x * x + y * y)
    return R


def orbit_camera(xyz, W=1600, H=1040, fov_deg=60, elev=1.0, azim=0.0, dist_mul=2.0):
    """Synthesize a world->cam camera that frames the cloud centroid (COLMAP +z fwd / +y down).

    Robust for a demo view when COLMAP's own frames only catch a strip of the scene.
    """
    c = np.median(xyz, axis=0)
    radius = np.percentile(np.linalg.norm(xyz - c, axis=1), 70)   # central extent, ignore outliers
    dist = radius * dist_mul
    down_w = np.array([0.0, 1.0, 0.0])                            # world +y is down
    ce, se = np.cos(elev), np.sin(elev)
    ca, sa = np.cos(azim), np.sin(azim)
    pos = c + np.array([ce * sa, -se, ce * ca]) * dist            # -y => above the scene
    z = c - pos; z /= np.linalg.norm(z)                          # forward
    x = np.cross(down_w, z); x /= np.linalg.norm(x)              # right
    y = np.cross(z, x)                                           # down
    R = np.stack([x, y, z])                                      # world->cam rows
    f = 0.5 * W / np.tan(np.radians(fov_deg) / 2)
    return dict(fx=f, fy=f, cx=W / 2, cy=H / 2, W=W, H=H, R=R, t=-R @ pos)


def render(g, cam, highlight=None, max_radius=160, bg=(0.05, 0.05, 0.06), return_depth=False):
    """Rasterize Gaussians `g` from `cam`. `highlight` (bool mask) tints those Gaussians red.

    With return_depth=True, also returns (depth, coverage): the alpha-weighted surface depth and
    accumulated opacity per pixel — used to lift a 2D mask back to the front-surface Gaussians.
    """
    fx, fy, cx, cy = cam["fx"], cam["fy"], cam["cx"], cam["cy"]
    W, H = int(cam["W"]), int(cam["H"])
    R, t = cam["R"], cam["t"]
    Xc = g["xyz"] @ R.T + t
    z = Xc[:, 2]
    m = z > 0.2                                                  # cull behind / near plane
    Xc, z = Xc[m], z[m]
    S, Q, op = g["scale"][m], g["quat"][m], g["op"][m]
    col = g["col"][m].copy()
    if highlight is not None:
        hm = highlight[m]
        col[hm] = col[hm] * 0.4 + np.array([1.0, 0.2, 0.2]) * 0.6
    u = fx * Xc[:, 0] / z + cx
    v = fy * Xc[:, 1] / z + cy
    Rg = quats_to_R(Q)
    Sig = np.einsum("nij,nj,nkj->nik", Rg, S * S, Rg)           # world covariance
    Sig = np.einsum("ij,njk,lk->nil", R, Sig, R)               # -> camera covariance
    J = np.zeros((len(z), 2, 3))
    J[:, 0, 0] = fx / z; J[:, 0, 2] = -fx * Xc[:, 0] / z ** 2
    J[:, 1, 1] = fy / z; J[:, 1, 2] = -fy * Xc[:, 1] / z ** 2
    cov2d = np.einsum("nij,njk,nlk->nil", J, Sig, J)
    cov2d[:, 0, 0] += 0.3; cov2d[:, 1, 1] += 0.3                # low-pass (anti-alias) filter
    det = cov2d[:, 0, 0] * cov2d[:, 1, 1] - cov2d[:, 0, 1] ** 2
    ok = det > 1e-6
    inv = np.zeros_like(cov2d)
    inv[ok, 0, 0] = cov2d[ok, 1, 1] / det[ok]; inv[ok, 1, 1] = cov2d[ok, 0, 0] / det[ok]
    inv[ok, 0, 1] = inv[ok, 1, 0] = -cov2d[ok, 0, 1] / det[ok]
    rad = np.clip(np.ceil(3 * np.sqrt(np.maximum(cov2d[:, 0, 0], cov2d[:, 1, 1]))).astype(int), 1, max_radius)
    keep = ok & (u > -rad) & (u < W + rad) & (v > -rad) & (v < H + rad) & (op > 0.05)
    order = np.argsort(z[keep])                                  # front -> back
    ui, vi, radi, ci, opi, invi, zi = (u[keep][order], v[keep][order], rad[keep][order],
                                       col[keep][order], op[keep][order], inv[keep][order], z[keep][order])
    img = np.zeros((H, W, 3)); T = np.ones((H, W)); D = np.zeros((H, W))   # colour, transmittance, depth
    for k in range(len(ui)):
        r = radi[k]; x0, y0 = int(ui[k]), int(vi[k])
        xa, xb = max(0, x0 - r), min(W, x0 + r + 1)
        ya, yb = max(0, y0 - r), min(H, y0 + r + 1)
        if xa >= xb or ya >= yb:
            continue
        yy, xx = np.mgrid[ya:yb, xa:xb]
        dx = xx - ui[k]; dy = yy - vi[k]
        A = invi[k]
        pw = np.exp(-0.5 * (A[0, 0] * dx * dx + 2 * A[0, 1] * dx * dy + A[1, 1] * dy * dy))
        a = np.clip(opi[k] * pw, 0, 0.99)
        tile = T[ya:yb, xa:xb]
        w = a * tile
        img[ya:yb, xa:xb] += w[:, :, None] * ci[k]
        D[ya:yb, xa:xb] += w * zi[k]
        T[ya:yb, xa:xb] = tile * (1 - a)
    img += T[:, :, None] * np.asarray(bg)
    rgb = (np.clip(img, 0, 1) * 255).astype(np.uint8)
    if return_depth:
        cover = 1 - T
        return rgb, D / np.maximum(cover, 1e-4), cover
    return rgb


def select_box(xyz, cx, cz, rxz, ylo, yhi):
    """Cylinder-in-XZ + Y-band object selection (world space)."""
    return ((xyz[:, 0] - cx) ** 2 + (xyz[:, 2] - cz) ** 2 < rxz ** 2) & (xyz[:, 1] > ylo) & (xyz[:, 1] < yhi)


def _triplet(s):
    return [float(x) for x in s.split(",")]


def main():
    ap = argparse.ArgumentParser(description="EWA splat rasterizer with optional object move")
    ap.add_argument("ply")
    ap.add_argument("--out", nargs="+", required=True, help="before.png [after.png]")
    ap.add_argument("--select", help="cx,cz,rxz,ylo,yhi — object to move")
    ap.add_argument("--move", help="dx,dy,dz — world translation of the selected object")
    ap.add_argument("--elev", type=float, default=1.0)
    ap.add_argument("--azim", type=float, default=0.0)
    ap.add_argument("--dist", type=float, default=2.0)
    ap.add_argument("--tint", action="store_true", help="tint the moved object red in the after frame")
    a = ap.parse_args()

    g = load_ply(a.ply)
    cam = orbit_camera(g["xyz"], elev=a.elev, azim=a.azim, dist_mul=a.dist)
    Image.fromarray(render(g, cam)).save(a.out[0])
    print("wrote", a.out[0])

    if len(a.out) > 1 and a.select and a.move:
        cx, cz, rxz, ylo, yhi = _triplet(a.select)
        sel = select_box(g["xyz"], cx, cz, rxz, ylo, yhi)
        g2 = {k: v.copy() for k, v in g.items()}
        g2["xyz"][sel] += np.array(_triplet(a.move))
        Image.fromarray(render(g2, cam, highlight=sel if a.tint else None)).save(a.out[1])
        print("wrote", a.out[1], f"({int(sel.sum())} Gaussians moved)")


if __name__ == "__main__":
    main()
