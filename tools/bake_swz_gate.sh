#!/bin/bash
# bake_swz_gate.sh — Phase 5b: the PRE-SWIZZLED payload's writer/reader contract, as ONE command.
#
# `tools/bake_3ds.py --emit-swz` (the writer) and `port/src/tgfx_texbake.c`'s swizzled reader are
# two independent implementations of one row format. Neither can assert the other; only running
# them against each other can. This gate compiles the reader's self-test
# (`-DTGFX_TEXBAKE_SELFTEST`, its `main` is inside `port/src/tgfx_texbake.c`) and compares, for
# EVERY row the tool emits, the bytes the reader copies against a direct read at the index's own
# offset — both tiers, because the 16-bit tier changes `bpp` and the format names.
#
# What it does NOT prove (do not let it stand in for the rest):
#   - that PICA agrees with the baked tile order. The order is `c3d_tile_rgba8`'s and the payload
#     is produced by a Python port of it; a wrong order round-trips through its own inverse. That
#     needs the runtime `t->tex.data` dump (Phase 5b wiring-list step 5).
#   - that the runtime ever CONSOMS a swizzled payload: no consumer is wired yet (step 3). This
#     gate is about the contract, and it is deliberately kept apart from the acceptance claim.
#
#   tools/bake_swz_gate.sh                # bake both tiers + compile + run (~45 s)
#   tools/bake_swz_gate.sh --reuse-bake   # reuse WORK/swz.* and WORK/swz16.*
#
# Environment:
#   TUROK_ROM          the retail cartridge           [default baserom.us.v12.z64]
#   BAKE_SWZ_DIR       work dir                        [default /tmp/bake_swz_gate]
#   CC                 host C compiler                 [default cc]
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
ROM=${TUROK_ROM:-$ROOT/baserom.us.v12.z64}
WORK=${BAKE_SWZ_DIR:-/tmp/bake_swz_gate}
CC=${CC:-cc}
REUSE=0
for a in "$@"; do
	[ "$a" = "--reuse-bake" ] && REUSE=1
done

fail() { echo "bake_swz_gate: $*" >&2; exit 2; }
[ -f "$ROM" ] || fail "no cartridge at $ROM — set TUROK_ROM"
mkdir -p "$WORK" || fail "cannot create $WORK"

# The self-test's `main` lives beside the reader it tests, so the binary under test and the test
# body can never drift apart.
echo "[bake_swz] compile   $WORK/check"
$CC -O2 -Wall -Wextra -DTGFX_TEXBAKE_SELFTEST -I"$ROOT/port/include" \
	"$ROOT/port/src/tgfx_texbake.c" -o "$WORK/check" || fail "self-test did not compile"
rm -f "$WORK/check.log"

for tier in rgba8 swz16; do
	BAKE=$WORK/swz
	[ $tier = swz16 ] && BAKE=$WORK/swz16
	if [ $REUSE = 1 ] && [ -f "$BAKE.tswz.idx" ] && [ -f "$BAKE.tswz.bin" ]; then
		echo "[bake_swz] reused    $BAKE.tswz.idx"
	else
		# The path must follow --emit-swz directly (it takes the value); --swz16 is a flag.
		EMIT=(--emit-swz "$BAKE")
		[ $tier = swz16 ] && EMIT+=(--swz16)
		echo "[bake_swz] bake      $tier -> $BAKE.tswz.bin"
		python3 "$ROOT/tools/bake_3ds.py" "${EMIT[@]}" --rom "$ROM" >> "$WORK/check.log" 2>&1 || {
			tail -20 "$WORK/check.log" >&2; fail "bake ($tier) failed"; }
		tail -2 "$WORK/check.log" | sed 's/^/[bake_swz]           /'
	fi
	echo "[bake_swz] reader    $tier"
	if ! "$WORK/check" "$BAKE" >> "$WORK/check.log" 2>&1; then
		tail -20 "$WORK/check.log" >&2
		fail "the reader disagrees with the tool on the $tier index (see $WORK/check.log)"
	fi
	grep -E '^rows in index|^PASS' "$WORK/check.log" | tail -2 | sed 's/^/[bake_swz]           /'
done

echo "[bake_swz] PASS      every row of both tiers survives the reader byte-identically, the"
echo "[bake_swz]           capacity is enforced in bytes, and a corrupted payload is detected"
echo "[bake_swz] NOTE      PICA's agreement with the baked tile order is NOT measured here — that"
echo "[bake_swz]           needs the runtime t->tex.data dump (wiring-list step 5)"
exit 0
