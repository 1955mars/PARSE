#!/usr/bin/env bash
# PARSE hands-free development loop.
#
# Each iteration:
#   1. Refresh main, read TASKS.md fresh, pick the first unchecked task `[ ]`
#      whose predecessors are merged (file order == dependency/merge order).
#   2. Skip human/GPU tasks (e.g. M0-0) — idle & re-poll until a human clears them.
#   3. Create a worktree + branch, invoke `claude` headless to implement the task
#      in its lane (implement + commit only; the loop owns push/PR).
#   4. If claude hits a DECISION POINT / blocker it writes BLOCKER.md; the loop opens
#      (or reuses) a `BLOCKER: <task> — <need>` GitHub issue, prints the link, and polls
#      the issue for a decision comment. On a decision it resumes claude with it and
#      closes the issue; on timeout it leaves the issue open and idles.
#   5. Build + test (engine-core). Open a PR (draft if red) titled with the task.
#   6. Poll the PR: once it is approved (a formal Approve OR a comment saying approved/lgtm)
#      AND CI is green, the loop merges it itself. Changes-requested holds; closed advances.
#   7. On merge: remove the worktree, delete the branch, pull main, loop.
#
# The loop NEVER pushes to main directly — all changes land via PR review.
#
# Controls:
#   scripts/.auto-loop.stop   touch to request a graceful stop after the current step
#   scripts/auto-loop.log     full log
#   DRY_RUN=1                 select + print only; no worktree, no claude, no PR
#   MAX_ITERS=N               stop after N task iterations (0 = unlimited)
#   DECISION_TIMEOUT=N        seconds to wait for a blocker decision (default 1800 = 30m)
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
DECISION_TIMEOUT="${DECISION_TIMEOUT:-1800}"  # seconds to wait for a blocker decision
MAX_ITERS="${MAX_ITERS:-0}"
DRY_RUN="${DRY_RUN:-0}"
# Hidden marker on every comment the loop posts, so we never mistake our own chatter
# for a human/reviewer decision (the gh account == Mansoor's account, so login can't tell them apart).
LOOP_MARKER="<!-- auto-loop -->"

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
- Keep comments minimal — only where the code is genuinely non-obvious. No narration, no
  restating what the code does, no milestone/section banners. Terse code is preferred.
- If the task depends on an unresolved [SPIKE], resolve the spike first.
- Build + test green: cmake --preset engine-core && cmake --build --preset engine-core && ctest --preset engine-core
  (VCPKG_ROOT is set in the environment.)

When done: check off THIS task's checkbox in TASKS.md (change its \`- [ ]\` to \`- [x]\` for $1) as
part of your commit — the loop advances by TASKS.md, so an unchecked task gets redone. Then commit
your work to the CURRENT branch with a clear message ending in the Co-Authored-By trailer.
Do NOT push, do NOT open a PR, do NOT touch $MAIN.

Also write PR.md at the repo root (do NOT commit it) for the reviewer:
line 1 = a concise, descriptive PR title that conveys the FEATURE (not just "$id: $lane");
then a blank line; then a SHORT body — 2-4 sentences or a few bullets on what changed and how
you tested it. Keep it terse: no "## Milestone"/section banners, no filler, no restating the diff.

If you hit a DECISION POINT you cannot resolve yourself (a genuine choice the team must make,
e.g. "Open3D vs PCL+CGAL"), OR a hard blocker (missing dependency/data fixture like
data/sample/scene.ply), do NOT commit code — instead write BLOCKER.md at the repo root in
EXACTLY this format and stop:

# <one line: the decision needed or what is blocking>

## Problem
<what is blocking, concretely>

## Options
- <option A and its tradeoff>
- <option B and its tradeoff>

## Needed from you
<the specific decision or input required to proceed>
EOF
}

# Prompt to resume a task after the team makes a decision on its blocker.
resume_prompt() {  # $1=id $2=lane $3=decision text
  cat <<EOF
You previously paused task $1 (lane $2) on a blocker recorded in BLOCKER.md.
The team has decided:

    $3

Continue implementing task $1 using this decision, following the same lane rules
(own only your lane dir, shared §5 types, Result<T>, determinism, engine-core builds+tests
green). Delete BLOCKER.md. Commit to the CURRENT branch when done (Co-Authored-By trailer).
Do NOT push, do NOT open a PR, do NOT touch $MAIN.

If the decision tells you to SKIP or abandon this task rather than implement it, write
SKIP.md at the repo root with a one-line reason and stop (do not commit code).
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

# Aggregate CI state for a branch's PR: pass / pending / fail.
ci_state() {  # $1=branch
  local buckets
  buckets="$(cd "$REPO" && gh pr checks "$1" --json bucket --jq '.[].bucket' 2>/dev/null)"
  [ -z "$buckets" ] && { echo pending; return; }           # no checks reported yet
  printf '%s\n' "$buckets" | grep -qE '^(fail|cancel)$' && { echo fail; return; }
  printf '%s\n' "$buckets" | grep -q  '^pending$'        && { echo pending; return; }
  echo pass                                                # only pass/skipping left
}

# Approval signal for a PR: approved / changes / none.
# Approval can arrive three ways, all handled here:
#   1. a formal GitHub "Approve" review (state APPROVED),
#   2. approval text in the latest review BODY — e.g. a "Comment" review saying "approved!",
#   3. approval text in the latest issue comment.
# Negation (changes requested / "don't merge") holds. Loop-posted text ignored via the marker.
approval_signal() {  # $1=branch
  local br="$1" rbody cbody blob review
  local neg='(not approv|do ?n.?t merge|do not merge|reject|request.*change|changes requested)'
  local pos='(^|[^a-z])(approved?|lgtm|ship ?it|merge ?it)([^a-z]|$)'
  rbody="$(cd "$REPO" && gh pr view "$br" --json reviews \
    --jq "[.reviews[]|select(.body|contains(\"$LOOP_MARKER\")|not)]|last|.body // \"\"" 2>/dev/null)"
  cbody="$(cd "$REPO" && gh pr view "$br" --json comments \
    --jq "[.comments[]|select(.body|contains(\"$LOOP_MARKER\")|not)]|last|.body // \"\"" 2>/dev/null)"
  blob="$(printf '%s\n%s' "$rbody" "$cbody" | tr '[:upper:]' '[:lower:]')"
  printf '%s' "$blob" | grep -qE "$neg" && { echo changes; return; }
  printf '%s' "$blob" | grep -qE "$pos" && { echo approved; return; }
  review="$(cd "$REPO" && gh pr view "$br" --json reviews \
    --jq '[.reviews[]|select(.state=="APPROVED" or .state=="CHANGES_REQUESTED")]|last|.state // ""' 2>/dev/null)"
  [ "$review" = "APPROVED" ]          && { echo approved; return; }
  [ "$review" = "CHANGES_REQUESTED" ] && { echo changes;  return; }
  echo none
}

# Wait until the PR is approved (review or comment) + CI green -> merge & echo MERGED.
# Also returns MERGED if it was merged out-of-band, CLOSED if closed, STOP on stop-file.
poll_pr() {  # $1=branch
  local br="$1" state sig ci
  while true; do
    [ -f "$STOP_FILE" ] && { echo STOP; return; }
    state="$(cd "$REPO" && gh pr view "$br" --json state --jq .state 2>/dev/null)"
    case "$state" in
      MERGED) echo MERGED; return ;;
      CLOSED) echo CLOSED; return ;;
    esac
    sig="$(approval_signal "$br")"
    if [ "$sig" = "approved" ]; then
      ci="$(ci_state "$br")"
      if [ "$ci" = "pass" ]; then
        log "  PR[$br] approved + CI green → merging"
        if (cd "$REPO" && gh pr merge "$br" --squash >>"$LOG" 2>&1); then echo MERGED; return; fi
        log "  ! merge failed for $br; will retry"
      else
        log "  PR[$br] approved but CI=$ci; waiting to merge"
      fi
    elif [ "$sig" = "changes" ]; then
      log "  … PR[$br] changes requested; holding (resolve on the PR)"
    else
      log "  … PR[$br] awaiting approval; sleeping ${POLL_SECONDS}s"
    fi
    sleep "$POLL_SECONDS"
  done
}

# Find an existing open BLOCKER issue for the task, else create one from BLOCKER.md.
# Echoes the issue number; prints the issue URL to stdout for visibility.
find_or_create_blocker_issue() {  # $1=task id  $2=path to BLOCKER.md
  local id="$1" bf="$2" title num url body deadline
  title="$(grep -m1 '^# ' "$bf" | sed -E 's/^# +//')"
  [ -z "$title" ] && title="decision needed"
  # reuse an open issue for this task so we don't spawn duplicates each iteration.
  # Filter the live list client-side — gh --search hits GitHub's search index, which
  # lags behind creation and would miss an issue we just opened.
  num="$(cd "$REPO" && gh issue list --state open --json number,title 2>/dev/null \
           | jq -r --arg p "BLOCKER: $id " 'map(select(.title|startswith($p))) | .[0].number // empty')"
  if [ -n "$num" ]; then
    url="$(cd "$REPO" && gh issue view "$num" --json url --jq .url 2>/dev/null)"
    printf '%s\n' "$url"; echo "$num"; return
  fi
  deadline="_Auto-loop is waiting for a decision — polling this issue every $((POLL_SECONDS/60)) min for up to $((DECISION_TIMEOUT/60)) min. Reply with a clear decision (e.g. \`use Open3D\` or \`skip this, move to M0-5\`)._"
  body="$(printf '%s\n\n%s\n\n%s\n%s' "$(cat "$bf")" "$deadline" "🤖 opened by scripts/auto-loop.sh" "$LOOP_MARKER")"
  url="$(cd "$REPO" && gh issue create --title "BLOCKER: $id — $title" --body "$body" 2>/dev/null | tail -1)"
  num="$(printf '%s' "$url" | sed -E 's#.*/issues/([0-9]+).*#\1#')"
  printf '%s\n' "$url"; echo "$num"
}

# Poll an issue for a decision comment (latest comment NOT posted by the loop).
# Echoes the decision text, or empty on timeout/stop.
poll_issue_for_decision() {  # $1=issue number
  local num="$1" waited=0 body
  while [ "$waited" -lt "$DECISION_TIMEOUT" ]; do
    [ -f "$STOP_FILE" ] && { echo ""; return; }
    # newest comment whose body does not carry our marker == a human/reviewer decision
    body="$(cd "$REPO" && gh issue view "$num" --json comments \
              --jq "[.comments[] | select(.body | contains(\"$LOOP_MARKER\") | not)] | last | .body // \"\"" 2>/dev/null)"
    if [ -n "$body" ]; then printf '%s' "$body"; return; fi
    log "    … issue #$num: no decision yet; sleeping ${POLL_SECONDS}s ($((waited/60))/$((DECISION_TIMEOUT/60))m)"
    sleep "$POLL_SECONDS"; waited=$((waited+POLL_SECONDS))
  done
  echo ""   # timed out
}

run_iteration() {
  ( cd "$REPO" && git fetch origin --quiet && git checkout "$MAIN" --quiet && git pull --quiet origin "$MAIN" )

  local sel id lane human br wt prompt result state pr_flag issue_url issue_num decision adopt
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

  # Adopt an already-open PR for this task (e.g. after a restart) instead of redoing it.
  adopt="$(cd "$REPO" && gh pr list --state open --head "$br" --json number --jq '.[0].number // ""' 2>/dev/null)"

  if [ "$DRY_RUN" = "1" ]; then
    log "[DRY_RUN] would: ${adopt:+adopt open PR #$adopt; }worktree $wt, run claude, build/test, open PR."
    return 0
  fi

  if [ -n "$adopt" ]; then
    log "  task $id already has open PR #$adopt ($br) — adopting; skipping re-implementation."
  else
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

  # decision point / blocker? -> raise a GitHub issue, wait for a decision, resume.
  if [ -f "$wt/BLOCKER.md" ]; then
    log "  task $id hit a blocker/decision point:"; sed 's/^/    /' "$wt/BLOCKER.md" | tee -a "$LOG"
    { read -r issue_url; read -r issue_num; } < <(find_or_create_blocker_issue "$id" "$wt/BLOCKER.md")
    log "  BLOCKER issue #$issue_num: $issue_url"
    echo "BLOCKER[$id] needs a decision: $issue_url"   # stdout so Mansoor sees it
    decision="$(poll_issue_for_decision "$issue_num")"
    if [ -z "$decision" ]; then
      [ -f "$STOP_FILE" ] && { log "  stop requested while awaiting decision on #$issue_num."; return 1; }
      ( cd "$REPO" && gh issue comment "$issue_num" --body "No decision within $((DECISION_TIMEOUT/60))m; auto-loop will keep polling this issue on later iterations.
$LOOP_MARKER" >/dev/null 2>&1 )
      log "  no decision on #$issue_num within deadline; leaving issue open, idling."
      git -C "$REPO" worktree remove --force "$wt"; git -C "$REPO" branch -D "$br" 2>/dev/null
      sleep "$POLL_SECONDS"; return 0
    fi
    log "  decision on #$issue_num: $decision"
    prompt="$(resume_prompt "$id" "$lane" "$decision")"
    if [ -n "$TIMEOUT_CMD" ]; then
      ( cd "$wt" && $TIMEOUT_CMD "$CLAUDE_TIMEOUT" claude -p "$prompt" $CLAUDE_FLAGS ) >>"$LOG" 2>&1
    else
      ( cd "$wt" && claude -p "$prompt" $CLAUDE_FLAGS ) >>"$LOG" 2>&1
    fi
    if [ -f "$wt/SKIP.md" ]; then
      log "  task $id skipped per decision:"; sed 's/^/    /' "$wt/SKIP.md" | tee -a "$LOG"
      ( cd "$REPO" && gh issue close "$issue_num" --comment "Resolved: skipped per decision — please update TASKS.md accordingly.
$LOOP_MARKER" >/dev/null 2>&1 )
      git -C "$REPO" worktree remove --force "$wt"; git -C "$REPO" branch -D "$br" 2>/dev/null
      sleep "$POLL_SECONDS"; return 0
    fi
    if [ -z "$(git -C "$wt" log "origin/$MAIN..HEAD" --oneline 2>/dev/null)" ]; then
      ( cd "$REPO" && gh issue comment "$issue_num" --body "Decision received but task still isn't complete; auto-loop will retry.
$LOOP_MARKER" >/dev/null 2>&1 )
      log "  decision applied but no commit yet for $id; leaving issue open, idling."
      git -C "$REPO" worktree remove --force "$wt"; git -C "$REPO" branch -D "$br" 2>/dev/null
      sleep "$POLL_SECONDS"; return 0
    fi
    ( cd "$REPO" && gh issue close "$issue_num" --comment "Resolved: decision applied, implementation committed; PR incoming.
$LOOP_MARKER" >/dev/null 2>&1 )
    log "  decision applied, closed #$issue_num; proceeding to build/test/PR."
  fi
  # any new commit? (normal path, or a blocker that resumed into a commit)
  if [ -z "$(git -C "$wt" log "origin/$MAIN..HEAD" --oneline 2>/dev/null)" ]; then
    log "  claude produced no commit for $id and no BLOCKER.md — treating as failed; idling."
    git -C "$REPO" worktree remove --force "$wt"; git -C "$REPO" branch -D "$br" 2>/dev/null
    sleep "$POLL_SECONDS"; return 0
  fi

  # build + test gate
  result="$(build_and_test "$wt")"
  log "  build+test: $result"
  pr_flag=""
  [ "$result" = "FAIL" ] && pr_flag="--draft"

  # push branch + open PR (never main); prefer the agent-authored PR.md (title + template)
  git -C "$wt" push -u origin "$br" >>"$LOG" 2>&1
  local pr_title pr_body ci_note
  ci_note="Local build+test (engine-core): **$result**${pr_flag:+ — opened as draft because tests are red}."
  if [ -s "$wt/PR.md" ]; then
    pr_title="$(head -1 "$wt/PR.md" | sed -E 's/^#+ *//')"
    pr_body="$(tail -n +2 "$wt/PR.md")"
  else
    pr_title="$id · $lane"
    pr_body="Autonomous implementation of **$id** (lane: $lane)."
  fi
  ( cd "$wt" && gh pr create --base "$MAIN" --head "$br" $pr_flag \
      --title "$pr_title" \
      --body "$pr_body

---
$ci_note
Generated by scripts/auto-loop.sh (task $id, lane $lane); CI will re-verify.

🤖 Generated with [Claude Code](https://claude.com/claude-code)" ) >>"$LOG" 2>&1
  log "  PR opened for $br (build+test=$result)."
  fi

  # wait for approval + merge (shared by freshly-built and adopted PRs)
  state="$(poll_pr "$br")"
  log "  PR[$br] -> $state"
  if [ "$state" = "MERGED" ]; then
    git -C "$REPO" worktree remove --force "$wt" 2>/dev/null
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
