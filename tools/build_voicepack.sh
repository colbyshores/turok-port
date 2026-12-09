#!/usr/bin/env bash
# build_voicepack.sh - build and verify the voice pack from the retail ROM.
#
#   tools/build_voicepack.sh --bin <turok> [--out DIR]
#
# 1. runs the headless host build with TUROK_WAVEDUMP, which loads both sound banks through the game's
#    own loader and writes every wave, decoded exactly as the N64 decode, to DIR/dump
#    (needs the GFX=egl build: the game boots far enough to run initAudio);
# 2. tools/mkvoicepack.c encodes them as DSP-ADPCM into DIR/voices.pak (format: port/include/turok_voicepack.h);
# 3. it decodes the pack back and reports SNR and loop-seam error per wave in DIR/report.tsv.
#
# DIR defaults to ./voicepack (git-ignored). The pack comes from the owner's ROM: never commit it.
set -eu
cd "$(dirname "$0")/.."
ROOT="$(pwd)"
BIN="" OUT="$ROOT/voicepack"
while [ $# -gt 0 ]; do
  case "$1" in
    --bin) BIN="$2"; shift 2 ;;
    --out) OUT="$2"; shift 2 ;;
    -h|--help) sed -n '2,13p' "$0"; exit 0 ;;
    *) echo "unknown arg: $1" >&2; exit 2 ;;
  esac
done
[ -x "$BIN" ] || { echo "build_voicepack: pass the host binary with --bin <turok>" >&2; exit 1; }
ROM="${ROM:-$ROOT/baserom.us.v12.z64}"
[ -f "$ROM" ] || { echo "build_voicepack: ROM not found: $ROM" >&2; exit 1; }

mkdir -p "$OUT"
TOOL="$OUT/mkvoicepack"
gcc -O2 -Wall -Wextra -o "$TOOL" tools/mkvoicepack.c -lm

rm -rf "$OUT/dump"
env -u DISPLAY TUROK_ROM="$ROM" TUROK_CARTDATA="$ROOT/src/PR/cartdata.dat" TUROK_WARP=0 \
    TUROK_WAVEDUMP="$OUT/dump" "$BIN" 2>&1 | grep '^\[wavedump\]'
"$TOOL" build "$OUT/dump" "$OUT/voices.pak"
"$TOOL" check "$OUT/dump" "$OUT/voices.pak" "$OUT/report.tsv"
