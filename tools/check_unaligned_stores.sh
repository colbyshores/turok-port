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
# Loads the compiler merges into another line's code (CSE) are attributed to that line, not the site, so
# a second pass scans the WHOLE body of every section that holds a call site: each multi-word / dual /
# VFP / NEON access outside the call-site lines whose base is not provably sp-, pc- or global-derived
# (straight-line tracking, reset at every branch target) is listed. Those accesses were triaged by hand
# (docs/merge-evidence/perf-o3ds-60fps.md, "check_unaligned_stores full-body triage"); TRIAGED records,
# per section, how many there are and a fingerprint of their (load/store, file, source text). Any change
# fails the gate until the new list is triaged and TRIAGED updated (LIST=1 prints every access).
# Triage of the current list (devkitARM GCC 15.2.0 -O2), none derived from a byte-parsed source:
#   A engine objects through their pointers: CGameObjectInstance (pThis, pInstance, pInst, incl. its
#     m_BoundsRect), CCollide (pThis, p_wc->pCollide), CWallRadiusCollision2 (p_wc -> the caller's local
#     wallCollision), CLine (pThis: CCollision::m_Line[] or a caller local), CScene::m_WarpPoint and
#     CEngineApp (GetApp()), CTurokMovement, the vNormalCache static, the caller's float behind *Out;
#   B locals reached through a register the tracker dropped at a branch merge: vTCorners (DoDrawMap; the
#     V[] of the inlined CBoundsRect__EncloseVectors), clip[] (DoDrawMap: `ldrd` of clip[cEdge] and
#     clip[cNextEdge] through a pointer set to sp+96 and stepped by 4, so 4-aligned), qRotY;
#   C m_pEA->m_CollisionHeight (romstruc.c CalculateOrientationMatrix): the CEnemyAttributes array of a cart
#     unindexed set, not one of the byte-parsed buffers above; the AI reads it with vldr everywhere.
# In every function the copied value is then read from its aligned local (_vc, _alignedCorner, _bnd,
# _c0-_c2, vPoint, vCorner, _vca/_vcb, CLine__Construct's turok_rd_f32 locals), never from the source.
# Exit 0 = safe, 1 = unsafe instruction (or site list / triage out of date), 2 = tooling missing.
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
# Full-body triage: "<section without .text.> <accesses> <fingerprint>" (see the header).
TRIAGED="
CGeometry__Morph 0 da39a3ee5e
CGeometry__MorphInc 0 da39a3ee5e
DoDrawMap.part.0.isra.0 12 813f4fc92e
DoRevealMap 1 9e329ac751
CGameObjectInstance__CalculateOrientationMatrix 33 da0dbfe58f
CGameRegion__GetGroundHeight 0 da39a3ee5e
CGameRegion__GetGroundIntersection 2 aba2afa5c7
CGameRegion__GetGroundNormal 2 31eca78eec
CScene__WarpPointsReceived 4 adc8f8f4cd
CCollide__IntersectCylinder 11 d8cc1fa917
CLine__Construct 6 0b8a1c6329
CWallRadiusCollision2__Recurse 42 6ea065b87a
"
LOADS='ldm[a-z.]*|ldrd[a-z.]*|vldr[a-z.0-9]*|vldm[a-z.0-9]*|vld1[a-z.0-9]*'
STORES='stm[a-z.]*|strd[a-z.]*|vstr[a-z.0-9]*|vstm[a-z.0-9]*|vst1[a-z.0-9]*'
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
# The full-body scanner: scan.py <dis> <file.c> <site lines,> <section>... prints one line per access
# "<section>\t<addr>\t<insn>\t<file:line>\t<L|S>|<file>|<source text>". A register counts as sp- or
# global-derived only along straight-line code (add/sub/mov from sp, a literal-pool address, or such a
# register); every branch target forgets everything, so control flow cannot make an access look safe.
cat > "$T/scan.py" <<'EOF'
import re, sys
dis, cfile, sites, secs = sys.argv[1], sys.argv[2], set(x for x in sys.argv[3].split(',') if x), set(sys.argv[4:])
insn_re = re.compile(r'^\s*([0-9a-f]+):\s+[0-9a-f]{8}\s+(\S+)\s*(.*)$')
mark_re = re.compile(r'^(?:inlined by )?(\S+):(\d+)(?: \(discriminator \d+\))?(?: \(.*\))?$')
MULTI = re.compile(r'^(ldm|stm|ldrd|strd|vldr|vstr|vldm|vstm|vld1|vst1)')
LOAD = re.compile(r'^(ldm|ldrd|vldr|vldm|vld1)')
NODEST = re.compile(r'^(str|stm|cmp|cmn|tst|teq|b|bx|push|vstr|vstm|vst1|vcmp|vmrs|nop|svc|pld|dmb|mcr)')
REGS = set('r%d' % i for i in range(13)) | {'ip', 'lr', 'fp', 'sl', 'sb'}
src_cache = {}
def text(path, n):
    if path not in src_cache:
        try: src_cache[path] = open(path, errors='replace').read().split('\n')
        except OSError: src_cache[path] = []
    t = src_cache[path][n - 1] if 0 < n <= len(src_cache[path]) else ''
    return ' '.join(t.split())
body = {}; sec = None
for ln in open(dis).read().split('\n'):
    if ln.startswith('Disassembly of section '):
        sec = ln.split()[3].rstrip(':'); continue
    if sec in secs: body.setdefault(sec, []).append(ln)
for sec, lines in body.items():
    targets = set()
    for ln in lines:
        m = insn_re.match(ln)
        if m and re.match(r'^b(?!l|ic)[a-z]*$', m.group(2)):
            t = re.match(r'([0-9a-f]+)', m.group(3))
            if t: targets.add(int(t.group(1), 16))
    spd, glob, marks, after = set(), set(), [], False
    for ln in lines:
        m = insn_re.match(ln)
        if not m:
            mm = mark_re.match(ln)
            if mm or re.match(r'^\S+\(\):$', ln):
                if after: marks, after = [], False
                if mm: marks.append((mm.group(1), int(mm.group(2))))
            continue
        after = True
        addr, op = int(m.group(1), 16), m.group(2)
        args = re.split(r'\t@|\s@ ', m.group(3))[0].strip()
        if addr in targets: spd, glob = set(), set()
        ops = [a.strip() for a in re.split(r',(?![^\[{]*[\]}])', args)]
        if MULTI.match(op):
            b = re.search(r'\[(\w+)', args) if '[' in args else re.match(r'(\w+)', args)
            base = b.group(1)
            on_site = any(p.split('/')[-1] == cfile and str(n) in sites for p, n in marks)
            safe = base == 'sp' or (base == 'pc' and LOAD.match(op)) or base in spd or base in glob
            if not safe and not on_site and marks:
                p, n = marks[0]
                print('%s\t%x\t%s %s\t%s:%d\t%s|%s|%s' % (sec, addr, op, args, p.split('/')[-1], n,
                      'L' if LOAD.match(op) else 'S', p.split('/')[-1], text(p, n)))
            if LOAD.match(op):
                for r in re.findall(r'\b(r\d+|ip|lr|fp|sl|sb)\b', args.split('{')[1] if '{' in args else ','.join(ops[:2])):
                    spd.discard(r); glob.discard(r)
            continue
        if op.startswith('bl'):
            for r in ('r0', 'r1', 'r2', 'r3', 'ip', 'lr'): spd.discard(r); glob.discard(r)
            continue
        if NODEST.match(op) or not ops or ops[0] not in REGS: continue
        dst = ops[0]
        from_sp = (re.match(r'^(add|sub)$', op) and len(ops) == 3 and (ops[1] == 'sp' or ops[1] in spd) and ops[2].startswith('#')) \
            or (op == 'mov' and len(ops) == 2 and (ops[1] == 'sp' or ops[1] in spd))
        from_gl = (op == 'ldr' and len(ops) > 1 and ops[1].startswith('[pc')) \
            or (re.match(r'^(add|sub)$', op) and len(ops) == 3 and ops[1] in glob and ops[2].startswith('#')) \
            or (op == 'mov' and len(ops) == 2 and ops[1] in glob)
        if op.startswith('ldr') and re.search(r'\]!$|\], ', args):     # base writeback: base changes
            wb = re.search(r'\[(\w+)', args).group(1); spd.discard(wb); glob.discard(wb)
        spd.discard(dst); glob.discard(dst)
        if from_sp: spd.add(dst)
        if from_gl: glob.add(dst)
EOF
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
	# one record per (instruction, marker of this file): "<line>\t<function>\t<section>\t<instruction>". Each
	# instruction is preceded by its marker lines ("<path>:<line>" and "inlined by <path>:<line> (fn)").
	awk -v f="${src##*/}" '
		/^Disassembly of section / { sec = $4; sub(/:$/, "", sec); next }
		/^[^ \t]+\(\):$/ { fn = substr($0, 1, length($0) - 3); if (after) { n = 0; after = 0 } next }
		/^[[:space:]]*[0-9a-f]+:/ { for (i = 1; i <= n; i++) print m[i] "\t" sec "\t" $0; after = 1; next }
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
		cut -f4- "$T/site.txt" | awk -v loads="^($LOADS)\$" -v stores="^($STORES)\$" -v dest=$dest '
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
			echo "ok    $site (${fns% }, dest $dest): $n insns, mem ops: $(cut -f4- "$T/site.txt" | grep -oE '\b(ldr|str|ldm|stm|vldr|vstr)[a-z]*\b' | sort | uniq -c | awk '{printf "%s %s ", $1, $2}' | tr '\n' ' ')"
		fi
	done < "$T/calls.txt"
	# the sites found must be exactly the SITES rows for this file
	want=$(echo "$SITES" | awk -v s="$src" '$1 == s {print $2}' | sort | tr '\n' ' ')
	got=$(sort "$T/found.txt" | tr '\n' ' ')
	if [ "$want" != "$got" ]; then
		echo "FAIL  $src: call sites by function [$got] != SITES [$want] (update SITES)"; fail=1
	fi
	# Full-body scan: every section that holds a call site, every multi-word / VFP / NEON access whose
	# base is not provably sp-, pc- or global-derived, outside the call-site lines (judged above).
	sites=$(cut -d: -f1 "$T/calls.txt" | tr '\n' ',')
	secs=$(awk -F'\t' -v l=",$sites" 'index(l, "," $1 ",") {print $3}' "$T/rec.txt" | sort -u)
	python3 "$T/scan.py" "$T/dis.txt" "${src##*/}" "$sites" $secs > "$T/hits.txt" || { echo "scan failed: $src"; exit 2; }
	for sec in $secs; do
		name=${sec#.text.}
		awk -F'\t' -v s="$sec" '$1 == s' "$T/hits.txt" > "$T/sh.txt"
		n=$(wc -l < "$T/sh.txt")
		fp=$(cut -f5 "$T/sh.txt" | LC_ALL=C sort | sha1sum | cut -c1-10)
		want=$(echo "$TRIAGED" | awk -v s="$name" '$1 == s {print $2 " " $3}')
		[ -n "$want" ] || want="0 $(printf '' | sha1sum | cut -c1-10)"
		if [ "$n $fp" = "$want" ]; then
			echo "ok    body $name: $n non-sp accesses, all triaged (fingerprint $fp)"
		else
			echo "FAIL  body $name: $n non-sp multi-word/VFP accesses (fingerprint $fp) != triaged [$want]; re-triage, then update TRIAGED:"
			cut -f2-4 "$T/sh.txt" | sed 's/^/        /'; fail=1
		fi
		[ -n "${LIST:-}" ] && cut -f2-5 "$T/sh.txt" | sed "s/^/        $name /"
	done
done
[ $fail -eq 0 ] && echo "check_unaligned_stores: PASS" || echo "check_unaligned_stores: FAIL"
exit $fail
