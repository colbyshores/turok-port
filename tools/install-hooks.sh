#!/usr/bin/env bash
# One-time setup for the reverse-engineered-code / port review automation.
# Safe to re-run. Git config is not versioned, so run this once per clone.
set -euo pipefail

cd "$(git rev-parse --show-toplevel)"

git config core.hooksPath .githooks
git config branch.master.mergeoptions --no-ff
git config branch.main.mergeoptions   --no-ff

echo "reverse-pr review automation configured:"
echo "  core.hooksPath              = $(git config --get core.hooksPath)"
echo "  branch.master.mergeoptions  = $(git config --get branch.master.mergeoptions)"
echo "  branch.main.mergeoptions    = $(git config --get branch.main.mergeoptions)"
echo
echo "The pre-merge review now runs automatically on 'git merge' into master."
echo "Bypass a single merge with:  git merge --no-verify <branch>   (or GATE_SKIP=1 git merge ...)"
