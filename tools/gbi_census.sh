#!/bin/bash
# gbi_census.sh — count the GBI commands each game TU still emits.
#
# WHY: the P5 delete's finish line is a COUNT, not a judgement (vault pattern
# 30-architecture/patterns/deleting-an-interpreter-is-a-compile-time-gate-per-file.md):
# a file is done when the count of emitted GBI commands in the flag-OFF preprocessed
# text is ZERO. Preprocessor output, not source text, because a source-level `gSP*`
# inside a live `#if TUROK_GBI_DL` block contributes nothing to the native build.
#
# The metric counts the two shapes a GBI command takes after preprocessing
# (lib/ultralib/include/PR/gbi.h):
#   DYNAMIC  `gSP*(pkt, ...)`  ->  `_g->words.w0 = ...`     (one per command)
#   STATIC   `gsSP*(...)`      ->  a Gfx array initialiser  (`((-65 - N))` opcode)
# The `((-65 - N))` form is the SHIFTED opcode table (G_MOVEWORD = -65-3 = -68, etc.),
# so it is unique to a static GBI command.
#
# Usage:
#   tools/gbi_census.sh              # census at TUROK_GBI_DL=0 (the native build)
#   tools/gbi_census.sh 1            # census at TUROK_GBI_DL=1 (the reference arm)
#   tools/gbi_census.sh 0 --verbose  # also print the per-opcode breakdown
set -u
cd "$(dirname "$0")/.."

GBI_DL="${1:-0}"
VERBOSE="${2:-}"

DEFS="-DPLATFORM_PORT=1 -D_LANGUAGE_C=1 -D_MIPS_SZLONG=32 -DF3DEX_GBI -DN_MICRO -D_FINALROM -DNDEBUG -DSHIP_IT -DTUROK_GBI_DL=$GBI_DL"
INC="-Isrc/PR/tengine -Ilib/ultralib/include -Ilib/ultralib/include/PR -Iport/include -include port/include/turok_port.h"

total=0
dirty=0
for f in src/PR/tengine/*.c; do
  b=$(basename "$f" .c)
  [ "$b" = coll ] && continue
  txt=$(gcc -E -P $DEFS $INC -w "$f" 2>/dev/null)
  [ -z "$txt" ] && { echo "PREPROCESS-FAIL $b" >&2; continue; }
  # dynamic commands: each GBI macro writes one command word
  dyn=$(printf '%s' "$txt" | grep -c 'words\.w0 =')
  # static commands: the shifted-opcode table form, unique to a Gfx array initialiser
  sta=$(printf '%s' "$txt" | grep -cE '\(\(unsigned int\)\(\(-65 -')
  n=$((dyn + sta))
  [ "$n" -gt 0 ] && { dirty=$((dirty+1)); total=$((total+n)); }
  if [ -n "$VERBOSE" ] || [ "$n" -gt 0 ]; then
    if [ -n "$VERBOSE" ]; then
      brk=$(printf '%s' "$txt" | grep -oE '\(\(unsigned int\)\(\(-65 -[0-9]+\)\)|\(0x[0-9a-f]{2}\) & \(\(0x01 << \(8\)\) - 1\)\) << \(24\)' | grep -oE '\-65 -[0-9]+|0x[0-9a-f]{2}' | sort | uniq -c | tr '\n' ' ')
    else
      brk=""
    fi
    printf '%6d  %-18s (dyn %d / static %d) %s\n' "$n" "$b" "$dyn" "$sta" "$brk"
  fi
done

echo "---"
echo "TUROK_GBI_DL=$GBI_DL: $dirty file(s) still emit GBI commands; $total command(s) total"
[ "$GBI_DL" = "0" ] && [ "$dirty" -eq 0 ] && echo "CLEAN: no game TU emits a GBI command in the native build"
exit 0
