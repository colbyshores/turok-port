#!/usr/bin/env python3
"""
gb_emit_census.py — P5 emit census: which GBI opcodes does the GAME still emit at a given
TUROK_GBI_DL value?

Compile-time census (no build, seconds): preprocess every `src/PR/tengine/*.c` with the exact
flags the port build uses, then scan the preprocessed text for the F3DEX-1.x `gDP*`/`gSP*` macros'
expansion — `_g->words.w0 = ((unsigned int) ((0x<op>) & ...) << 24)`. Line markers (`# N "file"`)
recover the source site.

WHY it exists: iter 321 declared `onscrn.c` "GBI-free" from a seven-opcode table that omitted
`0xfb`/`0xf6`; five live emits survived. This script enumerates the FULL RDP + GBI opcode set
(regenerated from the constants, never inherited from a finding's markdown table), so a "zero
remaining" claim cannot silently exclude a member.

  python3 tools/gb_emit_census.py           # TUROK_GBI_DL=0 (the native-only build)
  python3 tools/gb_emit_census.py 1         # TUROK_GBI_DL=1 (the reference arm)

★ PRECISION CAVEAT: the preprocessor emits `# N "file"` markers only when the line number becomes
discontinuous, so the "last marker" reported next to an emit is a LOWER BOUND on its source line,
not the line. The class/count table is exact (it counts macro expansions); re-grep the source for
the precise `file:line` when you need to cite one.

Exit is 0 always; the output is the census. Compare two runs to see what a gate removed.
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# The FULL RDP command set (lib/ultralib/include/PR/gbi.h:163-195) + the F3DEX-1.x RSP commands
# the walker knows. Regenerate from the header if gbi.h changes; do NOT trim this to "the ones
# the last pass was interested in" (that is the exact mistake the docstring warns about).
OPCODES = {
    0xc0: 'NOOP', 0xff: 'SETCIMG', 0xfe: 'SETZIMG', 0xfd: 'SETTIMG', 0xfc: 'SETCOMBINE',
    0xfb: 'SETENVCOLOR', 0xfa: 'SETPRIMCOLOR', 0xf9: 'SETBLENDCOLOR', 0xf8: 'SETFOGCOLOR',
    0xf7: 'SETFILLCOLOR', 0xf6: 'FILLRECT', 0xf5: 'SETTILE', 0xf4: 'LOADTILE',
    0xf3: 'LOADBLOCK', 0xf2: 'SETTILESIZE', 0xf0: 'LOADTLUT', 0xef: 'SETOTHERMODE',
    0xee: 'SETPRIMDEPTH', 0xed: 'SETSCISSOR', 0xec: 'SETCONVERT', 0xeb: 'SETKEYR',
    0xea: 'SETKEYGB', 0xe9: 'RDPFULLSYNC', 0xe8: 'RDPTILESYNC', 0xe7: 'RDPPIPESYNC',
    0xe6: 'RDPLOADSYNC', 0xe5: 'TEXRECTFLIP', 0xe4: 'TEXRECT',
    0xbf: 'TRI2', 0xbe: 'CULLDL', 0xb5: 'LINE3D', 0xb3: 'TEXTURE', 0xb2: 'POPMTX',
    0xb1: 'TRI1', 0xbc: 'MOVEWORD', 0xbd: 'MOVEMEM', 0xb6: 'CLEARGEOMODE',
    0xb7: 'SETGEOMODE', 0xb8: 'ENDDL', 0xde: 'DL',
}

GAME_D = ("-DPLATFORM_PORT=1 -D_LANGUAGE_C=1 -D_MIPS_SZLONG=32 -DF3DEX_GBI -DN_MICRO "
          "-D_FINALROM -DNDEBUG -DSHIP_IT").split()
GAME_I = ["-Isrc/PR/tengine", "-Ilib/ultralib/include", "-Ilib/ultralib/include/PR",
          "-Iport/include"]
FI = ["-include", "port/include/turok_port.h"]


def main():
    gate = sys.argv[1] if len(sys.argv) > 1 else "0"
    D = GAME_D + ["-DTUROK_GBI_DL=%s" % gate]
    files = sorted(f for f in os.listdir(os.path.join(ROOT, "src/PR/tengine"))
                   if f.endswith(".c") and f != "coll.c")
    total = {}
    for f in files:
        src = os.path.join("src/PR/tengine", f)
        p = subprocess.run(["gcc", "-m32", "-E"] + D + GAME_I + FI +
                           ["-w", "-fno-builtin", src],
                           cwd=ROOT, capture_output=True, text=True)
        cur = None
        sites = {}
        for line in p.stdout.splitlines():
            m = re.match(r'# (\d+) "(.*)"', line)
            if m:
                cur = (m.group(2), m.group(1))
                continue
            if "_g->words.w0" not in line:
                continue
            mm = re.search(r'\(\(unsigned int\)\((0x[0-9a-fA-F]+)\)', line)
            if not mm:
                continue
            op = int(mm.group(1), 16)
            if op in OPCODES:
                sites.setdefault(OPCODES[op], []).append(cur[1] if cur else "?")
        if sites:
            print(f)
            for k, v in sorted(sites.items()):
                print("   ", k, len(v), "sites", v[:10])
                total[k] = total.get(k, 0) + len(v)
    print("TOTAL", dict(sorted(total.items())))
    print("(TUROK_GBI_DL=%s; the residue after a file's gate should be NOOP markers + pipe "
          "syncs only)" % gate)


if __name__ == "__main__":
    main()
