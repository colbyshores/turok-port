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
REVIEWS="$DOCS/reviews"
PROGRESS_COMPACT_BYTES="${RALPH_PROGRESS_COMPACT_BYTES:-49152}"   # compact PROGRESS.md above this size
LOCK="$LOOPDIR/.ralph.lock"

# runtime flags
DRY_RUN=0; ONCE=0; DO_RESET=0; DO_STATUS=0; DO_SELFTEST=0
while [ $# -gt 0 ]; do
  case "$1" in
    --once) ONCE=1 ;;
    --max) shift; MAX_ITERS="${1:-$MAX_ITERS}" ;;
    --dry-run) DRY_RUN=1 ;;
    --status) DO_STATUS=1 ;;
    --reset) DO_RESET=1 ;;
    --selftest) DO_SELFTEST=1 ;;
    -h|--help) sed -n '2,40p' "${BASH_SOURCE[0]}"; exit 0 ;;
    *) echo "unknown arg: $1 (see --help)" >&2; exit 2 ;;
  esac
  shift
done

# --------------------------------------------------------------------------- helpers
log()  { printf '[ralph %s] %s\n' "$(date -u +%H:%M:%S)" "$*"; }
warn() { printf '[ralph %s] WARN: %s\n' "$(date -u +%H:%M:%S)" "$*" >&2; }
die()  { printf '[ralph] FATAL: %s\n' "$*" >&2; exit 1; }

# Delta-logic self-test: proves the fingerprint diff sees the cases a porcelain-line diff
# got wrong. Runs in a throwaway git repo; touches nothing in the real tree.
delta_selftest() {
  local T; T="$(mktemp -d)"
  (
    cd "$T" || exit 1
    git init -q .; git config user.email t@t; git config user.name t
    printf 'a\n' > clean.txt; printf 'b\n' > dirty.txt; printf 'c\n' > untouched.txt
    git add -A; git commit -qm init
    printf 'b-pre\n' > dirty.txt          # dirty BEFORE the turn
    git add -A; git commit -qm pre
    REPO="$T"
    BEFORE="$(tree_snapshot)"
    printf 'a-changed\n' > clean.txt      # clean before, agent edits
    printf 'b-post\n'  > dirty.txt        # ALREADY dirty, agent edits  <- the old bug
    printf 'new\n'     > created.txt      # agent creates
    rm untouched.txt                     # agent deletes
    AFTER="$(tree_snapshot)"
    DELTA="$(delta_paths "$BEFORE" "$AFTER")"
    echo "delta: $(printf '%s' "$DELTA" | tr '\n' ' ')"
    fail=0
    for want in clean.txt dirty.txt created.txt untouched.txt; do
      printf '%s\n' "$DELTA" | grep -qxF "$want" || { echo "FAIL: $want not in delta"; fail=1; }
    done
    if printf '%s\n' "$DELTA" | grep -qxF 'dirty.txt'; then
      echo "PASS: already-dirty edit detected (the old porcelain-line diff missed this)"
    else
      echo "FAIL: already-dirty edit missed"; fail=1
    fi
    exit $fail
  )
  local rc=$?
  rm -rf "$T"
  [ $rc -eq 0 ] && echo "selftest: PASS" || echo "selftest: FAIL"
  return $rc
}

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

# Snapshot of the working tree: one "path<TAB>fingerprint" line per candidate file.
#
# WHY A FINGERPRINT INSTEAD OF A PORCELAIN-LINE DIFF: a porcelain line for a file that was
# ALREADY modified before the turn does not change when the agent edits it again — it reads
# " M f" before the turn and " M f" after it. A line-set diff therefore MISSES every edit to
# an already-dirty file: that work was never committed and never build-gated. A content
# fingerprint changes whenever the file is rewritten, so those edits are detected. Files the
# agent did not touch keep their fingerprint and stay out of the delta.
#
# -uall is required: without it git collapses untracked directories to one line, which
# hides the individual files the agent created inside them.
fp_path() { printf '%s' "$1" | sed -E 's/^.{1,3}//' | sed -E 's/^.* -> //' | sed -E 's/^"//; s/"$//'; }
tree_snapshot() { # prints "path<TAB>hash" for every candidate file, sorted
  local tmp
  tmp="$(mktemp)"
  git_r status --porcelain -uall 2>/dev/null | while IFS= read -r line; do
    p="$(fp_path "$line")"; [ -n "$p" ] || continue; printf '%s\n' "$p"
  done | LC_ALL=C sort -u > "$tmp.paths"
  # existing files -> one batched sha1sum (per-file spawns cost ~46 s over NFS; batching ~2 s)
  while IFS= read -r p; do
    [ -n "$p" ] || continue
    [ -f "$REPO/$p" ] && printf '%s\0' "$REPO/$p"
  done < "$tmp.paths" | xargs -0 -r sha1sum 2>/dev/null \
    | awk -v repo="$REPO/" '{ h=$1; sub(/^[0-9a-f]+  /,""); if (index($0,repo)==1) $0=substr($0,length(repo)+1); print $0 "\t" h }' > "$tmp.out"
  # deleted files -> MISSING sentinel
  while IFS= read -r p; do
    [ -n "$p" ] || continue
    [ -f "$REPO/$p" ] || printf '%s\tMISSING\n' "$p" >> "$tmp.out"
  done < "$tmp.paths"
  LC_ALL=C sort "$tmp.out"
  rm -f "$tmp.paths" "$tmp.out"
}

# Files whose fingerprint changed between the two snapshots = created / modified / deleted
# this iteration.
#
# TWO DISTINCT SENTINELS MATTER HERE:
#   ABSENT  — the path was not in that snapshot at all (e.g. a clean tracked file: git's
#             porcelain does not list it).
#   MISSING — the path WAS in the snapshot but the file is gone now (a deletion).
# Collapsing the two hides deletions: a clean tracked file that the agent deletes appears
# only in the AFTER snapshot, so with one shared sentinel both sides compare equal and the
# deletion is never committed.
delta_paths() { # $1=before $2=after
  join -t $'\t' -a1 -a2 -e ABSENT -o 0,1.2,2.2 \
    <(printf '%s\n' "$1") <(printf '%s\n' "$2") 2>/dev/null \
    | awk -F'\t' '$2 != $3 { print $1 }'
}

# ---------------------------------------------------------------- commit scope
# Paths the ralph is allowed to COMMIT. Kept in ONE place here and mirrored by
# tools/ralph_review.sh's allow-list (the auditor FAILs a commit carrying anything else).
#
# WHY THIS EXISTS (iter 111). The checkpoint below commits every path whose fingerprint moved
# during the turn — and a fingerprint cannot tell the AGENT from the HUMAN. This tree is shared:
# the person who runs the loop also writes docs, release notes and game text in the same working
# tree while a 20-minute turn is in flight, so those files look exactly like agent output and were
# swept into iter 110's checkpoint (congratulations.txt, docs/PUSH_TO_PRODUCTION_SPEC.md,
# docs/double_to_float_spec.md, docs/reddit_*.md). Attribution gets muddied and a reviewer can no
# longer ask "what did the ralph change?" of the commit log. So: filter at COMMIT time (this
# function), leave the rest untouched in the working tree (the human's WIP keeps working), and say
# so loudly + in the ledger row.
#
# Makefile.3ds / Makefile.port BELONG in scope: this script's own gates treat them as project files
# (`touches_build` matches `Makefile`, `touches_3ds` matches `Makefile\.3ds`), and a 3DS shader
# cannot land without a Makefile.3ds rule — excluding them from the allow-list was the reviewer's
# bug, not the port's.
SCOPE_RE="${RALPH_SCOPE_RE:-^(docs/gbi-free/|tools/|port/|src/PR/tengine/|GBI_FREE_SPEC\.md$|Makefile\.(3ds|port)$)}"
in_scope_paths()  { sed '/^$/d' | grep -E  "$SCOPE_RE" || true; }
out_scope_paths() { sed '/^$/d' | grep -vE "$SCOPE_RE" || true; }

# Stage repo-relative paths from stdin (existing -> `add`, gone -> `add -A` so a deletion lands).
# A function rather than an inline loop so scope_selftest can drive the REAL staging code in a
# throwaway repo instead of testing a copy of it.
stage_paths() {
  local p
  while IFS= read -r p; do
    [ -n "$p" ] || continue
    if [ -e "$REPO/$p" ]; then
      git_r add -- "$p" 2>/dev/null || true
    else
      git_r add -A -- "$p" 2>/dev/null || true   # a deletion the agent made
    fi
  done
}

# Scope-filter self-test: proves an out-of-scope path is dropped and an in-scope one survives.
# Pure string work — needs no repo, so it also proves the filter cannot be a no-op.
scope_selftest() {
  local inp out dropped fail=0
  inp="$(printf '%s\n' docs/gbi-free/PROGRESS.md port/src/tgfx_c3d.c Makefile.3ds Makefile.port \
                        congratulations.txt docs/reddit_update_7-8.md src/PR/tengine/scene.c GBI_FREE_SPEC.md)"
  out="$(printf '%s\n' "$inp" | in_scope_paths)"
  dropped="$(printf '%s\n' "$inp" | out_scope_paths)"
  echo "in scope:  $(printf '%s' "$out" | tr '\n' ' ')"
  echo "dropped:   $(printf '%s' "$dropped" | tr '\n' ' ')"
  for want in docs/gbi-free/PROGRESS.md port/src/tgfx_c3d.c Makefile.3ds Makefile.port \
              src/PR/tengine/scene.c GBI_FREE_SPEC.md; do
    printf '%s\n' "$out" | grep -qxF "$want" || { echo "FAIL: $want should be in scope"; fail=1; }
  done
  for bad in congratulations.txt docs/reddit_update_7-8.md; do
    printf '%s\n' "$dropped" | grep -qxF "$bad" || { echo "FAIL: $bad should be out of scope"; fail=1; }
  done
  # the real iter-110 violation, replayed: 6 of its 33 paths must not be committable by the ralph
  local n110; n110="$(printf '%s\n' Makefile.3ds congratulations.txt docs/PUSH_TO_PRODUCTION_SPEC.md \
      docs/double_to_float_spec.md docs/reddit_r3dsqrcodes_post.md docs/reddit_update_7-8.md \
      docs/reddit_update_7-9.md docs/gbi-free/PROGRESS.md port/src/tgfx_c3d.c | in_scope_paths | grep -c .)"
  if [ "$n110" = 3 ]; then echo "PASS: iter-110 replay keeps 3/10 (the two source files + PROGRESS), drops 6"
  else echo "FAIL: iter-110 replay kept $n110 paths, expected 3"; fail=1; fi
  [ $fail -eq 0 ] && echo "scope selftest: PASS" || echo "scope selftest: FAIL"
  return $fail
}

# End-to-end scope test in a throwaway repo: the REAL filter + the REAL staging function, so a
# regression that lets the human's file into the index (or drops the agent's own edit) fails here
# instead of in production 20 iterations later.
scope_commit_selftest() {
  local T; T="$(mktemp -d)"
  (
    cd "$T" || exit 1
    git init -q .; git config user.email t@t; git config user.name t
    mkdir -p port/src docs/gbi-free
    printf 'a\n' > port/src/tgfx_c3d.c
    printf 'p\n' > docs/gbi-free/PROGRESS.md
    git add -A; git commit -qm init
    REPO="$T"
    # one agent edit (in scope), one human write that landed mid-turn (out of scope)
    printf 'a2\n' > port/src/tgfx_c3d.c
    printf 'human\n' > congratulations.txt
    printf 'p2\n' > docs/gbi-free/PROGRESS.md
    printf 'rules\n' > Makefile.3ds
    DELTA="$(printf '%s\n' port/src/tgfx_c3d.c congratulations.txt docs/gbi-free/PROGRESS.md Makefile.3ds)"
    OUT="$(printf '%s\n' "$DELTA" | out_scope_paths)"
    printf '%s\n' "$DELTA" | in_scope_paths | stage_paths
    STAGED="$(git diff --cached --name-only | LC_ALL=C sort | tr '\n' ' ')"
    echo "staged: $STAGED| dropped: $(printf '%s' "$OUT" | tr '\n' ' ')"
    fail=0
    for want in docs/gbi-free/PROGRESS.md port/src/tgfx_c3d.c Makefile.3ds; do
      printf '%s' "$STAGED" | grep -qF "$want" || { echo "FAIL: $want was not staged"; fail=1; }
    done
    if printf '%s' "$STAGED" | grep -qF 'congratulations.txt'; then
      echo "FAIL: the human's out-of-scope file reached the index"; fail=1
    else
      echo "PASS: the out-of-scope file stayed out of the index (still present on disk: $([ -e congratulations.txt ] && echo yes || echo NO))"
    fi
    exit $fail
  )
  local rc=$?
  rm -rf "$T"
  [ $rc -eq 0 ] && echo "scope commit selftest: PASS" || echo "scope commit selftest: FAIL"
  return $rc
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

# Adversarial gate (deterministic — no model). Recounts the agent's claims instead of trusting
# them: every file:line citation resolved against the real file, every ledger row re-parsed,
# every finding checked for its vault copy, every iteration commit checked for unrelated files,
# and the A/B report checked for an unreachable threshold. It NEVER edits the agent's work.
REVIEW_VERDICT="PASS"; REVIEW_ISSUES=""
# Keep the checklist compact — LOSSLESS: the pre-compaction file is archived verbatim and every
# note that is not kept inline is relocated to a finding note, so nothing is lost. The checklist
# had reached ~107 KB and is injected into every prompt; left alone it grows without bound and
# eventually breaks the turn (it once exceeded the 128 KB single-argv limit).
run_progress_compaction() {
  local sz; sz="$(wc -c < "$REPO/$PROGRESS" 2>/dev/null || echo 0)"
  [ "$sz" -gt "$PROGRESS_COMPACT_BYTES" ] || return 0
  log "compacting PROGRESS.md ($sz bytes > $PROGRESS_COMPACT_BYTES) — lossless"
  if ! ( cd "$REPO" && python3 tools/progress_compact.py --file "$PROGRESS" --quiet ); then
    warn "progress compaction failed — leaving PROGRESS.md as is"
    return 0
  fi
  git_r add -- "$PROGRESS" "$DOCS/findings" "$DOCS/progress-archive" 2>/dev/null || true
  if git_r diff --cached --quiet 2>/dev/null; then
    return 0
  fi
  git_r commit -q -m "ralph(gbi-free): compact PROGRESS.md (lossless — detail relocated to findings + verbatim archive)" 2>/dev/null \
    && log "compaction committed" || warn "could not commit the compaction"
}

run_review_gate() {
  local out rc
  out="$(cd "$REPO" && tools/ralph_review.sh --no-write 2>&1)"; rc=$?
  if [ "$rc" -eq 0 ]; then
    REVIEW_VERDICT="PASS"; REVIEW_ISSUES=""
  else
    REVIEW_VERDICT="FAIL"
    REVIEW_ISSUES="$(printf '%s\n' "$out" | grep -E '^- \*\*FAIL\*\*' | sed -e 's/^- \*\*FAIL\*\* /  - /' -e 's/ — .*//')"
  fi
  mkdir -p "$REPO/$REVIEWS" 2>/dev/null || true
  {
    echo "# Ralph adversarial review — iteration $ITER"
    echo ""
    echo "generated: $(date -u +%FT%TZ) by tools/ralph_review.sh (deterministic; no model)"
    echo ""
    if [ -n "$REVIEW_ISSUES" ]; then printf '%s\n' "$REVIEW_ISSUES"; else echo "- no issues found"; fi
    echo ""
    echo "**Verdict: $REVIEW_VERDICT**"
  } > "$REPO/$REVIEWS/review-iter_$(printf '%03d' "$ITER").md" 2>/dev/null || true
  log "adversarial gate: $REVIEW_VERDICT${REVIEW_ISSUES:+ — $(printf '%s' "$REVIEW_ISSUES" | head -1)}"
}

# A compact digest of the checklist for the prompt: FULL text for every UNCHECKED box (those are
# the candidates — the notes under them carry the detail the agent needs), and only the title
# line for boxes already done. The full file stays at docs/gbi-free/PROGRESS.md for the agent to
# Read when it needs more. Inlining the whole file put the prompt at ~131 KB — past Linux's
# 128 KB single-argument limit (MAX_ARG_STRLEN), which killed every agent turn with
# "/usr/bin/timeout: Argument list too long" (rc=126).
progress_digest_block() {
  awk '
    /^- \[[ x]\] / {
      if (pending) { printf "%s", buf; pending = 0 }
      if ($0 ~ /^- \[ \]/) { pending = 1; buf = $0 "\n"; next }
      line = $0; if (length(line) > 180) line = substr(line, 1, 180) " ...";
      print line; next
    }
    pending { buf = buf $0 "\n" }
    END { if (pending) printf "%s", buf }
  ' "$REPO/$PROGRESS" 2>/dev/null
}

save_state() {
  cat > "$REPO/$STATE" <<EOF
# ralph loop runtime state (regenerated each iteration; safe to delete)
ITER=$ITER
MODEL=$MODEL
OBSIDIAN_OK=$OBSIDIAN_OK
LAST_BUILD_OK=${BUILD_OK:-1}
EMU_VERDICT=${EMU_VERDICT:-n/a}
REVIEW_VERDICT=${REVIEW_VERDICT:-PASS}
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
  if [ "${REVIEW_VERDICT:-PASS}" != "PASS" ]; then step="$step [review:FAIL]"; fi
  # The scope filter can leave files uncommitted; the audit trail must show that it happened even
  # though the commit is clean, or a reader cannot tell "the agent wrote nothing else" from "the
  # agent's non-project write was thrown away".
  case "${SKIPPED_OUT:-0}" in
    ''|*[!0-9]*) : ;;
    *) [ "$SKIPPED_OUT" -gt 0 ] && step="$step [uncommitted-out-of-scope:${SKIPPED_OUT}]" ;;
  esac
  now="$(date -u +%Y-%m-%dT%H:%M:%SZ)"
  printf '| %s | %s | %s | %s | %s | %s | %s | %s |\n' \
    "$now" "$ITER" "${MODEL##*/}" "$outcome" "$build" "${commit:--}" "$nfiles" "$step" \
    >> "$REPO/$LEDGER"
}

# --------------------------------------------------------------------------- preflight
cd "$REPO" || die "cannot cd $REPO"
mkdir -p "$LOOPDIR" "$FINDINGS"
ledger_init

if [ "$DO_SELFTEST" = 1 ]; then delta_selftest && scope_selftest && scope_commit_selftest; exit $?; fi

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
# Resume the iteration counter from the ledger: the ledger is the durable record, so a
# restarted loop must not reuse iteration numbers (duplicate rows would corrupt the audit
# trail and the stall accounting).
LEDGER_LAST_ITER="$(awk -F'|' '/^\| 20/ { gsub(/[ \t]/,"",$3); if ($3+0 > m) m=$3+0 } END { print m+0 }' "$REPO/$LEDGER" 2>/dev/null)"
[ -n "$LEDGER_LAST_ITER" ] || LEDGER_LAST_ITER=0
ITER="${LEDGER_LAST_ITER:-0}"; STALL=0; ESCALATE=0; BUILD_OK=1; BUILD_TAIL=""; EMU_VERDICT="n/a"; EMU_NOTE=""; PREV_DIGEST="$(progress_digest)"
START_ITER="$ITER"
[ "$LEDGER_LAST_ITER" -gt 0 ] && log "resuming after ledger iter $LEDGER_LAST_ITER (next: $((LEDGER_LAST_ITER+1)))"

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
    if [ "${REVIEW_VERDICT:-PASS}" = "FAIL" ]; then
      echo "- *** ADVERSARIAL REVIEW FAILED on the previous iteration — fix these FIRST ***"
      echo "  (tools/ralph_review.sh recounts your claims: citations are resolved against the real"
      echo "   files, ledger rows re-parsed, findings checked for their vault copy, commits checked"
      echo "   for unrelated files. These are mechanical defects — fix them before new work.)"
      printf '    %s\n' "$REVIEW_ISSUES"
    fi
    if [ "$ESCALATE" = 1 ]; then
      echo "- STALL WARNING: the last $STALL iterations produced no measurable progress."
      echo "  Change strategy: pick a DIFFERENT incomplete seam, shrink the step to the"
      echo "  smallest verifiable slice, or record a precise BLOCKED note in PROGRESS.md"
      echo "  explaining exactly what is missing. Do not repeat a prior failed approach."
    fi
    echo
    echo "----- current PROGRESS.md (digest: full text for UNCHECKED boxes, titles for done ones) -----"
    echo "The full checklist is at docs/gbi-free/PROGRESS.md — Read it before working an item; the"
    echo "notes under a box hold the detail (what is still open, what was measured)."
    echo
    progress_digest_block
  } >> "$PROMPT_TMP"

  # ★ PASS THE PROMPT AS A FILE, NOT AS AN ARGVUMENT. The prompt is assembled from PROMPT.md +
  # PROGRESS.md + the playbook + the runtime state, and it has outgrown Linux's 128 KB
  # single-argument limit (MAX_ARG_STRLEN): the turn died with
  #   /usr/bin/timeout: Argument list too long   (rc=126, three tries, no work done).
  # `pi` expands a positional @file into the prompt, so the size limit disappears.
  PROMPT_FILE="$REPO/$LOOPDIR/prompt_iter_$(printf '%03d' "$ITER").md"
  mv -f "$PROMPT_TMP" "$PROMPT_FILE"

  if [ "$DRY_RUN" = 1 ]; then
    printf '%s\n' "----- DRY RUN prompt (iteration $ITER) -----"
    head -60 "$PROMPT_FILE"
    echo "... [truncated] ... ($(wc -c < "$PROMPT_FILE") bytes) ..."
    log "dry-run: would run '$LAUNCHER --model $MODEL --approve --thinking $THINKING --no-session -p @$PROMPT_FILE'"
    break
  fi

  # ---- run the agent (fresh session each turn), with transient-failure retries ----
  BEFORE="$(tree_snapshot)"
  RC=1; TRY=0
  while [ "$TRY" -le "$RETRIES" ]; do
    TRY=$((TRY+1))
    log "agent turn (try $TRY/$((RETRIES+1)), timeout ${ITER_TIMEOUT}s)..."
    timeout "$ITER_TIMEOUT" "$LAUNCHER" --model "$MODEL" --approve --thinking "$THINKING" \
      --no-session -p "@$PROMPT_FILE" > "$REPO/$LOOPDIR/iter_$(printf '%03d' "$ITER").log" 2>&1
    RC=$?
    if [ "$RC" -eq 0 ]; then break; fi
    if [ "$RC" -eq 124 ]; then warn "agent turn timed out"; else warn "agent turn rc=$RC"; fi
    sleep $((TRY*5))
  done
  AFTER="$(tree_snapshot)"
  DELTA="$(delta_paths "$BEFORE" "$AFTER")"

  # ---- scope filter: the ralph commits only project files (see SCOPE_RE) ----
  # Applied BEFORE the gates, because an out-of-scope path must neither be committed nor trigger a
  # gate (iter 110's Makefile.3ds change came from the human's own WIP and ran a pointless 3DS boot).
  COMMIT="-"; SKIPPED_OUT=0
  OUT_DELTA="$(printf '%s\n' "$DELTA" | out_scope_paths)"
  DELTA="$(printf '%s\n' "$DELTA" | in_scope_paths)"
  if [ -n "$OUT_DELTA" ]; then
    SKIPPED_OUT="$(printf '%s\n' "$OUT_DELTA" | grep -c .)"
    warn "$SKIPPED_OUT changed path(s) are OUT OF PROJECT SCOPE — left UNCOMMITTED in the working tree:"
    warn "(a file fingerprint cannot tell the agent from the human; decide which of these is whose):"
    printf '%s\n' "$OUT_DELTA" | sed 's/^/    /' >&2
  fi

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

  # ---- checkpoint: commit ONLY what the agent touched, and only IN SCOPE (never -A) ----
  if [ -n "$DELTA" ]; then
    # stage only paths that still exist and are not ignored; in-scope only (the filter ran above)
    printf '%s\n' "$DELTA" | stage_paths
    # Transparency: a file that was ALREADY dirty before this turn is staged in full, so the
    # commit also carries whatever pre-existing edits it held. List those so it is reviewable
    # (never stage unrelated files silently).
    OVERLAP="$(LC_ALL=C comm -12 <(printf '%s\n' "$BEFORE" | cut -f1 | LC_ALL=C sort) \
                              <(printf '%s\n' "$DELTA" | LC_ALL=C sort))"
    if [ -n "$OVERLAP" ]; then
      warn "already-dirty file(s) staged this iteration — review for unrelated pre-existing edits:"
      printf '%s\n' "$OVERLAP" | sed 's/^/    /' >&2
    fi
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
  # The ledger row is appended AFTER the checkpoint commit, so it must be committed on its own
  # or the audit trail silently accumulates uncommitted rows in the working tree. Path-limited
  # commit, so it can never pick up unrelated staged files.
  if ! git_r diff --quiet -- "$LEDGER" 2>/dev/null; then
    git_r commit -q -m "ralph(gbi-free): ledger iter $ITER — $COMMIT" -- "$LEDGER" 2>/dev/null \
      || warn "could not commit the ledger row for iter $ITER"
  fi

  # ---- keep the checklist compact (lossless) ----
  run_progress_compaction

  # ---- knowledge base: mirror repo findings into the vault (no-clobber) ----
  mirror_findings

  # ---- adversarial gate: deterministic recount of the agent's claims ----
  # Never edits the agent's work; it RECOUNTS (citations resolve, ledger shape, vault parity,
  # commit scope, A/B reachability). A FAIL becomes the next turn's first instruction.
  run_review_gate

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
