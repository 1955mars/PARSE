# SPIKE-2 — Headless GL on the dev box

**Status:** RESOLVED (M0-8, render lane) · **Decision:** self-contained CPU rasterizer (no GL context) · **Date:** 2026-07-10

## Question (from AGENT_BUILD_GUIDE §8)

EGL/OSMesa vs a hidden GLFW window for rendering to PNG **without a display**, so `engine-core`
stays laptop- and CI-testable. Blocks Render (M0-8) and the M0 acceptance render.

## What M0 actually needs

The M0 render is the **mesh path**: rasterize a handful of watertight triangle meshes
(`SceneGraph`) from one `Camera` to `out.png` (§7.5). No splats, no textures, no shadows — just
projected, depth-buffered, shaded triangles. A few thousand triangles, once, offline.

So the decision reduces to: is standing up a real GL context worth it just to fill triangles?

## Evidence (measured on this box: macOS 26 / arm64, vcpkg 2026-05-27)

| Approach | Headless story | Cross-platform CI (Linux **and** macOS) | Footprint |
|---|---|---|---|
| **Hidden GLFW window** | Needs a window server; not truly headless. On Linux CI needs Xvfb; on macOS a hidden window still needs a logged-in WindowServer. | fragile, per-runner setup | glfw3 + glad + system OpenGL |
| **EGL surfaceless** | Truly headless **on Linux** with a GPU/GL driver. | **no EGL on macOS** (deprecated GL, no EGL) → CI diverges | egl + a GL loader + driver |
| **OSMesa** (software GL) | Truly headless, CPU-only, no display. | no clean vcpkg port; separate Mesa build; macOS arm64 story poor | mesa/osmesa |
| **CPU rasterizer (ours)** | No context, no display, no driver — pure CPU. | identical on every OS/runner | **none** (Eigen only) |

Key facts:
1. **macOS has deprecated OpenGL and never had EGL**, so any real-GL path (GLFW/EGL) makes the
   two CI runners (§4: Linux + macOS) behave differently — the opposite of a stable golden test.
2. **OSMesa** would give portable software GL but has no clean vcpkg port and drags in a Mesa
   build; that is a heavy dependency for triangle fill.
3. The mesh path is a few hundred lines of projection + z-buffer + flat shading. §6 already
   classifies Render as **"OURS (mesh path first)"**; GL was only ever a convenience.

## Decision

**Neither GL path. Rasterize on the CPU ourselves** (Eigen-only), matching the precedent SPIKE-1
set for the geometry core. Concretely:

- World→camera via `CameraPose` (`p_cam = R·p_world + t`), pinhole projection with
  `CameraIntrinsics` (+Z forward, matching the ingest camera convention), a dense **z-buffer** for
  hidden-surface removal, and two-sided Lambert + ambient shading from a fixed light.
- **PNG written directly** (8-bit RGB) with a self-contained encoder: stored (uncompressed)
  DEFLATE blocks + Adler-32 + CRC-32, so there is **no zlib/libpng dependency** either.
- Deterministic (fixed light, fixed per-object palette, integer rasterization) → byte-identical
  re-renders → stable golden tests (§9, §11).

This keeps `engine-core` display-free and dependency-free on every runner, which is the whole
point of the spike.

If a later milestone needs the real GL pipeline (splat rasterization, interactive/large scenes,
GPU compositing — SPIKE-5), add it behind the `full` preset with EGL on Linux; do **not** put it
in `engine-core`.

## Deliverable (this task, M0-8)

- `engine/include/engine/modules/render/RenderModule.h` — `RenderRequest{SceneGraph, Camera,
  out_png}` → `Result<std::string>` (the written path), plus a small `Config` (image size
  override, background, light).
- `engine/src/modules/render/RenderModule.cpp` — the CPU rasterizer + self-contained PNG writer.
- `engine/tests/test_render.cpp` — renders a two-object scene (box on a slab) and asserts a valid,
  non-empty PNG whose foreground pixels differ from the background, plus byte-identical re-render.

`main.cpp` already delegates to the `Orchestrator`; wiring the full ingest→…→render CLI run is
**M0-9** (orchestrator lane) and deliberately not done here.
