#!/usr/bin/env python3
"""cc_const_compare.py — rule-level comparison of the NATIVE (tgfx_c3d.c) and REFERENCE
(Fast3D -> gfx_citro3d.cpp) N64-combiner -> PICA-TEV mappings, for the two band-owner
combiners named by findings/3ds6-the-covering-set-is-refuted-*.md §4:

    cc=12 = TUROK_CC(G_CC_TRILERP,   G_CC_MODULATERGB2)     (G_CC_TRILERP__G_CC_MODULATERGB2)
    cc=13 = TUROK_CC(G_CC_ROB_LIGHTED_TEXTURE, G_CC_FXMODODE_NONE)

WHY THIS TOOL EXISTS (iter 168, 3DS-6): the named NEXT from
findings/3ds6-the-half-texel-convention-is-at-its-optimum-*.md §7 is to compare, for each band-owner
material, the native `c3d_stage_const()` word with the constant the reference's own rule folds from
the same 16 selectors. iter 176 bounded the device residual (`mae 6.0475`) to two files
(`port/src/tgfx_c3d.c` or `port/fast3d/gfx_citro3d.cpp`), which makes an offline rule comparison the
cheapest next question.

★★ iter 177 — THIS TOOL'S FIRST VERSION MODELLED THE WRONG REFERENCE. It assumed the reference
realises every combiner on its `env` TEV chain (the `buildTev` first pass). That is only true when the
combiner never references INPUT_2 in cycle 1: `buildTev` builds THREE chains and the per-draw selector
(`gfx_citro3d.cpp:2170-2206`) picks `envS` / `envC` / `env` from `cyc1UsesI2` and a per-batch
`batchVaries()` test. **cc=12 references SHADE at INPUT_2 in BOTH cycles** (cycle-1 rgb `c2`, cycle-1
alpha `d`), so `cyc1UsesI2` is true and cc=12 is NEVER built on `env` — it is `envS` when the shade
varies across the batch and `envC` when it does not. The three `*** DIFFER` rows the first version
printed were artifacts of that, and this version retires them. A rule comparison that models the wrong
chain reports a defect in the rules where the defect was in the model.

WHAT IT COMPARES NOW — per OPERAND, not per constant word, because the operands are where the two rule
sets can actually disagree:
  * every one of the <=3 source operands of every stage of both cycles, both pipes;
  * as a (TOKEN, DELIVERY) pair, where TOKEN is which of the 16 N64 selectors' VALUE arrives and
    DELIVERY is how it arrives (texel / per-vertex interpolant / previous stage / flat constant);
  * plus the `have_tex1` collapse, stated rather than assumed: with no second tile the native planner
    maps C3D_S_TEX1 -> GPU_TEXTURE0 (`tgfx_c3d.c:1347`), and the GL twin does the same
    (`tgfx_gl.c:476` `t1 = (u_useTex1==1) ? texture(u_tex1,v_uv) : t0`), so a combiner that names
    TEXEL1 collapses to TEXEL0 and a TRILERP lerp factor cancels out of it.

Every table below is transcribed from the shipped sources, with the file:line it came from:

  * G_CCMUX_*/G_ACMUX_*  : lib/ultralib/include/PR/gbi.h (the token values)
  * combiner rows        : src/PR/tengine/geometry.c:641 (TUROK_CC) against
                           lib/ultralib/include/PR/gbi.h (G_CC_TRILERP at :520, G_CC_MODULATEI2 at :538)
                           and src/PR/tengine/geometry.h:48 (G_CC_FXMODE_NONE), :128 (G_CC_ROB_LIGHTED_TEXTURE)
  * gfx_pc CCFeatures    : port/fast3d/gfx_cc.cpp (do_single/multiply/mix)
  * gfx_pc input mapping : port/fast3d/gfx_pc.cpp:717-820 (G_CCMUX/G_ACMUX -> SHADER_*, per-PIPE
                           first-appearance input numbering; the alpha pass's LOD_FRACTION is only
                           numbered at j==2, gfx_pc.cpp:789-795)
  * gfx_pc input VALUES  : port/fast3d/gfx_pc.cpp:2283-2340 (INPUT_k value from the token's register:
                           PRIMITIVE -> rdp.prim_color, SHADE -> the vertex colour, ENVIRONMENT -> env,
                           LOD_FRACTION -> 255 unless G_TL_LOD, ...)
  * reference tevSrc     : port/fast3d/gfx_citro3d.cpp:662-690 (SHADER_* -> GPU source, per chain)
  * reference chains     : port/fast3d/gfx_citro3d.cpp:827-840 (env / envC / envS)
  * reference chain pick : port/fast3d/gfx_citro3d.cpp:2164-2206 (cyc1UsesI2 + batchVaries)
  * reference recConst   : port/fast3d/gfx_citro3d.cpp:706 (first-wins per pipe)
  * reference stageConst : port/fast3d/gfx_citro3d.cpp:2325-2341 (a folded INPUT_k takes vertex 0's value)
  * native classify      : port/src/tgfx_c3d.c:1173-1216 (c3d_cls_rgb/c3d_cls_a -> C3D_S_*)
  * native plan stage    : port/src/tgfx_c3d.c:1309-1378 (do_* + operand pick + const fold + TEX1 collapse)
  * native const word    : port/src/tgfx_c3d.c:1895-1930 (c3d_const_abgr + c3d_stage_const)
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
         (("TEXEL1", "TEXEL0", "LOD_FRACTION", "TEXEL0"),
          ("TEXEL1", "TEXEL0", "LOD_FRACTION", "TEXEL0"),
          ("COMBINED", "ZERO", "SHADE", "ZERO"),
          ("ZERO", "ZERO", "ZERO", "SHADE"))),
    13: ("G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_NONE",
         (("TEXEL0", "ZERO", "SHADE", "ZERO"),
          ("TEXEL0", "ZERO", "PRIMITIVE", "ZERO"),
          ("ZERO", "ZERO", "ZERO", "COMBINED"),
          ("ZERO", "ZERO", "ZERO", "COMBINED"))),
}

# ---- native classifier: C3D_S_* ranks (tgfx_c3d.c:1166) -------------------------------------
UNSUP, TEX0, TEX1, PRIMARY, PREV, CPRIM, CENV, CLIT, CZERO, FOG = range(10)
NATIVE_RGB = {"COMBINED": PREV, "ONE": CLIT, "TEXEL0": TEX0, "TEXEL1": TEX1, "PRIMITIVE": CPRIM,
              "SHADE": PRIMARY, "ENVIRONMENT": CENV, "TEXEL0_ALPHA": TEX0, "TEXEL1_ALPHA": TEX1,
              "PRIMITIVE_ALPHA": CPRIM, "SHADE_ALPHA": PRIMARY, "ENV_ALPHA": CENV, "ZERO": CZERO}
NATIVE_A = {"COMBINED": PREV, "TEXEL0": TEX0, "TEXEL1": TEX1, "PRIMITIVE": CPRIM, "SHADE": PRIMARY,
            "ENVIRONMENT": CENV, "ONE": CLIT, "ZERO": CZERO}
NNAME = {UNSUP: "UNSUP", TEX0: "TEX0", TEX1: "TEX1", PRIMARY: "PRIMARY", PREV: "PREV",
         CPRIM: "CPRIM", CENV: "CENV", CLIT: "CLIT", CZERO: "CZERO", FOG: "FOG"}

# classes that the native planner folds into the single per-stage CONSTANT register
N_CONST = (CPRIM, CENV, CLIT, CZERO)


def native_stage(c, alpha):
    """Mirror c3d_plan_stage (tgfx_c3d.c:1309) for one pipe.

    Returns (func, ops) where ops is a list of (token, delivery, substituted):
      token       the N64 selector whose VALUE this operand DELIVERS (the substitute's name when the
                  planner could not classify the selector, i.e. UNSUP -> the shade)
      delivery    'texel0' | 'texel1' | 'primary' | 'prev' | 'const'
      substituted True when the selector was unclassifiable and the shade was drawn instead
                  (the `default:` arm, tgfx_c3d.c:1365-1367). The reference has no such arm.
    """
    cls = [(NATIVE_A if alpha else NATIVE_RGB).get(t, UNSUP) for t in c]
    do_single = cls[2] == CZERO
    do_multiply = cls[1] == CZERO and cls[3] == CZERO
    do_mix = cls[1] == cls[3]
    if do_single:
        func, pick = "REPLACE", [3]
    elif do_multiply:
        func, pick = "MODULATE", [0, 2]
    elif do_mix:
        func, pick = "INTERPOLATE", [0, 1, 2]
    else:
        func, pick = "MODULATE", [0, 2]          # (a-b)*c+d -> MODULATE(a,c); b,d dropped
    ops = []
    for k in pick:
        cl, tok = cls[k], c[k]
        if cl in (TEX0, TEX1):
            ops.append((tok, "texel0" if cl == TEX0 else "texel1", False))
        elif cl == PRIMARY:
            ops.append((tok, "primary", False))
        elif cl == PREV:
            ops.append((tok, "prev", False))
        elif cl in N_CONST:
            ops.append((tok, "const", False))
        else:                                     # UNSUP -> DRAWN AS THE SHADE, silently
            ops.append(("SHADE", "primary", True))
    return func, ops


def ref_numbering(rows):
    """gfx_pc.cpp:717-820 — assign INPUT_1.. per PIPE, in order of first appearance.
    RGB pass scans c[i][0][*]; ALPHA pass scans c[i][1][*]. The alpha pass numbers a LOD_FRACTION
    only at j==2 (gfx_pc.cpp:789-795 rewrites it to G_CCMUX_LOD_FRACTION there and falls through);
    at any other position an ACMUX LOD_FRACTION is read as COMBINED, which takes no number."""
    mp, aq = {}, {}
    nxt = 1
    for cyc in range(2):
        for j in range(4):
            t = rows[cyc * 2][j]
            if t in ("PRIMITIVE", "PRIMITIVE_ALPHA", "PRIM_LOD_FRAC", "SHADE", "SHADE_ALPHA",
                     "ENVIRONMENT", "ENV_ALPHA", "LOD_FRACTION"):
                if t not in mp:
                    mp[t] = nxt
                    nxt += 1
    nxt = 1
    for cyc in range(2):
        for j in range(4):
            t = rows[cyc * 2 + 1][j]
            if t == "LOD_FRACTION" and j != 2:
                continue                          # read as ACMUX_COMBINED
            if t in ("PRIMITIVE", "SHADE", "ENVIRONMENT", "LOD_FRACTION"):
                if t not in aq:
                    aq[t] = nxt
                    nxt += 1
    return mp, aq


def ref_shader(tok, plane, num):
    """gfx_pc.cpp:717-820 — token -> SHADER_* code for one pipe."""
    if tok == "ZERO":
        return "SHADER_0"
    if tok == "ONE":
        return "SHADER_1"
    if tok == "TEXEL0":
        return "SHADER_TEXEL0"
    if tok == "TEXEL1":
        return "SHADER_TEXEL1"
    if tok == "COMBINED":
        return "SHADER_COMBINED"
    if tok in ("TEXEL0_ALPHA",):
        return "SHADER_TEXEL0A"
    if tok in ("TEXEL1_ALPHA",):
        return "SHADER_TEXEL1A"
    n = num.get(tok)
    return "SHADER_INPUT_%d" % n if n else "SHADER_COMBINED"


def ref_deliver(shader, cycle, chain):
    """gfx_citro3d.cpp:662-690 `tevSrc` — SHADER_* -> GPU source for a chain.

    Returns (delivery, input_number_or_None) where delivery is
    'literal' | 'primary' | 'const' | 'prev' | 'texel0' | 'texel1'.
    """
    if shader in ("SHADER_0", "SHADER_1"):
        return ("literal", None)                  # the always-bound white texture (sWhiteTex)
    if shader == "SHADER_INPUT_1":
        return ("const", 1) if chain == "envS" else ("primary", 1)
    if shader == "SHADER_INPUT_2":
        if chain == "envS":
            return ("primary", 2)
        if chain == "envC":
            return ("const", 2)
        return ("const", 2) if cycle == 0 else ("prev", 2)   # env
    if shader.startswith("SHADER_INPUT_"):
        return ("const", int(shader.rsplit("_", 1)[1]))       # 3..7 always fold
    if shader == "SHADER_TEXEL0":
        return ("texel0", None)
    if shader == "SHADER_TEXEL1":
        return ("texel1", None)
    if shader in ("SHADER_TEXEL0A",):
        return ("texel0", None)
    if shader in ("SHADER_TEXEL1A",):
        return ("texel1", None)
    if shader == "SHADER_COMBINED":
        return ("prev", None)
    return ("const", None)


# the shader codes that are not an INPUT_k still name a selector: the value they deliver
SHADER_TOKEN = {"SHADER_0": "ZERO", "SHADER_1": "ONE",
                "SHADER_TEXEL0": "TEXEL0", "SHADER_TEXEL1": "TEXEL1",
                "SHADER_TEXEL0A": "TEXEL0_ALPHA", "SHADER_TEXEL1A": "TEXEL1_ALPHA",
                "SHADER_COMBINED": "COMBINED"}

# selectors whose value is a per-DRAW RDP register (prim_color / env_color): a flat constant and a
# per-vertex slot carry the same number for these, so the two delivery classes are interchangeable.
UNIFORM_PER_DRAW = ("PRIMITIVE", "PRIMITIVE_ALPHA", "ENVIRONMENT", "ENV_ALPHA")


def ref_stage(c, alpha, cycle, mp, aq, chain):
    """Mirror buildStage/gfx_cc for one pipe on one chain.
    Returns (func, ops) with ops = list of (token, delivery), token resolved from the INPUT number."""
    num = aq if alpha else mp
    inv = {v: k for k, v in num.items()}
    sh = [ref_shader(t, "a" if alpha else "rgb", num) for t in c]
    do_single = sh[2] == "SHADER_0"
    do_multiply = sh[1] == "SHADER_0" and sh[3] == "SHADER_0"
    do_mix = sh[1] == sh[3]
    if do_single:
        func, pick = "REPLACE", [3]
    elif do_multiply:
        func, pick = "MODULATE", [0, 2]
    elif do_mix:
        func, pick = "INTERPOLATE", [0, 1, 2]
    else:
        func, pick = "MODULATE", [0, 2]
    ops = []
    for k in pick:
        dlv, numk = ref_deliver(sh[k], cycle, chain)
        if numk is not None:
            tok = inv.get(numk, "?")
        else:
            tok = SHADER_TOKEN.get(sh[k], sh[k])
        ops.append((tok, dlv))
    return func, ops


def chain_for(rows):
    """gfx_citro3d.cpp:2170-2206 — which chain the reference builds for this combiner.

    `cyc1UsesI2` is a code fact: does cycle 1 reference SHADER_INPUT_2 anywhere (either pipe)?
    When it does NOT, `chainSel` stays 0 (env). When it does, a non-decal draw is `envS` if the
    INPUT_2 lane varies across the batch and `envC` if it is flat, otherwise `env`.
    Returns (uses_i2, cyc1_uses_i2, [chains the reference can pick]).
    """
    mp, aq = ref_numbering(rows)
    uses = cyc1 = False
    for cyc in range(2):
        for alpha in (0, 1):
            c = rows[cyc * 2 + alpha]
            num = aq if alpha else mp
            for t in c:
                if ref_shader(t, "a" if alpha else "rgb", num) == "SHADER_INPUT_2":
                    uses = True
                    if cyc == 1:
                        cyc1 = True
    if not cyc1:
        return uses, cyc1, ["env"]
    return uses, cyc1, ["envS", "envC"]


def neutralised(func, vs):
    """A lerp between two operands that deliver the SAME sample cannot depend on its factor.

    That is exactly what the `have_tex1` collapse does to cc=12's cycle 0: with one tile the native
    plan maps TEXEL1 -> GPU_TEXTURE0 (tgfx_c3d.c:1347) and the GL twin does the same
    (tgfx_gl.c:476), so INTERPOLATE(t, t, anything) == t. Mark the factor operand as neutralised so a
    rule DIFFERENCE that cannot reach a pixel is not counted as a residual candidate.
    """
    if func != "INTERPOLATE" or len(vs) != 3:
        return vs
    if vs[0][2].startswith("texel") and vs[0][2] == vs[1][2]:
        v = vs[2]
        vs[2] = ("NEUTRAL(t,t,f)", v[1], v[2], v[3], v[4])
    return vs


def verdict(nops, rops, have_tex1, chain=None):
    """Compare two operand lists as (token, delivery) pairs.

    Returns a list of per-operand verdict strings. A pair is:
      SAME      — same token, same delivery class
      EQUIV     — same token, different delivery (flat constant vs per-vertex slot); numerically equal
                  only when the token's per-draw value is uniform across the draw (PRIMITIVE and
                  ENVIRONMENT are rdp registers => always uniform; SHADE is not)
      COLLAPSED — native TEX1 collapsed to TEX0 by the no-second-tile rule while the reference samples
                  a second tile: the SAME operand but a different sample
      DIFF      — different token (a real value difference)
    """
    out = []
    for (ntok, ndlv, sub), (rtok, rdlv) in zip(nops, rops):
        nd = ndlv
        if not have_tex1 and ndlv == "texel1":
            nd = "texel0"                          # tgfx_c3d.c:1347 - the plan's own collapse
        if ntok != rtok:
            out.append(("DIFF" if not sub else "DIFF(sub)", ntok, nd, rtok, rdlv))
        elif nd == rdlv:
            out.append(("SAME", ntok, nd, rtok, rdlv))
        elif nd.startswith("texel") and rdlv.startswith("texel"):
            # same selector, but one arm samples the second tile and the other the first
            out.append(("COLLAPSED" if not have_tex1 else "DIFF(tile)",
                        ntok, nd, rtok, rdlv))
        elif {nd, rdlv} == {"const", "primary"}:
            if rtok in UNIFORM_PER_DRAW:
                out.append(("EQUIV(flat)", ntok, nd, rtok, rdlv))
            elif chain == "envC":
                # envC is only reached when batchVaries(INPUT_2) is FALSE, i.e. the lane is flat
                # across this draw, so a vertex-0 fold and a per-vertex slot carry the same number.
                out.append(("EQUIV(flat batch)", ntok, nd, rtok, rdlv))
            else:
                out.append(("FLAT?", ntok, nd, rtok, rdlv))
        else:
            out.append(("DIFF(delivery)", ntok, nd, rtok, rdlv))
    return out


# -------------------------------------------------------------------------------------------
# iter 179: the const-register VALUE join (iter 178's named NEXT). The operand decode above says
# WHICH register each stage's constant comes from; this section answers what NUMBER each arm folds
# into it, for the recorded band-owner material.
#   native    : c3d_stage_const (tgfx_c3d.c:1895-1930) -> c3d_const_abgr over mat.prim/mat.env,
#               rgb half from the rgb pipe's const class, alpha half from the alpha pipe's, and when a
#               pipe names NO constant the half is filled from the OTHER pipe's class (the `cv`
#               fallback at tgfx_c3d.c:1984).
#   reference : stageConst (gfx_citro3d.cpp:2325-2341) -> ABGR over the folded INPUT's vertex-0 value
#               (PRIMITIVE/ENVIRONMENT are per-draw RDP registers, so vertex 0 IS the register), and a
#               pipe that recorded no constant (recConst leaves 0xFF, gfx_citro3d.cpp:714-717) folds
#               to WHITE.
# The two can therefore differ only in a half that one or both pipes DO NOT READ; that is printed as
# UNUSED rather than folded into a verdict, because an unread half cannot reach a pixel.
CONST_VAL = {"PRIMITIVE": "prim", "PRIMITIVE_ALPHA": "prim", "ENVIRONMENT": "env",
             "ENV_ALPHA": "env", "ONE": "one", "ZERO": "zero"}


def _abgr(px):
    return ((px[3] << 24) | (px[2] << 16) | (px[1] << 8) | px[0]) & 0xFFFFFFFF


def _const_ops(c, alpha):
    """The const-class operands of one pipe, as tokens (first-wins, like recConst)."""
    _f, ops = native_stage(c, alpha)
    return [tok for (tok, dlv, _s) in ops if dlv == "const"]


def _ref_const_token(c, alpha, cycle, mp, aq, chain):
    """What the REFERENCE folds into this pipe's constant register, or None when it reads none.

    recConst (gfx_citro3d.cpp:714-717) only runs for a shader `tevSrc` flags as needing the constant
    register (`k` true); a folded INPUT that arrives as the interpolated PRIMARY/COMBINED sample does
    not, so on that pipe the register is written 0xFFFFFFFF (gfx_citro3d.cpp:2356) and never read.
    """
    _f, ops = ref_stage(c, alpha, cycle, mp, aq, chain)
    for (tok, dlv) in ops:
        if dlv == "const":
            return tok
    return None


def const_value_join(cc, name, rows, prim, env, live_px):
    one = (255, 255, 255, 255)
    zero = (0, 0, 0, 0)
    px = {"prim": prim, "env": env, "one": one, "zero": zero}
    print(f"\n=== const-register VALUE join — cc={cc}  {name} ===")
    print(f"  material  prim={''.join('%02x' % b for b in prim)}  env={''.join('%02x' % b for b in env)}"
          f"  (recorded: {live_px})")
    any_read_diff = False
    mp, aq = ref_numbering(rows)
    chain = "env"
    for cyc in range(2):
        crgb = _const_ops(rows[cyc * 2 + 0], 0)
        calp = _const_ops(rows[cyc * 2 + 1], 1)
        # native
        n_rgb = _abgr(px[CONST_VAL[crgb[0]]]) if crgb else None
        n_alp = _abgr(px[CONST_VAL[calp[0]]]) if calp else None
        if n_rgb is None and n_alp is None:
            nw = 0xFFFFFFFF
        else:
            nw = ((n_rgb if n_rgb is not None else n_alp) & 0x00FFFFFF) | \
                 ((n_alp if n_alp is not None else (n_rgb or 0)) & 0xFF000000)
        # reference
        r_tok_rgb = _ref_const_token(rows[cyc * 2 + 0], 0, cyc, mp, aq, chain)
        r_tok_alp = _ref_const_token(rows[cyc * 2 + 1], 1, cyc, mp, aq, chain)
        r_rgb = _abgr(px[CONST_VAL[r_tok_rgb]]) if r_tok_rgb else 0xFFFFFFFF
        r_alp = _abgr(px[CONST_VAL[r_tok_alp]]) if r_tok_alp else 0xFFFFFFFF
        rw = (r_rgb & 0x00FFFFFF) | (r_alp & 0xFF000000)
        read = [i for i in range(2) if [crgb or r_tok_rgb, calp or r_tok_alp][i]]
        diffs = []
        if 0 in read and (nw & 0x00FFFFFF) != (rw & 0x00FFFFFF):
            diffs.append("rgb")
        if 1 in read and (nw & 0xFF000000) != (rw & 0xFF000000):
            diffs.append("alpha")
        any_read_diff |= bool(diffs)
        tag = "READ-HALF SAME" if not diffs else "READ-HALF DIFF %s" % ",".join(diffs)
        unread = []
        if 0 not in read and (nw & 0x00FFFFFF) != (rw & 0x00FFFFFF):
            unread.append("rgb")
        if 1 not in read and (nw & 0xFF000000) != (rw & 0xFF000000):
            unread.append("alpha")
        print(f"  cyc{cyc}  native={nw:08x}  reference={rw:08x}  [{tag}]"
              f"  const sources native rgb={crgb or '-'} alpha={calp or '-'}"
              f" / reference rgb={r_tok_rgb or '-'} alpha={r_tok_alp or '-'}"
              + (f"  UNUSED half differs: {','.join(unread)}" if unread else ""))
    return any_read_diff


def run(cc, name, rows, have_tex1):
    mp, aq = ref_numbering(rows)
    uses, cyc1, chains = chain_for(rows)
    print(f"\n=== cc={cc}  {name} ===")
    print(f"  reference INPUT numbering : rgb={ {k: f'IN{v}' for k, v in mp.items()} }")
    print(f"                              alpha={ {k: f'IN{v}' for k, v in aq.items()} }")
    print(f"  reference uses INPUT_2    : any={uses}  cycle-1={cyc1}"
          f"  => chainSel in {chains} (never 'env' when cycle-1 uses INPUT_2)")
    print(f"  native have_tex1          : {have_tex1}"
          f"  (TEXEL1 {'-> a real second tile' if have_tex1 else 'collapses to TEXEL0'})")
    any_diff = False
    for chain in chains:
        print(f"  --- reference chain '{chain}' "
              f"({'INPUT_2 varies across the batch' if chain == 'envS' else 'INPUT_2 flat' if chain == 'envC' else 'no cycle-1 INPUT_2'}) ---")
        for cyc in range(2):
            for alpha in (0, 1):
                c = rows[cyc * 2 + alpha]
                nfunc, nops = native_stage(c, alpha)
                rfunc, rops = ref_stage(c, alpha, cyc, mp, aq, chain)
                vs = neutralised(rfunc, verdict(nops, rops, have_tex1, chain))
                tag = "alpha" if alpha else "rgb  "
                bad = [v for v in vs if v[0] != "SAME"]
                any_diff |= any(v[0].startswith("DIFF") for v in bad)
                flag = "ok" if not bad else ", ".join(v[0] for v in bad)
                print(f"    cyc{cyc} {tag} sel={list(c)}  func {nfunc}/{rfunc}  [{flag}]")
                for i, v in enumerate(vs):
                    print(f"      op{i}: native {v[1]:<13} as {v[2]:<8} | "
                          f"reference {v[3]:<13} as {v[4]:<8} => {v[0]}")
    return any_diff


def main():
    print("cc_const_compare.py — per-OPERAND decode of the two band-owner combiners.")
    print("prim/env are NOT needed for the operand comparison (they only set a folded constant's VALUE;")
    print("the question here is WHICH register each operand reads).")
    have_tex1 = 0
    if "--have-tex1" in sys.argv:
        have_tex1 = 1
    print(f"\nassumed material: have_tex1={have_tex1}  "
          f"(the recorded band owners mat 10/11 are cc=12 fl=00000005 => TGFX_MF_TEX1 clear)")
    diff = False
    for cc, (name, rows) in ROWS.items():
        diff |= run(cc, name, rows, have_tex1)
    print("\nSUMMARY:", "a TOKEN-level difference remains (see DIFF rows)" if diff
          else "no TOKEN-level difference on any chain the reference can pick")
    if "--const-values" in sys.argv:
        # The four largest per-material residuals are the cc=13 viewmodel materials (findings/
        # 3ds6-the-covering-set-is-refuted-and-the-tex-column-was-reading-the-wrong-tile.md §2);
        # their recorded primitive stage dump is `mat prim=000000ff env=ffffffff fog=000000 fa=-1`
        # (findings/3ds6-the-light-set-is-refuted-and-the-cc13-plan-is-correct.md §2).
        vd = False
        vd |= const_value_join(13, ROWS[13][0], ROWS[13][1], (0, 0, 0, 255), (255, 255, 255, 255),
                               "mat prim=000000ff env=ffffffff, iter 156 §2 dump")
        print("\nVALUE SUMMARY:", "a READ half of a stage constant differs" if vd
              else "every READ half of every stage constant is bit-identical; only unread halves differ")
    return 0


if __name__ == "__main__":
    sys.exit(main())
