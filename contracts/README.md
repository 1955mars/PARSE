# contracts/ — the single source of truth for interfaces

- **C++ engine interfaces** live in `../engine/include/engine/{types,module}` (headers are the contract).
- **Cross-language / cross-service schemas** live here in `schemas/`:
  - `scene_artifact.schema.json` — what `recon` (Python) hands the engine.
  - `result.schema.json` — what the gateway returns to iOS/web clients.

**Change protocol:** edits happen in the `contracts` worktree, are reviewed, and MERGE FIRST,
before any dependent lane builds against them. No feature lane edits these unless that IS its task.
