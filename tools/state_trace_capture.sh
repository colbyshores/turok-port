#!/bin/bash
# state_trace_capture.sh — capture the per-draw GPU state ORACLE for the golden scenes.
#
# WHY: the native path's state ownership is moving off the Fast3D interpreter (the interpreter's
# live `rsp`/`rdp` at the S2 marker). A PIXEL diff is far too coarse to verify that migration:
# the first attempt at it produced an MP that matched the interpreter's element-for-element and a
# byte-identical display list, yet the A/B went 16/16 PASS -> 0/16 PASS, because the modelview the
# native path held was ONE FRAME STALE (`gSPMatrix` is a MOVEWORD that carries the matrix's
# ADDRESS; the RSP copies the bytes at WALK time, and the game rebuilds its matrices every frame).
#
# This captures the REFERENCE side of that oracle — the state, per draw, that a native
# implementation must reproduce — for the same scenes the pixel A/B uses, so the two can be
# compared at the DRAW level rather than the PIXEL level.
#
# Usage:
#   tools/state_trace_capture.sh                 # every golden scene
#   tools/state_trace_capture.sh w0 map         # only these scenes
#   TUROK_STATETRACE_MAXLINES=5000 tools/state_trace_capture.sh w0
#
# Output: one trace per scene under docs/gbi-free/statetrace/<scene>.ref.txt, plus a manifest.
set -u
cd "$(dirname "$0")/.."

OUT_DIR="${TUROK_STATETRACE_DIR:-docs/gbi-free/statetrace}"
BIN="${TUROK_STATETRACE_BIN:-}"
ONLY="$*"

# The golden scenes (scene|startframe|maxframes|env) — kept in step with tools/golden_capture.sh's
# SCENES table, because the oracle must describe the SAME frames the pixel A/B measures.
SCENES="
w0|120|200|TUROK_WARP=0
w0-nohud|120|200|TUROK_WARP=0 TUROK_HUD=0
w2000|120|220|TUROK_WARP=2000
w6000|120|220|TUROK_WARP=6000
w8000|120|220|TUROK_WARP=8000
pause|200|300|TUROK_WARP=0 TUROK_FAKEINPUT=9
map|200|240|TUROK_WARP=0 TUROK_FAKEINPUT=10
sun|60|120|TUROK_WARP=0 TUROK_QA_SUN=1 TUROK_QA_PITCH=1.0
tint|60|120|TUROK_WARP=0 TUROK_QA_TINT=255,0,0,128
fx6000|190|210|TUROK_WARP=6000
particles|200|240|TUROK_WARP=0 TUROK_FAKEINPUT=5
fxtotrans|120|200|TUROK_WARP=0 TUROK_FXFORCE=1
fxtocolor|120|200|TUROK_WARP=0 TUROK_FXFORCE=3
fxglare|120|200|TUROK_WARP=0 TUROK_FXFORCE=7
pflame|64|90|TUROK_WARP=6000
"

if [ -z "$BIN" ]; then
    echo "[statetrace] building the reference binary (TUROK_GBI_DL=1)..."
    TUROK_GBI_DL=1 GFX=egl TUROK_OUT=/tmp/turok_statetrace_build \
        bash tools/build_port.sh release >/dev/null 2>&1 || { echo "BUILD FAILED"; exit 1; }
    BIN=/tmp/turok_statetrace_build/turok
fi
[ -x "$BIN" ] || { echo "[statetrace] no binary at $BIN"; exit 1; }

mkdir -p "$OUT_DIR"
: > "$OUT_DIR/MANIFEST.txt"

echo "$SCENES" | while IFS='|' read -r scene start maxf env; do
    [ -z "$scene" ] && continue
    if [ -n "$ONLY" ]; then
        case " $ONLY " in *" $scene "*) ;; *) continue ;; esac
    fi
    out="$OUT_DIR/$scene.ref.txt"
    echo "[statetrace] $scene -> $out"
    # env -u DISPLAY: the headless EGL path. The scene's own env (TUROK_WARP etc.) is applied.
    # shellcheck disable=SC2086
    env -u DISPLAY \
        TUROK_STATETRACE="$out" \
        TUROK_CARTDATA="$PWD/src/PR/cartdata.dat" \
        TUROK_ROM="$PWD/baserom.us.v12.z64" \
        TUROK_NATIVE=all \
        TUROK_MAX_FRAMES="$maxf" \
        $env \
        timeout 300 "$BIN" >/dev/null 2>&1
    n=$(wc -l < "$out" 2>/dev/null || echo 0)
    printf '%s\t%s\t%s\t%s\n' "$scene" "$start" "$maxf" "$n" >> "$OUT_DIR/MANIFEST.txt"
    echo "[statetrace]   $n draw record(s)"
done

echo "[statetrace] manifest:"
cat "$OUT_DIR/MANIFEST.txt"
