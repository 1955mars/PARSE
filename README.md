# PARSE — Physics-Aware Reconfiguration of Scanned Environments

Real2sim system: a phone video of a space becomes a physics-enabled 3D digital twin,
then gets rearranged into physically-valid, optimized configurations.

**New here? Open Claude Code in this folder and say "start".** It will read the docs,
confirm the Milestone 0 plan, and begin. Humans: read `CLAUDE.md`, then `docs/`.

Monorepo. Parallel work uses git worktrees (`claude --worktree <lane>`), not multiple repos.
See `docs/PARSE_PARALLEL_DEV.md`.

## Building the engine (`engine-core` profile)

The `engine-core` profile builds the C++ engine **without CUDA** so it stays laptop-testable.
C++ dependencies come from the vcpkg manifest (`third_party/vcpkg.json`).

**Prerequisites:** CMake ≥ 3.24, Ninja, `pkg-config`, and [vcpkg](https://github.com/microsoft/vcpkg)
with `VCPKG_ROOT` exported (the preset reads the toolchain from there).

```bash
export VCPKG_ROOT=/path/to/vcpkg          # once bootstrapped via ./bootstrap-vcpkg.sh
cmake --preset engine-core                # first configure builds the vcpkg deps
cmake --build --preset engine-core
ctest --preset engine-core                # "green" = all three succeed
```

CI runs the same three commands on Linux + macOS (`.github/workflows/engine-core.yml`).
