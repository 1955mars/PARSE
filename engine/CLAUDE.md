# engine/ — C++ engine (scoped context)

Consumes reconstruction artifacts (`scene.ply` + `cameras.json`) and owns everything
downstream. Builds WITHOUT CUDA under the `engine-core` preset.

- **Shared contracts (do not edit unless you are the `contracts` lane):**
  `include/engine/types/*` and `include/engine/module/*`.
- **Your lane = one dir under `src/modules/` (or `src/pipeline/`).** Implement the matching
  header in `include/engine/modules/<lane>/`. Return `Result<T>`; never throw across boundaries.
- **Build/test:** `cmake --preset engine-core && cmake --build --preset engine-core && ctest --preset engine-core`.
- **Determinism:** seed any randomness so golden tests are stable.
- Module contracts + acceptance criteria: `../docs/AGENT_BUILD_GUIDE.md` §5–§7.
