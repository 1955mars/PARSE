# Physics-Aware Spatial Reconfiguration — Engineering Plan

*A real2sim system that reconstructs a real space from a phone video and shows it rearranged in physically-valid, optimized configurations.*

**Owner:** Mansoor · **Status:** Planning (pre-build) · **Last updated:** July 9, 2026

> This is a living planning document capturing every decision made to date. Sections marked **[OPEN]** are not yet decided. Nothing here is locked in code; it's the shared blueprint we build against next.

---

## 1. Vision & Positioning

### 1.1 One line
Point your phone at a room, describe what you want, and see your *actual* space re-furnished and rearranged in 3D — with the layout respecting real physics, not just aesthetics.

### 1.2 The problem
People make spatial decisions (moving into a new home, redecorating, laying out a store or warehouse) with poor tools. Today they take photos and ask ChatGPT to hallucinate a furnished image, or they browse Pinterest. Those outputs are not *their* space, not physically grounded, not navigable in 3D, and not tied to furniture they can actually buy.

### 1.3 The product
A pipeline that turns a handheld video into a physics-enabled 3D digital twin, then generates and ranks alternative arrangements against real objectives (space, flow, accessibility, feel). Output is a set of navigable 3D configurations — not a flat generated image.

### 1.4 Why this is worth doing now
- The full technical pipeline is understood end-to-end (see §3) and buildable solo to prototype.
- Low barriers to entry for the home vertical — no hospital partnerships, no field access, no regulatory gates.
- Incumbents in layout software use hand-built CAD models and heuristics, not photorealistic real2sim + physics (see §8). There is a genuine gap.

### 1.5 Phased market path
1. **Home furniture placement** — MVP target. Highest volume, lowest friction, no regulatory hurdles.
2. **Small retail stores** — higher value, more constraints (customer flow, sales adjacency), still tractable.
3. **Warehouses / industrial** — highest ROI and complexity, different (B2B) sales motion. Enter only after proving the tech at smaller scale.

### 1.6 Eventual moat (not the technology itself)
The tech will be commoditized as the industry adopts Gaussian splatting. Durable advantages come from: accumulated layout/outcome data, domain-specific optimization quality, UX, and retailer catalog integrations (e.g. mapping recommended items to buyable SKUs). Aspirational retail partnerships (IKEA / Wayfair-type catalogs) are **[OPEN]** and explicitly *not* an early dependency.

---

## 2. Prototype Definition

### 2.1 Scope decision — full pipeline, no shortcuts
This is treated as a real engineering project, not a throwaway demo. Explicit decision: **build the whole pipeline** (video → reconstruction → segmentation → mesh → physics properties → prompt-driven rearrangement → rendered output) rather than faking stages with hand-modeled scenes. It is both a shipping effort and a deliberate learning exercise.

### 2.2 Input / output contract
- **Input:** a handheld video of a space **+** a natural-language prompt describing the desired rearrangement (e.g. "make it feel more open," "optimize for movement").
- **Output:** the same space rendered in one or more rearranged, physics-valid configurations, viewable as images/video on mobile and navigable in 3D on web.

### 2.3 User flow
1. User opens the iOS app, records a walkthrough video of the room.
2. Video (optionally pre-processed on-device) uploads to the server.
3. Server reconstructs, segments, extracts meshes, infers physical properties, and builds a physics-enabled digital twin.
4. User supplies a prompt; the system generates candidate rearrangements, simulates each for validity, and ranks them.
5. Results stream back: quick previews on mobile, full interactive navigation on web.

### 2.4 Platform scope for prototype
- **iOS:** required (native Swift).
- **Web:** required (visualization + interaction + prompt input).
- **Android:** optional / stretch.

---

## 3. Technical Pipeline

Each stage below was reasoned from first principles in earlier sessions. Gaussian splatting reconstruction itself is documented separately in the companion piece *"From Measurement Error to Gaussian Splatting."* This section focuses on the full real2sim chain and the method chosen at each stage.

### 3.1 Video input & frame extraction
Decode the walkthrough video, select well-spaced keyframes, and prepare them for reconstruction. Feature detection/matching here also seeds the reconstruction geometry.

### 3.2 Reconstruction (Structure-from-Motion → dense → Gaussians)
- **Structure from motion:** match distinctive features across frames, triangulate crossing sightlines into a sparse 3D point cloud (known camera poses + matched features → 3D points).
- **Dense reconstruction (multi-view stereo):** for every pixel, hypothesize a 3D position and keep the one whose color is consistent across views, guided by the sparse cloud. Yields a dense cloud of colored 3D points.
- **Gaussian splatting:** convert points into optimizable 3D Gaussians (mean, covariance, color via spherical harmonics, opacity) and train them by differentiable rendering against the captured frames.

### 3.3 Segmentation (Gaussians → objects)
Group the field of Gaussians into discrete objects (mug vs. table vs. floor):
- Signals discussed: color and, more reliably, **spatial structure** (depth/shape). Color alone fails under shadow/highlight.
- **Method chosen:** build a **connectivity graph** — two Gaussians share an edge if their spatial extents (mean + covariance) overlap. This single overlap test subsumes the "proximity" idea. Then find **connected components**; each component is one object.

### 3.4 Mesh extraction (Gaussians → simulatable geometry)
Physics engines need solid boundaries, not probability clouds. Two approaches were built up:
- **Ray-casting (intuition / baseline):** cast rays outward on a spherical grid from an object's centroid; mark where accumulated density crosses a threshold; triangulate neighboring exit points. Simple, but **fails on non-convex shapes** (e.g. a mug handle) and objects with concavities.
- **Voxelization + marching cubes (chosen default):** bound the object, fill with a voxel grid, mark each voxel inside/outside by testing for the object's Gaussians, then run marching cubes on the inside/outside boundary to get a watertight triangle mesh. Handles complex geometry.
- Note: modern research alternatives (SuGaR, MILo, TSDF, GS2Mesh) exist and may be swapped in later; the modular design (see §4) makes this a plug-point.

### 3.5 Physical property inference (mesh → material behavior)
The engine needs mass, friction, restitution, rigidity per object.
- **Chosen for prototype:** render each segmented object and query a vision-capable LLM ("what material is this; estimate density/friction/elasticity") — the *GaussianProperty / PhysSplat*-style zero-shot route. No training, no manual labeling, works with limited compute.
- Flagged explicitly as a **placeholder**: unreliable at scale. Later options include learned material predictors (Pixie-style), feature→property regression (NeRF2Physics-style), or user input.

### 3.6 Physics simulation
Load the meshes with inferred properties into a physics engine to enforce gravity, collisions, contact, and stability. Used both to validate that a proposed arrangement is physically legal and to measure task/flow metrics.

### 3.7 Prompt-driven rearrangement & optimization
- LLM interprets the user prompt into rearrangement intent/constraints.
- Candidate layouts are generated, each simulated for physical validity, then scored against objectives (openness, movement/flow, accessibility, "feel").
- Optimization strategy is **[OPEN]**: start with heuristics/constraints (no overlap, clear egress, sightlines), consider RL or constraint-satisfaction later.

### 3.8 Rendering / output
Render the rearranged scene (Gaussians and/or meshes) for the clients — lightweight previews on mobile, full interactive navigation on web.

---

## 4. System Architecture

### 4.1 Client / server split
Because Gaussian splatting reconstruction is GPU-heavy (see §6), heavy computation lives server-side.

- **Mobile (iOS):** capture, optional lightweight preprocessing (frame selection / feature extraction), upload, result display.
- **Web:** interactive 3D visualization, scene navigation, prompt input, viewing multiple configurations.
- **Server (cloud):** the full C++ engine — reconstruction, segmentation, mesh extraction, property inference, physics, LLM calls, and result APIs.

### 4.2 Engine philosophy
A **custom, lightweight C++ engine, purpose-built for this pipeline** — deliberately *not* Unity or Unreal. Rationale: full control, freedom to tweak/extend internals, no licensing or black-box constraints, and it's a tool built *for* the project rather than the project itself.

Design requirements (explicit): **loosely coupled, independently testable, easily maintainable, replaceable, and extensible.** We own the composition/orchestration architecture; each stage is a module wrapping a best-in-class open-source library. Modules don't know about each other — they communicate through the engine via well-defined, serializable data contracts (point clouds, Gaussians, meshes, simulation states). This makes each stage a clean plug-point (e.g. swapping the mesh extractor).

### 4.3 Modules, contracts, and library choices

| Module | Responsibility | Input → Output | Library |
|---|---|---|---|
| VideoInputModule | Decode video, extract/select frames, feature prep | video file → frames (+ features) | OpenCV |
| GaussianSplattingModule | Reconstruct 3D Gaussians from multi-view frames | frames → 3D Gaussians | original `gaussian-splatting` (CUDA/C++); nerfstudio as alt |
| SegmentationModule | Group Gaussians into objects | Gaussians → labeled object clusters | PCL + custom connectivity-graph logic |
| MeshExtractionModule | Solid geometry per object | object cluster → triangle mesh | CGAL or Open3D (marching cubes) |
| PhysicsModule | Simulate meshes with material properties | meshes + properties → sim state | Bullet (Rapier as alt, needs FFI) |
| RenderingModule | Visualize Gaussians/meshes & configurations | scene → rendered views | OpenGL 4.5+ (Vulkan as alt) |
| LLMModule | Property inference + prompt→rearrangement intent | image/prompt → properties/plan | OpenAI API via libcurl + nlohmann/json |
| (shared) Math | Linear algebra & graphics transforms | — | Eigen (heavy math) + GLM (graphics) |

---

## 5. Technology Stack (consolidated)

- **Server engine:** C++, modular/plugin-style architecture.
- **Reconstruction:** CUDA-based Gaussian splatting.
- **Core libs:** OpenCV, PCL, CGAL/Open3D, Bullet, OpenGL, Eigen, GLM, libcurl, nlohmann/json, OpenAI API.
- **Mobile:** native Swift (iOS), AVFoundation for capture.
- **Web:** Three.js + WebGL (chosen for maturity, existing GS renderer support, mobile-friendliness, built-in interactivity); Babylon.js considered as alternative.
- **Cloud:** GPU backend + API layer + video upload/download pipeline. Provider **[OPEN]**.

---

## 6. Compute & Deployment

- **Bottleneck:** Gaussian splatting reconstruction. Needs a CUDA GPU; ~4–8 GB VRAM minimum, 16 GB+ ideal; roughly 10–30 min per scene depending on video length/quality. Not feasible on-device.
- **Decision:** **cloud backend** for the heavy lifting. Accepted as a required component.
- **Model:** hybrid — client does capture and optional lightweight preprocessing (frame selection, feature extraction); server does reconstruction and all downstream stages.
- **Implied infrastructure:** GPU server(s), an API layer between clients and server, and a video upload/result-download pipeline.

---

## 7. End-to-End Data Flow

1. iOS app captures walkthrough video (+ optional on-device preprocessing).
2. Upload to server.
3. Server pipeline: frames → Gaussians → object clusters → meshes → material properties → physics-enabled digital twin.
4. User prompt → LLM intent → candidate layouts → physics validation → scoring/ranking.
5. Serialize scene + ranked configurations; stream back.
6. Mobile shows previews; web renders the scene interactively (Three.js) for navigation and comparison.

Serialization format between server and Three.js is **[OPEN]** (JSON vs. binary; how Gaussians vs. meshes are delivered to the web renderer).

---

## 8. Competitive Landscape

**Warehouse / industrial layout:** AutoStore Grid Designer, AnyLogic, Slot3D, Fraunhofer WarehouseDesigner (optimization via simulation, but on hand-built CAD/grid models); Matterport (captures 3D spatial data, weak on optimization).

**Home / interior:** Planner 5D, DecorAI, DeHome.ai, HOMEE AI (AI furniture placement via design heuristics — traffic flow, proportion, focal points — good for visualization, no physics); academic work like UCLA's *Make it Home* (optimization-based but old, not commercialized).

**The gap / our positioning:** No one combines **(1)** automatic photorealistic reconstruction from real photos (Gaussian splatting), **(2)** genuine physics-aware simulation (collision/stability/flow, not just design rules), and **(3)** task-driven optimization, in one **end-to-end** system. The edge is the real2sim + physics pipeline, not the optimization algorithm alone. Realistic read: this enters a real market (layout optimization is large) but approaches it differently from incumbents.

---

## 9. Build Plan

### 9.1 Starting point — server C++ engine first
Rationale: it's the core everything depends on; enables the fastest feedback loop (test modules independently, headless/CLI); de-risks the hardest unknowns (GS integration, physics, LLM-guided rearrangement) before any client work. Trade-off accepted: working headless (CLI + file I/O) before there are pretty renders.

### 9.2 First module(s) to build
**VideoInputModule + GaussianSplattingModule** together — the data entry point. Milestone: feed a test video, get reconstructed 3D Gaussians out. Everything downstream is meaningless until this works.

### 9.3 Indicative sequence (post-reconstruction)
Reconstruction → Segmentation → Mesh extraction → Physics properties (LLM) → Physics sim → Rearrangement/optimization → Rendering → then bolt on iOS and web clients as networking/UI glue.

Concrete calendar timeline is **[OPEN]** — deliberately not fixed yet.

---

## 10. Risks & Open Questions

### 10.1 Technical
- **Gaussian splatting failure modes:** reflective surfaces, thin objects, low light can break reconstruction. Need graceful degradation / re-capture prompts / fallback capture path — **[OPEN]**.
- **Property inference is a placeholder:** LLM material guesses are unreliable at scale; plan migration to learned/vision-based predictors or user input.
- **Non-convex mesh extraction:** ray-casting baseline is insufficient; voxel + marching cubes is the default, with research methods (SuGaR/MILo/TSDF) as future swap-ins.
- **Compute cost / latency:** per-scene GPU time and cloud cost shape unit economics and UX.

### 10.2 Product / GTM
- **Real competition is inertia and free tools** (Pinterest, ChatGPT), not enterprise incumbents. The result must be clearly, visibly better to justify onboarding.
- **Retail partnerships are hard early;** start with individual users or small retailers, build credibility before approaching large catalogs.
- **Perfectionism / "engine-from-scratch" trap** (a known personal pattern): the deliberate choice to build the full pipeline is sound *as an engineering project*, but velocity to a testable end-to-end result must be protected. Own the composition; lean on existing libraries for the components.
- **Go-to-market focus:** pick one vertical (home first), go deep, get 5–10 real users, iterate on their feedback rather than building for everyone.

### 10.3 Open decisions to revisit
Cloud provider · server↔web serialization format · optimization strategy (heuristics → RL/CSP) · GS implementation variant · concrete timeline · monetization and catalog integration.

---

## 11. Guiding Principles

- Own the **orchestration**; compose best-in-class open source for the **components**.
- Keep modules **loosely coupled and independently testable** so any stage can be swapped.
- Protect **velocity to a working end-to-end result**, even while building the full pipeline properly.
- Go **deep on one vertical** before generalizing.
- Treat physics fidelity and property inference as **improvable placeholders**, not solved problems.

---

## 12. Immediate Next Steps

1. Stand up the C++ engine skeleton with the module boundaries and data contracts from §4.3.
2. Implement **VideoInputModule** (OpenCV): video → selected frames (+ features).
3. Integrate **GaussianSplattingModule**: frames → 3D Gaussians; validate on a test capture.
4. Define the serializable data structures passed between modules (Gaussians, clusters, meshes, sim state).
5. Only then move downstream (segmentation → mesh → properties → physics → rearrangement) and, later, the iOS/web clients.
