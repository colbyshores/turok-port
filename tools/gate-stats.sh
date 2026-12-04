#!/usr/bin/env bash
# Usage/bypass visibility for the reverse-pr review gate.
#
# The gate (manual: reverse-pr-gate.sh, auto: reverse-pr-merge-hook.sh) logs
# every run under .claude/logs/. Neither script can see 'git merge --no-verify'
# bypasses (git skips the hook entirely before our code runs) or GATE_SKIP=1
# runs (the hook exits before creating a log file) — this report says so
# explicitly rather than implying the log count is the full picture.
#
# Usage: tools/gate-stats.sh

set -euo pipefail

REPO_ROOT="$(git rev-parse --show-toplevel)"
LOG_DIR="$REPO_ROOT/.claude/logs"

if [[ ! -d "$LOG_DIR" ]]; then
  echo "no logs yet: $LOG_DIR does not exist (gate has never run)."
  exit 0
fi

shopt -s nullglob
MANUAL_LOGS=("$LOG_DIR"/reverse-pr-gate-*.log)
MERGE_LOGS=("$LOG_DIR"/reverse-pr-merge-*.log)
shopt -u nullglob

count_verdict() {
  local verdict="$1"; shift
  local n=0
  for f in "$@"; do
    if grep -q "^GATE_VERDICT: ${verdict}\$" "$f" 2>/dev/null; then
      n=$((n + 1))
    fi
  done
  echo "$n"
}

count_no_verdict() {
  local n=0
  for f in "$@"; do
    if ! grep -q '^GATE_VERDICT:' "$f" 2>/dev/null; then
      n=$((n + 1))
    fi
  done
  echo "$n"
}

report() {
  local label="$1"; shift
  local files=("$@")
  local total=${#files[@]}
  echo "-- $label ($total run(s) logged) --"
  if [[ "$total" -eq 0 ]]; then
    echo "  (none)"
    return
  fi
  echo "  PASS:      $(count_verdict PASS "${files[@]}")"
  echo "  FAIL:      $(count_verdict FAIL "${files[@]}")"
  echo "  UNCERTAIN: $(count_verdict UNCERTAIN "${files[@]}")"
  echo "  no verdict (tooling error / crash): $(count_no_verdict "${files[@]}")"
  echo "  most recent: $(basename "$(ls -t "${files[@]}" | head -n1)")"
}

report "manual gate (reverse-pr-gate.sh)" "${MANUAL_LOGS[@]}"
echo
report "auto merge gate (pre-merge-commit hook)" "${MERGE_LOGS[@]}"
echo
echo "NOTE: this only counts runs that produced a log file. It cannot see:"
echo "  - 'git merge --no-verify' (git skips the hook before it runs at all)"
echo "  - GATE_SKIP=1 runs (the hook exits before opening a log file)"
echo "If merges are landing on master with no corresponding log entry here,"
echo "that gap is exactly those two bypass paths — not a bug in this report."
