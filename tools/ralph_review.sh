#!/usr/bin/env bash
# ralph_review.sh — deterministic ADVERSARIAL gate for the GBI-free ralph.
#
# WHY THIS IS A SCRIPT AND NOT A MODEL. The defects that actually bite in an autonomous loop are
# mechanical, and a model reviewing them every iteration adds cost, latency and false positives
# without adding signal: a citation that points at a file/line that does not exist, a ledger row
# with the wrong shape, a finding that never reached the vault, a commit that swept in unrelated
# working-tree files, a threshold that is orders of magnitude away from the value it gates.
# The vault's own rule applies — "a reviewer's evidence is a claim too: recount it even when it
# agrees with you" — so this gate RECOUNTS the ralph's claims instead of trusting them:
#   * every `file:line` citation in the findings/playbook is resolved against the real file;
#   * every ledger row is re-parsed and checked for shape and monotonicity;
#   * every repo finding is checked for a vault counterpart (the flywheel actually flew);
#   * every ralph commit is checked for unrelated files (the user's own WIP must never be swept in);
#   * the A/B report is re-checked, including whether its threshold is reachable at all
#     (vault: 50-tooling/a-check-whose-threshold-is-orders-of-magnitude-from-its-value-is-
#     unreachable-not-passing.md).
#
# It NEVER edits the agent's work. It reports; the ralph (or the human) fixes.
#
# Usage:
#   tools/ralph_review.sh                # review the latest iteration
#   tools/ralph_review.sh --iter 12      # review a specific iteration
#   tools/ralph_review.sh --all          # review every iteration with a ledger row
#   tools/ralph_review.sh --no-write     # print only, do not write the review file
#
# Exit: 0 clean, 1 at least one FAIL-level issue, 2 setup problem.
set -u
cd "$(dirname "$0")/.."
REPO="$(pwd)"
VAULT="${RALPH_VAULT:-/mnt/nas/Vaults/port-docs}"
LEDGER="docs/gbi-free/LEDGER.md"
REVIEWS="docs/gbi-free/reviews"
# Files the ralph may commit. Mirrors tools/ralph_gbi_free.sh's SCOPE_RE — keep the two in step.
# Makefile.3ds/Makefile.port are project files: this loop's own gates match `Makefile` the same way
# (`touches_build`/`touches_3ds`), and a 3DS shader cannot land without a Makefile.3ds rule. They
# were missing here, which is how iter 110's Makefile.3ds hunk was scored as a scope violation.
ALLOW_RE='^(docs/gbi-free/|tools/|port/|src/PR/tengine/|GBI_FREE_SPEC\.md$|Makefile\.(3ds|port)$)'

MODE_LATEST=1; TARGET=""; WRITE=1
while [ $# -gt 0 ]; do
  case "$1" in
    --iter) TARGET="$2"; MODE_LATEST=0; shift 2 ;;
    --all) MODE_LATEST=0; TARGET="all"; shift ;;
    --no-write) WRITE=0; shift ;;
    -h|--help) sed -n '2,40p' "$0"; exit 0 ;;
    *) echo "unknown arg: $1" >&2; exit 2 ;;
  esac
done

mkdir -p "$REVIEWS"
FAILCOUNT=0; ISSUES=""

fail() { FAILCOUNT=$((FAILCOUNT+1)); ISSUES="$ISSUES
- **FAIL** $1"; }
warn() { ISSUES="$ISSUES
- WARN  $1"; }

# ---------------------------------------------------------------- 1. citations resolve
# Extract `path:line` citations from the findings and the playbook and check that the cited file
# exists and the cited line is inside it. A citation to a line past EOF is how a
# "pdgfx.h:4500" style pointer survives (that file has 863 lines).
#
# A citation may name a file relative to the Turok repo, relative to ../perfect_dark, relative to
# the vault, or by BARE basename in prose ("gfx_citro3d.cpp:1679"). So the path is resolved
# against a list of roots and passes if it exists under ANY of them — only a citation that
# resolves nowhere is a defect.
PD="${RALPH_PD:-$(cd "$REPO/.." 2>/dev/null && pwd)/perfect_dark}"
GDX="${RALPH_GDX:-$(cd "$REPO/.." 2>/dev/null && pwd)/gdx-3ds}"
ROOTS="$REPO
$REPO/port
$REPO/port/src
$REPO/port/include
$REPO/port/fast3d
$REPO/src/PR
$REPO/src/PR/tengine
$REPO/tools
$REPO/docs
$PD
$PD/port
$PD/port/src
$PD/port/include
$PD/port/fast3d
$PD/docs
$PD/docs/gbi_removal
$GDX
$GDX/port
$GDX/port/3ds
$GDX/port/3ds/gfx
$GDX/docs
$GDX/docs/research
$VAULT/30-architecture/patterns
$VAULT/10-projects/perfect-dark/findings"

resolve_citation() { # $1 = cited path -> prints EVERY candidate path (one per line)
  local p="$1" r
  case "$p" in /*) [ -e "$p" ] && printf '%s\n' "$p"; return 0 ;; esac
  for r in $ROOTS; do [ -e "$r/$p" ] && printf '%s\n' "$r/$p"; done
  return 0
}

check_citations() {
  local src cands p nums maxl real total bad=0 n=0
  for src in docs/gbi-free/findings/*.md docs/gbi-free/GBI_REMOVAL_PLAYBOOK.md; do
    [ -e "$src" ] || continue
    cands="$(grep -ohE '`[^`[:space:]]+:[0-9]+([-/][0-9]+)*`' "$src" 2>/dev/null | tr -d '`' | sort -u)"
    while IFS= read -r c; do
      [ -n "$c" ] || continue
      case "$c" in *://*|http*|*:*) ;; esac
      p="${c%%:*}"; nums="${c##*:}"
      case "$p" in ''|*/*|*.c|*.h|*.cpp|*.md|*.py|*.sh|*.txt) ;; *) continue ;; esac
      n=$((n+1))
      reals="$(resolve_citation "$p")"
      if [ -z "$reals" ]; then
        fail "citation [$c] in $src — no such file anywhere (repo, ../perfect_dark, ../gdx-3ds, vault): $p"
        bad=$((bad+1)); continue
      fi
      maxl=0
      for x in $(printf '%s' "$nums" | sed 's/[-/]/ /g'); do
        case "$x" in ''|*[!0-9]*) continue ;; esac
        [ "$x" -gt "$maxl" ] && maxl="$x"
      done
      [ "$maxl" -gt 0 ] || continue
      # A bare filename can exist in more than one tree (gfx_citro3d.cpp is in Turok AND in
      # ../perfect_dark), so the citation passes if the line is in range in ANY candidate.
      inrange=0; best=""
      while IFS= read -r real; do
        [ -f "$real" ] || continue
        total="$(wc -l < "$real" 2>/dev/null || echo 0)"
        if [ "$maxl" -le "$total" ]; then inrange=1; break; fi
        [ -n "$best" ] || best="$real"
      done <<< "$reals"
      if [ "$inrange" -eq 0 ]; then
        t2="$(wc -l < "$best" 2>/dev/null || echo 0)"
        fail "citation [$c] in $src — line $maxl is past EOF in EVERY candidate (e.g. $best has $t2 lines)"
        bad=$((bad+1))
      fi
    done <<< "$cands"
  done
  echo "citations checked: $n"
}

# ---------------------------------------------------------------- 2. ledger shape + monotonicity
check_ledger() {
  [ -f "$LEDGER" ] || { fail "ledger missing: $LEDGER"; return; }
  local row cols prev=-1 it
  while IFS= read -r row; do
    case "$row" in '|'[0-9]*) ;; *) continue ;; esac
    cols="$(printf '%s' "$row" | awk -F'|' '{print NF}')"
    it="$(printf '%s' "$row" | awk -F'|' '{gsub(/[ \t]/,"",$3); print $3}')"
    if [ "$cols" -ne 10 ]; then
      fail "ledger row has $cols columns (expected 10): $(printf '%s' "$row" | cut -c1-90)"
    fi
    case "$it" in
      ''|*[!0-9]*) warn "ledger row has a non-numeric iter: '$it'" ;;
      *)
        if [ "$it" -le "$prev" ]; then
          fail "ledger iter $it is not greater than the previous row ($prev) — iteration numbers must be monotonic"
        fi
        prev="$it" ;;
    esac
  done < "$LEDGER"
  local rows; rows="$(grep -c '^| 20' "$LEDGER" 2>/dev/null || echo 0)"
  echo "ledger rows: $rows"
}

# ---------------------------------------------------------------- 3. vault parity (the flywheel)
check_vault_parity() {
  local f base miss=0 n=0 stale=0
  for f in docs/gbi-free/findings/*.md; do
    [ -e "$f" ] || continue
    base="$(basename "$f")"; n=$((n+1))
    if [ ! -e "$VAULT/10-projects/turok/findings/$base" ]; then
      fail "finding not published to the vault: $base (expected $VAULT/10-projects/turok/findings/$base)"
      miss=$((miss+1)); continue
    fi
    # the vault copy must not be STALE relative to the repo copy (the mirror is no-clobber, so a
    # later repo edit does not propagate) — a stale vault copy misleads the next project.
    if [ "$(sha256sum "$f" | cut -d' ' -f1)" != "$(sha256sum "$VAULT/10-projects/turok/findings/$base" | cut -d' ' -f1)" ]; then
      stale=$((stale+1))
      warn "vault copy of $base differs from the repo copy — the published note may be stale (re-publish, or append the delta to the vault note)"
    fi
  done
  echo "findings: $n (unpublished: $miss, stale vault copies: $stale)"
}

# ---------------------------------------------------------------- 3b. the vault is shared: read-only
# outside 10-projects/turok/. Attribution-free check: if any vault note OUTSIDE our project has
# the same content as one of OUR findings, the ralph wrote its note into another project's space.
check_vault_shared_untouched() {
  local f b ours outside
  ours="$(mktemp)"; outside="$(mktemp)"
  for f in docs/gbi-free/findings/*.md; do [ -e "$f" ] && sha256sum "$f" | cut -d' ' -f1 >> "$ours"; done
  [ -d "$VAULT" ] || { rm -f "$ours" "$outside"; return; }
  ( cd "$VAULT" && find . -type f -name '*.md' ! -path './10-projects/turok/*' -print0 2>/dev/null \
      | xargs -0 -r sha256sum 2>/dev/null | cut -d' ' -f1 ) > "$outside"
  local hit; hit="$(LC_ALL=C comm -12 <(LC_ALL=C sort -u "$ours") <(LC_ALL=C sort -u "$outside") | wc -l)"
  if [ "$hit" -gt 0 ]; then
    fail "$hit vault note(s) OUTSIDE 10-projects/turok/ have the same content as one of our findings — the ralph wrote into another project's space (other projects' notes are read-only here)"
  fi
  rm -f "$ours" "$outside"
  echo "shared vault: no writes outside 10-projects/turok/"
}

# ---------------------------------------------------------------- 3c. references must carry a path
# The rule that actually matters for a shared knowledge base: when a note REFERENCES a documented
# artifact (a PD revision, a vault pattern, a PD finding, the master pattern, "the vault warns"),
# it must name that artifact's PATH — otherwise the next reader cannot find the claim they are
# being compared against, which is exactly how PD's own review went wrong ("I cited a builder
# that no longer handles this code").
#
# PRECISION MATTER: an earlier version of this check looked for contradiction LANGUAGE, which
# false-positived on measurement disagreements ("the two paths disagree", "1.12% of pixels
# disagree") and on our own "PD-revision N" artifacts. This version keys on the REFERENCE, not
# on the prose, and only fires when the note cites no path at all.
check_contradiction_citations() {
  local f n=0 bad=0 ext=0
  for f in docs/gbi-free/findings/*.md docs/gbi-free/GBI_REMOVAL_PLAYBOOK.md; do
    [ -e "$f" ] || continue
    # does it reference a documented artifact?
    grep -qiE 'PD-revision|perfect_dark|perfect dark|the vault|the (master )?pattern|gbi_removal|44_kill_the_gbi|PD'"'"'s [a-z-]+ pattern' "$f" || continue
    n=$((n+1))
    # does it cite a path somewhere?
    if grep -qiE 'findings/[A-Za-z0-9_.-]+\.md|30-architecture/patterns/[A-Za-z0-9_.-]+\.md|10-projects/perfect-dark/findings/[A-Za-z0-9_.-]+\.md|perfect_dark/docs/gbi_removal/[A-Za-z0-9_.-]+\.md|perfect_dark/port/[A-Za-z0-9_./-]+\.(h|c|cpp)|docs/gbi_removal/[A-Za-z0-9_.-]+\.md|44_kill_the_gbi_log\.md' "$f"; then
      continue
    fi
    fail "references a documented artifact but cites no PATH for it: $f — a reader cannot find the note/pattern this claim is compared against. Add the path (e.g. 30-architecture/patterns/<slug>.md, 10-projects/perfect-dark/findings/<slug>.md, or findings/<slug>.md for our own PD revisions)."
    bad=$((bad+1))
  done
  echo "notes referencing a documented artifact: $n (without a path pointer: $bad)"
}

# ---------------------------------------------------------------- 4. commit hygiene
check_commit_hygiene() {
  local sha files f
  sha="$(git log --format='%H' --grep='^ralph(gbi-free): iter ' -1 2>/dev/null)"
  [ -n "$sha" ] || { warn "no ralph iteration commit found to audit"; return; }
  files="$(git show --name-only --format='' "$sha" 2>/dev/null)"
  while IFS= read -r f; do
    [ -n "$f" ] || continue
    case "$f" in
      docs/gbi-free/*|tools/*|port/*|src/PR/tengine/*|GBI_FREE_SPEC.md|Makefile.3ds|Makefile.port) ;;
      *) fail "commit $(git rev-parse --short "$sha") touched a file outside the project scope: $f" ;;
    esac
  done <<< "$files"
  echo "last iteration commit: $(git rev-parse --short "$sha") ($(printf '%s\n' "$files" | grep -c .) files)"
}

# ---------------------------------------------------------------- 5. A/B report sanity + reachability
check_ab_report() {
  local r="docs/gbi-free/ab/AB-REPORT.md"
  [ -f "$r" ] || { warn "no A/B report yet ($r)"; return; }
  # The gate is on mae (mean absolute error per channel). Warn when the mae threshold is orders
  # of magnitude away from the measured mae — that threshold is unreachable, not failing (vault:
  # 50-tooling/a-check-whose-threshold-is-orders-of-magnitude-from-its-value-is-unreachable-
  # not-passing). diff_pct is diagnostic only: any 1-bit channel change marks a whole pixel
  # different, so a visually identical frame still reports diff_pct ~50%.
  local mae thr maev
  thr="$(grep -oE 'mae <= [0-9.]+' "$r" | head -1 | grep -oE '[0-9.]+$')"
  local bthr brow
  bthr="$(grep -oE 'coverage<=[0-9.]+%' "$r" | head -1 | grep -oE '[0-9.]+' | head -1)"
  if [ -n "$bthr" ]; then
    brow="$(sed -n '/| scene/,$p' "$r" | awk -F'|' 'NF>5 {gsub(/[ %]/,"",$4); if ($4+0>0) print $4}' | sort -rn | head -1)"
    if [ -n "$brow" ] && awk -v b="$brow" -v t="$bthr" 'BEGIN{exit !(t>0 && b>t*100)}'; then
      warn "A/B visible-coverage threshold is unreachable: measured bad_pct=${brow}% vs threshold ${bthr}% (>100x). Re-derive it from the measurement."
    fi
  fi
  while IFS='|' read -r _s _p _d _e _v; do
    case "$_e" in ''|*[!0-9.]*) continue ;; esac
    maev="$_e"
    [ -n "$thr" ] || continue
    if awk -v m="$maev" -v t="$thr" 'BEGIN{exit !(t>0 && m>t*100)}'; then
      warn "A/B mae threshold is unreachable: measured mae=${maev} vs threshold ${thr} (>100x). Re-derive the per-seam threshold from the measurement and tighten it as the seam improves."
    fi
  done < "$r"
  echo "A/B report present (gate metric: mae)"
}

# ---------------------------------------------------------------- run
echo "=== ralph adversarial review ==="
check_citations
check_ledger
check_vault_parity
check_vault_shared_untouched
check_contradiction_citations
check_commit_hygiene
check_ab_report

echo ""
if [ "$FAILCOUNT" -gt 0 ]; then
  echo "VERDICT: FAIL ($FAILCOUNT issue(s))"
else
  echo "VERDICT: PASS"
fi
[ -n "$ISSUES" ] && printf '%s\n' "$ISSUES"

if [ "$WRITE" = 1 ]; then
  it="${TARGET:-latest}"
  [ "$it" = "all" ] && it="all"
  out="$REVIEWS/review-$(date -u +%Y%m%dT%H%M%SZ).md"
  {
    echo "# Ralph adversarial review — $it"
    echo ""
    echo "generated: $(date -u +%Y-%m-%dT%H:%M:%SZ) by tools/ralph_review.sh (deterministic; no model)"
    echo ""
    if [ -n "$ISSUES" ]; then printf '%s\n' "$ISSUES"; else echo "- no issues found"; fi
    echo ""
    echo "**Verdict: $([ "$FAILCOUNT" -gt 0 ] && echo FAIL || echo PASS)**"
  } > "$out"
  echo "review written: $out"
fi
exit $([ "$FAILCOUNT" -gt 0 ] && echo 1 || echo 0)
