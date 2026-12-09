#!/bin/sh
# check_hwi_sites.sh -- keep the hardware-harness markers minimal.
#
#   tools/check_hwi_sites.sh            exit 0 = clean, 1 = a violation (printed)
#
# port/include/turok_hwinstr.h is the only harness surface in the tree: its markers compile to no code
# outside a harness build, and the hook definitions live in the hw-soak harness overlay. This checks
# every tracked .c/.cpp/.h/.inc file:
#   (1) TUROK_HW_HARNESS appears only in turok_hwinstr.h (no harness #if blocks at call sites);
#   (2) the hook functions (plat3dsHw*, plat3dsTick) are named only there (sites use the macros);
#   (3) one marker per line;
#   (4) every zone opened in a file is also closed in it;
#   (5) the number of marker lines stays at or below CEILING. Lower CEILING when sites are removed;
#       raising it is a reviewed decision, not a fix for a failing check.
set -u
cd "$(dirname "$0")/.."
CEILING=96
HDR=port/include/turok_hwinstr.h
fail=0

files=$(git ls-files '*.c' '*.cpp' '*.h' '*.inc' | grep -vx "$HDR")

hits=$(echo "$files" | xargs grep -n 'TUROK_HW_HARNESS' 2>/dev/null)
[ -n "$hits" ] && { echo "check_hwi_sites: TUROK_HW_HARNESS outside $HDR:"; echo "$hits"; fail=1; }

hits=$(echo "$files" | xargs grep -nE 'plat3dsHw[A-Za-z]*|plat3dsTick' 2>/dev/null)
[ -n "$hits" ] && { echo "check_hwi_sites: harness hook named outside $HDR (use the HWI_ macros):"; echo "$hits"; fail=1; }

MARK='HWI_(ZONE_BEGIN|ZONE_END|COUNT|MARK)\('
sites=$(echo "$files" | xargs grep -nE "$MARK" 2>/dev/null)

hits=$(echo "$sites" | awk -v re="$MARK" '{ s = $0; n = gsub(re, "", s); if (n > 1) print }')
[ -n "$hits" ] && { echo "check_hwi_sites: more than one marker on a line:"; echo "$hits"; fail=1; }

hits=$(echo "$sites" | sed -nE 's/^([^:]+):[0-9]+:.*HWI_ZONE_(BEGIN|END)\(([A-Za-z0-9_]+)\).*/\1 \3 \2/p' | sort -u |
	awk '{ k = $1 " " $2; seen[k] = seen[k] " " $3 }
	     END { for (k in seen) if (seen[k] !~ /BEGIN/ || seen[k] !~ /END/) print k ":" seen[k] }')
[ -n "$hits" ] && { echo "check_hwi_sites: zone not both opened and closed in its file (file zone: seen):"; echo "$hits"; fail=1; }

n=0
[ -n "$sites" ] && n=$(echo "$sites" | wc -l)
nfiles=0
[ -n "$sites" ] && nfiles=$(echo "$sites" | cut -d: -f1 | sort -u | wc -l)
if [ "$n" -gt "$CEILING" ]; then
	echo "check_hwi_sites: $n marker lines in $nfiles files exceeds the ceiling $CEILING"
	fail=1
fi

if [ $fail = 0 ]; then
	echo "check_hwi_sites: PASS - $n marker lines in $nfiles files (ceiling $CEILING); TUROK_HW_HARNESS only in $HDR"
else
	echo "check_hwi_sites: FAIL"
fi
exit $fail
