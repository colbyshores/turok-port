#!/bin/bash
# stagehash_ab.sh -- STAGEHASH-GATE (docs/PERF_O3DS_60FPS_PLAN.md P2.4): run a base and a candidate
# host binary under the same scripted input with TUROK_STAGEHASH=1 and compare the per-frame
# [stagehash] streams. Identical stream = identical staged input to the renderer. Both binaries must
# contain the STAGEHASH line (build the base from the commit that introduced it or later).
#
#   tools/stagehash_ab.sh BASE_BIN CAND_BIN
#   WARPS="7999 2252 4008 2000 6000" FRAMES=1700 tools/stagehash_ab.sh BASE CAND
#   TICKDIV=3 tools/stagehash_ab.sh BASE CAND          # TUROK_TICK_DIV=3 arm
#   WARPS=11 FRAMES=9020 tools/stagehash_ab.sh BASE CAND   # "11" = fakeinput 11, no warp, fresh pak
#
# Environment: WARPS ["7999 2252 4008 2000"], FRAMES [300], FAKE [7], TICKDIV [unset], OUT [/tmp/stagehash_ab].
# Exit 0 when every scenario is identical, 1 on any difference, 2 on a setup error.
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BASE=${1:-}; CAND=${2:-}
[ -x "$BASE" ] && [ -x "$CAND" ] || { echo "usage: $0 BASE_BIN CAND_BIN" >&2; exit 2; }
WARPS=${WARPS:-"7999 2252 4008 2000"}; FRAMES=${FRAMES:-300}; FAKE=${FAKE:-7}
TICKDIV=${TICKDIV:-}; OUT=${OUT:-/tmp/stagehash_ab}
mkdir -p "$OUT"
rc=0
run() {   # run BIN WARP TAG
	local bin=$1 w=$2 tag=$3 fake=$FAKE; local pak="$OUT/$3.pak"
	local -a opt=(TUROK_WARP="$2")
	rm -f "$pak"
	if [ "$w" = 11 ]; then fake=11; opt=(); fi
	[ -n "$TICKDIV" ] && opt+=(TUROK_TICK_DIV="$TICKDIV")
	env -u DISPLAY "${opt[@]}" TUROK_CARTDATA="$ROOT/src/PR/cartdata.dat" TUROK_ROM="$ROOT/baserom.us.v12.z64" \
		TUROK_WIN_W=640 TUROK_WIN_H=480 TUROK_FPS=0 TUROK_TICK_FPS=0 TUROK_PAK="$pak" \
		TUROK_STAGEHASH=1 TUROK_FAKEINPUT="$fake" \
		TUROK_MAX_FRAMES="$FRAMES" timeout 600 "$bin" 2>&1 >/dev/null | grep -a '^\[stagehash\]' > "$OUT/$tag.txt"
}
for w in $WARPS; do
	run "$BASE" "$w" "base_$w"; run "$CAND" "$w" "cand_$w"
	nb=$(wc -l < "$OUT/base_$w.txt"); nc=$(wc -l < "$OUT/cand_$w.txt")
	if [ "$nb" -eq 0 ]; then echo "warp $w: base printed no [stagehash] lines"; rc=2; continue; fi
	if cmp -s "$OUT/base_$w.txt" "$OUT/cand_$w.txt"; then
		echo "warp $w: IDENTICAL ($nb frames)"
	else
		first=$(diff "$OUT/base_$w.txt" "$OUT/cand_$w.txt" | grep -a -m1 '^[<>]' | sed 's/^[<>] //')
		nd=$(diff "$OUT/base_$w.txt" "$OUT/cand_$w.txt" | grep -ac '^<')
		echo "warp $w: DIFF (base $nb lines, cand $nc, $nd base lines differ); first differing: $first"
		diff "$OUT/base_$w.txt" "$OUT/cand_$w.txt" | grep -a -m2 '^[<>]'
		[ "$rc" -eq 0 ] && rc=1
	fi
done
exit $rc
