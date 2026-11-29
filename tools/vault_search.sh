#!/usr/bin/env bash
# vault_search.sh — mine the shared knowledge base for notes relevant to the current work.
#
# WHY THIS EXISTS. The vault (/mnt/nas/Vaults/port-docs, also served by the obsidian MCP) is the
# accumulated hard-won knowledge of FIVE N64->3DS ports: Turok, Perfect Dark, Forsaken, Banjo,
# GoldenEye. It already contains:
#   * 10-projects/perfect-dark/findings/  — 93 findings from a parallel effort doing the IDENTICAL
#     N64-GBI -> native-Citro3D bypass. This is the closest thing to a solution manual for the
#     seams this branch is migrating.
#   * 30-architecture/patterns/            — 493 cross-project patterns (deliberately generic).
#   * 50-tooling/                         — tooling patterns, including ones about THIS loop and
#     its A/B metric.
# The ralph was PUBLISHING to the vault but never MINING it, so it kept re-deriving things other
# ports already paid for. Mine it BEFORE designing a seam.
#
# This script is the disk-side search (no MCP needed, so it works even when the obsidian MCP is
# unavailable). When the MCP IS available the agent may also use obsidian `search_notes`.
#
# Usage:
#   tools/vault_search.sh citro3d texenv          # search titles + content for terms
#   tools/vault_search.sh "stereo replay"         # quoted phrase
#   tools/vault_search.sh --list 30-architecture/patterns citro   # list filenames matching
#   tools/vault_search.sh --dir 10-projects/perfect-dark/findings native draw
#
# Options:
#   --limit N     max notes to print (default 12)
#   --dir PATH    restrict to a vault subdirectory (repeatable)
#   --list        list matching note PATHS only (no content), for quick triage
#   --json        machine-readable output
set -u
VAULT="${RALPH_VAULT:-/mnt/nas/Vaults/port-docs}"
LIMIT=12
LIST=0
JSON=0
DIRS=()
QUERY=""

while [ $# -gt 0 ]; do
  case "$1" in
    --limit) LIMIT="$2"; shift 2 ;;
    --dir) DIRS+=("$2"); shift 2 ;;
    --list) LIST=1; shift ;;
    --json) JSON=1; shift ;;
    -h|--help) sed -n '2,30p' "$0"; exit 0 ;;
    *) QUERY="$QUERY $1"; shift ;;
  esac
done
QUERY="$(printf '%s' "$QUERY" | sed 's/^ *//; s/ *$//')"
[ -n "$QUERY" ] || { echo "vault_search: give at least one search term" >&2; exit 2; }
[ -d "$VAULT" ] || { echo "vault_search: vault not found: $VAULT" >&2; exit 2; }

# Default search space: the corpora that matter for this project.
if [ ${#DIRS[@]} -eq 0 ]; then
  DIRS=(10-projects/perfect-dark/findings 10-projects/turok/findings 30-architecture/patterns 50-tooling 20-runbooks)
fi

# Build the file list
FILES=""
for d in "${DIRS[@]}"; do
  [ -d "$VAULT/$d" ] && FILES="$FILES$(find "$VAULT/$d" -type f -name '*.md' 2>/dev/null)
"
done
[ -n "$FILES" ] || { echo "vault_search: no notes found under: ${DIRS[*]}" >&2; exit 2; }

# Match on filename OR content (case-insensitive), one regex from the terms.
REGEX="$(printf '%s' "$QUERY" | tr ' ' '|' | sed 's/[|]\+/|/g; s/^|//; s/|$//')"
HITS="$(printf '%s' "$FILES" | grep -v '^$' | xargs -r grep -ilE "$REGEX" 2>/dev/null | head -200)"

if [ "$LIST" = 1 ]; then
  printf '%s\n' "$HITS" | sed "s|^$VAULT/||" | head -"$LIMIT"
  exit 0
fi

if [ -z "$HITS" ]; then
  echo "vault_search: no note matches '$QUERY' under: ${DIRS[*]}"
  exit 0
fi

# Rank: more matched lines first, then cross-project patterns ahead of project-specific ones
# (patterns are deliberately generic, so they transfer).
ranked="$(printf '%s\n' "$HITS" | while IFS= read -r f; do
  [ -f "$f" ] || continue
  n="$(grep -icE "$REGEX" "$f" 2>/dev/null || echo 0)"
  rel="${f#$VAULT/}"
  case "$rel" in 30-architecture/*) prio=0 ;; 10-projects/perfect-dark/*) prio=1 ;; 50-tooling/*) prio=2 ;; *) prio=3 ;; esac
  printf '%s\t%s\t%s\t%s\n' "$prio" "$n" "$rel" "$f"
done | sort -t$'\t' -k1,1n -k2,2nr | head -"$LIMIT")"

if [ "$JSON" = 1 ]; then
  printf '['
  first=1
  while IFS=$'\t' read -r _prio _n rel f; do
    title="$(sed -n 's/^title: *//p' "$f" 2>/dev/null | head -1 | tr -d '"'"'"'')"
    [ -n "$title" ] || title="$(basename "$f" .md)"
    snippet="$(grep -iE -m1 "$REGEX" "$f" 2>/dev/null | cut -c1-180)"
    [ $first -eq 1 ] || printf ','
    first=0
    printf '{"path":"%s","title":"%s","snippet":"%s"}' "$rel" "$title" "$snippet"
  done <<< "$ranked"
  printf ']\n'
  exit 0
fi

echo "vault_search: '$QUERY' -> $(printf '%s\n' "$HITS" | grep -c .) note(s) matched under: ${DIRS[*]}"
echo ""
while IFS=$'\t' read -r _prio n rel f; do
  title="$(sed -n 's/^title: *//p' "$f" 2>/dev/null | head -1 | tr -d '"'"'"'')"
  [ -n "$title" ] || title="$(basename "$f" .md)"
  echo "=== $rel"
  echo "    $title   ($n matching line(s))"
  grep -iE -m2 "$REGEX" "$f" 2>/dev/null | cut -c1-200 | sed 's/^/    | /'
  echo ""
done <<< "$ranked"
