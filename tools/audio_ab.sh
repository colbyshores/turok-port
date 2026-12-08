#!/usr/bin/env bash
# audio_ab.sh - A/B the voice backend against the software Acmd mixer on headless scenes.
#
#   tools/audio_ab.sh --bin <turok> --pack <voices.pak> [--out DIR] [--frames N] [--scenes "warp:input ..."]
#
# Each scene is captured twice (audio_voices 0 and 1) with TUROK_AUDIO_LOCKSTEP=1, which makes the audio a
# pure function of the game's deterministic timeline (two captures of one engine are byte-identical), then
# tools/audio_ab.py compares the pair: overall level, per-window level, per-band level. Scenes are
# "<warp>:<fakeinput>": fakeinput 7 = patrol, 5 = forward + fire. Needs the retail ROM and the voice pack
# (tools/build_voicepack.sh); the captures are written to DIR and are not for committing.
set -u
cd "$(dirname "$0")/.."
ROOT="$(pwd)"
BIN="" PACK="" OUT="/tmp/audio_ab" FRAMES=900 MAXDB=0.5
SCENES="0:7 2000:7 4000:7 6000:7 8000:7 0:5 2000:5 4000:5 6000:5 8000:5"
while [ $# -gt 0 ]; do
  case "$1" in
    --bin) BIN="$2"; shift 2 ;;
    --pack) PACK="$2"; shift 2 ;;
    --out) OUT="$2"; shift 2 ;;
    --frames) FRAMES="$2"; shift 2 ;;
    --scenes) SCENES="$2"; shift 2 ;;
    --max-db) MAXDB="$2"; shift 2 ;;
    -h|--help) sed -n '2,11p' "$0"; exit 0 ;;
    *) echo "unknown arg: $1" >&2; exit 2 ;;
  esac
done
[ -x "$BIN" ] && [ -f "$PACK" ] || { echo "audio_ab: need --bin <turok> and --pack <voices.pak>" >&2; exit 1; }
mkdir -p "$OUT"

capture() {   # warp input voices wav
  printf 'audio_voices %s\n' "$3" > "$4.cfg"
  env -u DISPLAY TUROK_ROM="$ROOT/baserom.us.v12.z64" TUROK_CARTDATA="$ROOT/src/PR/cartdata.dat" \
      TUROK_WARP="$1" TUROK_FAKEINPUT="$2" TUROK_MAX_FRAMES="$FRAMES" TUROK_FPS=0 TUROK_TICK_FPS=0 \
      TUROK_AUDIO_LOCKSTEP=1 TUROK_AUDIO_WAV="$4" TUROK_VOICEPACK="$PACK" TUROK_CFG="$4.cfg" \
      timeout 300 "$BIN" > "${4%.wav}.log" 2>&1
}

for s in $SCENES; do
  w="${s%%:*}" i="${s##*:}"
  capture "$w" "$i" 0 "$OUT/w${w}_i${i}_mixer.wav" &
  capture "$w" "$i" 1 "$OUT/w${w}_i${i}_voices.wav" &
  wait
done

rc=0
for s in $SCENES; do
  w="${s%%:*}" i="${s##*:}"
  grep -q "synthesizer drives voices" "$OUT/w${w}_i${i}_voices.log" || { echo "scene $s: voice mode did not engage" >&2; rc=1; }
  echo "== warp $w fakeinput $i"
  python3 tools/audio_ab.py "$OUT/w${w}_i${i}_mixer.wav" "$OUT/w${w}_i${i}_voices.wav" --max-db "$MAXDB" || rc=1
done
exit $rc
