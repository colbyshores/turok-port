#!/usr/bin/env bash
# dettick_ab.sh A B — deterministic render-only-frame A/B (perf item 2, DETTICK).
#
# Runs binaries A and B for 600 presents (frame 599 captured, then exit) with TUROK_TICK_DIV=2 (logic tick on every 2nd present,
# render interpolation alpha = k/2, NO wall clock anywhere), warps 0 / 2000 / 6000, TUROK_STATEHASH=1.
# Diffs (1) the [statehash] stream (player pos/yaw, RNG seed, game_frame_number, every instance's
# pos/yaw/health, one CRC32 per logic tick) and (2) one captured frame per warp (an ODD present, i.e.
# a render-only frame, so the interpolated image is what is compared). Exit 0 = identical, 1 = differ.
#
#   tools/dettick_ab.sh /tmp/base/turok /tmp/new/turok
#   DIV=3 PRESENTS=900 CAPTURE=898 WARPS="0 2000" OUT=/tmp/dt tools/dettick_ab.sh A B
#
# Both binaries must be GFX=egl builds. Use A == B twice to prove the mode itself is deterministic.
set -u
cd "$(dirname "$0")/.."
ROOT="$(pwd)"
[ $# -eq 2 ] || { sed -n 2,13p "$0"; exit 2; }
A="$1"; B="$2"
[ -x "$A" ] && [ -x "$B" ] || { echo "dettick: binary not executable" >&2; exit 2; }
DIV="${DIV:-2}"; PRESENTS="${PRESENTS:-600}"; CAPTURE="${CAPTURE:-$((PRESENTS-1))}"
WARPS="${WARPS:-0 2000 6000}"
OUT="${OUT:-$(mktemp -d /tmp/dettick.XXXXXX)}"
ROM="${ROM:-$ROOT/baserom.us.v12.z64}"; CARTDATA="$ROOT/src/PR/cartdata.dat"
mkdir -p "$OUT"
status=0

run() {   # bin warp tag
  local bin="$1" w="$2" tag="$3"
  env -u DISPLAY TUROK_CARTDATA="$CARTDATA" TUROK_ROM="$ROM" TUROK_WIN_W=640 TUROK_WIN_H=480 \
      TUROK_FPS=0 TUROK_TICK_FPS=0 TUROK_TICK_DIV="$DIV" TUROK_STATEHASH=1 TUROK_WARP="$w" \
      TUROK_PAK="$OUT/$tag.pak" \
      TUROK_MAX_FRAMES="$((PRESENTS+20))" TUROK_CAPTURE_FRAME="$CAPTURE" TUROK_CAPTURE_PATH="$OUT/$tag.png" \
      timeout 300 "$bin" 2>&1 >/dev/null | grep '^\[statehash\]' > "$OUT/$tag.hash"
}

for w in $WARPS; do
  run "$A" "$w" "w$w.A"; run "$B" "$w" "w$w.B"
  na=$(wc -l < "$OUT/w$w.A.hash"); nb=$(wc -l < "$OUT/w$w.B.hash")
  if [ "$na" -eq 0 ] || [ "$nb" -eq 0 ]; then echo "dettick: warp $w: NO hash lines (A=$na B=$nb)"; status=1; continue; fi
  if cmp -s "$OUT/w$w.A.hash" "$OUT/w$w.B.hash"; then hs="hash=SAME($na lines)"
  else hs="hash=DIFF"; status=1
       first=$(diff "$OUT/w$w.A.hash" "$OUT/w$w.B.hash" | grep -m1 '^[<>]' || true)
       echo "dettick: warp $w first divergence: $first"; fi
  if [ ! -s "$OUT/w$w.A.png" ] || [ ! -s "$OUT/w$w.B.png" ]; then fs="frame=MISSING"; status=1
  elif cmp -s "$OUT/w$w.A.png" "$OUT/w$w.B.png"; then fs="frame=SAME"
  else fs="frame=DIFF"; status=1; fi
  echo "dettick: warp $w: $hs $fs"
done
[ $status -eq 0 ] && echo "dettick: IDENTICAL (out=$OUT)" || echo "dettick: DIFFERENT (out=$OUT)"
exit $status
