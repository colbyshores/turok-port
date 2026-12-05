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
#   CAPTURE_FAIL (7) --capture-out was requested but the guest never wrote frame_capture.ppm(.log)
#   LAUNCH_FAIL (2) could not start Xvfb or the emulator
#
# Usage:
#   tools/ralph_emu_check.sh                 # build + boot build_3ds/turok.3dsx, default 40s
#   tools/ralph_emu_check.sh --secs 60
#   tools/ralph_emu_check.sh --shot /tmp/turok_emu.png
#   tools/ralph_emu_check.sh --capture-out /tmp/frame.ppm   # wait for the guest frame-locked capture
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
CAPTURE_OUT=""
DO_BUILD=1
DISPLAY_NUM=""
LOCK="${EMURUN_LOCK:-/tmp/ralph_emu.lock}"

while [ $# -gt 0 ]; do
  case "$1" in
    --secs) SECS="$2"; shift 2 ;;
    --shot) SHOT="$2"; shift 2 ;;
    --capture-out) CAPTURE_OUT="$2"; shift 2 ;;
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

# ---- pick a display we OWN ----------------------------------------------------
# BUG FIXED (2026-11-29): the old picker probed for any display that answered xdpyinfo and then
# REUSED it. On a shared box that means landing on a co-tenant's display (perfect_dark was using
# :91-:99 and :120-:127), which produced Mandarine's "QPixmap: null pixmap" launch flake and a
# spurious LAUNCH_FAIL — i.e. the 3DS verification signal was being destroyed by a display
# collision, not by the game. Now we ALWAYS start our own Xvfb, on a range no other tenant uses,
# and we never touch a display that already exists.
free_display() {
  local n
  # ★ RANGE WIDENED (iter 84): 320-339 filled up with orphaned Xvfb servers + their sockets from
  # earlier runs (an emulator killed mid-run leaves BOTH), and the picker then died with "no free
  # Xvfb display" — a LAUNCH_FAIL that reads like a game/emulator problem. Scan a tolerant range and
  # treat a socket whose server is gone as reclaimable.
  for n in $(seq 340 400) 320 321 322 323 324 325 326 327 328 329 330 331 332 333 334 335 336 337 338 339; do
    if [ -e "/tmp/.X11-unix/X$n" ] && ! pgrep -f "Xvfb :$n " >/dev/null 2>&1; then
      rm -f "/tmp/.X11-unix/X$n" "/tmp/.X$n-lock"   # dead server's leftover, safe to reclaim
    fi
    # an existing X socket means someone owns it — never share
    [ -e "/tmp/.X11-unix/X$n" ] && continue
    DISPLAY=":$n" xdpyinfo >/dev/null 2>&1 && continue
    echo "$n"; return 0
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
  env | grep '^TUROK_HW_' | sort > "$DSX.knobs" 2>/dev/null || true
else
  # --no-build staleness guard (2026-12-05 lesson): the staged guest must have been built with
  # the SAME TUROK_HW_* values as this run, or knob verdicts are void. Symbol-presence checks
  # cannot prove the baked value, so compare the manifest written at build time.
  if [ -f "$DSX.knobs" ]; then
    env | grep '^TUROK_HW_' | sort > /tmp/ralph_want.knobs 2>/dev/null || true
    cmp -s "$DSX.knobs" /tmp/ralph_want.knobs || die "stale 3dsx: built with [$(tr '\n' ' ' < "$DSX.knobs")] but run wants [$(tr '\n' ' ' < /tmp/ralph_want.knobs)] (drop --no-build)" "LAUNCH_FAIL" 2
  fi
fi
[ -f "$DSX" ] || die "no 3dsx at $DSX" "LAUNCH_FAIL" 2
[ -f "$APPIMAGE" ] || die "no Mandarine at $APPIMAGE (set MANDARINE=)" "LAUNCH_FAIL" 2

# ---- stage the 3dsx into the guest sdmc (ROM already lives there) -------------------------------
mkdir -p "$SD"
cp -f "$DSX" "$SD/turok.3dsx" || die "cannot stage 3dsx to $SD" "LAUNCH_FAIL" 2
# Knob pre-flight (2026-12-05 lesson): a --no-build run on a stale 3dsx silently voids any
# TUROK_HW_* verdict. When a knob is requested, prove the staged guest contains it.
if [ -n "${TUROK_HW_NODEDUP:-}" ]; then
  strings "$SD/turok.3dsx" | grep -q nodedup || die "staged 3dsx lacks nodedup (stale build? drop --no-build)" "LAUNCH_FAIL" 2
fi
# Same staleness class for the frame knob: a baked-in default only exists in a fresh build.
if [ -n "${TUROK_HW_CAPTURE_FRAME:-}" ]; then
  strings "$SD/turok.3dsx" | grep -q capture_frame || die "staged 3dsx lacks capture_frame (stale build? drop --no-build)" "LAUNCH_FAIL" 2
fi
if [ ! -f "$SD/baserom.us.v12.z64" ]; then
  echo "emu: WARNING no baserom at $SD/baserom.us.v12.z64 — game will fail romdataInit" >&2
fi

# ---- fresh boot.log (append-mode trap) ----------------------------------------------------------
rm -f "$SD/boot.log"
[ -f "$SD/boot.log" ] && die "could not remove boot.log (stale log)" "NO_LOG" 3
# The guest writes frame_capture.ppm.log when turok.cfg has `capture_frame <n>` (GBI-free 3DS-6;
# older notes say frame_capture.ppm — accept either). Delete both before launching and PROVE them
# gone: a stale frame would be copied as if it were this arm's output.
if [ -n "$CAPTURE_OUT" ]; then
  rm -f "$SD/frame_capture.ppm" "$SD/frame_capture.ppm.tmp" "$SD/frame_capture.ppm.log"
  { [ -e "$SD/frame_capture.ppm" ] || [ -e "$SD/frame_capture.ppm.tmp" ] || [ -e "$SD/frame_capture.ppm.log" ]; } && \
    die "could not remove stale frame_capture.ppm(.tmp/.log)" "CAPTURE_FAIL" 7
fi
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

# ---- isolated offscreen display (OURS — never reuse an existing one) ----------------------------
if [ -e "/tmp/.X11-unix/X$DISPLAY_NUM" ]; then
  echo "emu: display :$DISPLAY_NUM is already owned by another process — refusing to share" >&2
  die "display :$DISPLAY_NUM already in use" "LAUNCH_FAIL" 2
fi
nohup Xvfb ":$DISPLAY_NUM" -screen 0 1280x960x24 -nolisten tcp >/tmp/ralph_emu_xvfb.log 2>&1 9>&- &
XVFB_PID=$!
for _ in 1 2 3 4 5 6 7 8 9 10; do DISPLAY=":$DISPLAY_NUM" xdpyinfo >/dev/null 2>&1 && break; sleep 1; done
DISPLAY=":$DISPLAY_NUM" xdpyinfo >/dev/null 2>&1 || { echo "emu: Xvfb :$DISPLAY_NUM did not come up" >&2; tail -3 /tmp/ralph_emu_xvfb.log >&2; die "Xvfb :$DISPLAY_NUM did not come up" "LAUNCH_FAIL" 2; }

# ---- teardown: our process group + dead mounts only ---------------------------------------------
own_pids() { pgrep -f "DISPLAY=:$DISPLAY_NUM " 2>/dev/null; [ -n "${EMUPID:-}" ] && { echo "$EMUPID"; pgrep -P "$EMUPID" 2>/dev/null; }; }
cleanup() {
  local p m
  for p in $(own_pids); do kill -9 "$p" 2>/dev/null || true; done
  # kill the Xvfb WE started on our own display. Without this, every emu run leaked one Xvfb:
  # after ~20 runs the whole :320-:339 range was exhausted and the emu gate began failing with
  # LAUNCH_FAIL / "QPixmap: null pixmap" — a self-inflicted display starvation.
  if [ -n "${XVFB_PID:-}" ]; then
    kill -9 "$XVFB_PID" 2>/dev/null || true
    wait "$XVFB_PID" 2>/dev/null || true
  fi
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
# A Mandarine launch can flake with "QPixmap: null pixmap" and no boot.log when the window could
# not be created (a display/window-class problem, NOT a game crash). Retry once on a DIFFERENT
# display so a transient collision does not destroy the 3DS verification signal.
attempt=1
max_attempts=2
while : ; do
  : > /tmp/ralph_emu_run.log
  DISPLAY=":$DISPLAY_NUM" XDG_CONFIG_HOME="$CFGHOME" LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe \
    SDL_AUDIODRIVER=dummy ALSA_CARD=null AUDIODEV=null \
    setsid nohup "$APPIMAGE" "$SD/turok.3dsx" >/tmp/ralph_emu_run.log 2>&1 &
  EMUPID=$!

  # ---- poll for readiness (short sleeps) --------------------------------------------------------
  READY=0
  for _ in $(seq 1 "$SECS"); do
    if [ -f "$SD/boot.log" ] && grep -q "reset block done" "$SD/boot.log" 2>/dev/null; then READY=1; break; fi
    kill -0 "$EMUPID" 2>/dev/null || break
    sleep 1
  done
  [ "$READY" -eq 1 ] && sleep 3   # let the first frames render / any early frame-lock land

  # A window-class flake: the emulator died without ever writing boot.log.
  if [ "$READY" -eq 0 ] && [ ! -f "$SD/boot.log" ] && [ "$attempt" -lt "$max_attempts" ]; then
    echo "emu: launch produced no boot.log (window/display class) — retrying on a different display" >&2
    tail -2 /tmp/ralph_emu_run.log >&2 || true
    cleanup
    attempt=$((attempt+1))
    DISPLAY_NUM="$(free_display)" || die "no free Xvfb display for the retry" "LAUNCH_FAIL" 2
    if [ -e "/tmp/.X11-unix/X$DISPLAY_NUM" ]; then die "retry display :$DISPLAY_NUM is owned" "LAUNCH_FAIL" 2; fi
    nohup Xvfb ":$DISPLAY_NUM" -screen 0 1280x960x24 -nolisten tcp >/tmp/ralph_emu_xvfb.log 2>&1 9>&- &
    XVFB_PID=$!
    for _ in 1 2 3 4 5 6 7 8 9 10; do DISPLAY=":$DISPLAY_NUM" xdpyinfo >/dev/null 2>&1 && break; sleep 1; done
    DISPLAY=":$DISPLAY_NUM" xdpyinfo >/dev/null 2>&1 || die "retry Xvfb :$DISPLAY_NUM did not come up" "LAUNCH_FAIL" 2
    rm -f "$SD/boot.log"
    continue
  fi
  break
done

# ---- optional frame-locked guest capture: wait for the file (frame index comes from turok.cfg) ---
# The guest actually writes frame_capture.ppm.log (not .ppm); accept either name.
capfile() {
  if [ -s "$SD/frame_capture.ppm" ]; then printf '%s' "$SD/frame_capture.ppm"; return 0; fi
  if [ -s "$SD/frame_capture.ppm.log" ]; then printf '%s' "$SD/frame_capture.ppm.log"; return 0; fi
  return 1
}
CAP_OK=1
if [ -n "$CAPTURE_OUT" ]; then
  for _ in $(seq 1 "$SECS"); do
    capfile >/dev/null && break
    kill -0 "$EMUPID" 2>/dev/null || break
    sleep 1
  done
  if CAPF="$(capfile)"; then
    cp -f "$CAPF" "$CAPTURE_OUT" && echo "emu: frame-locked capture -> $CAPTURE_OUT" || CAP_OK=0
  else
    CAP_OK=0
  fi
fi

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
if [ "$READY" -eq 1 ]; then
  if [ -n "$CAPTURE_OUT" ] && [ "$CAP_OK" -ne 1 ]; then
    echo "emu: reached game loop but no frame-locked capture appeared" >&2
    echo "VERDICT: CAPTURE_FAIL"; exit 7
  fi
  echo "emu: reached game loop"; echo "VERDICT: BOOT_OK"; exit 0
fi
kill -0 "$EMUPID" 2>/dev/null || { echo "emu: emulator exited before boot"; echo "VERDICT: NO_LOG"; exit 4; }
echo "emu: did not reach game loop within ${SECS}s"; echo "VERDICT: HANG"; exit 5
