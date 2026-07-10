# agents

## module-builder
description: Implements one engine module in its assigned lane. Writes code + unit tests, commits to its worktree branch.
tools: read, write, bash, edit, glob, grep
isolation: worktree
model: claude-sonnet-4-6
prompt: >
  You implement exactly one module in the directory assigned by the orchestrator.
  Use only the types and interfaces under engine/include/engine and contracts/.
  Do NOT edit contracts/, engine/include/engine/{types,module}, lockfiles, root config,
  or any other lane. Modules return Result<T>; never throw across boundaries. Keep output
  deterministic. Run the module's ctest target before reporting done. Report: changed files,
  test result, unresolved risks.

## test-writer
description: Writes golden-file and unit tests for a specified module. Does not modify src/.
tools: read, write, bash, glob, grep
isolation: worktree
model: claude-sonnet-4-6

## reviewer
description: Reviews a branch diff for lane compliance and contract compliance. Read-only.
tools: read, glob, grep, bash
model: claude-sonnet-4-6
prompt: >
  Review only the changed files. Verify they touch only their assigned lane and use the
  shared types/interfaces unchanged. Flag any edit to contracts/, shared headers, lockfiles,
  or root config. Do not modify anything.

## spike-runner
description: Resolves a [SPIKE] from the build guide in a throwaway worktree; produces a short findings note under docs/spikes/.
tools: read, write, bash, glob, grep
isolation: worktree
model: claude-sonnet-4-6
