#!/bin/bash
# bake_gate.sh — Phase 5b equality gate (texture half), as ONE command.
#
# The acceptance sentence for Phase 5b is "must match PC runtime path byte for byte". Two
# separate instruments make that measurable — `tools/bake_3ds.py --emit` (the offline decode)
# and `TUROK_BAKE_DUMP=<dir>` in `src/PR/tengine/textload.c` (the runtime's own decode) — and
# `tools/bake_check.py` compares them. This script is the gate around that recipe, because a
# recipe in prose is a measurement, not a gate (findings/p5-acceptance-the-native-only-artifact-
# is-built-gated-and-boots.md makes the same point about the Fast3D link census).
#
# It bakes, dumps a fixed set of warps, compares, and exits non-zero on any byte mismatch or on
# any runtime-decoded texture the bake cannot serve.
#
#   tools/bake_gate.sh                 # bake + dump + compare (default: warps 0 2000 3000 6000 8000)
#   tools/bake_gate.sh --reuse-bake    # keep an existing WORK/tex.* (skip the ~15 s bake)
#   tools/bake_gate.sh --mesh          # the MESH half instead (--emit-mesh / TUROK_BAKE_MESH_DUMP)
#
# Environment:
#   TUROK_BIN    the headless (GFX=egl) PC binary   [default /tmp/turok_ralph/turok]
#   TUROK_ROM    the retail cartridge               [default baserom.us.v12.z64]
#   BAKE_GATE_WARPS   warps to dump                 [default "0 2000 3000 6000 8000"]
#   BAKE_GATE_FRAMES  frames per warp               [default 50]
#   BAKE_GATE_DIR     work dir                      [default /tmp/bake_gate]
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=${TUROK_BIN:-/tmp/turok_ralph/turok}
ROM=${TUROK_ROM:-$ROOT/baserom.us.v12.z64}
WARPS=${BAKE_GATE_WARPS:-0 2000 3000 6000 8000}
FRAMES=${BAKE_GATE_FRAMES:-50}
WORK=${BAKE_GATE_DIR:-/tmp/bake_gate}
REUSE=0
MESH=0
for a in "$@"; do
	[ "$a" = "--reuse-bake" ] && REUSE=1
	[ "$a" = "--mesh" ] && MESH=1
done

fail() { echo "bake_gate: $*" >&2; exit 2; }
[ -x "$BIN" ] || fail "no executable at $BIN — build one with 'GFX=egl tools/build_port.sh' or set TUROK_BIN"
[ -f "$ROM" ] || fail "no cartridge at $ROM — set TUROK_ROM"

mkdir -p "$WORK" || fail "cannot create $WORK"
if [ $MESH = 1 ]; then
	BAKE=$WORK/mesh
	DUMP=$WORK/meshdump
	DUMPVAR=TUROK_BAKE_MESH_DUMP
	CHECK="--mesh"
else
	BAKE=$WORK/tex
	DUMP=$WORK/dump
	DUMPVAR=TUROK_BAKE_DUMP
	CHECK=""
fi

echo "[bake_gate] bake      -> $BAKE"
if [ $REUSE = 1 ] && [ -f "$BAKE.idx" ] && [ -f "$BAKE.bin" ]; then
	echo "[bake_gate] reused    $BAKE.idx ($(wc -l < "$BAKE.idx" | tr -d ' ') lines)"
else
	if [ $MESH = 1 ]; then EMIT=--emit-mesh; else EMIT=--emit; fi
	python3 "$ROOT/tools/bake_3ds.py" $EMIT "$BAKE" > "$WORK/bake.log" 2>&1 || {
		tail -20 "$WORK/bake.log" >&2; fail "bake failed (see $WORK/bake.log)"; }
	tail -1 "$WORK/bake.log"
fi

# A fresh dump directory every run: the instrument skips nothing, but a stale dump would
# silently narrow or widen the population being compared.
rm -rf "$DUMP"; mkdir -p "$DUMP"

for w in $WARPS; do
	env TUROK_NATIVE=all "$DUMPVAR"="$DUMP" TUROK_ROM="$ROM" TUROK_WARP="$w" \
		TUROK_MAX_FRAMES="$FRAMES" TUROK_FPS=0 TUROK_NOAUDIO=1 \
		timeout 300 "$BIN" > "$WORK/run_$w.log" 2>&1
	rc=$?
	[ $rc = 0 ] || fail "warp $w exited rc=$rc (see $WORK/run_$w.log)"
	echo "[bake_gate] warp $w    dumps so far: $(ls "$DUMP" | wc -l | tr -d ' ')"
done

echo "[bake_gate] compare   $DUMP vs $BAKE"
python3 "$ROOT/tools/bake_check.py" $CHECK "$DUMP" "$BAKE" | tee "$WORK/check.log"
rc=${PIPESTATUS[0]}
if [ $rc = 0 ]; then
	if [ $MESH = 1 ]; then
		echo "[bake_gate] PASS      every runtime-built section mesh matches the bake (shade masked)"
	else
		echo "[bake_gate] PASS      every runtime-decoded texture is in the bake and byte-identical"
	fi
else
	echo "[bake_gate] FAIL      see $WORK/check.log"
fi
exit $rc
