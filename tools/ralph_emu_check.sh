#!/usr/bin/env bash
# ralph_emu_check.sh — build the 3DS target and boot it in Mandarine OFFSCREEN, then print a verdict.
#
# This is the Turok port of perfect_dark's battle-tested tools/emurun.sh, trimmed to what the
# GBI-free Ralph loop needs. It encodes the same hard-won Mandarine gotchas so an autonomous agent
# cannot silently mis-measure a run:
#   * NEVER launch on the user's :1 (or a co-tenant's display). We start our own Xvfb on a free
#     high display number and only ever touch processes/mounts on THAT display.
#   * Private XDG_CONFIG_HOME copy so we never edit the shared ~/.config/mandarine-emu/qt-config.ini
#     that a co-tenant (perfect_dark) is also using. Audio forced off every launch.
#   * Software GL (llvmpipe) so we never contend for the user's GPU.
#   * boot.log is APPEND-mode in the guest: delete it and PROVE it is gone before launching, or a
#     failed launch reads the PREVIOUS run's log as if it were fresh.
#   * The AppImage forks an AppRun.wrapped child; teardown kills our own process group and reclaims
#     only DEAD /tmp/.mount_mandar* endpoints (never one a live process executes from).
#   * Poll with short sleeps; a bare long sleep is blocked by the agent harness.
#
# Verdict (printed on the last line, exit code in parens):
#   BOOT_OK   (0)  reached "A: reset block done" -> game loop entered
#   CRASH     (6)  mandarine_log.txt shows an unmapped access / unhandled exception at a PC
#   HANG      (5)  booted partway then stalled; last boot.log line is where it stopped
#   NO_LOG    (4)  emulator produced no boot.log (launch failed / wedged)
#   LAUNCH_FAIL (2) could not start Xvfb or the emulator
#
# Usage:
#   tools/ralph_emu_check.sh                 # build + boot build_3ds/turok.3dsx, default 40s
#   tools/ralph_emu_check.sh --secs 60
#   tools/ralph_emu_check.sh --shot /tmp/turok_emu.png
#   tools/ralph_emu_check.sh --no-build      # boot the already-built 3dsx
#   tools/ralph_emu_check.sh --dsx path/to/x.3dsx --display 91
set -u

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DSX="$REPO/build_3ds/turok.3dsx"
APPIMAGE="${MANDARINE:-/mnt/nas/Development/mandarine.AppImage}"
SD="${XDG_DATA_HOME:-$HOME/.local/share}/mandarine-emu/sdmc/3ds/turok"
CFGHOME="${EMURUN_CFG:-$HOME/.config/emurun-turok}"
SECS=40
SHOT=""
DO_BUILD=1
DISPLAY_NUM=""
LOCK="${EMURUN_LOCK:-/tmp/ralph_emu.lock}"

while [ $# -gt 0 ]; do
  case "$1" in
    --secs) SECS="$2"; shift 2 ;;
    --shot) SHOT="$2"; shift 2 ;;
    --dsx) DSX="$2"; shift 2 ;;
    --display) DISPLAY_NUM="$2"; shift 2 ;;
    --no-build) DO_BUILD=0; shift ;;
    -h|--help) sed -n '2,40p' "$0"; exit 0 ;;
    *) echo "unknown arg: $1" >&2; exit 2 ;;
  esac
done

die() { echo "emu: $1" >&2; echo "VERDICT: $2"; exit "${3:-2}"; }

# ---- serialize our own launches (co-tenant runs on other displays are fine) --------------------
exec 9>"$LOCK"
flock -w 300 9 || die "another ralph emu run holds $LOCK" "LAUNCH_FAIL" 2

# ---- pick a free display if none given ----------------------------------------------------------
free_display() {
  local n
  for n in 91 92 93 94 95 96 97 98 120 121 122 123 124 125 126 127; do
    DISPLAY=":$n" xdpyinfo >/dev/null 2>&1 || { echo "$n"; return 0; }
  done
  return 1
}
[ -n "$DISPLAY_NUM" ] || DISPLAY_NUM="$(free_display)" || die "no free Xvfb display" "LAUNCH_FAIL" 2

# ---- build the 3DS target -----------------------------------------------------------------------
if [ "$DO_BUILD" -eq 1 ]; then
  echo "emu: building 3DS target (make -f Makefile.3ds)..."
  if ! ( cd "$REPO" && make -f Makefile.3ds -j"$(nproc)" >/tmp/ralph_emu_build.log 2>&1 ); then
    echo "emu: 3DS build FAILED (see /tmp/ralph_emu_build.log)"; tail -5 /tmp/ralph_emu_build.log >&2
    die "3DS build failed" "LAUNCH_FAIL" 2
  fi
fi
[ -f "$DSX" ] || die "no 3dsx at $DSX" "LAUNCH_FAIL" 2
[ -f "$APPIMAGE" ] || die "no Mandarine at $APPIMAGE (set MANDARINE=)" "LAUNCH_FAIL" 2

# ---- stage the 3dsx into the guest sdmc (ROM already lives there) -------------------------------
mkdir -p "$SD"
cp -f "$DSX" "$SD/turok.3dsx" || die "cannot stage 3dsx to $SD" "LAUNCH_FAIL" 2
if [ ! -f "$SD/baserom.us.v12.z64" ]; then
  echo "emu: WARNING no baserom at $SD/baserom.us.v12.z64 — game will fail romdataInit" >&2
fi

# ---- fresh boot.log (append-mode trap) ----------------------------------------------------------
rm -f "$SD/boot.log"
[ -f "$SD/boot.log" ] && die "could not remove boot.log (stale log)" "NO_LOG" 3
ML="$HOME/.local/share/mandarine-emu/log/mandarine_log.txt"
ML_BEFORE="$( [ -f "$ML" ] && wc -l < "$ML" || echo 0 )"

# ---- private config (seed once, force audio off every launch) ---------------------------------
mkdir -p "$CFGHOME/mandarine-emu"
[ -f "$CFGHOME/mandarine-emu/qt-config.ini" ] || \
  cp "$HOME/.config/mandarine-emu/qt-config.ini" "$CFGHOME/mandarine-emu/qt-config.ini" 2>/dev/null || true
_cfg="$CFGHOME/mandarine-emu/qt-config.ini"
set_cfg() {
  if grep -q "^$1=" "$_cfg" 2>/dev/null; then sed -i "s|^$1=.*|$1=$2|" "$_cfg"; else printf '%s=%s\n' "$1" "$2" >>"$_cfg"; fi
  grep -q "^$1\\\\default=" "$_cfg" 2>/dev/null && sed -i "s|^$1\\\\default=.*|$1\\\\default=false|" "$_cfg"
}
set_cfg volume 0; set_cfg output_engine null; set_cfg output_type 0; set_cfg enable_realtime_audio false

# ---- isolated offscreen display -----------------------------------------------------------------
if ! DISPLAY=":$DISPLAY_NUM" xdpyinfo >/dev/null 2>&1; then
  nohup Xvfb ":$DISPLAY_NUM" -screen 0 1280x960x24 -nolisten tcp >/tmp/ralph_emu_xvfb.log 2>&1 9>&- &
  for _ in 1 2 3 4 5 6 7 8 9 10; do DISPLAY=":$DISPLAY_NUM" xdpyinfo >/dev/null 2>&1 && break; sleep 1; done
fi
DISPLAY=":$DISPLAY_NUM" xdpyinfo >/dev/null 2>&1 || die "Xvfb :$DISPLAY_NUM did not come up" "LAUNCH_FAIL" 2

# ---- teardown: our process group + dead mounts only ---------------------------------------------
own_pids() { pgrep -f "DISPLAY=:$DISPLAY_NUM " 2>/dev/null; [ -n "${EMUPID:-}" ] && { echo "$EMUPID"; pgrep -P "$EMUPID" 2>/dev/null; }; }
cleanup() {
  local p m
  for p in $(own_pids); do kill -9 "$p" 2>/dev/null || true; done
  sleep 1
  for m in $(awk '$2 ~ /mount_mandar/ {print $2}' /proc/mounts 2>/dev/null); do
    local used=0 q
    for q in $(pgrep -f 'mandarine\.AppImage|AppRun\.wrapped' 2>/dev/null); do
      case "$(readlink "/proc/$q/exe" 2>/dev/null || true)" in "$m"/*) used=1; break ;; esac
    done
    [ "$used" -eq 1 ] && continue
    timeout 3 stat "$m" >/dev/null 2>&1 && continue
    fusermount -uz "$m" 2>/dev/null || true; rmdir "$m" 2>/dev/null || true
  done
}
trap cleanup EXIT

foreign="$(pgrep -fc 'mandarine\.AppImage|AppRun\.wrapped' 2>/dev/null)"; foreign="${foreign:-0}"
echo "emu: display :$DISPLAY_NUM  co-tenant mandarine procs on other displays: $(( foreign > 0 ? foreign : 0 ))"

# ---- launch -------------------------------------------------------------------------------------
DISPLAY=":$DISPLAY_NUM" XDG_CONFIG_HOME="$CFGHOME" LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe \
  SDL_AUDIODRIVER=dummy ALSA_CARD=null AUDIODEV=null \
  setsid nohup "$APPIMAGE" "$SD/turok.3dsx" >/tmp/ralph_emu_run.log 2>&1 &
EMUPID=$!

# ---- poll for readiness (short sleeps) ----------------------------------------------------------
READY=0
for _ in $(seq 1 "$SECS"); do
  if [ -f "$SD/boot.log" ] && grep -q "reset block done" "$SD/boot.log" 2>/dev/null; then READY=1; break; fi
  kill -0 "$EMUPID" 2>/dev/null || break
  sleep 1
done
[ "$READY" -eq 1 ] && sleep 3   # let a few frames render before screenshot

# ---- optional screenshot (top screen = left half of the dual-screen window) ---------------------
if [ -n "$SHOT" ]; then
  if DISPLAY=":$DISPLAY_NUM" import -window root "$SHOT" 2>/dev/null; then
    echo "emu: screenshot -> $SHOT"
  elif DISPLAY=":$DISPLAY_NUM" xwd -root -silent 2>/dev/null | convert xwd:- "$SHOT" 2>/dev/null; then
    echo "emu: screenshot -> $SHOT (xwd)"
  else
    echo "emu: screenshot failed (no import/convert)" >&2
  fi
fi

# ---- verdict ------------------------------------------------------------------------------------
LOG="$SD/boot.log"
if [ ! -f "$LOG" ]; then
  echo "emu: no boot.log produced"; echo "VERDICT: NO_LOG"; exit 4
fi
LAST="$(grep -v '^[[:space:]]*$' "$LOG" | tail -1)"
echo "emu: boot.log last line: $LAST"
if [ -f "$ML" ] && [ "$(wc -l < "$ML" 2>/dev/null || echo 0)" -gt "$ML_BEFORE" ]; then
  CRASH="$(tail -n +"$((ML_BEFORE+1))" "$ML" 2>/dev/null | grep -iE 'unmapped (Read|Write)|Unhandled|segmentation|abort|assert' | tail -1)"
  [ -n "$CRASH" ] && { echo "emu: crash: $CRASH"; echo "VERDICT: CRASH"; exit 6; }
fi
if [ "$READY" -eq 1 ]; then echo "emu: reached game loop"; echo "VERDICT: BOOT_OK"; exit 0; fi
kill -0 "$EMUPID" 2>/dev/null || { echo "emu: emulator exited before boot"; echo "VERDICT: NO_LOG"; exit 4; }
echo "emu: did not reach game loop within ${SECS}s"; echo "VERDICT: HANG"; exit 5
