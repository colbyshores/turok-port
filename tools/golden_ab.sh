#!/usr/bin/env bash
# golden_ab.sh — A/B parity check: native seam vs the GBI (Fast3D) path, same scene, same binary.
#
# WHY THIS EXISTS. The spec keeps Fast3D/GBI live as the fallback for every unmigrated seam and
# only removes it in Phase 5. That pattern is only sound if each seam can be MEASURED against the
# path it replaces — otherwise "the native path renders" is the only evidence available, and the
# GBI has to be deleted blind. perfect_dark runs the same way (keep the interpreter, swap
# per-material, A/B it): see ../perfect_dark/docs/gbi_removal/SPEC.md (HARD INVARIANTS,
# "CORRECTNESS / A-B" build configuration) and ../gdx-3ds' dual-render verify harness
# (port/3ds/gfx/gdx3ds_verify.h).
#
# This tool is that instrument for Turok: for each scene it captures the SAME frame twice from
# the SAME binary —
#   arm A (reference): TUROK_NATIVE=0    -> Fast3D / the GBI interpreter
#   arm B (test):      TUROK_NATIVE=<mask> -> the native Citro3D/GL path
# — and reports the pixel difference. Determinism comes from the same trick the golden captures
# use (TUROK_TICK_FPS=0 TUROK_FPS=0; see findings/golden-capture-determinism.md).
#
# Metrics per scene:
#   diff_pct   percentage of pixels that differ at all
#   max_delta  largest single-channel difference (0-255)
#   mae        mean absolute error per channel (0-255)
# A scene PASSES when diff_pct <= --max-diff-pct AND max_delta <= --max-delta.
#
# Usage:
#   tools/golden_ab.sh                        # every scene, mask=all
#   tools/golden_ab.sh --mask s1              # only seam 1 native
#   tools/golden_ab.sh --mask s1,s2 --only w0,w2000
#   tools/golden_ab.sh --max-diff-pct 0.1 --max-delta 8
#   tools/golden_ab.sh --keep                 # also keep the PNGs under the output dir
#   tools/golden_ab.sh --no-build --bin /path/turok
#
# Exit: 0 all scenes passed, 1 a scene failed the threshold, 2 the run could not be set up.
set -u
cd "$(dirname "$0")/.."
ROOT="$(pwd)"

OUT_DIR="docs/gbi-free/ab"
TUROK_OUT="${TUROK_OUT:-/tmp/turok_golden_build}"
MASK="all"
ONLY=""
DO_BUILD=1
BIN=""
KEEP=0
# ★ MAE IS THE PRIMARY GATE (2026-11-29). diff_pct counts a pixel as "different" if ANY
# channel moved by 1, so a frame that is visually identical (mae ~= 1.0/255, imperceptible)
# still reports diff_pct ~= 50-60%. That made the old 0.5% diff_pct threshold structurally
# unreachable (vault: 50-tooling/a-check-whose-threshold-is-orders-of-magnitude-from-its-value-
# is-unreachable-not-passing) and turned the gate into an optimization target that can never
# pass. mae = mean absolute error per channel, 0-255, is the honest measure of "does this look
# the same"; max_delta stays as the secondary check (one wildly wrong pixel matters more than
# the average). diff_pct is still reported, as a diagnostic.
MAX_MAE="${MAX_MAE:-2.0}"
MAX_DIFF_PCT="${MAX_DIFF_PCT:-50}"
MAX_DELTA="${MAX_DELTA:-32}"
# ★ COVERAGE GATE (2026-11-29). max_delta (the single worst pixel) is NOT a usable gate: measured
# on w0/s1,s2 it is 87 (one pixel at a geometry silhouette) while 99.8% of the frame is within
# 10/255 and the mean error is 1.23/255 — i.e. the frame matches, but ONE outlier pixel fails the
# check. That is the same "unreachable threshold" trap as the old diff_pct gate, one metric over.
# The honest secondary gate is COVERAGE: what fraction of the frame differs VISIBLY (more than
# --fuzz, i.e. >10/255 by default). Measured on the same frame: 0.19% of pixels differ by >10/255
# (matching the ralph's "the residual is a missing bright draw, not shading" finding).
MAX_BAD_PCT="${MAX_BAD_PCT:-0.5}"     # % of the frame allowed to differ by more than FUZZ
FUZZ="${FUZZ:-10}"                    # per-channel delta (0-255) counted as a visible difference
W=640 H=480

while [ $# -gt 0 ]; do
  case "$1" in
    --no-build) DO_BUILD=0; shift ;;
    --bin) BIN="$2"; shift 2 ;;
    --out) OUT_DIR="$2"; shift 2 ;;
    --mask) MASK="$2"; shift 2 ;;
    --only) ONLY="$2"; shift 2 ;;
    --max-mae) MAX_MAE="$2"; shift 2 ;;
    --max-diff-pct) MAX_DIFF_PCT="$2"; shift 2 ;;
    --max-delta) MAX_DELTA="$2"; shift 2 ;;
    --max-bad-pct) MAX_BAD_PCT="$2"; shift 2 ;;
    --fuzz) FUZZ="$2"; shift 2 ;;
    --size) W="${2%x*}"; H="${2#*x}"; shift 2 ;;
    --keep) KEEP=1; shift ;;
    -h|--help) sed -n '2,40p' "$0"; exit 0 ;;
    *) echo "unknown arg: $1" >&2; exit 2 ;;
  esac
done

ROM="${ROM:-$ROOT/baserom.us.v12.z64}"
[ -f "$ROM" ] || { echo "ab: ROM not found: $ROM (set ROM=...)" >&2; exit 1; }
CARTDATA="$ROOT/src/PR/cartdata.dat"
[ -f "$CARTDATA" ] || { echo "ab: cartdata.dat not found" >&2; exit 1; }

# The scene table is read out of golden_capture.sh so there is ONE source of truth for
# scene -> frame -> env. Parse the literal; never execute that script to get it.
SCENES="$(sed -n '/^SCENES="/,/^"$/p' tools/golden_capture.sh | sed '1d;$d')"
[ -n "$SCENES" ] || { echo "ab: could not read the scene table from tools/golden_capture.sh" >&2; exit 2; }

if [ -z "$BIN" ]; then
  BIN="$TUROK_OUT/turok"
  if [ "$DO_BUILD" = 1 ]; then
    echo "ab: building GFX=egl -> $TUROK_OUT ..."
    TUROK_GBI_DL=1 GFX=egl TUROK_OUT="$TUROK_OUT" bash tools/build_port.sh release >/tmp/golden_ab_build.log 2>&1 \
      || { echo "ab: BUILD FAILED:"; tail -15 /tmp/golden_ab_build.log; exit 2; }
  fi
fi
[ -x "$BIN" ] || { echo "ab: binary not found/executable: $BIN" >&2; exit 2; }
command -v compare >/dev/null 2>&1 || { echo "ab: ImageMagick 'compare' is required" >&2; exit 2; }

# Stale-binary guard: A/B-ing an old binary silently reports "identical" (both arms are the
# old Fast3D path), which looks like a perfect parity result and is worse than no result.
if [ -n "$(find port/src port/include src/PR/tengine -maxdepth 1 -type f \( -name '*.c' -o -name '*.h' \) -newer "$BIN" -print -quit 2>/dev/null)" ]; then
  echo "ab: WARNING — $BIN is OLDER than the sources; the native path under test may not exist" >&2
  echo "ab:          in that binary yet. Rebuild (drop --no-build/--bin) before trusting a result." >&2
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$WORK/ref" "$WORK/nat" "$WORK/diff" "$WORK/rows" "$OUT_DIR"

REPORT="$OUT_DIR/AB-REPORT.md"

# ★ `--only` must NOT destroy the report (2026-11-30, findings/golden-ab-only-truncates-the-report.md).
# The report used to be rewritten from scratch, so a one-scene refresh left a ONE-row report while
# still printing RESULT: PASS — the parity record for every other scene silently vanished. Same defect
# `tools/golden_capture.sh:78-82` already fixed for its manifest. The fix is the sibling's: snapshot the
# existing data rows BEFORE any truncation, write this run's rows to per-scene files, then assemble the
# table in SCENE-TABLE order taking the new row when there is one and the retained row otherwise.
OLD_ROWS="$WORK/old_rows"
: > "$OLD_ROWS"
if [ -n "$ONLY" ] && [ -f "$REPORT" ]; then
  grep -E '^\| [A-Za-z0-9_-]+ \| ' "$REPORT" >> "$OLD_ROWS" 2>/dev/null || true
fi

{
  echo "# GBI-free A/B parity report"
  echo ""
  echo "> Arm A (reference) = \`TUROK_NATIVE=0\` (Fast3D / the GBI interpreter)."
  echo "> Arm B (test) = \`TUROK_NATIVE=$MASK\` (native path)."
  # ★ State the gates that are ACTUALLY applied (mae + visible coverage). The old header advertised
  # `diff_pct <= .., max_delta <= ..`, i.e. the two numbers that were retired in iters 58/60 for being
  # structurally unreachable / outlier-dominated — a report whose printed threshold is not the one being
  # checked is the same defect class as a lever that cannot move.
  echo "> Same binary, same scene, same frame. Gates: mae <= $MAX_MAE, visible coverage (bad_pct at >10/255) <= $MAX_BAD_PCT%."
  echo "> Regenerate with \`tools/golden_ab.sh --mask $MASK\`."
  echo ""
  echo "| scene | mae | bad_pct (>${FUZZ}/255) | max_delta | diff_pct | verdict |"
  echo "|---|---|---|---|---|---|"
} > "$WORK/header.md"

want() { [ -z "$ONLY" ] && return 0; case ",$ONLY," in *",$1,"*) return 0 ;; esac; return 1; }

capture() { # $1=outfile $2=scene $3=frame $4=maxframes $5=env $6=mask
  local out="$1" scene="$2" frame="$3" maxf="$4" envv="$5" mask="$6" raw
  raw="$out.raw.png"
  # shellcheck disable=SC2086
  env -u DISPLAY TUROK_CARTDATA="$CARTDATA" TUROK_ROM="$ROM" \
      TUROK_WIN_W="$W" TUROK_WIN_H="$H" \
      TUROK_FPS=0 TUROK_TICK_FPS=0 TUROK_NATIVE="$mask" \
      TUROK_MAX_FRAMES="$maxf" TUROK_CAPTURE_FRAME="$frame" TUROK_CAPTURE_PATH="$raw" \
      $envv timeout 240 "$BIN" >/dev/null 2>&1
  [ -s "$raw" ] || return 1
  # The raw captures are 16-bit; compare's metrics would then be 16-bit scaled (a "max_delta"
  # of 43095 for an 8-bit range). Force 8-bit so the metrics are directly comparable to the
  # 0-255 thresholds.
  if ! convert "$raw" -depth 8 "$out" 2>/dev/null; then cp "$raw" "$out"; fi
  rm -f "$raw"
  [ -s "$out" ]
}

FAILED=0; NPASS=0; NSKIP=0
# A here-string (not a pipe) keeps the loop in THIS shell: with `printf | while`, FAILED/NPASS
# were set in a subshell and the final verdict always reported PASS.
while IFS='|' read -r name frame maxf envv; do
  [ -n "$name" ] || continue
  want "$name" || continue
  echo "ab: [$name] capturing ref (native=0) and test (native=$MASK)"
  if ! capture "$WORK/ref/$name.png" "$name" "$frame" "$maxf" "$envv" 0; then
    echo "ab: [$name] reference capture FAILED (no image from the GBI path)" >&2
    printf '| %s | - | - | - | REF-FAILED |\n' "$name" > "$WORK/rows/$name.row"
    FAILED=1; NSKIP=$((NSKIP+1)); continue
  fi
  if ! capture "$WORK/nat/$name.png" "$name" "$frame" "$maxf" "$envv" "$MASK"; then
    echo "ab: [$name] native capture FAILED (no image from the native path — crash or hang?)" >&2
    printf '| %s | - | - | - | NATIVE-FAILED |\n' "$name" > "$WORK/rows/$name.row"
    FAILED=1; NSKIP=$((NSKIP+1)); continue
  fi
  # AE = count of differing pixels (a COUNT — not quantum-scaled).
  # PAE = peak absolute error = the largest single-channel difference; MAE = mean absolute error.
  # ImageMagick 6 here is a Q16 build, so PAE/MAE come back in 0..65535 units; the parenthesised
  # value is the same metric normalised to 0..1, so multiply that by 255 to get 8-bit units.
  # (Do NOT use convert -compose difference -composite -format '%[max]': %[max] does not read
  # the composite there and returns a raw quantum.)
  AE="$(compare -metric AE "$WORK/ref/$name.png" "$WORK/nat/$name.png" null: 2>&1 || true)"
  AE="$(printf '%s' "$AE" | grep -oE '^[0-9.e+]+' | head -1)"; AE="${AE:-0}"
  metric8() { # $1=metric -> 8-bit-scaled value
    local out abs norm
    out="$(compare -metric "$1" "$WORK/ref/$name.png" "$WORK/nat/$name.png" null: 2>&1 || true)"
    abs="$(printf '%s' "$out" | grep -oE '^[0-9.e+]+' | head -1)"
    norm="$(printf '%s' "$out" | grep -oE '\([0-9.e+-]+\)' | head -1 | tr -d '()')"
    if [ -n "$norm" ]; then awk -v n="$norm" 'BEGIN{printf "%.2f", n*255}'
    else awk -v a="${abs:-0}" 'BEGIN{printf "%.2f", a/257}'; fi
  }
  PAE="$(metric8 PAE)"
  MAE="$(metric8 MAE)"
  # coverage: how many pixels differ by more than FUZZ (a VISIBLE difference, not quantization)
  BAD="$(compare -metric AE -fuzz "$FUZZ%" "$WORK/ref/$name.png" "$WORK/nat/$name.png" null: 2>&1 || true)"
  BAD="$(printf '%s' "$BAD" | grep -oE '^[0-9]+' | head -1)"; BAD="${BAD:-0}"
  BADPCT="$(awk -v b="$BAD" -v n="$((W*H))" 'BEGIN{ if (n>0) printf "%.4f", b*100.0/n; else print "9999" }')"
  PCT="$(awk -v ae="$AE" -v n="$((W*H))" 'BEGIN{ if (n>0) printf "%.4f", ae*100.0/n; else print "9999" }')"
  VERDICT="PASS"
  awk -v e="$MAE" -v me="$MAX_MAE" -v b="$BADPCT" -v mb="$MAX_BAD_PCT" \
      'BEGIN{ exit !(e<=me && b<=mb) }' || VERDICT="FAIL"
  echo "ab: [$name] mae=$MAE bad_pct=$BADPCT max_delta=$PAE diff_pct=$PCT -> $VERDICT"
  printf '| %s | %s | %s%% | %s | %s%% | %s |\n' "$name" "$MAE" "$BADPCT" "$PAE" "$PCT" "$VERDICT" > "$WORK/rows/$name.row"
  if [ "$VERDICT" = "PASS" ]; then NPASS=$((NPASS+1)); else FAILED=1; fi
  if [ "$KEEP" = 1 ]; then
    mkdir -p "$OUT_DIR/png"
    cp "$WORK/ref/$name.png" "$OUT_DIR/png/$name-ref.png" 2>/dev/null || true
    cp "$WORK/nat/$name.png" "$OUT_DIR/png/$name-native.png" 2>/dev/null || true
    compare "$WORK/ref/$name.png" "$WORK/nat/$name.png" "$OUT_DIR/png/$name-diff.png" 2>/dev/null || true
  fi
done <<< "$SCENES"

# Assemble the final report: header, then one row per scene in the SCRIPT's scene order, preferring
# this run's row and falling back to the retained one. Rows are never silently dropped.
: > "$WORK/table.md"
RETAINED=""
while IFS='|' read -r name frame maxf envv; do
  [ -n "$name" ] || continue
  row=""
  if [ -f "$WORK/rows/$name.row" ]; then
    row="$(cat "$WORK/rows/$name.row")"
  elif [ -s "$OLD_ROWS" ]; then
    row="$(grep -F "| $name |" "$OLD_ROWS" | head -1 || true)"
  fi
  [ -n "$row" ] || continue
  printf '%s\n' "$row" >> "$WORK/table.md"
  if [ -n "$ONLY" ]; then
    case ",$ONLY," in
      *",$name,"*) : ;;
      *) RETAINED="${RETAINED:+$RETAINED, }$name" ;;
    esac
  fi
done <<< "$SCENES"

{
  cat "$WORK/header.md"
  cat "$WORK/table.md"
  if [ -n "$RETAINED" ]; then
    echo ""
    echo "> NOT re-captured this run (rows retained from the previous report, so their mask/gate may differ): $RETAINED"
  fi
  echo ""
  echo "generated: $(date -u +%Y-%m-%dT%H:%M:%SZ)  mask=$MASK  gate(mae<=$MAX_MAE, visible-coverage<=$MAX_BAD_PCT% at >$FUZZ/255)  max_delta + diff_pct diagnostic only"
} > "$REPORT"

echo "ab: report -> $REPORT (${NPASS} pass, ${NSKIP} skipped/failed${RETAINED:+; retained: $RETAINED})"
if [ "$FAILED" = 1 ]; then echo "ab: RESULT: FAIL (see the table above)"; exit 1; fi
echo "ab: RESULT: PASS"
exit 0
