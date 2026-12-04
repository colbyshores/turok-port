#!/usr/bin/env bash
# hw_cycle.sh — Turok hardware soak loop for a real Old 3DS on the netload appliance.
#
# Implements the Obsidian runbook 20-runbooks/3ds-autonomous-hardware-profiling-loop.md
# for this repo (taking the same shape as Perfect Dark's loop and MDK's hw_cycle.sh):
#
#   push (3dslink) -> boot -> run TUROK_AUTOQUIT seconds -> self-quit -> done-marker
#   -> chain-load netload_stub -> pull boot.log, with freshness proven by md5.
#
# Completion is a POSITIVE signal (runbook rule): the game's hw_done.txt fetched
# over the ATM sysmodule's :8080 (404 = absent, clean discriminator) — never a
# fixed sleep, never waiting for silence (the stub reports forever by design).
# An iteration must end shortly after the console returns to the stub; if an
# iteration takes materially longer than the run itself, the harness is blocked
# on something that cannot happen — the runner times out loudly instead of
# raising the timeout.
#
# Usage:
#   tools/hw_cycle.sh                      # build (AUTOQUIT=90) + 1 cycle
#   tools/hw_cycle.sh --soak 5             # build + 5 cycles, summary at the end
#   tools/hw_cycle.sh --secs 60 --cycles 3
#   tools/hw_cycle.sh --ip 192.168.4.167 --no-build
#   TUROK_HW_IP=192.168.4.167 tools/hw_cycle.sh --soak 10
#
# Device prep (once, by a human): console in netload_stub autoboot
# (`atm cmd "config_autoboot netload"`). No SD prep needed: the ROM rides in
# the 3dsx's RomFS (hw-3dsx target, proven in Mandarine with the SD ROM hidden)
# and turok.cfg is auto-created on first boot (turok_main.c, debug 1 on).
# The stub itself is /mnt/nas/Development/Luma3DS/netload_stub (netload_stub.3dsx
# already installed on the SD as /3ds/netload_stub.3dsx — that path is what the
# game's chain-load registers).
#
# Exit codes: 0 = every cycle FRESH; 1 = stale log; 2 = setup/push failure;
#             3 = timeout waiting for loop closure; 4 = device unreachable / not ready.
set -u
cd "$(dirname "$0")/.."

IP="${TUROK_HW_IP:-192.168.4.167}"   # MDK's old3ds-lan167; PD's loop used .30 — override per console
SECS="${TUROK_HW_SECS:-90}"
CYCLES=1
DO_BUILD=1
BUILD=build_3ds_hw
DSX="$BUILD/turok.3dsx"
WORK="${TUROK_HW_WORK:-/tmp/turok_hw}"
LOGDIR="$WORK/logs"

while [ $# -gt 0 ]; do
  case "$1" in
    --ip) IP="$2"; shift 2 ;;
    --secs) SECS="$2"; shift 2 ;;
    --cycles|--soak) CYCLES="$2"; shift 2 ;;
    --no-build) DO_BUILD=0; shift ;;
    --build) BUILD="$2"; DSX="$BUILD/turok.3dsx"; shift 2 ;;
    -h|--help) sed -n '2,40p' "$0"; exit 0 ;;
    *) echo "unknown arg: $1" >&2; exit 2 ;;
  esac
done

mkdir -p "$LOGDIR"
export PATH="/opt/devkitpro/devkitARM/bin:$PATH"

for t in 3dslink curl; do
  command -v "$t" >/dev/null 2>&1 || { echo "hw: missing tool: $t" >&2; exit 2; }
done

if [ "$DO_BUILD" = 1 ]; then
  # `make clean` is mandatory on any -D flip (objects are keyed by path only).
  # hw-3dsx (not all): the ELF repacked with the ROM in RomFS, so the console
  # needs zero SD prep — cfg is auto-created on first boot (turok_main.c).
  echo "hw: clean-building self-contained harness 3dsx (AUTOQUIT=$SECS, BUILD=$BUILD)..."
  make -f Makefile.3ds BUILD="$BUILD" clean >/dev/null 2>&1
  TUROK_HW_HARNESS=1 TUROK_AUTOQUIT="$SECS" make -f Makefile.3ds BUILD="$BUILD" -j"$(nproc)" hw-3dsx \
    >/tmp/turok_hw_build.log 2>&1 || { echo "hw: BUILD FAILED (see /tmp/turok_hw_build.log)"; exit 2; }
  # Runbook: verify the emitted code, not the source.
  if ! arm-none-eabi-nm -u "$BUILD/obj/port/src/sys_3ds.c.o" 2>/dev/null | grep -q "U svcGetSystemTick"; then
    echo "hw: harness object lacks svcGetSystemTick — AUTOQUIT hook not compiled in" >&2; exit 2
  fi
  echo "hw: built $DSX ($(stat -c%s "$DSX" 2>/dev/null || echo '?') bytes)"
fi
[ -f "$DSX" ] || { echo "hw: no 3dsx at $DSX (build first)"; exit 2; }

marker_url="http://$IP:8080/3ds/turok/hw_done.txt"
log_url="http://$IP:8080/3ds/turok/boot.log"

echo "hw: probing $IP:8080 ..."
if ! curl -s -o /dev/null --max-time 8 -w "%{http_code}" "http://$IP:8080/3ds/atm_stub_trace.log" 2>/dev/null | grep -qE "200|404"; then
  echo "hw: device unreachable at $IP (:8080 no answer). Is the console on, in the netload stub, on this LAN?" >&2
  echo "VERDICT: UNREACHABLE"; exit 4
fi
# No SD-prep preflight: the payload is self-contained (ROM in the 3dsx's RomFS,
# cfg auto-created on first boot). The ATM server's per-extension filtering makes
# absence-by-body unreliable for these paths anyway (measured: cfg/ROM probe as
# "forbidden" while the stub trace serves fine). The per-cycle boot.log freshness
# proof below is the backstop — a run that wrote nothing reads STALE, not a pass.
echo "hw: payload is self-contained (ROM in RomFS, cfg auto-created); no SD preflight"

prev_md5=""
pass=0; fail=0
printf '%-7s %-9s %-10s %s\n' CYCLE RESULT SECONDS LOG-MD5

for c in $(seq 1 "$CYCLES"); do
  T0=$(date +%s)
  # Snapshot any pre-existing marker: completion requires a NEW marker (the game
  # deletes the marker at boot and writes a fresh tick at exit; a stale one left
  # by an earlier run must never read as this run's closure — measured live).
  snap=$(curl -s --max-time 10 "$marker_url" 2>/dev/null || true)
  3dslink -a "$IP" "$DSX" >/dev/null 2>&1 || { echo "hw: 3dslink FAILED (cycle $c)"; printf '%-7s %-9s\n' "$c" PUSH_FAIL; fail=$((fail+1)); break; }
  # Poll the positive loop-closure signal. Hard cap = run + 240s, per runbook.
  deadline=$((T0 + SECS + 240))
  closed=""
  while [ "$(date +%s)" -lt "$deadline" ]; do
    code=$(curl -s -o "$WORK/hw_done.c$c.txt" --max-time 10 -w "%{http_code}" "$marker_url" 2>/dev/null || echo 000)
    if [ "$code" = "200" ] && [ "$(cat "$WORK/hw_done.c$c.txt" 2>/dev/null)" != "$snap" ]; then closed=1; break; fi
    sleep 3
  done
  elapsed=$(( $(date +%s) - T0 ))
  if [ -z "$closed" ]; then
    printf '%-7s %-9s %-10s %s\n' "$c" TIMEOUT "$elapsed" "-"
    echo "hw: no done-marker within $((SECS + 240))s — do NOT raise the timeout; find what cannot happen (runbook)." >&2
    fail=$((fail+1)); break
  fi
  sleep 3   # let the stub finish relaunching before pulling (PD loop's settle)
  out="$LOGDIR/boot_cycle$c.log"
  if ! curl -s --max-time 20 -o "$out" "$log_url" 2>/dev/null || [ ! -s "$out" ] || \
     [ "$(head -c 20 "$out")" = "file not found" ] || ! grep -qE "main:|\[turok\]|boot" "$out"; then
    printf '%-7s %-9s %-10s %s\n' "$c" NO_LOG "$elapsed" "-"
    fail=$((fail+1)); break
  fi
  md5=$(md5sum "$out" | awk '{print $1}')
  if [ -n "$prev_md5" ] && [ "$md5" = "$prev_md5" ]; then
    printf '%-7s %-9s %-10s %s\n' "$c" STALE "$elapsed" "$md5"
    echo "hw: boot.log unchanged — the run wrote nothing (stale log is not data)" >&2
    fail=$((fail+1)); break
  fi
  prev_md5="$md5"
  printf '%-7s %-9s %-10s %s\n' "$c" FRESH "$elapsed" "$md5"
  # Surface the soak-relevant tail (frame/PROF lines) without dumping the log.
  grep -E "\[turok\] frame|PROF|cpu_busy|WATCHDOG|CRASH|data abort" "$out" | tail -3 | sed 's/^/    /' || true
  pass=$((pass+1))
done

echo "hw: $pass fresh, $fail failed (of $CYCLES requested); logs in $LOGDIR"
[ "$fail" = 0 ] && [ "$pass" = "$CYCLES" ] && { echo "VERDICT: SOAK_OK"; exit 0; }
echo "VERDICT: SOAK_FAIL"; exit 1
