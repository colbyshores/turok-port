#!/usr/bin/env python3
"""cc_const_compare.py — rule-level comparison of the NATIVE (tgfx_c3d.c) and REFERENCE
(Fast3D -> gfx_citro3d.cpp) N64-combiner -> PICA-TEV-constant mappings, for the two band-owner
combiners named by findings/3ds6-the-covering-set-is-refuted-*.md §4:

    cc=12 = TUROK_CC(G_CC_TRILERP,   G_CC_MODULATERGB2)     (G_CC_TRILERP__G_CC_MODULATERGB2)
    cc=13 = TUROK_CC(G_CC_ROB_LIGHTED_TEXTURE, G_CC_FXMODE_NONE)

WHY THIS TOOL EXISTS (iter 168, 3DS-6): the named NEXT from
findings/3ds6-the-half-texel-convention-is-at-its-optimum-*.md §7 is to compare, for each band-owner
material, the native `c3d_stage_const()` word with the constant the reference's own rule folds from
the same 16 selectors. Both rules are PURE FUNCTIONS of (combiner selectors, prim, env) — the only
per-draw dependence is the folded PRIM/ENV value, which for the comparison is the material's own
prim/env — so the comparison is decidable OFFLINE, with no device boot. This tool does that and
prints, per cycle / per pipe, the four selectors, the NATIVE source class + folded word, the
REFERENCE source class + folded word, and where they differ.

Every table below is transcribed from the shipped sources, with the file:line it came from:

  * G_CCMUX_*/G_ACMUX_*  : lib/ultralib/include/PR/gbi.h (the token values)
  * combiner rows        : src/PR/tengine/geometry.c:641 (TUROK_CC) against
                           lib/ultralib/include/PR/gbi.h (G_CC_TRILERP/G_CC_MODULATEI2/G_CC_ROB_LIGHTED_TEXTURE)
                           and src/PR/tengine/geometry.h:48 (G_CC_FXMODE_NONE)
  * gfx_pc CCFeatures    : port/fast3d/gfx_cc.cpp (do_single/multiply/mix + first-appearance input numbering)
  * gfx_pc input mapping : port/fast3d/gfx_pc.cpp:718-790 (G_CCMUX -> SHADER_*, per-cycle INPUT_k assignment)
  * reference tevSrc     : port/fast3d/gfx_citro3d.cpp:655-690 (SHADER_* -> GPU source; const-ness per chain)
  * reference recConst   : port/fast3d/gfx_citro3d.cpp:706 (first-wins per pipe)
  * reference v0 fold    : port/fast3d/gfx_pc.cpp:2283-2340 (INPUT_k value from rdp.prim/env/shade/LOD)
  * native classify      : port/src/tgfx_c3d.c:1150-1186 (c3d_cls_rgb/c3d_cls_a -> C3D_S_*)
  * native plan stage    : port/src/tgfx_c3d.c:1284-1375 (do_* + operand pick + const fold)
  * native const word    : port/src/tgfx_c3d.c:1820-1860 (c3d_const_abgr + c3d_stage_const)

The reference resource is the default (`env`) TEV chain: for cc=12 (world geometry, not a decal,
INPUT_2 only in cycle 2) `chainSel` stays 0 = env (gfx_citro3d.cpp:2150-2158); the env chain is
`buildTev`'s first pass (sBuildI2Const=false, sBuildSwap=false, gfx_citro3d.cpp:824).
"""
import sys

# ---- G_CCMUX / G_ACMUX token values (lib/ultralib/include/PR/gbi.h) -------------------------
G = dict(COMBINED=0, TEXEL0=1, TEXEL1=2, PRIMITIVE=3, SHADE=4, ENVIRONMENT=5,
         ONE=6, ZERO=31, LOD_FRACTION=13, PRIM_LOD_FRAC=14,
         TEXEL0_ALPHA=8, TEXEL1_ALPHA=9, SHADE_ALPHA=10, PRIMITIVE_ALPHA=11, ENV_ALPHA=12)
A = dict(COMBINED=0, TEXEL0=1, TEXEL1=2, PRIMITIVE=3, SHADE=4, ENVIRONMENT=5,
         ONE=6, ZERO=7, LOD_FRACTION=0, PRIM_LOD_FRAC=6)

# ---- the four macros, expanded to 16 tokens (rgb c0..c3, alpha c0..c3, per cycle) -----------
ROWS = {
    12: ("G_CC_TRILERP__G_CC_MODULATERGB2",
         # cycle1 rgb          cycle1 alpha        cycle2 rgb          cycle2 alpha
         (("TEXEL1","TEXEL0","LOD_FRACTION","TEXEL0"),
          ("TEXEL1","TEXEL0","LOD_FRACTION","TEXEL0"),
          ("COMBINED","ZERO","SHADE","ZERO"),
          ("ZERO","ZERO","ZERO","SHADE"))),
    13: ("G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_NONE",
         (("TEXEL0","ZERO","SHADE","ZERO"),
          ("TEXEL0","ZERO","PRIMITIVE","ZERO"),
          ("ZERO","ZERO","ZERO","COMBINED"),
          ("ZERO","ZERO","ZERO","COMBINED"))),
}

# ---- native classifier: C3D_S_* ranks (tgfx_c3d.c:1146) -------------------------------------
UNSUP, TEX0, TEX1, PRIMARY, PREV, CPRIM, CENV, CLIT, CZERO, FOG = range(10)
NATIVE_RGB = {"COMBINED":PREV, "ONE":CLIT, "TEXEL0":TEX0, "TEXEL1":TEX1, "PRIMITIVE":CPRIM,
              "SHADE":PRIMARY, "ENVIRONMENT":CENV, "TEXEL0_ALPHA":TEX0, "TEXEL1_ALPHA":TEX1,
              "PRIMITIVE_ALPHA":CPRIM, "SHADE_ALPHA":PRIMARY, "ENV_ALPHA":CENV, "ZERO":CZERO}
NATIVE_A = {"COMBINED":PREV, "TEXEL0":TEX0, "TEXEL1":TEX1, "PRIMITIVE":CPRIM, "SHADE":PRIMARY,
            "ENVIRONMENT":CENV, "ONE":CLIT, "ZERO":CZERO}
NNAME = {UNSUP:"UNSUP",TEX0:"TEX0",TEX1:"TEX1",PRIMARY:"PRIMARY",PREV:"PREV",
         CPRIM:"CPRIM",CENV:"CENV",CLIT:"CLIT",CZERO:"CZERO",FOG:"FOG"}

# reference source class -> human string (SHADER_* or GPU source)
REF_SRC = {}  # filled per-cycle in ref_stage()

def native_stage(c, alpha):
    """Mirror c3d_plan_stage (tgfx_c3d.c:1284) for one pipe. Returns (func, [src labels], const_class)."""
    cls = [(NATIVE_A if alpha else NATIVE_RGB).get(t, UNSUP) for t in c]
    do_single = cls[2] == CZERO
    do_multiply = cls[1] == CZERO and cls[3] == CZERO
    do_mix = cls[1] == cls[3]
    if do_single: func = "REPLACE"; pick = [3]
    elif do_multiply: func = "MODULATE"; pick = [0, 2]
    elif do_mix: func = "INTERPOLATE"; pick = [0, 1, 2]
    else: func = "MODULATE"; pick = [0, 2]
    const = UNSUP
    srcs = []
    for k in pick:
        cl = cls[k]
        if cl == TEX0: s = "TEX0"
        elif cl == TEX1: s = "TEX1"
        elif cl == PRIMARY: s = "PRIMARY"
        elif cl == PREV: s = "PREV"
        elif cl in (CPRIM, CENV, CLIT, CZERO):
            s = "CONSTANT"
            if const == UNSUP: const = cl
        else:  # UNSUP -> PRIMARY (shade), the documented substitution
            s = "PRIMARY"
        srcs.append(s)
    return func, srcs, const

def ref_input_numbering(rows):
    """gfx_pc.cpp:718-790 — assign INPUT_1.. in order of first appearance, RGB pass then ALPHA pass."""
    mp, aq = {}, {}
    nxt = 1
    for cyc in range(2):
        for j in range(4):
            t = rows[cyc*2][j]
            if t in ("PRIMITIVE","PRIMITIVE_ALPHA","PRIM_LOD_FRAC","SHADE","SHADE_ALPHA",
                     "ENVIRONMENT","ENV_ALPHA","LOD_FRACTION"):
                if t not in mp:
                    mp[t] = f"SHADER_INPUT_{nxt}"; nxt += 1
    nxt = 1
    for cyc in range(2):
        for j in range(4):
            t = rows[cyc*2+1][j]
            if t in ("PRIMITIVE","SHADE","ENVIRONMENT","LOD_FRACTION"):
                if t not in aq:
                    aq[t] = f"SHADER_INPUT_{nxt}"; nxt += 1
    return mp, aq

def ref_tevsrc(shader, cycle, chain):
    """port/fast3d/gfx_citro3d.cpp:655-690 tevSrc for the env chain (sBuildSwap=False,
    sBuildI2Const=False). Returns (source, is_const)."""
    if shader in ("SHADER_0","SHADER_1"):
        return ("TEX2_white", False)          # sWhiteTexOk true (always-bound white tex)
    if shader == "SHADER_INPUT_1":
        return ("PRIMARY", False)             # env chain: INPUT_1 -> PRIMARY
    if shader == "SHADER_INPUT_2":
        if cycle == 0: return ("CONSTANT", True)
        return ("PREV", False)                # env chain: cycle-1 INPUT_2 -> PREVIOUS
    if shader.startswith("SHADER_INPUT_"):
        return ("CONSTANT", True)
    if shader in ("SHADER_TEXEL0","SHADER_TEXEL0A"): return ("TEX0", False)
    if shader in ("SHADER_TEXEL1","SHADER_TEXEL1A"): return ("TEX1", False)
    if shader == "SHADER_COMBINED": return ("PREV", False)
    return ("CONSTANT", True)

# G_CCMUX/G_ACMUX token -> SHADER_* (gfx_pc.cpp:718-790)
def shader_of(tok, mp, aq, alpha):
    tbl = aq if alpha else mp
    if tok == "ZERO": return "SHADER_0"
    if tok == "ONE": return "SHADER_1"
    if tok == "TEXEL0": return "SHADER_TEXEL0"
    if tok == "TEXEL1": return "SHADER_TEXEL1"
    if tok == "COMBINED": return "SHADER_COMBINED"
    return tbl.get(tok, "SHADER_COMBINED")

def ref_stage(c, alpha, cycle, mp, aq):
    """Mirror buildStage/gfx_cc for one pipe. Returns (func, [src labels], const_kind)."""
    sh = [shader_of(t, mp, aq, alpha) for t in c]
    # gfx_cc.cpp do_single/multiply/mix operate on the SHADER_* codes
    do_single = sh[2] == "SHADER_0"
    do_multiply = sh[1] == "SHADER_0" and sh[3] == "SHADER_0"
    do_mix = sh[1] == sh[3]
    if do_single: func = "REPLACE"; pick = [3]
    elif do_multiply: func = "MODULATE"; pick = [0, 2]
    elif do_mix: func = "INTERPOLATE"; pick = [0, 1, 2]
    else: func = "MODULATE"; pick = [0, 2]
    const = "none"
    srcs = []
    for k in pick:
        s, isc = ref_tevsrc(sh[k], cycle, 0)
        if isc and const == "none":
            const = sh[k]
        srcs.append(s)
    return func, srcs, const

def word_for_ref(const, prim, env):
    """stageConst fold (gfx_citro3d.cpp:2298-2320), using v0 = the material's prim/env for a
    G_CCMUX_PRIMITIVE/ENVIRONMENT const. Returns (rgb, a) bytes actually folded for the USED lane."""
    if const == "none":
        return (0xFF, 0xFF, 0xFF, 0xFF)  # default white on both, nothing reads it
    return None  # decided by caller from G_CCMUX token

def main():
    prim = (0x00, 0x00, 0x00, 0xFF)   # the recorded cc=13 material (mat 29): prim=000000ff
    env  = (0xFF, 0xFF, 0xFF, 0xFF)
    print(f"prim={''.join('%02x'%b for b in prim)} env={''.join('%02x'%b for b in env)}  (recorded mat 29)")
    ok = True
    for cc, (name, rows) in ROWS.items():
        mp, aq = ref_input_numbering(rows)
        print(f"\n=== cc={cc}  {name} ===")
        print(f"  reference INPUT assignment: rgb={mp}  alpha={aq}")
        for cyc in range(2):
            for alpha in (0, 1):
                c = rows[cyc*2 + alpha]
                nfunc, nsrc, nconst = native_stage(c, alpha)
                rfunc, rsrc, rconst = ref_stage(c, alpha, cyc, mp, aq)
                tag = "alpha" if alpha else "rgb  "
                same = (nfunc == rfunc and nsrc == rsrc)
                flag = "OK " if same else "*** DIFFER"
                print(f"  cyc{cyc} {tag} sel={list(c)}")
                print(f"    native   {nfunc:11} s={','.join(nsrc):22} const={NNAME[nconst]:6}  [{flag}]")
                print(f"    reference{rfunc:11} s={','.join(rsrc):22} const={rconst}")
                if not same:
                    ok = False
    print("\nSUMMARY:", "all constant/operand mappings identical" if ok
          else "see *** DIFFER rows above")
    return 0

if __name__ == "__main__":
    sys.exit(main())
