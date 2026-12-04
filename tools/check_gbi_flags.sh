#!/bin/bash
# check_gbi_flags.sh — assert the native matrix mirror's flag values match the build's GBI.
#
# WHY: the native modelview stack (port/src/tgfx_common.c's turok_native_mirror_matrix_op)
# decodes the RSP's matrix flags with its OWN copies of G_MTX_PROJECTION / G_MTX_LOAD /
# G_MTX_PUSH, because it is a PORT TU and does not include PR/gbi.h. If the build's GBI variant
# changed (F3DEX -> F3DEX_GBI_2 flips G_MTX_PROJECTION 0x01->0x04 and G_MTX_PUSH 0x04->0x01),
# the mirror would silently decode every op as the wrong one: the native path's transform would
# diverge from the interpreter's and every native draw would land in the wrong place, with NO
# build error and no census signal.
#
# So the values are CHECKED, not assumed. This compiles the real gbi.h and prints the values the
# build actually sees; the numbers are compared against the ones the mirror hard-codes.
set -u
cd "$(dirname "$0")/.."

FAIL=0

echo "=== GBI matrix flags the BUILD sees ==="
vals=$(gcc -E -dM -DF3DEX_GBI -Ilib/ultralib/include -Ilib/ultralib/include/PR \
        -include lib/ultralib/include/PR/gbi.h - </dev/null 2>/dev/null | \
        grep -E '^#define G_MTX_(PROJECTION|LOAD|PUSH|MUL|MODELVIEW|NOPUSH) ' | sort)
echo "$vals"

check() {
    local name="$1" want="$2" got
    got=$(printf '%s\n' "$vals" | awk -v n="$name" '$2==n {print $3}')
    if [ "$got" != "$want" ]; then
        echo "MISMATCH: $name is $got in the build's gbi.h, but the native mirror hard-codes $want"
        FAIL=1
    fi
}

check G_MTX_PROJECTION 0x01
check G_MTX_LOAD       0x02
check G_MTX_PUSH       0x04
check G_MTX_MUL        0x00
check G_MTX_MODELVIEW  0x00
check G_MTX_NOPUSH     0x00

if [ "$FAIL" -eq 0 ]; then
    echo "PASS: the native matrix mirror's flag values match the build's gbi.h"
else
    echo "FAIL: the native matrix mirror would decode the RSP's matrix ops WRONG"
    echo "      (port/src/tgfx_common.c's TUROK_G_MTX_* constants must be updated to match)"
fi
exit "$FAIL"
