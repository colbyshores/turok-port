#!/usr/bin/env bash
# check_unaligned_stores.sh -- gate for the 3DS misaligned-access contract (port/include/turok_align.h).
#
#   tools/check_unaligned_stores.sh [BUILD_DIR]     (default build_3ds; a finished `make -f Makefile.3ds` tree)
#
# The turok_memcpy_unaligned() call sites whose source OR destination is a byte-parsed buffer (so the
# access may be misaligned) are only safe because GCC lowers a constant 4/12-byte memcpy through void*
# to single `ldr`/`str`. A toolchain change could fuse them into ldm/stm/ldrd/strd/vldr/vstr, which
# fault on a non-4-aligned address on the ARM11. This recompiles the four translation units with the
# exact Makefile.3ds command plus -g, disassembles with line info, and fails if any instruction
# attributed to a listed source line is one of those. A site that yields no instructions also fails
# (the line moved: update SITES below).
# Exit 0 = safe, 1 = unsafe instruction (or site not found), 2 = tooling missing.
set -u
cd "$(dirname "$0")/.."
B=${1:-build_3ds}
DK=${DEVKITARM:-/opt/devkitpro/devkitARM}
OD=$DK/bin/arm-none-eabi-objdump
[ -x "$OD" ] || { echo "check_unaligned_stores: $OD missing" >&2; exit 2; }
SITES="src/PR/tengine/wallcoll.c:30 src/PR/tengine/wallcoll.c:31 src/PR/tengine/scene.c:516
src/PR/tengine/geometry.c:2837 src/PR/tengine/geometry.c:2909"
BAD='^[[:space:]]*[0-9a-f]+:[[:space:]]+([0-9a-f]{8}[[:space:]]+)?(ldm|stm|ldrd|strd|vldr|vstr|vldm|vstm|vld1|vst1)[a-z.0-9]*[[:space:]]'
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
fail=0
for src in $(echo "$SITES" | tr ' ' '\n' | cut -d: -f1 | sort -u); do
	obj=$B/obj/$src.o
	cmd=$(make -f Makefile.3ds BUILD="$B" -n -W "$src" "$obj" 2>/dev/null | grep -- " -c $src " | head -1)
	[ -n "$cmd" ] || { echo "check_unaligned_stores: no compile command for $src (build $B first)" >&2; exit 2; }
	cmd=${cmd/ -o $obj/ -g -o $T/x.o}
	eval "$cmd" 2>"$T/cc.err" || { echo "compile failed: $src"; cat "$T/cc.err"; exit 2; }
	"$OD" -d -l --inlines "$T/x.o" > "$T/dis.txt"
	for site in $(echo "$SITES" | tr ' ' '\n' | grep "^$src:"); do
		line=${site#*:}
		# instructions after a "<path>/<file>.c:<line>" marker until the next marker
		awk -v f="${src##*/}" -v l="$line" '
			# objdump --inlines: each instruction is preceded by its marker lines ("<path>:<line>" and
			# "inlined by <path>:<line> (fn)"); an instruction belongs to the site if any of them matches.
			/^[[:space:]]*[0-9a-f]+:/ { if (cur) print; afterinsn = 1; next }
			/^(inlined by )?[^ \t]+:[0-9]+( \(.*\))?$/ {
				if (afterinsn) { cur = 0; afterinsn = 0 }
				if ($0 ~ ("/" f ":" l "( |$)")) cur = 1; next }' "$T/dis.txt" > "$T/site.txt"
		n=$(wc -l < "$T/site.txt")
		if [ "$n" -eq 0 ]; then echo "FAIL  $site: no instructions attributed (line moved?)"; fail=1; continue; fi
		if grep -E "$BAD" "$T/site.txt" >"$T/bad.txt"; then
			echo "FAIL  $site: misalignment-unsafe instruction(s):"; sed 's/^/        /' "$T/bad.txt"; fail=1
		else
			echo "ok    $site: $n insns, mem ops: $(grep -oE '\b(ldr|str)[a-z]*\b' "$T/site.txt" | sort | uniq -c | tr '\n' ' ')"
		fi
	done
done
[ $fail -eq 0 ] && echo "check_unaligned_stores: PASS" || echo "check_unaligned_stores: FAIL"
exit $fail
