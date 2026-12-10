#!/usr/bin/env bash
# golden_capture.sh — deterministic PC headless-GL golden captures (GBI-free Phase 0.3).
#
# These frames are the PARITY ORACLE for every later renderer phase: a native-renderer change
# is only "done" when its frame matches the corresponding golden here. They are produced by the
# current (Fast3D) renderer at a fixed game state, so they must be reproducible run-to-run.
#
# ★ DETERMINISM (the whole trick — see findings/golden-capture-determinism.md):
#   Capture with TUROK_TICK_FPS=0 TUROK_FPS=0. With zero tick interval, os_shim's
#   turok_render_alpha() returns 0.0 (no real-time interpolation) and the logic steps once per
#   render frame. Any nonzero TICK_FPS makes the interpolation alpha a wall-clock function, so the
#   SAME command produces a DIFFERENT image every run. With TICK=0 the frames are bit-identical
#   across runs (verified: repeated md5 of the raw pixels is stable).
#
# ★ QA HOOKS the pause/map/sun/tint scenes need (capture-only instrumentation, present in the
#   working tree — see the finding for the exact diff):
#     input.c   : TUROK_FAKEINPUT=9 (pause) / =10 (stable map)
#     camera.c  : TUROK_QA_YAW / TUROK_QA_PITCH  (aim the render camera)
#     tengine.c : TUROK_QA_SUN=1, TUROK_QA_TINT="r,g,b,a"
#     introcam.c: TUROK_FRONTENDLOG=1 (permanent: front-end stage/mode trace, + TUROK_MODELOG)
#     sched.c   : CSunFrameData__RDPComplete on the finished last task (else the sun never draws)
#   The warp scenes need only already-committed hooks (TUROK_WARP / TUROK_HUD).
#
# Usage:
#   tools/golden_capture.sh                    # build GFX=egl then capture all scenes
#   tools/golden_capture.sh --no-build         # reuse $TUROK_OUT/turok if present
#   tools/golden_capture.sh --bin /path/turok  # use a specific binary (skips build)
#   tools/golden_capture.sh --out DIR          # target dir (default docs/gbi-free/golden)
#   tools/golden_capture.sh --only w0,sun      # capture a subset
#   ROM=/path/other.z64 tools/golden_capture.sh
#
# Requires: the retail ROM at ./baserom.us.v12.z64 (Path B), src/PR/cartdata.dat, a GPU render
# node (EGL/GBM, no X server), and ImageMagick `convert` (to re-encode stored PNGs ~3.5x smaller).
set -u
cd "$(dirname "$0")/.."
ROOT="$(pwd)"

OUT_DIR="docs/gbi-free/golden"
TUROK_OUT="${TUROK_OUT:-/tmp/turok_golden_build}"
BIN=""
DO_BUILD=1
ONLY=""
W=640 H=480

while [ $# -gt 0 ]; do
  case "$1" in
    --no-build) DO_BUILD=0; shift ;;
    --bin) BIN="$2"; shift 2 ;;
    --out) OUT_DIR="$2"; shift 2 ;;
    --only) ONLY="$2"; shift 2 ;;
    --size) W="${2%x*}"; H="${2#*x}"; shift 2 ;;
    -h|--help) sed -n '2,40p' "$0"; exit 0 ;;
    *) echo "unknown arg: $1" >&2; exit 2 ;;
  esac
done

ROM="${ROM:-$ROOT/baserom.us.v12.z64}"
[ -f "$ROM" ] || { echo "golden: ROM not found: $ROM (set ROM=...)" >&2; exit 1; }
CARTDATA="$ROOT/src/PR/cartdata.dat"
[ -f "$CARTDATA" ] || { echo "golden: cartdata.dat not found" >&2; exit 1; }
# The settings the committed goldens were captured with (drawdist 3 is the one that changes the image).
# Pinned so the result does not depend on whatever turok.cfg sits in the repo root; the game only reads it.
export TUROK_CFG="${TUROK_CFG:-$ROOT/docs/gbi-free/golden/capture.cfg}"
[ -f "$TUROK_CFG" ] || { echo "golden: capture config not found: $TUROK_CFG" >&2; exit 1; }

if [ -z "$BIN" ]; then
  BIN="$TUROK_OUT/turok"
  if [ "$DO_BUILD" = 1 ]; then
    echo "golden: building GFX=egl -> $TUROK_OUT ..."
    GFX=egl TUROK_OUT="$TUROK_OUT" bash tools/build_port.sh release >/tmp/golden_build.log 2>&1 \
      || { echo "golden: BUILD FAILED:"; tail -15 /tmp/golden_build.log; exit 1; }
  fi
fi
[ -x "$BIN" ] || { echo "golden: binary not found/executable: $BIN" >&2; exit 1; }

mkdir -p "$OUT_DIR"
MAN="$OUT_DIR/MANIFEST.md"

# ★ `--only` must NOT destroy the manifest. The manifest is rewritten from scratch below (one row
# per CAPTURED scene), so a subset capture used to leave a one-row manifest that silently dropped
# every other scene's row (observed: a `--only fx6000` run reduced it to a single line). Snapshot the
# existing scene rows BEFORE the truncation and append the ones this run does not re-capture.
OLD_ROWS=""
if [ -n "$ONLY" ] && [ -f "$MAN" ]; then
  OLD_ROWS="$(grep -E '^\| [A-Za-z0-9_-]+ \| [A-Za-z0-9_.-]+\.png \|' "$MAN")"
fi

: > "$MAN"

# scene table: name | capture_frame | max_frames | extra env (space-separated K=V, may be empty)
# frames chosen so a) the level is fully loaded, b) the feature is on screen, c) the state is settled.
#
# ★ `pflame` is the SEAM-OWNERSHIP scene for S8 (particle billboards), and it exists because the
# `particles` scene is VACUOUS for S8. Measured with the frame-gated `[dyn]` census (TUROK_NATIVE_DYNFRAME):
# every particle draw at warp 0/3000/5000 sits 450-3000 units from the camera (zw 0.983..0.9999) and lands
# BEHIND the world geometry at its own pixels, so the billboard paints nothing in EITHER arm — and the
# ablation `TUROK_NATIVE=all` vs `all-minus-s8` on that scene is 0 differing pixels. At warp 6000 frame 64 a
# billboard owns a real 25x15 px patch and the same ablation moves 73 px, so this scene CAN falsify the seam.
# See findings/s8-particle-oracle-was-vacuous.md.
#
# `fx6000` is the SEAM-OWNERSHIP scene for S9 (FX swooshes, src/PR/tengine/fx.c CFxSystem__DrawSwoosh):
# at warp 6000 the Campaigner's hand ribbon rasterises from ~frame 170 and owns ~0.22% of the frame at
# 190 (verified with TUROK_NATIVE_FXTINT=1, which flattens the ribbon to magenta — the dynamic-draw
# analogue of TUROK_NATIVE_IDBUF). Without a scene where a seam's geometry actually lands on pixels,
# its A/B is VACUOUS: an arm that draws nothing is also byte-identical to the reference (vault
# 30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md).
#
# `fxtotrans` / `fxtocolor` / `fxglare` are the P2 acceptance scenes for `fx_mode`
# (to-transparent / to-color / glare — the three the spec names). Those modes cannot be reached
# headlessly from live game state: `TUROK_NATIVE_FXLOG=1` reports ZERO fx sections at warps
# 0..8000 over 200 frames, because no enemy melts/freezes/glows in view on a scripted run. So
# `TUROK_FXFORCE=<FXMODE_*>` (src/PR/tengine/geometry.c, PLATFORM_PORT, capture-only) forces ONE
# mode onto every world section. It changes the SCENE for BOTH arms of an A/B and never one
# renderer — which is exactly what makes the fx prim/env publication measurable rather than
# asserted (findings/s2-fx-mode-prim-env-publication.md).
# ★ `pause` captures FRAME 200, not 90 (iter 312). At 90 the pause overlay is not up yet: that
# frame was measured BYTE-IDENTICAL (mae 0.0000, 0 differing pixels) to the same frame with no
# fake input at all, so the scene was a plain world frame and every `pause` A/B row measured the
# world, not the menu. At 200 the menu is up (mae 15.83 / 42.2 % of pixels differ from the
# no-input frame) and the selection bar owns 2.33 % bad_pct of the frame (TUROK_BARALPHA lever).
# See docs/gbi-free/findings/the-pause-golden-scene-was-a-world-frame.md.
# `title` is the SEAM-OWNERSHIP scene for S14 (title / attract front-end). It is the ONLY scene
# that boots the REAL front-end: with no TUROK_WARP the engine takes its normal MODE_RESETGAME path
# -> legal screen -> Acclaim/Iggy/bow intros -> zoom-to-logo -> MODE_TITLE (the title menu drawn by
# CPause__Draw on top of the logo level). That path could not be captured before because
# CCamera__Update early-returned whenever m_pPlayer was NULL (camera.c), and the intro camera code
# is what ENDS each stage (introcam.c CCamera__Code_INTRO_ZOOM_TO_LOGO sets MODE_TITLE) — so the
# front-end froze at the final zoom and MODE_TITLE was never reached. Frame 1500 is ~400 render
# frames after MODE_TITLE is entered (title starts ~1110) and well before the 20 s attract demo
# hands off (~1910), so the capture is the title screen itself, not the demo. See
# findings/s14-the-front-end-never-reached-mode-title.md.
# ★ The MENU on top of the logo needs a SECOND fix, or this scene A/Bs vacuously (the logo renders
# but nothing from CPause__Draw does): the scheduler's OS_SC_RETRACE_MSG was never delivered in the
# port, so the game's retrace handler (tengine.c:3829) ran once per PROCESS instead of once per
# frame — m_ModeTime never advanced, MODE_TITLE's one-shot CPause__Construct never ran, and the
# title menu therefore never existed. sched.c scSendCommand now posts the retrace to every
# scheduler client on each presented LAST_TASK, matching __scHandleRetrace (sched.c:464). Verified
# by probing the menu: font-colour px 0 -> 296 in this frame.
SCENES="
title|1500|1600|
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

# is $1 in the comma list $ONLY?  (empty ONLY = all)
want() { [ -z "$ONLY" ] && return 0; case ",$ONLY," in *",$1,"*) return 0 ;; esac; return 1; }

echo "# GBI-free golden captures" > "$MAN"
echo "" >> "$MAN"
echo "> Deterministic PC headless-GL references (Fast3D renderer) for renderer-parity checks." >> "$MAN"
echo "> Regenerate with \`tools/golden_capture.sh\` (TICK=0/FPS=0 => no real-time interpolation)." >> "$MAN"
echo "" >> "$MAN"
echo "resolution: ${W}x${H}   ROM: $(basename "$ROM")   config: $(basename "$TUROK_CFG")" >> "$MAN"
echo "" >> "$MAN"
echo "| scene | file | capture frame | env | pixel-sha256 |" >> "$MAN"
echo "|---|---|---|---|---|" >> "$MAN"

n=0
printf '%s' "$SCENES" | while IFS='|' read -r name frame maxf env; do
  [ -n "$name" ] || continue
  want "$name" || continue
  raw="$OUT_DIR/.$name.tmp.png"
  echo "golden: [$name] frame=$frame ${env}"
  # shellcheck disable=SC2086
  env -u DISPLAY TUROK_CARTDATA="$CARTDATA" TUROK_ROM="$ROM" \
      TUROK_WIN_W="$W" TUROK_WIN_H="$H" \
      TUROK_FPS=0 TUROK_TICK_FPS=0 \
      TUROK_MAX_FRAMES="$maxf" TUROK_CAPTURE_FRAME="$frame" TUROK_CAPTURE_PATH="$raw" \
      $env timeout 200 "$BIN" >/dev/null 2>&1
  if [ ! -s "$raw" ]; then echo "golden: [$name] FAILED (no image)" >&2; continue; fi
  sig="$(convert "$raw" -format '%#' info: 2>/dev/null)"
  final="$OUT_DIR/$name.png"
  if command -v convert >/dev/null 2>&1; then
    convert "$raw" -strip -define png:compression-level=9 "$final" 2>/dev/null || mv "$raw" "$final"
    rm -f "$raw"
  else
    mv "$raw" "$final"
  fi
  printf '| %s | %s | %s | `%s` | `%s` |\n' "$name" "$name.png" "$frame" "$env" "$sig" >> "$MAN"
  n=$((n+1))
done

if [ -n "$OLD_ROWS" ]; then
  printf '%s\n' "$OLD_ROWS" | while IFS= read -r row; do
    [ -n "$row" ] || continue
    nm="${row#| }"; nm="${nm%% |*}"
    grep -q "^| $nm |" "$MAN" || printf '%s\n' "$row" >> "$MAN"
  done
fi

echo "golden: wrote captures to $OUT_DIR ($(ls "$OUT_DIR"/*.png 2>/dev/null | wc -l | tr -d ' ') png)"
