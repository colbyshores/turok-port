#!/usr/bin/env bash
# ralph_gbi_free.sh — self-healing, autonomous "Ralph Wiggum" loop that implements
# GBI_FREE_SPEC.md on the experimental/gbi-free branch using pi-host + a deepseek model.
#
# THE IDEA (see CLAUDE.md §11.1 for the repo's ralph convention):
#   A deliberately persistent loop. Each iteration hands the agent the spec + the
#   current PROGRESS + the last build status, lets it do ONE unit of work, then the
#   loop re-verifies (PC build gate), checkpoints (commit only what the agent touched),
#   mirrors findings to the knowledge base, and goes again. State lives in FILES, not
#   in the model's context, so a fresh session each turn is both cheaper and more robust.
#
# SELF-HEALING:
#   * Build gate after every code-changing iteration. If the build breaks, the next
#     iteration is forced into "fix-first" mode (no new features) until it is green.
#   * Transient agent/API failures are retried with backoff; a dead primary model
#     endpoint falls back to the secondary model.
#   * Stall detection: N iterations with zero progress escalates the prompt; 2N stops
#     with a clear BLOCKED report instead of thrashing forever.
#   * Every successful step is committed, so the run is resumable after a crash/ctrl-C.
#
# KNOWLEDGE BASE (the documentation requirement):
#   Every iteration the agent writes durable findings to ./docs/gbi-free/findings/ AND
#   pushes them to Obsidian through the obsidian MCP (write_note). If the MCP is not
#   reachable it falls back to writing the same note straight into the vault on disk
#   ($RALPH_VAULT). The loop also safety-mirrors ./docs findings into the vault so the
#   fallback copy always exists.
#
# USAGE:
#   tools/ralph_gbi_free.sh                 # run the loop until done / max iters
#   tools/ralph_gbi_free.sh --once          # single iteration (then exit)
#   tools/ralph_gbi_free.sh --max 20        # cap iterations this run
#   tools/ralph_gbi_free.sh --dry-run       # show what would run; no agent, no commits
#   tools/ralph_gbi_free.sh --status        # print loop state and exit
#   tools/ralph_gbi_free.sh --reset         # clear loop runtime state (keeps PROGRESS)
#
# All knobs are env-overridable (see CONFIG). The loop must be started from a shell that
# can reach the LiteLLM proxy and (for the MCP path) obsidian.lab.home.
set -uo pipefail
umask 002   # group-writable artifacts so the agent (group development) can edit them

# --------------------------------------------------------------------------- config
REPO="${RALPH_REPO:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"
BRANCH="${RALPH_BRANCH:-experimental/gbi-free}"
LAUNCHER="${RALPH_LAUNCHER:-pi-host}"          # pi-host = full egress (obsidian + vault + git)
MODEL_PRIMARY="${RALPH_MODEL:-litellm/deepseek-v4.1-flash-th}"
MODEL_FALLBACK="${RALPH_MODEL_FALLBACK:-litellm/deepseek-v4.1-flash}"
THINKING="${RALPH_THINKING:-high}"
KILO_CONFIG="${RALPH_KILO_CONFIG:-$HOME/.config/kilo/kilo.jsonc}"

MAX_ITERS="${RALPH_MAX_ITERS:-300}"
ITER_TIMEOUT="${RALPH_ITER_TIMEOUT:-1200}"      # seconds per agent turn
COOLDOWN="${RALPH_COOLDOWN:-5}"                 # seconds between iterations
STALL_LIMIT="${RALPH_STALL_LIMIT:-4}"           # iters w/o progress -> escalate
RETRIES="${RALPH_RETRIES:-2}"                   # agent-turn retries on transient failure
PUSH_EVERY="${RALPH_PUSH_EVERY:-5}"             # git push cadence (iterations)
BUILD_GATE="${RALPH_BUILD:-1}"                  # run PC build gate each code-changing iter
AUTOREVERT="${RALPH_AUTOREVERT:-0}"             # 1 = revert the checkpoint commit if build breaks
BUILD_DIR="${RALPH_BUILD_DIR:-/tmp/turok_ralph}"
EMU_GATE="${RALPH_EMU:-1}"                      # run 3DS Mandarine boot gate on 3DS-touching iters
EMU_SECS="${RALPH_EMU_SECS:-40}"                # seconds to let Mandarine boot before verdict
EMU_COOLDOWN="${RALPH_EMU_COOLDOWN:-90}"        # min seconds between Mandarine launches (shared emulator)
EMU_SHOT_DIR="${RALPH_EMU_SHOTS:-/tmp/ralph_emu_shots}"

VAULT="${RALPH_VAULT:-/mnt/nas/Vaults/port-docs}"
VAULT_FINDINGS="$VAULT/10-projects/turok/findings"

DOCS="docs/gbi-free"
FINDINGS="$DOCS/findings"
LOOPDIR="$DOCS/loop"
PROGRESS="$DOCS/PROGRESS.md"
PROMPT_FILE="$REPO/tools/ralph/PROMPT.md"
DONE_FILE="$DOCS/DONE"
STATE="$LOOPDIR/state.env"
LEDGER="$DOCS/LEDGER.md"
LOCK="$LOOPDIR/.ralph.lock"

# runtime flags
DRY_RUN=0; ONCE=0; DO_RESET=0; DO_STATUS=0
while [ $# -gt 0 ]; do
  case "$1" in
    --once) ONCE=1 ;;
    --max) shift; MAX_ITERS="${1:-$MAX_ITERS}" ;;
    --dry-run) DRY_RUN=1 ;;
    --status) DO_STATUS=1 ;;
    --reset) DO_RESET=1 ;;
    -h|--help) sed -n '2,40p' "${BASH_SOURCE[0]}"; exit 0 ;;
    *) echo "unknown arg: $1 (see --help)" >&2; exit 2 ;;
  esac
  shift
done

# --------------------------------------------------------------------------- helpers
log()  { printf '[ralph %s] %s\n' "$(date -u +%H:%M:%S)" "$*"; }
warn() { printf '[ralph %s] WARN: %s\n' "$(date -u +%H:%M:%S)" "$*" >&2; }
die()  { printf '[ralph] FATAL: %s\n' "$*" >&2; exit 1; }

git_r() { git -C "$REPO" "$@"; }

# Parse a dotted key out of the (jsonc) kilo config without ever printing secrets.
kilo_get() { # $1 = python expression path suffix, e.g. "['obsidian']['url']"
  KILO_PATH="$KILO_CONFIG" KILO_EXPR="$1" python3 - <<'PY' 2>/dev/null
import json,os
def strip(s):
    out=[];i=0;n=len(s);instr=False;esc=False
    while i<n:
        c=s[i]
        if instr:
            out.append(c)
            if esc: esc=False
            elif c=='\\': esc=True
            elif c=='"': instr=False
            i+=1; continue
        if c=='"': instr=True; out.append(c); i+=1; continue
        if c=='/' and i+1<n and s[i+1]=='/':
            while i<n and s[i]!='\n': i+=1
            continue
        if c=='/' and i+1<n and s[i+1]=='*':
            i+=2
            while i+1<n and not(s[i]=='*' and s[i+1]=='/'): i+=1
            i+=2; continue
        out.append(c); i+=1
    return ''.join(out)
try:
    d=json.loads(strip(open(os.environ['KILO_PATH']).read()))
    v=eval("d"+os.environ['KILO_EXPR'], {"d":d})
    print(v)
except Exception:
    pass
PY
}

# Probe whether a model id actually answers (cheap, no tools, no mcp).
probe_model() { # $1 = model id ; returns 0 if usable
  local m="$1" out
  out=$(timeout 75 "$LAUNCHER" --model "$m" --no-tools --no-mcp --no-session \
        -p "Reply with exactly: PONG" 2>/dev/null)
  [ -n "$out" ] && printf '%s' "$out" | grep -qi 'PONG'
}

# Wire obsidian into the launcher's GLOBAL mcp config (no project-trust needed) and
# report whether it connects. Never echoes the token.
setup_obsidian() {
  OBS_URL="$(kilo_get "['mcp']['obsidian']['url']")"
  local tok; tok="$(kilo_get "['mcp']['obsidian']['headers']['Authorization']")"
  if [ -z "$OBS_URL" ] || [ -z "$tok" ]; then
    warn "obsidian url/token not found in $KILO_CONFIG — MCP path disabled"
    OBSIDIAN_OK=0; return
  fi
  "$LAUNCHER" mcp add obsidian --url "$OBS_URL" --header "Authorization=$tok" >/dev/null 2>&1
  if "$LAUNCHER" mcp list 2>&1 | grep -q 'obsidian: connected'; then
    OBSIDIAN_OK=1
  else
    OBSIDIAN_OK=0; warn "obsidian MCP did not report 'connected' — using vault-file fallback"
  fi
}

# Snapshot of tracked working-tree state (porcelain, per-file), sorted for delta diffing.
# -uall is required: without it git collapses untracked directories to one line, which
# hides the individual files the agent created inside them.
tree_snapshot() { git_r status --porcelain -uall 2>/dev/null | LC_ALL=C sort; }

# Files the agent created/modified this iteration = porcelain lines present now but not
# before. Ignored paths (loop logs) never appear in porcelain, so they are excluded.
delta_paths() { # $1=before $2=after
  LC_ALL=C comm -13 <(printf '%s\n' "$1") <(printf '%s\n' "$2") \
    | sed -E 's/^.{1,3}//' | sed -E 's/^.* -> //' | sed -E 's/^"//; s/"$//' \
    | sed '/^$/d'
}

# Does the delta touch anything that affects the PC build?
touches_build() { printf '%s\n' "$1" | grep -qE '^(src/|port/|lib/|turoksnd/|Makefile|GBI_FREE_SPEC)'; }

# Does the delta touch the 3DS target (worth booting in Mandarine)?
touches_3ds() { printf '%s\n' "$1" | grep -qE '^(port/|Makefile\.3ds|src/PR/tengine/)'; }

# PC build gate. Sets BUILD_OK=1/0 and BUILD_TAIL (last error lines).
run_build_gate() {
  local out; out=$(cd "$REPO" && TUROK_OUT="$BUILD_DIR" tools/build_port.sh 2>&1)
  if [ $? -eq 0 ]; then BUILD_OK=1; BUILD_TAIL="build OK ($(printf '%s' "$out" | tail -1))"
  else BUILD_OK=0; BUILD_TAIL="$(printf '%s\n' "$out" | grep -iE 'error|Error|undefined reference|fatal' | tail -25)"; fi
}

# 3DS emulation gate: build the 3DS target and boot it in Mandarine OFFSCREEN (best-effort).
# Sets EMU_VERDICT (BOOT_OK/CRASH/HANG/NO_LOG/LAUNCH_FAIL/SKIP) and EMU_NOTE. Never fatal — a
# wedged/shared emulator must not stop the loop. Cooldown protects the shared Mandarine install.
EMU_LAST_LAUNCH=0
run_emu_gate() {
  local now out rc verdict
  now="$(date +%s)"
  if [ $(( now - EMU_LAST_LAUNCH )) -lt "$EMU_COOLDOWN" ]; then
    EMU_VERDICT="SKIP"; EMU_NOTE="cooldown"; return 0
  fi
  mkdir -p "$EMU_SHOT_DIR" 2>/dev/null || true
  log "emu gate: building 3DS + booting Mandarine offscreen (${EMU_SECS}s)..."
  out="$(cd "$REPO" && tools/ralph_emu_check.sh --secs "$EMU_SECS" --shot "$EMU_SHOT_DIR/iter_$(printf '%03d' "$ITER").png" 2>&1)"; rc=$?
  EMU_LAST_LAUNCH="$(date +%s)"
  verdict="$(printf '%s\n' "$out" | sed -n 's/^VERDICT: //p' | tail -1)"; verdict="${verdict:-NO_LOG}"
  EMU_VERDICT="$verdict"
  EMU_NOTE="$(printf '%s\n' "$out" | grep -E 'boot.log last line|crash:|reached game loop' | tail -1 | sed 's/^emu: //')"
  log "emu gate: $EMU_VERDICT${EMU_NOTE:+ — $EMU_NOTE}"
}

# Progress digest: HEAD + number of checked boxes + done-file presence.
progress_digest() {
  local head done
  head=$(git_r rev-parse --short HEAD 2>/dev/null)
  done=$(grep -c '^\- \[x\]' "$REPO/$PROGRESS" 2>/dev/null || true); done=${done:-0}
  printf '%s|%s|%s' "$head" "$done" "$([ -f "$REPO/$DONE_FILE" ] && echo 1 || echo 0)"
}

# Safety-mirror repo findings into the vault (no-clobber) so the fallback copy exists.
mirror_findings() {
  [ -d "$REPO/$FINDINGS" ] || return 0
  mkdir -p "$VAULT_FINDINGS" 2>/dev/null || return 0
  local f base
  for f in "$REPO/$FINDINGS"/*.md; do
    [ -e "$f" ] || continue; base=$(basename "$f")
    [ -e "$VAULT_FINDINGS/$base" ] && continue
    cp -n "$f" "$VAULT_FINDINGS/$base" 2>/dev/null || true
  done
}

save_state() {
  cat > "$REPO/$STATE" <<EOF
# ralph loop runtime state (regenerated each iteration; safe to delete)
ITER=$ITER
MODEL=$MODEL
OBSIDIAN_OK=$OBSIDIAN_OK
LAST_BUILD_OK=${BUILD_OK:-1}
EMU_VERDICT=${EMU_VERDICT:-n/a}
STALL=${STALL:-0}
ESCALATE=${ESCALATE:-0}
UPDATED=$(date -u +%FT%TZ)
EOF
}

# The iteration ledger: one appended row per loop turn — the durable audit trail.
ledger_init() {
  [ -f "$REPO/$LEDGER" ] && return 0
  cat > "$REPO/$LEDGER" <<'EOF'
# GBI-Free Ralph — Iteration Ledger

One row per loop iteration, appended automatically by `tools/ralph_gbi_free.sh`. This is the
running audit trail of the autonomous run. Spec state lives in `PROGRESS.md`; full per-turn
transcripts in `loop/iter_NNN.log`; cumulative findings in `GBI_REMOVAL_PLAYBOOK.md`.

| when (UTC) | iter | model | outcome | build | commit | files | step / note |
|---|---|---|---|---|---|---|---|
EOF
}

ledger_append() { # $1=iterlog $2=rc $3=commit $4=nfiles
  local logf="$1" rc="$2" commit="$3" nfiles="$4" status outcome step build now
  status="$(grep -E '^ITER .*—' "$logf" 2>/dev/null | tail -1)"
  [ -z "$status" ] && status="$(tail -1 "$logf" 2>/dev/null)"
  if [ "$rc" = "124" ]; then outcome="timeout"
  elif printf '%s' "$status" | grep -qi 'blocked'; then outcome="blocked"
  elif printf '%s' "$status" | grep -qi 'done'; then outcome="done"
  elif [ "$rc" != "0" ]; then outcome="error(rc=$rc)"
  else outcome="ran"; fi
  if [ "${BUILD_RAN:-0}" = 1 ]; then { [ "${BUILD_OK:-1}" = 1 ] && build="green" || build="broken"; }; else build="n/a"; fi
  step="$(printf '%s' "$status" | sed -E 's/^ITER [0-9]+: //' | tr '|' '/' | tr '\n' ' ')"
  [ -z "$step" ] && step="-"
  if [ -n "${EMU_VERDICT:-}" ] && [ "$EMU_VERDICT" != "n/a" ]; then step="$step [emu:$EMU_VERDICT]"; fi
  now="$(date -u +%Y-%m-%dT%H:%M:%SZ)"
  printf '| %s | %s | %s | %s | %s | %s | %s | %s |\n' \
    "$now" "$ITER" "${MODEL##*/}" "$outcome" "$build" "${commit:--}" "$nfiles" "$step" \
    >> "$REPO/$LEDGER"
}

# --------------------------------------------------------------------------- preflight
cd "$REPO" || die "cannot cd $REPO"
mkdir -p "$LOOPDIR" "$FINDINGS"
ledger_init

if [ "$DO_RESET" = 1 ]; then rm -f "$REPO/$STATE"; log "cleared loop state"; fi
if [ "$DO_STATUS" = 1 ]; then
  echo "== ralph status =="; [ -f "$REPO/$STATE" ] && cat "$REPO/$STATE" || echo "(no state yet)"
  echo "branch: $(git_r rev-parse --abbrev-ref HEAD)"
  echo "done:   $([ -f "$REPO/$DONE_FILE" ] && echo YES || echo no)"
  _cb=$(grep -c '^\- \[x\]' "$REPO/$PROGRESS" 2>/dev/null || true); echo "checked boxes: ${_cb:-0}"
  exit 0
fi

# single-instance lock
if [ -f "$LOCK" ] && kill -0 "$(cat "$LOCK" 2>/dev/null)" 2>/dev/null; then
  die "another ralph loop is running (pid $(cat "$LOCK"))"
fi
echo $$ > "$LOCK"; trap 'rm -f "$LOCK"' EXIT INT TERM

cur_branch="$(git_r rev-parse --abbrev-ref HEAD)"
if [ "$cur_branch" != "$BRANCH" ]; then
  warn "on branch '$cur_branch', expected '$BRANCH'. Switching."
  git_r checkout "$BRANCH" || die "cannot checkout $BRANCH"
fi

[ -f "$REPO/GBI_FREE_SPEC.md" ] || die "GBI_FREE_SPEC.md not found in $REPO"
[ -f "$PROMPT_FILE" ] || die "agent brain not found: $PROMPT_FILE"
command -v "$LAUNCHER" >/dev/null 2>&1 || die "launcher '$LAUNCHER' not found (set RALPH_LAUNCHER)"

# seed PROGRESS if missing
if [ ! -f "$REPO/$PROGRESS" ] && [ -f "$REPO/tools/ralph/PROGRESS.seed.md" ]; then
  cp "$REPO/tools/ralph/PROGRESS.seed.md" "$REPO/$PROGRESS"
  log "seeded $PROGRESS"
fi

# pick model (primary, else fallback)
MODEL="$MODEL_PRIMARY"
if ! probe_model "$MODEL_PRIMARY"; then
  warn "primary model '$MODEL_PRIMARY' unreachable; trying fallback '$MODEL_FALLBACK'"
  if probe_model "$MODEL_FALLBACK"; then MODEL="$MODEL_FALLBACK"
  else die "neither '$MODEL_PRIMARY' nor '$MODEL_FALLBACK' responded — is the LiteLLM proxy up?"
  fi
fi
log "model = $MODEL"

# obsidian MCP
if [ "$DRY_RUN" = 1 ]; then OBSIDIAN_OK=1
else setup_obsidian; fi
log "obsidian MCP = $([ "$OBSIDIAN_OK" = 1 ] && echo connected || echo 'unavailable (vault-file fallback)')"

log "repo=$REPO branch=$BRANCH launcher=$LAUNCHER max_iters=$MAX_ITERS build_gate=$BUILD_GATE"

# --------------------------------------------------------------------------- main loop
ITER=0; STALL=0; ESCALATE=0; BUILD_OK=1; BUILD_TAIL=""; EMU_VERDICT="n/a"; EMU_NOTE=""; PREV_DIGEST="$(progress_digest)"
START_ITER="$ITER"

while : ; do
  ITER=$((ITER+1))
  [ "$ITER" -gt "$MAX_ITERS" ] && { log "reached max iters ($MAX_ITERS) — stopping"; break; }
  [ -f "$REPO/$DONE_FILE" ] && { log "DONE sentinel present — spec complete"; break; }

  log "----- iteration $ITER -----"

  # ---- assemble the per-iteration prompt (static brain + dynamic state) ----
  PROMPT_TMP="$(mktemp)"
  cat "$PROMPT_FILE" > "$PROMPT_TMP"
  {
    echo
    echo "======================================================================"
    echo "## RUNTIME STATE (injected by the loop — iteration $ITER)"
    echo "- branch: $BRANCH"
    echo "- model: $MODEL"
    echo "- obsidian MCP: $([ "$OBSIDIAN_OK" = 1 ] && echo "AVAILABLE — use the write_note tool to publish findings to the vault" || echo "UNAVAILABLE — write the vault copy directly to $VAULT_FINDINGS/<slug>.md with your write tool")"
    echo "- vault fallback dir: $VAULT_FINDINGS"
    echo "- build dir for your own checks: TUROK_OUT=$BUILD_DIR (tools/build_port.sh)"
    if [ "${BUILD_OK:-1}" = 0 ]; then
      echo "- BUILD STATUS: *** BROKEN *** — you MUST fix the build FIRST this iteration."
      echo "  Last build errors:"
      printf '    %s\n' "$BUILD_TAIL"
    else
      echo "- BUILD STATUS: green."
    fi
    echo "- 3DS EMULATION: \`tools/ralph_emu_check.sh\` builds the 3DS target and boots it in Mandarine OFFSCREEN (isolated display, audio muted), printing a verdict: BOOT_OK (reached the game loop) / CRASH (unmapped access at a PC) / HANG (stalled partway) / NO_LOG. Run it yourself to verify any 3DS-relevant seam before you call a step done; add \`--shot /tmp/x.png\` for a frame. Last loop verdict: ${EMU_VERDICT}${EMU_NOTE:+ ($EMU_NOTE)}."
    if [ "$ESCALATE" = 1 ]; then
      echo "- STALL WARNING: the last $STALL iterations produced no measurable progress."
      echo "  Change strategy: pick a DIFFERENT incomplete seam, shrink the step to the"
      echo "  smallest verifiable slice, or record a precise BLOCKED note in PROGRESS.md"
      echo "  explaining exactly what is missing. Do not repeat a prior failed approach."
    fi
    echo
    echo "----- current PROGRESS.md -----"
    cat "$REPO/$PROGRESS" 2>/dev/null
  } >> "$PROMPT_TMP"

  PROMPT_TEXT="$(cat "$PROMPT_TMP")"; rm -f "$PROMPT_TMP"

  if [ "$DRY_RUN" = 1 ]; then
    printf '%s\n' "----- DRY RUN prompt (iteration $ITER) -----"
    printf '%s\n' "$PROMPT_TEXT" | head -60
    echo "... [truncated] ..."
    log "dry-run: would run '$LAUNCHER --model $MODEL --approve --thinking $THINKING --no-session -p <prompt>'"
    break
  fi

  # ---- run the agent (fresh session each turn), with transient-failure retries ----
  BEFORE="$(tree_snapshot)"
  RC=1; TRY=0
  while [ "$TRY" -le "$RETRIES" ]; do
    TRY=$((TRY+1))
    log "agent turn (try $TRY/$((RETRIES+1)), timeout ${ITER_TIMEOUT}s)..."
    timeout "$ITER_TIMEOUT" "$LAUNCHER" --model "$MODEL" --approve --thinking "$THINKING" \
      --no-session -p "$PROMPT_TEXT" > "$REPO/$LOOPDIR/iter_$(printf '%03d' "$ITER").log" 2>&1
    RC=$?
    if [ "$RC" -eq 0 ]; then break; fi
    if [ "$RC" -eq 124 ]; then warn "agent turn timed out"; else warn "agent turn rc=$RC"; fi
    sleep $((TRY*5))
  done
  AFTER="$(tree_snapshot)"
  DELTA="$(delta_paths "$BEFORE" "$AFTER")"

  # ---- build gate (only if the delta can affect the PC build) ----
  BUILD_RAN=0
  if [ "$BUILD_GATE" = 1 ] && [ -n "$DELTA" ] && touches_build "$DELTA"; then
    log "build gate: compiling..."
    run_build_gate
    BUILD_RAN=1
    log "build gate: $BUILD_TAIL"
  fi

  # ---- 3DS emulation gate (best-effort; only when the delta touches the 3DS target) ----
  EMU_VERDICT="n/a"; EMU_NOTE=""
  if [ "$EMU_GATE" = 1 ] && [ -n "$DELTA" ] && touches_3ds "$DELTA" && [ "${BUILD_OK:-1}" = 1 ]; then
    run_emu_gate
  fi

  # ---- checkpoint: commit ONLY what the agent touched (never -A) ----
  COMMIT="-"
  if [ -n "$DELTA" ]; then
    # stage only paths that still exist and are not ignored
    while IFS= read -r p; do
      [ -e "$REPO/$p" ] || continue
      git_r add -- "$p" 2>/dev/null || true
    done <<< "$DELTA"
    if ! git_r diff --cached --quiet; then
      SUMMARY="$(printf '%s' "$DELTA" | head -3 | tr '\n' ',' | sed 's/,$//')"
      if [ "${BUILD_OK:-1}" = 0 ]; then
        git_r commit -q -m "ralph(gbi-free): iter $ITER — WIP (build broken) [$SUMMARY]" || true
        if [ "$AUTOREVERT" = 1 ]; then
          warn "build broken and AUTOREVERT=1 — reverting checkpoint commit"
          git_r reset --hard HEAD~1 >/dev/null 2>&1 || true
        fi
      else
        git_r commit -q -m "ralph(gbi-free): iter $ITER — $SUMMARY" || true
      fi
      COMMIT="$(git_r rev-parse --short HEAD 2>/dev/null)"; COMMIT="${COMMIT:--}"
    fi
  fi
  NFILES="$(printf '%s' "$DELTA" | sed '/^$/d' | wc -l | tr -d ' ')"

  # ---- ledger: one durable row for this iteration ----
  ledger_append "$REPO/$LOOPDIR/iter_$(printf '%03d' "$ITER").log" "$RC" "$COMMIT" "$NFILES"

  # ---- knowledge base: mirror repo findings into the vault (no-clobber) ----
  mirror_findings

  # ---- progress / stall accounting ----
  DIGEST="$(progress_digest)"
  if [ "$DIGEST" = "$PREV_DIGEST" ] && [ "${BUILD_OK:-1}" = 1 ]; then
    STALL=$((STALL+1))
  else
    STALL=0; ESCALATE=0
  fi
  if [ "$STALL" -ge "$STALL_LIMIT" ]; then ESCALATE=1; fi
  if [ "$STALL" -ge $((STALL_LIMIT*2)) ]; then
    warn "no progress for $STALL iterations — stopping with BLOCKED status"
    printf 'ralph stopped BLOCKED at iter %s (no progress for %s iters)\n' "$ITER" "$STALL" \
      >> "$REPO/$LOOPDIR/BLOCKED.txt"
    break
  fi
  PREV_DIGEST="$DIGEST"
  save_state

  # ---- push periodically so origin/experimental/gbi-free tracks progress ----
  if [ $((ITER % PUSH_EVERY)) -eq 0 ]; then
    log "pushing to origin/$BRANCH..."
    git_r push -q origin "$BRANCH" 2>/dev/null || warn "push failed (will retry)"
  fi

  [ "$ONCE" = 1 ] && { log "--once: stopping after iteration $ITER"; break; }
  sleep "$COOLDOWN"
done

# --------------------------------------------------------------------------- finalize
git_r push -q origin "$BRANCH" 2>/dev/null || warn "final push failed"
save_state
log "loop finished after $((ITER-START_ITER)) iteration(s). status:"
[ -f "$REPO/$STATE" ] && sed 's/^/  /' "$REPO/$STATE"
if [ -f "$REPO/$DONE_FILE" ]; then
  log "RESULT: spec COMPLETE (DONE sentinel present)."
else
  log "RESULT: not complete yet — re-run tools/ralph_gbi_free.sh to continue."
fi
