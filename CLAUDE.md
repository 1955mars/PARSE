# CLAUDE.md — PARSE operating brief (auto-loaded)

PARSE turns a handheld video of a space into a physics-enabled 3D digital twin and
generates optimized, physically-valid rearrangements of it.

## ▶ START HERE (first action in a fresh session)
1. Read `docs/AGENT_BUILD_GUIDE.md` (architecture + Milestone 0), then `TASKS.md`.
2. Identify the first unchecked task in the **current milestone (M0)**.
3. Briefly confirm the plan for that task, then implement it in your lane.
4. If a task depends on an unresolved `[SPIKE]`, resolve the spike first.
Do **not** build ahead of the current milestone.

## Golden rules
- **Monorepo + worktrees.** Parallel sessions run in git worktrees (`claude --worktree <lane>`), each owning ONE lane. Never edit another lane, `contracts/`, lockfiles, or root config unless that IS your task. See `docs/PARSE_PARALLEL_DEV.md`.
- **Contracts merge first.** Interfaces live in `engine/include/engine/{types,module}` (C++) and `contracts/schemas` (cross-language). Changing them is its own task, reviewed and merged before dependents build on it.
- **The engine builds WITHOUT CUDA.** Keep GPU code behind a flag + interface so the `engine-core` preset stays laptop-testable. `cmake --preset engine-core && cmake --build --preset engine-core && ctest --preset engine-core` must stay green.
- **Errors are values.** Modules return `Result<T>` (see `engine/include/engine/module/Result.h`); never throw across module boundaries.
- **Determinism.** Segmentation/mesh outputs must be reproducible (seed randomness) so golden-file tests are stable.
- **SI units** everywhere (m, kg, s). COLMAP scale is ambiguous — record world scale in the SceneGraph.
- **Licensing.** Shipping path is permissive-only. Reconstruction uses **gsplat (Apache-2.0)** + COLMAP. Do **NOT** use graphdeco-inria/gaussian-splatting (non-commercial).

## Architecture in one breath
Reconstruction (COLMAP + gsplat) is a **Python/CUDA service** (`recon/`). It outputs
`scene.ply` + `cameras.json`. The **C++ engine** (`engine/`) consumes those and owns
everything downstream: ingest → segmentation → mesh → material → physics → rearrange → render.
There is a hard **language boundary**: never call gsplat/PyTorch from C++; consume its files.

## Lane ownership (one agent per lane; non-overlapping)
| lane / branch | owns | merge after |
|---|---|---|
| contracts | `contracts/`, `engine/include/engine/{types,module}` | — (first) |
| ingest | `engine/src/modules/ingest` | contracts |
| segmentation | `engine/src/modules/segmentation` | contracts, ingest |
| mesh | `engine/src/modules/mesh` | contracts, ingest |
| physics | `engine/src/modules/physics` | contracts, mesh |
| render | `engine/src/modules/render` | contracts |
| rearrange | `engine/src/modules/rearrange` | contracts, physics |
| orchestrator | `engine/src/pipeline` | all engine modules |
| recon | `recon/` | contracts (artifact schema) |
| web | `clients/web/` | contracts (result schema) |
| ios | `clients/ios/` | contracts (result schema) |

## Current milestone
**M0** — headless vertical slice on a *pretrained* splat: ingest → segment → mesh one object
→ drop in Bullet → render a PNG. Details + acceptance criteria in `docs/AGENT_BUILD_GUIDE.md §7`.
Task list + status: `TASKS.md`.

## Docs
- `docs/Real2Sim_Spatial_Optimization_Plan.md` — the why + product/strategy.
- `docs/AGENT_BUILD_GUIDE.md` — architecture, contracts, milestones, spikes, backlog (authoritative for build).
- `docs/PARSE_PARALLEL_DEV.md` — multi-agent / worktree workflow.
