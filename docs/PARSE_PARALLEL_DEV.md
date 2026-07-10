# Project PARSE — Multi-Agent Development Setup

*How to run several Claude Code instances in parallel on this project without collisions. This is the operating manual for parallel work; the architecture lives in `docs/AGENT_BUILD_GUIDE.md`.*

*(PARSE = Physics-Aware Reconfiguration of Scanned Environments — rename freely.)*

---

## 1. The model: one monorepo, many worktrees

**Do NOT split into multiple repos to get parallelism.** Parallelism comes from **git worktrees**, which Claude Code supports natively. One repo, one shared `.git`, many isolated working directories — each Claude session on its own branch, unable to touch another session's files.

Why monorepo over polyrepo here:
- Parallel agents only work when they share **contracts**. One repo = one source of truth for interfaces; polyrepo = cross-repo version bumps and synchronized PRs every time a contract changes.
- Claude Code supports per-area context via nested `CLAUDE.md`, so a monorepo still gives each agent a scoped view.
- Worktrees already provide the file isolation that separate repos would.

**Split a component into its own repo later** only when it has (a) an independent release cadence, (b) a stable published interface, and (c) different CI/permissions. Likely future candidates: `clients/ios` (App Store lifecycle) and possibly `recon` if it becomes an independently deployed service. Not now.

---

## 2. Bootstrap

```bash
mkdir project-parse && cd project-parse
git init

# scaffold (mirrors AGENT_BUILD_GUIDE §3, plus coordination surfaces)
mkdir -p contracts engine recon gateway clients/ios clients/web docs .claude
touch contracts/.gitkeep

# coordination + config files (contents in §4–§6)
touch CLAUDE.md AGENTS.md TASKS.md .gitignore .worktreeinclude
cp <the three planning docs> docs/

git add -A && git commit -m "PARSE: scaffold + coordination surfaces"
```

`.gitignore` must include:
```
.claude/worktrees/
.claude/settings.local.json
build/
.env
.env.local
```

`.worktreeinclude` (copies gitignored secrets into every new worktree so agents can run; uses .gitignore syntax, only copies files that are gitignored):
```
.env
.env.local
```

---

## 3. How to run agents in parallel

**Manual (you drive each one):** open a terminal per task, each in its own worktree.
```bash
claude --worktree segmentation     # agent A → branch worktree-segmentation
claude --worktree mesh             # agent B
claude --worktree recon-service    # agent C
```
Or use the desktop app, which creates a worktree per tab automatically and shows each tab's branch/path.

**Orchestrated (one lead session spawns workers):** define code-writing subagents with worktree isolation in `AGENTS.md` (§6) and tell the lead to "use worktrees for your agents." Each subagent gets a temporary worktree, auto-removed if it finishes with no changes.

Cleanup: clean worktrees are swept automatically; for ones with uncommitted work, `git worktree remove [--force] <path>`. List them with `git worktree list`.

**Concurrency ceiling:** 4–8 worktrees/dev before *review* becomes the bottleneck. Solo, keep it to ~3 implementation agents at once.

---

## 4. Coordination surfaces (isolation is not coordination)

Worktrees stop file collisions. They do **not** make agents agree on architecture. These four surfaces do:

1. **`contracts/`** — the single source of truth: the C++ data types & `IModule` interface (AGENT_BUILD_GUIDE §5–§6), plus the JSON/OpenAPI schemas for `recon` and `gateway` boundaries. **Change protocol:** contract edits happen in a dedicated `contracts` worktree, are reviewed, and are **merged before** any feature agent builds against them. No feature agent edits `contracts/` unless that IS its assigned task.

2. **`CLAUDE.md` (root + nested)** — project rules and the ownership map (§5). Nested `engine/CLAUDE.md`, `recon/CLAUDE.md`, `clients/web/CLAUDE.md` give each agent scoped context.

3. **`TASKS.md`** — the board: each active task's owner, the directory it owns, its done-condition, its test command, and the global **merge order**. Keep it current; it's how you see who's doing what across worktrees.

4. **CI (per-directory)** — each module has its own test target so any agent's branch is independently green before merge (AGENT_BUILD_GUIDE §11). Merge in dependency order.

---

## 5. Ownership map (non-overlapping lanes)

Each concurrent agent owns exactly one lane and touches nothing else. Derived from the module boundaries in AGENT_BUILD_GUIDE §6.

| Lane / branch | Owns (dir) | Depends on (must be merged first) |
|---|---|---|
| `contracts` | `contracts/`, `engine/include/engine/types`, `engine/include/engine/module` | — (merges first, always) |
| `ingest` | `engine/src/modules/ingest` | contracts |
| `segmentation` | `engine/src/modules/segmentation` | contracts, ingest |
| `mesh` | `engine/src/modules/mesh` | contracts, ingest |
| `physics` | `engine/src/modules/physics` | contracts, mesh |
| `render` | `engine/src/modules/render` | contracts |
| `rearrange` | `engine/src/modules/rearrange` | contracts, physics |
| `orchestrator` | `engine/src/pipeline` | all engine modules |
| `recon` | `recon/` | contracts (artifact schema only) |
| `web` | `clients/web/` | contracts (result schema only) |
| `ios` | `clients/ios/` | contracts (result schema only) |

**Hard rules for every agent:**
- Edit only your lane's directory.
- Never edit `contracts/`, lockfiles, root `CMakeLists.txt`/config, or another lane's files unless that is your explicit task.
- Commit to your worktree branch; open one thin PR per lane.
- State your done-condition and test command up front; don't report done until the test passes.

---

## 6. Config files

**`AGENTS.md`** — reusable worktree-isolated subagents for the orchestrated pattern:
```markdown
# agents

## module-builder
description: Implements one engine module in its assigned lane. Writes code + unit tests, commits to its worktree branch.
tools: read, write, bash, edit, glob, grep
isolation: worktree
model: claude-sonnet-4-6
prompt: >
  You implement exactly one module in the directory assigned by the orchestrator.
  Use only the types and interfaces in contracts/. Do not edit contracts/, lockfiles,
  root config, or any other lane. Run the module's test target before reporting done.
  Report: changed files, test result, unresolved risks.

## test-writer
description: Writes golden-file and unit tests for a specified module. Does not modify src.
tools: read, write, bash, glob, grep
isolation: worktree
model: claude-sonnet-4-6

## reviewer
description: Reviews a branch diff for contract compliance and correctness. Read-only.
tools: read, glob, grep, bash
model: claude-sonnet-4-6
prompt: >
  Review only the changed files. Verify they touch only their assigned lane and use
  contracts/ types unchanged. Flag any edit to shared files. Do not modify anything.
```

**`.claude/`** is checked in (settings, hooks, subagent defs, project memory). Worktrees of this repo share project-level memory; each worktree's conversation/plan is its own. `.claude/settings.local.json` stays gitignored.

**MCP caution:** if you later wire a stateful MCP server (a DB, a file index), run **one instance per worktree** scoped to that worktree's path — otherwise state bleeds between agents, which is the branch-collision problem one layer up. Stateless (pure-function) MCP tools are fine to share.

---

## 7. Daily loop

1. Pick a task from `TASKS.md` whose dependencies are already merged.
2. `claude --worktree <lane>` (or a desktop tab).
3. Agent works only in its lane, against `contracts/`, commits to its branch, runs its test target.
4. Open a thin PR for that lane; reviewer subagent (or you) checks contract compliance.
5. Merge in the dependency order from §5.
6. Remove the worktree.

**Contract changes are special:** they pause parallel work. Do them first in the `contracts` worktree, merge, then let feature agents rebase and continue.

---

## 8. Quick reference

- Start isolated session: `claude --worktree <name>` (`-w` short form)
- List / remove: `git worktree list` · `git worktree remove [--force] <path>`
- Branch a worktree from a PR: `claude --worktree <name>` with the PR number/URL
- Subagent isolation: `isolation: worktree` in `AGENTS.md`
- Parallel options, by need: **worktrees** (file isolation) · **subagents** (delegated context) · **agent teams** (shared task list + messaging) · **/batch** (repo-wide mechanical edits)
