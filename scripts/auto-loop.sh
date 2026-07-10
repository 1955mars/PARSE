#!/usr/bin/env bash
# PARSE hands-free development loop.
#
# Each iteration:
#   1. Refresh main, read TASKS.md fresh, pick the first unchecked task `[ ]`
#      whose predecessors are merged (file order == dependency/merge order).
#   2. Skip human/GPU tasks (e.g. M0-0) — idle & re-poll until a human clears them.
#   3. Create a worktree + branch, invoke `claude` headless to implement the task
#      in its lane (implement + commit only; the loop owns push/PR).
#   4. Build + test (engine-core). Open a PR (draft if red) titled with the task.
#   5. Poll every $POLL_SECONDS until the PR is merged or closed.
#   6. On merge: remove the worktree, delete the branch, pull main, loop.
#
# The loop NEVER pushes to main directly — all changes land via PR review.
#
# Controls:
#   scripts/.auto-loop.stop   touch to request a graceful stop after the current step
#   scripts/auto-loop.log     full log
#   DRY_RUN=1                 select + print only; no worktree, no claude, no PR
#   MAX_ITERS=N               stop after N task iterations (0 = unlimited)
set -uo pipefail

# ---- config (env-overridable) ----------------------------------------------
REPO="${REPO:-/Users/mansoor/Sim2Reals/PARSE}"
MAIN="${MAIN:-main}"
POLL_SECONDS="${POLL_SECONDS:-120}"
WT_ROOT="${WT_ROOT:-$REPO/.claude/worktrees}"
LOG="${LOG:-$REPO/scripts/auto-loop.log}"
STOP_FILE="${STOP_FILE:-$REPO/scripts/.auto-loop.stop}"
LOCK_FILE="${LOCK_FILE:-$REPO/scripts/.auto-loop.lock}"
export VCPKG_ROOT="${VCPKG_ROOT:-$HOME/.cache/vcpkg}"
CLAUDE_FLAGS="${CLAUDE_FLAGS:---dangerously-skip-permissions}"
CLAUDE_TIMEOUT="${CLAUDE_TIMEOUT:-3600}"   # seconds per task implementation
MAX_ITERS="${MAX_ITERS:-0}"
DRY_RUN="${DRY_RUN:-0}"

# timeout binary (macOS ships gtimeout via coreutils, if at all)
TIMEOUT_CMD=""
if command -v timeout >/dev/null 2>&1;  then TIMEOUT_CMD="timeout";  fi
if [ -z "$TIMEOUT_CMD" ] && command -v gtimeout >/dev/null 2>&1; then TIMEOUT_CMD="gtimeout"; fi

log() { printf '%s %s\n' "$(date '+%Y-%m-%d %H:%M:%S')" "$*" | tee -a "$LOG"; }

cleanup_lock() { rm -f "$LOCK_FILE"; }

# ---- single-instance lock ---------------------------------------------------
if [ -f "$LOCK_FILE" ] && kill -0 "$(cat "$LOCK_FILE" 2>/dev/null)" 2>/dev/null; then
  echo "auto-loop already running (PID $(cat "$LOCK_FILE")). Exiting." >&2
  exit 1
fi
mkdir -p "$(dirname "$LOG")" "$WT_ROOT"
echo $$ > "$LOCK_FILE"
trap cleanup_lock EXIT

# ---- helpers ----------------------------------------------------------------

# Print "ID|LANE|HUMAN" for the first unchecked task, or "NONE||0".
select_task() {
  local f="$REPO/TASKS.md" ln text block id lane human
  ln="$(grep -nE '^- \[ \] ' "$f" | head -1 | cut -d: -f1)"
  if [ -z "$ln" ]; then echo "NONE||0"; return; fi
  # capture the task block: its line + indented continuation lines
  block="$(awk -v s="$ln" 'NR>=s { if (NR>s && ($0 ~ /^- \[/ || $0 ~ /^#/)) exit; print }' "$f")"
  # first bold span after the checkbox is the task id (lines may contain later **[SPIKE-n]** spans)
  id="$(printf '%s' "$block" | head -1 | sed -E 's/^- \[[ x~]\][[:space:]]*\*\*([^*]+)\*\*.*/\1/')"
  lane="$(printf '%s' "$block" | grep -oE '\*Lane:\*[[:space:]]*[A-Za-z0-9_/-]+' | head -1 | sed -E 's/.*\*[[:space:]]*//')"
  lane="${lane%.}"
  if printf '%s' "$block" | grep -qi 'human'; then human=1; else human=0; fi
  echo "${id}|${lane}|${human}"
}

branch_name() {  # $1=id $2=lane -> lowercase, git-branch-safe
  local id="$1" lane="$2" b
  b="$(printf '%s-%s' "$id" "$lane" | tr '[:upper:]' '[:lower:]' \
        | tr -c 'a-z0-9-' '-' | tr -s '-')"
  b="${b#-}"; echo "${b%-}"
}

claude_prompt() {  # $1=id $2=lane
  cat <<EOF
You are an autonomous PARSE build agent. Implement EXACTLY ONE task and stop.

Task: $1   Lane: $2

Read CLAUDE.md, docs/AGENT_BUILD_GUIDE.md (§5–§7), and TASKS.md first, then implement
task $1 following the lane rules:
- Own ONLY your lane directory (engine/src/modules/$2 or the dir named by the task) and
  its matching header under engine/include/engine/modules/$2 and tests under engine/tests.
- Do NOT edit contracts (engine/include/engine/types|module), other lanes, lockfiles, or
  root config unless the task explicitly IS that.
- Exchange only the shared §5 types. Return Result<T>; never throw across module boundaries.
- Seed any randomness (determinism for golden tests). SI units.
- If the task depends on an unresolved [SPIKE], resolve the spike first.
- Build + test green: cmake --preset engine-core && cmake --build --preset engine-core && ctest --preset engine-core
  (VCPKG_ROOT is set in the environment.)

When done: commit your work to the CURRENT branch with a clear message ending in the
Co-Authored-By trailer. Do NOT push, do NOT open a PR, do NOT touch $MAIN.

If you CANNOT complete it (missing dependency, missing data fixture like data/sample/scene.ply,
unresolved external blocker), do NOT commit code — instead write a file BLOCKED.md at the repo
root explaining precisely what is missing, and stop.
EOF
}

# Build + test the worktree. Echoes "PASS" or "FAIL".
build_and_test() {  # $1=worktree path
  local wt="$1"
  ( cd "$wt" \
      && cmake --preset engine-core \
      && cmake --build --preset engine-core \
      && ctest --preset engine-core ) >>"$LOG" 2>&1 && echo PASS || echo FAIL
}

# Poll until the PR for $1 (branch) is merged/closed. Echo MERGED / CLOSED.
poll_pr() {  # $1=branch
  local br="$1" state
  while true; do
    [ -f "$STOP_FILE" ] && { echo STOP; return; }
    state="$(cd "$REPO" && gh pr view "$br" --json state --jq .state 2>/dev/null)"
    case "$state" in
      MERGED) echo MERGED; return ;;
      CLOSED) echo CLOSED; return ;;
    esac
    log "  … PR[$br] state=${state:-unknown}; sleeping ${POLL_SECONDS}s"
    sleep "$POLL_SECONDS"
  done
}

run_iteration() {
  ( cd "$REPO" && git fetch origin --quiet && git checkout "$MAIN" --quiet && git pull --quiet origin "$MAIN" )

  local sel id lane human br wt prompt result state pr_flag
  sel="$(select_task)"
  IFS='|' read -r id lane human <<<"$sel"

  if [ "$id" = "NONE" ]; then
    log "No unchecked tasks in TASKS.md — nothing to do. Idling ${POLL_SECONDS}s."
    sleep "$POLL_SECONDS"; return 0
  fi
  if [ "$human" = "1" ]; then
    log "Next task $id is a human/GPU task — the loop can't do it. Idling ${POLL_SECONDS}s (edit TASKS.md to unblock)."
    sleep "$POLL_SECONDS"; return 0
  fi

  br="$(branch_name "$id" "$lane")"
  wt="$WT_ROOT/$br"
  log "Selected task $id (lane=$lane) -> branch $br"

  if [ "$DRY_RUN" = "1" ]; then
    log "[DRY_RUN] would: worktree add $wt off origin/$MAIN, run claude, build/test, open PR."
    return 0
  fi

  # fresh worktree off the latest main
  git -C "$REPO" worktree remove --force "$wt" 2>/dev/null
  git -C "$REPO" branch -D "$br" 2>/dev/null
  if ! git -C "$REPO" worktree add -b "$br" "$wt" "origin/$MAIN" >>"$LOG" 2>&1; then
    log "  ! failed to create worktree for $br; idling."; sleep "$POLL_SECONDS"; return 0
  fi

  # implement via headless claude
  prompt="$(claude_prompt "$id" "$lane")"
  log "  running claude to implement $id (timeout ${CLAUDE_TIMEOUT}s)…"
  if [ -n "$TIMEOUT_CMD" ]; then
    ( cd "$wt" && $TIMEOUT_CMD "$CLAUDE_TIMEOUT" claude -p "$prompt" $CLAUDE_FLAGS ) >>"$LOG" 2>&1
  else
    ( cd "$wt" && claude -p "$prompt" $CLAUDE_FLAGS ) >>"$LOG" 2>&1
  fi

  # blocked?
  if [ -f "$wt/BLOCKED.md" ]; then
    log "  task $id reported BLOCKED:"; sed 's/^/    /' "$wt/BLOCKED.md" | tee -a "$LOG"
    git -C "$REPO" worktree remove --force "$wt"; git -C "$REPO" branch -D "$br" 2>/dev/null
    log "  idling ${POLL_SECONDS}s (fix TASKS.md / add the missing dependency to unblock)."
    sleep "$POLL_SECONDS"; return 0
  fi
  # any new commit?
  if [ -z "$(git -C "$wt" log "origin/$MAIN..HEAD" --oneline 2>/dev/null)" ]; then
    log "  claude produced no commit for $id and no BLOCKED.md — treating as failed; idling."
    git -C "$REPO" worktree remove --force "$wt"; git -C "$REPO" branch -D "$br" 2>/dev/null
    sleep "$POLL_SECONDS"; return 0
  fi

  # build + test gate
  result="$(build_and_test "$wt")"
  log "  build+test: $result"
  pr_flag=""
  [ "$result" = "FAIL" ] && pr_flag="--draft"

  # push branch + open PR (never main)
  git -C "$wt" push -u origin "$br" >>"$LOG" 2>&1
  ( cd "$wt" && gh pr create --base "$MAIN" --head "$br" $pr_flag \
      --title "$id: $lane" \
      --body "Autonomous implementation of **$id** (lane: $lane).

Local build+test (engine-core): **$result**${pr_flag:+ — opened as draft because tests are red}.

Generated by scripts/auto-loop.sh. Review and merge in chat; CI will re-verify.

🤖 Generated with [Claude Code](https://claude.com/claude-code)" ) >>"$LOG" 2>&1
  log "  PR opened for $br (build+test=$result)."

  # wait for review/merge
  state="$(poll_pr "$br")"
  log "  PR[$br] -> $state"
  if [ "$state" = "MERGED" ]; then
    git -C "$REPO" worktree remove --force "$wt"
    git -C "$REPO" branch -D "$br" 2>/dev/null
    git -C "$REPO" push origin --delete "$br" 2>/dev/null
    ( cd "$REPO" && git checkout "$MAIN" --quiet && git pull --quiet origin "$MAIN" )
    log "  merged & cleaned up $br."
  elif [ "$state" = "STOP" ]; then
    log "  stop requested while polling $br; leaving worktree/PR in place."
    return 1
  else
    log "  PR[$br] closed unmerged; removing worktree (branch kept on remote for inspection)."
    git -C "$REPO" worktree remove --force "$wt"; git -C "$REPO" branch -D "$br" 2>/dev/null
  fi
  return 0
}

# ---- main loop --------------------------------------------------------------
log "=== auto-loop started (PID $$, poll=${POLL_SECONDS}s, dry_run=$DRY_RUN, max_iters=$MAX_ITERS) ==="
iter=0
while true; do
  if [ -f "$STOP_FILE" ]; then log "stop file present — exiting."; rm -f "$STOP_FILE"; break; fi
  run_iteration || { [ -f "$STOP_FILE" ] && { rm -f "$STOP_FILE"; break; }; }
  iter=$((iter+1))
  if [ "$MAX_ITERS" -gt 0 ] && [ "$iter" -ge "$MAX_ITERS" ]; then
    log "reached MAX_ITERS=$MAX_ITERS — exiting."; break
  fi
done
log "=== auto-loop stopped ==="
