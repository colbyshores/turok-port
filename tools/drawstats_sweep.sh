#!/bin/bash
# drawstats_sweep.sh -- host draw load (draws, dynamic draws, dyn verts per frame) of warps under a
# scripted input. Prints one summary line per warp. Used to pick the real-play benchmark warps
# (docs/PERF_O3DS_60FPS_PLAN.md section 0.6).
#
#   TUROK_BIN=/tmp/x/turok tools/drawstats_sweep.sh 2000 7999 3903
#   FRAMES=1200 FAKE=7 SKIP=100 tools/drawstats_sweep.sh 1000 2000 3000
#
# Environment: TUROK_BIN (headless GFX=egl build), FRAMES [500], FAKE [7], SKIP [100: leading
# presents dropped as level-load settle], OUT [/tmp/drawstats_sweep]. Each run is deterministic
# (fps 0, tick 0): the same binary prints the same per-frame lines.
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=${TUROK_BIN:-/tmp/turok_build/turok}
FRAMES=${FRAMES:-500}; FAKE=${FAKE:-7}; SKIP=${SKIP:-100}; OUT=${OUT:-/tmp/drawstats_sweep}
[ -x "$BIN" ] || { echo "drawstats_sweep: no binary at $BIN (set TUROK_BIN)" >&2; exit 2; }
mkdir -p "$OUT"
for w in "$@"; do
	env -u DISPLAY TUROK_CARTDATA="$ROOT/src/PR/cartdata.dat" TUROK_ROM="$ROOT/baserom.us.v12.z64" \
		TUROK_WIN_W=640 TUROK_WIN_H=480 TUROK_FPS=0 TUROK_TICK_FPS=0 TUROK_PAK="$OUT/p$w.pak" \
		TUROK_DRAWSTATS=1 TUROK_WARP="$w" TUROK_FAKEINPUT="$FAKE" TUROK_MAX_FRAMES="$FRAMES" \
		timeout 120 "$BIN" 2>&1 >/dev/null | grep -a '^\[drawstats\]' > "$OUT/ds$w.txt"
	python3 - "$w" "$OUT/ds$w.txt" "$SKIP" <<'PY'
import re, sys
w, path, skip = sys.argv[1], sys.argv[2], int(sys.argv[3])
rows = [tuple(map(int, re.findall(r'=(\d+)', l))) for l in open(path)]
rows = [r for r in rows if r[0] >= skip]
if not rows:
    print(f"warp {w}: no data"); sys.exit()
d = sorted(r[1] for r in rows); n = len(d)
print(f"warp {w}: n={n} draws mean={sum(d)/n:.0f} p50={d[n//2]} p95={d[int(n*.95)]} max={d[-1]} "
      f"dyn_mean={sum(r[2] for r in rows)/n:.0f} dynverts_mean={sum(r[3] for r in rows)/n:.0f} "
      f"dynverts_max={max(r[3] for r in rows)}")
PY
done
