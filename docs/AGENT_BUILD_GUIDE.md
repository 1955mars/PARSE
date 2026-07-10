# Agent Build Guide — Physics-Aware Spatial Reconfiguration

*The document a Claude Code instance reads first. It turns the strategic plan (`Real2Sim_Spatial_Optimization_Plan.md`) into something executable: corrected architecture, repo layout, code-level contracts, a scoped first milestone with acceptance criteria, and explicit spikes for unsolved integrations.*

**Status:** pre-build · **Companion to:** `Real2Sim_Spatial_Optimization_Plan.md` · **Updated:** July 9, 2026

---

## 0. How an agent should use this doc

- Build **only what the current milestone (§7) asks for**. Do not scaffold future modules ahead of their milestone.
- Every module implements the interface in §6 and exchanges **only** the data types in §5. No module includes another module's headers.
- When a task depends on an unresolved **[SPIKE]** (§8), stop and resolve the spike first (it's a research/prototyping task with a concrete question), rather than guessing an external API.
- Prefer composing a named library over writing from scratch. If a library's real API differs from what's sketched here, the **interface we define (§5–§6) is the contract**; adapt the library behind it.
- Keep commits small and per-task (§10). Each task lists its own acceptance check.

---

## 1. Critical corrections to the plan (read before anything)

The strategic plan contains one wrong assumption and one legal landmine. Both are fixed here.

1. **Gaussian-splatting reconstruction is not a C++ library.** The reference implementation (graphdeco-inria) and the pragmatic alternative (Nerfstudio `gsplat`) are **Python + CUDA**. Reconstruction/training cannot be `#include`d into the C++ engine.
2. **The original repo is non-commercial licensed.** Do **not** build the product on graphdeco-inria/gaussian-splatting. Use **`gsplat`** (Apache-2.0) for training, with **COLMAP** for camera pose / SfM.
3. **Consequence — there is a language boundary.** Reconstruction runs as a **Python service**; the C++ engine consumes its artifact (`scene.ply` + `cameras.json`). This is consistent with "own the composition, compose the components."
4. **Hybrid Gaussian + mesh rendering is hard.** Splat rasterizers are CUDA-coupled and don't natively mix with mesh rasterization. For the prototype, **render meshes** (physics geometry) for the rearrangement view, and render **Gaussians** only for the untouched-background/visualization view. Full hybrid compositing is deferred (a spike, §8).

---

## 2. Revised architecture

```
┌────────────────────────────┐        artifacts (scene.ply, cameras.json, frames/)
│  Reconstruction Service     │ ───────────────────────────────────────────────┐
│  (Python + CUDA)            │                                                 │
│  COLMAP  →  gsplat train    │                                                 ▼
└────────────────────────────┘                                   ┌───────────────────────────────┐
        ▲                                                         │      C++ Engine (owns this)   │
        │ video + job                                             │                               │
        │                                                         │  IngestModule   (load .ply)   │
┌───────┴────────┐         REST/gRPC + object store               │  SegmentationModule           │
│  API / Gateway │ ◀──────────────────────────────────────────▶   │  MeshExtractionModule         │
└───────┬────────┘                                                │  MaterialModule (LLM adapter) │
        │                                                         │  PhysicsModule  (Bullet)      │
        │ results (scene graph, configs, renders)                 │  RearrangeModule              │
        ▼                                                         │  RenderModule   (OpenGL)      │
┌────────────────┐   ┌────────────────┐                           │  Orchestrator (pipeline)      │
│  iOS (Swift)   │   │  Web (Three.js)│                           └───────────────────────────────┘
│  capture+view  │   │  view+navigate │
└────────────────┘   └────────────────┘
```

**Ownership split**
- **Reconstruction service (Python):** COLMAP + gsplat. Input: frames. Output: `scene.ply` (trained Gaussians, standard 3DGS PLY layout) + `cameras.json`.
- **C++ engine:** everything from ingesting `scene.ply` onward. This is the differentiated work and where the custom, modular engine lives.
- **Clients / gateway:** thin. Capture, upload, display, prompt.

---

## 3. Repository layout

Monorepo. Concrete top-level tree to scaffold in Milestone 0 (create dirs even if empty, with a `.gitkeep`):

```
spatial-reconfig/
├── CLAUDE.md                      # symlink or copy of this guide
├── README.md
├── CMakeLists.txt                 # top-level, adds engine/
├── cmake/                         # toolchain files, FindXXX shims
├── third_party/                   # vcpkg manifest or submodules (see §4)
├── engine/                        # the C++ engine
│   ├── CMakeLists.txt
│   ├── include/engine/            # public headers = the contracts (§5, §6)
│   │   ├── types/                 # GaussianCloud.h, Mesh.h, Camera.h, ...
│   │   ├── module/IModule.h
│   │   └── pipeline/Orchestrator.h
│   ├── src/
│   │   ├── types/
│   │   ├── modules/
│   │   │   ├── ingest/
│   │   │   ├── segmentation/
│   │   │   ├── mesh/
│   │   │   ├── material/
│   │   │   ├── physics/
│   │   │   ├── rearrange/
│   │   │   └── render/
│   │   ├── pipeline/
│   │   └── main.cpp               # CLI entrypoint for headless runs
│   └── tests/                     # unit + golden-file tests per module
├── recon/                         # Python reconstruction service
│   ├── pyproject.toml
│   ├── recon/pipeline.py          # colmap + gsplat wrapper
│   └── recon/service.py           # thin HTTP wrapper (later milestone)
├── gateway/                       # API gateway (later milestone)
├── clients/
│   ├── ios/                       # Swift app (later milestone)
│   └── web/                       # Three.js app (later milestone)
├── data/                          # sample .ply + cameras.json for tests (git-lfs)
└── docs/
    ├── Real2Sim_Spatial_Optimization_Plan.md
    └── AGENT_BUILD_GUIDE.md
```

---

## 4. Build & environment

**Toolchain (pin these; a spike can bump versions):**
- C++20, CMake ≥ 3.24, Ninja.
- Compiler: Clang ≥ 16 or GCC ≥ 12 (macOS dev: AppleClang ok for non-CUDA modules).
- CUDA 12.x only where needed (reconstruction service; possibly render later). The **C++ engine core must build without CUDA** so it's testable on a laptop.
- Python 3.10 for `recon/` (gsplat requirement).

**Dependency acquisition — use vcpkg manifest mode** (`third_party/vcpkg.json`) for the C++ libs so the agent gets reproducible builds:
- `eigen3`, `glm`, `opengl`, `glfw3`, `glad`, `nlohmann-json`, `curl`, `bullet3`, `gtest`.
- Point-cloud / geometry: prefer **Open3D** if its vcpkg/build story is clean on the target OS; otherwise **PCL** + **CGAL**. **[SPIKE-1]** decides which.
- `.ply` I/O: `happly` (header-only) or Open3D's PLY reader.

**Two build profiles:**
- `engine-core` (no CUDA, no gsplat): must build + pass tests on a dev laptop. This is the default CI target.
- `full` (adds CUDA render paths / service hooks): built on a GPU box.

**Definition of "green":** `cmake --preset engine-core && cmake --build --preset engine-core && ctest --preset engine-core` all pass.

---

## 5. Core data contracts (the types that flow between modules)

These are **ours** — define them exactly; they don't depend on any external API. Header sketches (implement in `engine/include/engine/types/`):

```cpp
// Camera.h
struct CameraIntrinsics { float fx, fy, cx, cy; int width, height; };
struct CameraPose { Eigen::Matrix3f R; Eigen::Vector3f t; };      // world->cam
struct Camera { CameraIntrinsics K; CameraPose pose; std::string id; };

// GaussianCloud.h — the reconstruction artifact, loaded from scene.ply
struct Gaussian {
    Eigen::Vector3f mean;
    Eigen::Vector3f scale;          // log-scale in PLY; store linear here
    Eigen::Quaternionf rot;         // covariance = R S S^T R^T
    float opacity;                  // post-sigmoid [0,1]
    std::array<float, 48> sh;       // SH coeffs (deg 3, RGB); band 0 = base color
    int32_t object_id = -1;         // filled by SegmentationModule; -1 = unassigned
};
struct GaussianCloud {
    std::vector<Gaussian> splats;
    Eigen::AlignedBox3f bounds;
};

// ObjectSet.h — segmentation output
struct ObjectCluster { int32_t id; std::vector<uint32_t> splat_indices;
                       Eigen::AlignedBox3f bounds; std::string semantic_label; };
struct ObjectSet { std::vector<ObjectCluster> objects; };  // background = a reserved id

// Mesh.h
struct Mesh { std::vector<Eigen::Vector3f> verts;
              std::vector<Eigen::Vector3i> tris;
              Eigen::Vector3f centroid; };

// Material.h
struct MaterialProps { float density_kg_m3; float friction; float restitution;
                       bool is_static; std::string material_name; float confidence; };

// SceneGraph.h — the simulatable world + one arrangement
struct SceneObject { int32_t id; Mesh mesh; MaterialProps material;
                     Eigen::Isometry3f transform; std::string label; };
struct SceneGraph { std::vector<SceneObject> objects; Eigen::Vector3f gravity{0,-9.81f,0}; };

// Config.h — a scored candidate arrangement
struct Arrangement { std::vector<Eigen::Isometry3f> transforms;   // per object id
                     bool physically_valid; std::map<std::string,float> scores; };
```

Every module's I/O is expressed only in these types (or `std::vector`/`optional` of them).

---

## 6. Module interface & per-module status

**One interface, uniform lifecycle** (`engine/include/engine/module/IModule.h`):

```cpp
template <class In, class Out>
struct IModule {
    virtual ~IModule() = default;
    virtual std::string name() const = 0;
    virtual Result<Out> run(const In& in, const Context& ctx) = 0;  // Result = expected<Out,Error>
};
```

The `Orchestrator` wires modules by feeding one's `Out` as the next's `In`. Modules receive a `Context` (paths, config, logger) and never reach into each other.

| Module | In → Out | Backing lib | Status |
|---|---|---|---|
| Ingest | `path(.ply,cameras.json)` → `GaussianCloud, vector<Camera>` | happly / Open3D | **OURS** (well-defined format) |
| Segmentation | `GaussianCloud` → `ObjectSet` | PCL/Open3D + our graph code | **OURS**, algorithm decided (connectivity components) |
| MeshExtraction | `GaussianCloud+ObjectCluster` → `Mesh` | CGAL/Open3D marching cubes | **OURS** (voxel+MC); ray-cast is fallback only |
| Material | `Mesh + rendered crop` → `MaterialProps` | OpenAI vision via curl | **ADAPTER** — placeholder inference |
| Physics | `SceneGraph, Arrangement` → validity + metrics | Bullet | **ADAPTER** |
| Rearrange | `SceneGraph + prompt` → `vector<Arrangement>` | LLM + our search/scoring | **OURS**, strategy **[OPEN]** (heuristics first) |
| Render | `SceneGraph/GaussianCloud + Camera` → image | OpenGL | **OURS** (mesh path first; splat path later) |

Semantic labels for segmentation are **[OPEN]**: connectivity gives geometric objects; attaching a label ("chair") needs a VLM pass — defer, keep `semantic_label` optional.

---

## 7. Milestone 0 — first vertical slice (the actual starting task)

**Goal:** prove the C++ engine can take a *pretrained* splat scene and drive one object through the segmentation → mesh → physics → render path headlessly. No Python service, no clients, no reconstruction yet.

**Given (checked into `data/` via git-lfs):** one `scene.ply` + `cameras.json` for a simple scene (produced once, manually, with gsplat — see Task M0-0), e.g. a table with a single mug.

**The slice:**
1. `Ingest` loads `scene.ply` → `GaussianCloud`, and `cameras.json` → `vector<Camera>`.
2. `Segmentation` runs connectivity-component clustering → `ObjectSet` with ≥ 2 objects (mug, table/background).
3. `MeshExtraction` voxelizes one target object and runs marching cubes → watertight `Mesh`.
4. `Physics` builds a `SceneGraph` (target mesh dynamic, table static, hand-set `MaterialProps` — **skip the LLM in M0**), drops the target under gravity, steps until rest.
5. `Render` renders the resting `SceneGraph` from one input `Camera` via OpenGL → `out.png`.

**Acceptance criteria (all must hold):**
- `engine-core` profile builds and `ctest` passes on a laptop (CUDA not required for M0 — use a software/GL context or headless EGL; **[SPIKE-2]**).
- `Ingest` round-trips a known `.ply`: splat count and bounds match a golden value (unit test).
- `Segmentation` returns ≥ 2 clusters on the sample scene; the mug cluster's bbox is within the mug region (golden bbox ± tolerance).
- `MeshExtraction` outputs a mesh that is **manifold and watertight** (Euler characteristic check) with > 100 triangles.
- `Physics` reports the dropped object reaches rest with final height ≥ table height (it doesn't fall through) within N steps.
- `main.cpp --scene data/sample/scene.ply --object mug --out out.png` produces a non-empty PNG showing the mug on the table.

**Explicitly NOT in M0:** reconstruction from video, LLM material inference, prompt-driven rearrangement, splat rendering, clients, gateway. Those are M1+.

---

## 8. Spikes (resolve before the dependent task; each is a small timeboxed investigation)

- **[SPIKE-1] Geometry stack: Open3D vs PCL+CGAL.** Question: which builds cleanly via vcpkg on the dev OS and gives voxel-grid + marching-cubes + PLY I/O with the least friction? Deliverable: a throwaway branch that meshes one `.ply` blob with each; pick one. *Blocks:* MeshExtraction, Ingest.
- **[SPIKE-2] Headless GL on the dev box.** Question: EGL/OSMesa vs a hidden GLFW window for CI rendering without a display. Deliverable: a 10-line program that renders a triangle to PNG headlessly. *Blocks:* Render, M0 acceptance.
- **[SPIKE-3] `.ply` field layout from gsplat.** Question: exact property names/order/encoding (scales are log, opacity pre/post-sigmoid, SH ordering) that gsplat writes. Deliverable: a documented field map + a fixture `.ply`. *Blocks:* Ingest correctness.
- **[SPIKE-4] Reconstruction service contract (M1).** Question: minimal COLMAP+gsplat invocation (CLI flags, VRAM, wall-clock) to go frames → `scene.ply`; wrap as subprocess or HTTP? Deliverable: `recon/pipeline.py` that turns a folder of frames into the M0 artifact. *Blocks:* end-to-end M1.
- **[SPIKE-5] Hybrid splat+mesh render (deferred).** Question: depth-aware compositing of Gaussian background with mesh foreground (IPC/depth-buffer approach). Deliverable: feasibility note. *Blocks:* nothing in M0/M1; informs later visualization.
- **[SPIKE-6] Non-convex/thin-object mesh quality.** Question: does voxel+MC handle mug handles / thin table tops at the chosen voxel resolution, or is a research method (SuGaR/TSDF) needed? Deliverable: quality note with sample renders. *Blocks:* MeshExtraction hardening (post-M0).

---

## 9. Conventions & guardrails

- **Language boundary is sacred:** no attempt to call gsplat/PyTorch from C++. The engine consumes files/artifacts only.
- **No CUDA in `engine-core`.** Keep GPU code behind a compile flag and an interface, so the core stays laptop-testable.
- **Errors are values:** modules return `Result<T>` (`std::expected`-style), never throw across module boundaries.
- **Determinism:** segmentation/mesh steps must be deterministic given the same input (seed any randomness) so golden-file tests are stable.
- **Units:** SI throughout (meters, kg, seconds). Document the world scale recovered from reconstruction (COLMAP is scale-ambiguous — **note in SceneGraph**).
- **Licensing:** only permissively licensed deps in the shipping path. gsplat (Apache) yes; graphdeco original (non-commercial) no. Record each dep's license in `third_party/LICENSES.md`.
- **Don't build ahead of the milestone.** Stubs for future modules are fine; implementations are not.

---

## 10. Task backlog (ordered; M0 first)

Each ticket is self-contained with an acceptance check. Do them in order.

**M0**
- **M0-0** *(human/GPU, one-time)*: with gsplat, reconstruct the sample scene → commit `data/sample/{scene.ply,cameras.json}` (git-lfs). ✅ files load in a splat viewer.
- **M0-1**: scaffold repo (§3), top-level + engine CMake, vcpkg manifest, `engine-core` preset, empty CI. ✅ `engine-core` configures and builds an empty target.
- **M0-2**: define all types in §5 as headers + trivial tests. ✅ compiles; construct/serialize round-trip test green.
- **M0-3**: resolve **[SPIKE-3]**, implement `Ingest`. ✅ splat count + bounds golden test.
- **M0-4**: resolve **[SPIKE-1]**.
- **M0-5**: `Segmentation` (overlap-edge graph → connected components). ✅ ≥2 clusters, mug bbox golden.
- **M0-6**: `MeshExtraction` (voxel grid + marching cubes) for one object. ✅ watertight/manifold + tri-count test.
- **M0-7**: `Physics` adapter (Bullet): build `SceneGraph`, hand-set materials, drop-to-rest. ✅ no fall-through test.
- **M0-8**: resolve **[SPIKE-2]**, implement `Render` (mesh path) + `main.cpp` CLI. ✅ non-empty PNG from CLI.
- **M0-9**: wire `Orchestrator` for the M0 slice; end-to-end CLI run. ✅ all §7 criteria pass in one command.

**M1 (after M0 is green)**
- Reconstruction service (**[SPIKE-4]**): frames → artifact.
- `Material` LLM adapter replaces hand-set props.
- `Rearrange` v1: heuristic constraints (no overlap, clear egress) + physics validation + scoring; prompt → candidate `Arrangement`s.
- Gateway + minimal iOS capture/upload + web Three.js viewer.

---

## 11. Test strategy

- **Unit:** each type and pure function (graph building, voxel indexing, PLY parse).
- **Golden-file:** deterministic module outputs (cluster count/bboxes, mesh stats) checked against committed fixtures with tolerances.
- **Integration:** the M0 CLI run as a single test, asserting the §7 criteria.
- **No network in tests:** the `Material` LLM adapter is mocked; real calls live behind an interface and are exercised only in a manual/opt-in test.

---

## 12. Still-open decisions (deferred, not blocking M0)

Cloud provider · server↔web serialization format (Gaussians vs meshes to Three.js) · rearrangement strategy beyond heuristics (RL/CSP) · semantic labeling approach · monetization/catalog integration · concrete timeline. Revisit at M1 planning.
