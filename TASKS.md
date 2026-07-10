# TASKS — PARSE

Current milestone: **M0** (headless vertical slice). Rules: pick a task whose deps are
merged; own one lane; thin PR per lane; merge in the order below. `[ ]` todo `[~]` in progress
`[x]` done. Scaffold has pre-completed the structural parts of M0-1/M0-2 — verify, don't redo.

## Merge order (dependency DAG)
contracts → ingest → segmentation → mesh → physics → render → orchestrator

## Milestone 0
- [x] **M0-1** scaffold repo, CMake, vcpkg manifest, `engine-core` preset, empty CI.
      *Lane:* contracts. *Done:* `engine-core` configures & builds the (stubbed) targets; `ctest` runs.
      *(Preset carries the vcpkg toolchain via $VCPKG_ROOT; root `enable_testing()` fixed so ctest
      discovers suites; CI in `.github/workflows/engine-core.yml` runs build+ctest on Linux+macOS.)*
- [x] **M0-2** define all shared types as headers + trivial tests.
      *Lane:* contracts. *Done:* headers compile; construct/round-trip test green.
      *(All §5 types covered in `engine/tests/test_types.cpp`: defaults + copy round-trip; 11 tests pass.)*
- [ ] **M0-0** *(human/GPU, one-time)* reconstruct the sample scene with gsplat → commit
      `data/sample/{scene.ply,cameras.json}` (git-lfs). *Done:* files load in a splat viewer.
- [ ] **M0-3** implement `Ingest` (resolve **[SPIKE-3]** first: gsplat PLY field layout).
      *Lane:* ingest. *Done:* splat count + bounds golden test.
- [ ] **M0-4** resolve **[SPIKE-1]**: Open3D vs PCL+CGAL geometry stack. *Lane:* mesh.
- [ ] **M0-5** implement `Segmentation` (overlap-edge graph → connected components).
      *Lane:* segmentation. *Done:* ≥2 clusters on sample; mug bbox golden.
- [ ] **M0-6** implement `MeshExtraction` (voxel grid + marching cubes) for one object.
      *Lane:* mesh. *Done:* watertight/manifold + >100 tris test.
- [ ] **M0-7** implement `Physics` adapter (Bullet): build SceneGraph, hand-set materials,
      drop-to-rest. *Lane:* physics. *Done:* no fall-through test.
- [ ] **M0-8** resolve **[SPIKE-2]** (headless GL), implement `Render` (mesh path) + `main.cpp`.
      *Lane:* render. *Done:* non-empty PNG from CLI.
- [ ] **M0-9** wire `Orchestrator` for the M0 slice; end-to-end CLI run.
      *Lane:* orchestrator. *Done:* all AGENT_BUILD_GUIDE §7 criteria pass in one command.

## Milestone 1 (after M0 green)
- [ ] recon service (**[SPIKE-4]**): frames → `scene.ply` + `cameras.json`. *Lane:* recon.
- [ ] `Material` LLM adapter replaces hand-set props. *Lane:* material.
- [ ] `Rearrange` v1: heuristic constraints + physics validation + scoring; prompt → arrangements. *Lane:* rearrange.
- [ ] gateway + minimal iOS capture/upload + web Three.js viewer. *Lanes:* gateway/ios/web.
