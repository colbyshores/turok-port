#!/usr/bin/env bash
# tools/hw_guard.sh -- sourced by every script that can reach a physical console. FAILS CLOSED.
#
# Ported from Perfect Dark's tools/hw_guard.sh (owner directive 2026-11-24) so the Turok
# hardware loop obeys the same contract the sibling ports (PD, MDK, Forsaken) obey.
#
#   - No agent may push to ANY physical 3DS until Cole says otherwise. The scripts run only if
#     run-data/HARDWARE_ALLOWED exists in the MAIN checkout. ONLY Cole creates that file; an
#     agent must never create it, bypass this guard, or run 3dslink / atmctl by hand instead.
#   - Even when hardware is allowed, ONLY the Old 3DS appliance may be contacted. The Turok soak
#     uses the same appliance as PD/MDK/Forsaken: 192.168.4.167 (old3ds-lan167).
#
# The gate file is LOCAL (run-data/ is gitignored) — it is a permission, not a source artifact.
_hw_gitdir=$(git -C "$(dirname "${BASH_SOURCE[0]}")" rev-parse --path-format=absolute --git-common-dir 2>/dev/null)
if [ -z "$_hw_gitdir" ] || [ ! -e "${_hw_gitdir%/.git}/run-data/HARDWARE_ALLOWED" ]; then
    echo "REFUSED ($(basename "${BASH_SOURCE[0]}")): no agent may push to a physical 3DS (owner directive 2026-11-24; see CLAUDE.md). Create run-data/HARDWARE_ALLOWED only if Cole says so; until then record the measurement as OWED and keep working emulator-side." >&2
    exit 3
fi
unset _hw_gitdir

# Even when hardware is allowed, ONLY the Old 3DS appliance may be contacted. Call after the
# target address is final.
hw_check_ip() {
    [ "$1" = "192.168.4.167" ] && return 0
    echo "REFUSED ($(basename "${BASH_SOURCE[0]}")): target '$1' is not the Old 3DS appliance 192.168.4.167; no other console may be contacted (owner directive 2026-11-24)." >&2
    exit 3
}
