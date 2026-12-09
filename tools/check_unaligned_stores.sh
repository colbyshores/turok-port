#!/usr/bin/env bash
# check_unaligned_stores.sh -- gate for the 3DS misaligned-access contract (port/include/turok_align.h).
#
#   tools/check_unaligned_stores.sh [BUILD_DIR]     (default build_3ds; a finished `make -f Makefile.3ds` tree)
#
# Every constant-size turok_memcpy_unaligned() call copies out of (or, for a few, into) a byte-parsed
# buffer, so one side of the copy may be misaligned. That is only safe because GCC lowers a constant-size
# memcpy through void* to single `ldr`/`str`. A toolchain change could fuse it into ldm/stm/ldrd/strd/
# vldr/vstr/vldm/vstm/vld1/vst1, which fault on a non-4-aligned address on the ARM11.
#
# This recompiles each translation unit in SITES with the exact Makefile.3ds command plus -g, disassembles
# with `objdump -d -l --inlines`, and checks every instruction attributed to a call-site line:
#   - a multi-word / dual / VFP / NEON LOAD fails unless its base is sp or pc (a stack slot or literal);
#   - such a STORE fails unless its base is sp, or the call's destination is a named object (`&name`,
#     naturally aligned: a local or global), whose store is the only memory the copy writes.
# Call sites are found in the source by name on every run and matched to their function through the
# "inlined by <file>:<line> (<function>)" markers, so line drift needs no edit here. SITES lists each
# site as "<file> <function>" (one row per call; a function with three calls has three rows); the gate
# fails if the source has a site SITES does not list, or SITES lists one the source no longer has, or a
# site yields no instructions.
# Loads the compiler merged into another line's code (CSE) are attributed to that line, not the site;
# for the current build the only such case (wallcoll.c CLine__Construct) reuses turok_rd_f32's `ldr`s.
# Exit 0 = safe, 1 = unsafe instruction (or site list out of date), 2 = tooling missing.
set -u
cd "$(dirname "$0")/.."
B=${1:-build_3ds}
DK=${DEVKITARM:-/opt/devkitpro/devkitARM}
OD=$DK/bin/arm-none-eabi-objdump
[ -x "$OD" ] || { echo "check_unaligned_stores: $OD missing" >&2; exit 2; }
SITES="
src/PR/tengine/geometry.c CGeometry__MorphInc
src/PR/tengine/geometry.c CGeometry__Morph
src/PR/tengine/map.c DoRevealMap
src/PR/tengine/map.c DoRevealMap
src/PR/tengine/map.c DoRevealMap
src/PR/tengine/map.c DoDrawMap
src/PR/tengine/map.c DoDrawMap
src/PR/tengine/map.c DoDrawMap
src/PR/tengine/map.c DoDrawMap
src/PR/tengine/romstruc.c CGameRegion__GetGroundNormal
src/PR/tengine/romstruc.c CGameRegion__GetGroundNormal
src/PR/tengine/romstruc.c CGameRegion__GetGroundNormal
src/PR/tengine/romstruc.c CGameRegion__GetGroundHeight
src/PR/tengine/romstruc.c CGameRegion__GetGroundIntersection
src/PR/tengine/romstruc.c CGameObjectInstance__CalculateOrientationMatrix
src/PR/tengine/scene.c CScene__WarpPointsReceived
src/PR/tengine/unicol.c CCollide__IntersectCylinder
src/PR/tengine/wallcoll.c CLine__Construct
src/PR/tengine/wallcoll.c CLine__Construct
src/PR/tengine/wradcol.c CWallRadiusCollision2__Recurse
src/PR/tengine/wradcol.c CWallRadiusCollision2__Recurse
"
LOADS='ldm[a-z.]*|ldrd[a-z.]*|vldr[a-z.0-9]*|vldm[a-z.0-9]*|vld1[a-z.0-9]*'
STORES='stm[a-z.]*|strd[a-z.]*|vstr[a-z.0-9]*|vstm[a-z.0-9]*|vst1[a-z.0-9]*'
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
fail=0
# every call in the tree must be in a listed file
for f in $(git grep -l 'turok_memcpy_unaligned(' -- src port ':!port/include/turok_align.h'); do
	echo "$SITES" | grep -q "^$f " || { echo "FAIL  $f calls turok_memcpy_unaligned but is not in SITES"; fail=1; }
done
for src in $(echo "$SITES" | awk 'NF {print $1}' | sort -u); do
	obj=$B/obj/$src.o
	cmd=$(make -f Makefile.3ds BUILD="$B" -n -W "$src" "$obj" 2>/dev/null | grep -- " -c $src " | head -1)
	[ -n "$cmd" ] || { echo "check_unaligned_stores: no compile command for $src (build $B first)" >&2; exit 2; }
	cmd=${cmd/ -o $obj/ -g -o $T/x.o}
	eval "$cmd" 2>"$T/cc.err" || { echo "compile failed: $src"; cat "$T/cc.err"; exit 2; }
	"$OD" -d -l --inlines "$T/x.o" > "$T/dis.txt"
	# one record per (instruction, marker of this file): "<line>\t<function>\t<instruction>". Each
	# instruction is preceded by its marker lines ("<path>:<line>" and "inlined by <path>:<line> (fn)").
	awk -v f="${src##*/}" '
		/^[^ \t]+\(\):$/ { fn = substr($0, 1, length($0) - 3); if (after) { n = 0; after = 0 } next }
		/^[[:space:]]*[0-9a-f]+:/ { for (i = 1; i <= n; i++) print m[i] "\t" $0; after = 1; next }
		/^(inlined by )?[^ \t]+:[0-9]+( \(discriminator [0-9]+\))?( \(.*\))?$/ {
			if (after) { n = 0; after = 0 }
			s = $0; sub(/^inlined by /, "", s)
			if (s !~ ("(^|/)" f ":")) next
			split(s, a, " "); line = a[1]; sub(/.*:/, "", line)
			sub(/ \(discriminator [0-9]+\)/, "", s)
			g = fn; if (match(s, / \([^()]+\)$/)) g = substr(s, RSTART + 2, RLENGTH - 3)
			m[++n] = line "\t" g; next }' "$T/dis.txt" > "$T/rec.txt"
	# the call sites, from the source (code lines only)
	grep -n 'turok_memcpy_unaligned(' "$src" | grep -vE '^[0-9]+:[[:space:]]*(\*|/[*/])' > "$T/calls.txt"
	: > "$T/found.txt"
	while IFS= read -r call; do
		line=${call%%:*}; text=${call#*:}
		awk -F'\t' -v l="$line" '$1 == l' "$T/rec.txt" | sort -u > "$T/site.txt"
		fns=$(cut -f2 "$T/site.txt" | grep -v '^turok_memcpy_unaligned$' | sort -u | tr '\n' ' ')
		site="$src:$line"
		n=$(wc -l < "$T/site.txt")
		if [ "$n" -eq 0 ]; then echo "FAIL  $site: no instructions attributed"; fail=1; continue; fi
		for g in $fns; do echo "$g" >> "$T/found.txt"; done
		dest=buffer
		echo "$text" | grep -qE 'turok_memcpy_unaligned\([[:space:]]*&[A-Za-z_][A-Za-z0-9_]*[[:space:]]*,' && dest=named
		cut -f3- "$T/site.txt" | awk -v loads="^($LOADS)\$" -v stores="^($STORES)\$" -v dest=$dest '
			{ op = $3                                  # "<addr>: <encoding> <mnemonic> <operands>"
			  if (op !~ loads && op !~ stores) next
			  rest = $0; sub(/.*\t[a-z0-9.]+[ \t]+/, "", rest)
			  if (rest ~ /\[/) { base = rest; sub(/^[^[]*\[/, "", base); sub(/[],].*/, "", base) }
			  else { base = rest; sub(/[!, ].*/, "", base) }
			  ok = (base == "sp") || (op ~ loads && base == "pc") || (op ~ stores && dest == "named")
			  if (!ok) print }' > "$T/bad.txt"
		if [ -s "$T/bad.txt" ]; then
			echo "FAIL  $site (${fns% }, dest $dest): misalignment-unsafe instruction(s):"; sed 's/^/        /' "$T/bad.txt"; fail=1
		else
			echo "ok    $site (${fns% }, dest $dest): $n insns, mem ops: $(cut -f3- "$T/site.txt" | grep -oE '\b(ldr|str|ldm|stm|vldr|vstr)[a-z]*\b' | sort | uniq -c | awk '{printf "%s %s ", $1, $2}' | tr '\n' ' ')"
		fi
	done < "$T/calls.txt"
	# the sites found must be exactly the SITES rows for this file
	want=$(echo "$SITES" | awk -v s="$src" '$1 == s {print $2}' | sort | tr '\n' ' ')
	got=$(sort "$T/found.txt" | tr '\n' ' ')
	if [ "$want" != "$got" ]; then
		echo "FAIL  $src: call sites by function [$got] != SITES [$want] (update SITES)"; fail=1
	fi
done
[ $fail -eq 0 ] && echo "check_unaligned_stores: PASS" || echo "check_unaligned_stores: FAIL"
exit $fail
