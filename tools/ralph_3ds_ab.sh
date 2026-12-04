#!/usr/bin/env bash
# ralph_3ds_ab.sh — the 3DS leg's A/B: boot the SAME 3dsx twice with `turok.cfg native` toggled,
# pull each arm's frame-locked capture, score it with tools/ppm_ab.py, and append a stamped row to
# docs/gbi-free/ab/AB-3DS.md.
#
# WHY THIS FILE EXISTS (iter 158): 3DS-6's verdict rests on `mae` measured ON THE DEVICE, and for
# ~30 iterations that pair was produced by hand — which is how /tmp/iter145_A.ppm and
# /tmp/iter146_A.ppm ended up byte-identical to the NATIVE capture instead of the reference arm
# (iter 158 §1): a filename on /tmp does not identify an arm, and a mis-labelled pair is a
# measurement that silently reports the wrong thing. So every row here records WHICH arm each
# capture came from (the `native` mask + the cfg overrides + the md5 of the PPM), and the tool
# REFUSES to report a metric when the two arms are byte-identical (that means the mask did nothing —
# "the lever was inert", not "the residual is zero").
#
# Arrangement: arm A = `native 0` (the legacy Fast3D reference arm; the interpreter is deleted,
# so new work compares against the committed goldens via tools/golden_capture.sh instead); arm B =
# `native <mask>` (the native path) plus any `--set` overrides. The
# 3DS-only keys this family uses (`nativemip`, `nativeshade`, `nativefogpre`, …) are read ONLY by
# the native path, so leaving them in the guest cfg cannot contaminate arm A.
#
# Usage:
#   tools/ralph_3ds_ab.sh                          # A = native 0, B = the guest cfg's current mask
#   tools/ralph_3ds_ab.sh --mask s1,s2,s3,s4,s5,s7 --set nativemip=1
#   tools/ralph_3ds_ab.sh --no-build --secs 60     # reuse build_3ds/turok.3dsx
#   tools/ralph_3ds_ab.sh --region 0,280,400,344   # extra args go straight to ppm_ab.py
#   tools/ralph_3ds_ab.sh --mask s1,s2 --set nativemip=1 --baseline-b dd1afda8
#                                 # warns loudly when B equals a KNOWN baseline-B md5: that means the
#                                 # LEVER is inert (population 0 / never executed), which is a different
#                                 # finding from "the axis is neutral" (iter 181: nativepoint=1 reproduced
#                                 # the standing B md5 exactly and the run still printed AB_OK)
#
# Exit: 0 = both arms booted, captures differ, metric printed; 7 = a capture never appeared;
#       8 = the two arms are byte-identical (mask inert); 5 = a boot did not reach the game loop.
set -u

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SD="${T3DS_SD:-${XDG_DATA_HOME:-$HOME/.local/share}/mandarine-emu/sdmc/3ds/turok}"
CFG="$SD/turok.cfg"
EMU="$REPO/tools/ralph_emu_check.sh"
DO_BUILD=1
MASK=""
SECS=40
WORK=""
B_SETS=()
BASE_B=""  # optional known baseline-B md5 (prefix ok): B == it means the LEVER was inert
EXTRA=()   # extra ppm_ab.py args (everything from the first unrecognised token on)

cfg_set() { # key value  — rewrite `key <v>` in the guest cfg (append if absent), atomically
  local k="$1" v="$2" tmp="$CFG.new.$$"
  [ -f "$CFG" ] || : > "$CFG"
  awk -v k="$k" -v v="$v" '
    BEGIN { done = 0 }
    { n = split($0, f, /[ \t]+/); if (!done && n >= 1 && f[1] == k) { print k " " v; done = 1 } else print }
    END { if (!done) print k " " v }' "$CFG" > "$tmp" && mv "$tmp" "$CFG"
}

cfg_get() { # key — the guest cfg's current value, or "" (the guest may not carry the key at all)
  local k="$1"
  [ -f "$CFG" ] || return 0
  awk -v k="$k" '{ n = split($0, f, /[ \t]+/); if (n >= 2 && f[1] == k) { print f[2]; exit } }' "$CFG"
}

while [ $# -gt 0 ]; do
  case "$1" in
    --mask)     MASK="$2"; shift 2 ;;
    --set)      B_SETS+=("$2"); shift 2 ;;
    --baseline-b) BASE_B="$2"; shift 2 ;;
    --no-build) DO_BUILD=0; shift ;;
    --secs)     SECS="$2"; shift 2 ;;
    --out-dir)  WORK="$2"; shift 2 ;;
    -h|--help)  sed -n '2,40p' "$0"; exit 0 ;;
    --)         shift; EXTRA=("$@"); break ;;
    *)          EXTRA+=("$1"); shift ;;
  esac
done

die() { echo "3dsab: $1" >&2; echo "VERDICT: $2"; exit "${3:-2}"; }

[ -f "$EMU" ] || die "no $EMU" "LAUNCH_FAIL" 2
[ -f "$CFG" ] || die "no guest cfg at $CFG (boot the 3dsx once first, or set T3DS_SD)" "LAUNCH_FAIL" 2
[ -n "$WORK" ] || WORK="/tmp/ab3ds_$(date +%H%M%S)"
mkdir -p "$WORK" || die "cannot create $WORK" "LAUNCH_FAIL" 2

# ---- restore the guest cfg on EVERY exit path (never leave the SD in an experiment arm) --------
# ★ THE BACKUP MUST BE TAKEN BEFORE THE ARM PLAN MUTATES ANYTHING (iter 167). `--set` writes its keys
# into the guest cfg *below*, so backing up after that loop "restored" the experiment arm: with
# `--set nativeuvbias=5` the restored file still carried `nativeuvbias 5`, i.e. the next boot (including
# the loop's own post-turn emu gate) ran a non-default arm with no line saying so. This is the same
# failure the tool's own header warns about for captures, one level up: a backup taken after the
# mutation restores the mutation. Ordering is load-bearing here, not style.
cp -f "$CFG" "$WORK/turok.cfg.orig" || die "cannot back up $CFG" "LAUNCH_FAIL" 2
restore() { cp -f "$WORK/turok.cfg.orig" "$CFG" 2>/dev/null || true; }
trap restore EXIT INT TERM

# ---- the arm plan, decided BEFORE any boot so the report and the runs cannot disagree ----------
B_MASK="${MASK:-$(cfg_get native)}"
[ -n "$B_MASK" ] || B_MASK="0"
A_DESC="native 0 (GBI/Fast3D)"
B_DESC="native $B_MASK"
for s in "${B_SETS[@]+"${B_SETS[@]}"}"; do
  cfg_set "${s%%=*}" "${s#*=}"
  B_DESC="$B_DESC + $s"
done

arm() { # label ppm-file build-flag
  local label="$1" out="$2" buildflag="$3" log="$WORK/emu_$1.log" v
  local args=(--capture-out "$out" --secs "$SECS")
  [ "$buildflag" = "0" ] && args+=(--no-build)
  echo "3dsab: arm $label — $( [ "$1" = A ] && echo "$A_DESC" || echo "$B_DESC")"
  if [ "$label" = A ]; then cfg_set native 0; else cfg_set native "$B_MASK"; fi
  "$EMU" "${args[@]}" >"$log" 2>&1
  v="$(grep -E '^VERDICT:' "$log" | tail -1 | awk '{print $2}')"
  echo "3dsab: arm $label verdict ${v:-NONE} ($(tail -1 "$log" 2>/dev/null))"
  [ -s "$out" ] || die "arm $label wrote no capture (see $log)" "CAPTURE_FAIL" 7
  [ "${v:-}" = "BOOT_OK" ] || die "arm $label did not reach the game loop (verdict ${v:-NONE}, see $log)" "HANG" 5
}

arm A "$WORK/A.ppm" "$DO_BUILD"
arm B "$WORK/B.ppm" 0

# ---- the arm-identity guard: identical captures mean the mask was inert, not that parity holds --
MA="$(md5sum "$WORK/A.ppm" | awk '{print $1}')"
MB="$(md5sum "$WORK/B.ppm" | awk '{print $1}')"
if [ "$MA" = "$MB" ]; then
  echo "3dsab: A and B are byte-identical ($MA) — the mask changed nothing; not a measurement" >&2
  echo "VERDICT: ARM_INERT"; exit 8
fi

# ---- the metric (one definition, in the repo): tools/ppm_ab.py --------------------------------
echo "3dsab: A=$MA B=$MB"
# ★ A lever that changes NOTHING reproduces the standing B md5 and would otherwise read as
# "the axis is neutral" (iter 181: `nativepoint 1` -> B == the standing 9a9100fa..., AB_OK). Say so.
if [ -n "$BASE_B" ] && [ "${MB:0:${#BASE_B}}" = "$BASE_B" ]; then
  echo "3dsab: ★ LEVER INERT — B == the baseline-B md5 ($BASE_B); the lever changed no pixel."
  echo "3dsab:   that is NOT 'the axis is neutral': check the lever's POPULATION (is its input ever set?)."
fi
REPORT="$WORK/run.txt"
python3 "$REPO/tools/ppm_ab.py" "$WORK/A.ppm" "$WORK/B.ppm" "${EXTRA[@]+"${EXTRA[@]}"}" | tee "$REPORT"
MAE="$(awk '/^  mae /{print $2}' "$REPORT" | head -1)"
BAD="$(awk '/^  bad_pct /{print $2}' "$REPORT" | head -1)"

# ---- durable record: append to the repo's 3DS A/B table ---------------------------------------
ABMD="$REPO/docs/gbi-free/ab/AB-3DS.md"
mkdir -p "$(dirname "$ABMD")"
if [ ! -f "$ABMD" ]; then
  {
    echo "# 3DS A/B — the device leg of the GBI-free parity gate"
    echo
    echo "One row per \`tools/ralph_3ds_ab.sh\` run. **Arm A is \`native 0\` (the GBI/Fast3D reference);"
    echo "arm B is the native path.** \`mae\` is the verdict number (tools/ppm_ab.py), \`bad_pct\` is its"
    echo "companion; \`diff_pct\`/max_delta are diagnostics. Every row carries both PPM md5s because a"
    echo "capture's FILENAME has never reliably identified its arm (iter 158 §1)."
    echo
    echo "| when | arm B | frame | mae | bad_pct | md5 A | md5 B |"
    echo "|---|---|---|---|---|---|---|"
  } > "$ABMD"
fi
WHEN="$(date -u +%Y-%m-%dT%H:%MZ)"
FRAME="$( [ -n "$(cfg_get capture_frame)" ] && cfg_get capture_frame || echo ?)"
printf '| %s | `%s` | %s | %s | %s %% | %s | %s |\n' \
  "$WHEN" "$B_DESC" "$FRAME" "${MAE:-?}" "${BAD:-?}" "${MA:0:8}" "${MB:0:8}" >> "$ABMD"

echo "3dsab: captures $WORK/A.ppm $WORK/B.ppm (cfg restored)"
echo "3dsab: mask=$B_MASK mae=$MAE bad_pct=$BAD%"
echo "VERDICT: AB_OK"
exit 0
