#!/usr/bin/env bash
# ralph_offscreen.sh — start the GBI-free Ralph loop on an INVISIBLE display.
#
# Why: the loop's agent runs ad-hoc commands (PC oracle captures, manual emulator
# launches) that inherit the environment. Started from a desktop terminal, that
# inherits DISPLAY=:0/:1 and every test window pops up on the human's workspace.
# This wrapper points the whole process tree at a private Xvfb instead.
#
# What is already offscreen without this:
#   * tools/ralph_emu_check.sh  — always starts its own Xvfb (scans 320-400)
#   * tools/golden_ab.sh / golden_capture.sh — run the PC binary with `env -u DISPLAY`
# This wrapper covers everything else, i.e. whatever the agent runs by hand.
#
# Usage:
#   tools/ralph_offscreen.sh                      # same args as ralph_gbi_free.sh
#   tools/ralph_offscreen.sh --max 1500
#   RALPH_DISPLAY=:992 tools/ralph_offscreen.sh   # pick another private display
#   RALPH_MODEL=litellm/deepseek-v4.1-flash tools/ralph_offscreen.sh
set -u

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DISP="${RALPH_DISPLAY:-:991}"
NUM="${DISP#:}"

case "$NUM" in
  0|1) echo "ralph_offscreen: refusing to use the human's display $DISP (set RALPH_DISPLAY)" >&2; exit 2 ;;
esac

if ! DISPLAY="$DISP" xdpyinfo >/dev/null 2>&1; then
  if [ -e "/tmp/.X11-unix/X$NUM" ]; then
    echo "ralph_offscreen: $DISP socket exists but does not answer — remove /tmp/.X11-unix/X$NUM and /tmp/.X$NUM-lock if stale" >&2
    exit 2
  fi
  nohup Xvfb "$DISP" -screen 0 1280x960x24 -nolisten tcp >/tmp/ralph_offscreen_xvfb.log 2>&1 9>&- &
  for _ in $(seq 1 15); do DISPLAY="$DISP" xdpyinfo >/dev/null 2>&1 && break; sleep 1; done
  if ! DISPLAY="$DISP" xdpyinfo >/dev/null 2>&1; then
    echo "ralph_offscreen: Xvfb $DISP did not come up" >&2
    tail -3 /tmp/ralph_offscreen_xvfb.log >&2
    exit 2
  fi
fi

export DISPLAY="$DISP"
export LIBGL_ALWAYS_SOFTWARE="${LIBGL_ALWAYS_SOFTWARE:-1}"
exec "$REPO/tools/ralph_gbi_free.sh" "$@"
