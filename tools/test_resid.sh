#!/bin/sh
# test_resid.sh -- build and run tools/test_resid.c against port/src/tgfx_resid.c (host; exit 0 = pass).
set -eu
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
${CC:-cc} -O1 -Wall -Wextra -I port/include tools/test_resid.c port/src/tgfx_resid.c -o "$T/test_resid"
"$T/test_resid"
