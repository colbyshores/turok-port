#!/bin/sh
# test_realstep.sh -- build and run tools/test_realstep.c (host; exit 0 = pass).
# The engine macros it checks against are extracted from the source each run, so the test follows
# CALC_FRAMERATE (tengine.c), REFRESHES_TO_FRAME_INC / FRAME_FPS / max (defs.h) and MAX (gu.h).
set -eu
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
{
	grep -E '^#define MAX\(' lib/ultralib/include/PR/gu.h
	grep -E '^#define[[:space:]]+(max\(|FRAME_FPS[[:space:]]|REFRESHES_TO_FRAME_INC\()' src/PR/tengine/defs.h
	grep -E '^#define[[:space:]]+CALC_FRAMERATE\(' src/PR/tengine/tengine.c
} > "$T/engine_macros.h"
[ "$(wc -l < "$T/engine_macros.h")" -eq 5 ] || { echo "test_realstep: macro extraction failed:"; cat "$T/engine_macros.h"; exit 2; }
${CC:-cc} -O1 -Wall -I port/include -I "$T" tools/test_realstep.c -lm -o "$T/test_realstep"
"$T/test_realstep"
