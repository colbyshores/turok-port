---
title: "3DS-6 — the band-owner constant lane is unused and identical; the named difference is the cycle-1 SHADE operand (native PRIMARY vs reference PREV) and the cc=13 alpha PRIM vs shade"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 168
confidence: medium
project: turok
tags: [gbi-free, 3ds, parity, combiner, tev, constant, 3ds-6, instrument]
---

# 3DS-6 — the band-owner constant lane is unused; the real difference is the cycle-1 SHADE operand

**Box NOT ticked** (`mae 6.0475` standing arm). This unit is the named NEXT of
[`3ds6-the-half-texel-convention-is-at-its-optimum-and-a-position-shift-cannot-raise-variance.md`](3ds6-the-half-texel-convention-is-at-its-optimum-and-a-position-shift-cannot-raise-variance.md)
§7: print the band-owner materials' native `c3d_stage_const()` word
([`port/src/tgfx_c3d.c:1833`](../../../port/src/tgfx_c3d.c)) beside the constant the **reference's** own
rule folds from the same 16 selectors (`recConst`, [`port/fast3d/gfx_citro3d.cpp:706`](../../../port/fast3d/gfx_citro3d.cpp)).

It answers the question **offline**, because both rules are pure functions of (16 selectors, prim, env) and
the per-draw dependence is only the folded PRIM/ENV value — which for a rule comparison is the material's own
prim/env. So no device boot is spent; the deliverable is a hermetic tool plus the result it prints. The tool
is [`tools/cc_const_compare.py`](../../../tools/cc_const_compare.py); every table in it cites its source line.

## 1. The two band owners (decoded, verified)

From [`src/PR/tengine/geometry.c:641`](../../../src/PR/tengine/geometry.c) (`TUROK_CC`) against
`lib/ultralib/include/PR/gbi.h` and [`src/PR/tengine/geometry.h:48`](../../../src/PR/tengine/geometry.h):

| cc | macro | cycles |
|---|---|---|
| **12** | `TUROK_CC(G_CC_TRILERP, G_CC_MODULATERGB2)` | c0 = `TEXEL1,TEXEL0,LOD_FRACTION,TEXEL0` (both pipes); c1 = rgb `COMBINED,0,SHADE,0`, a `0,0,0,SHADE` |
| **13** | `TUROK_CC(G_CC_ROB_LIGHTED_TEXTURE, G_CC_FXMODE_NONE)` | c0 = rgb `TEXEL0,0,SHADE,0`, a `TEXEL0,0,PRIMITIVE,0`; c1 = `0,0,0,COMBINED` (both pipes) |

## 2. What the tool prints (verbatim)

```
=== cc=12  G_CC_TRILERP__G_CC_MODULATERGB2 ===
  reference INPUT assignment: rgb={'LOD_FRACTION': 'SHADER_INPUT_1', 'SHADE': 'SHADER_INPUT_2'}  alpha={'LOD_FRACTION': 'SHADER_INPUT_1', 'SHADE': 'SHADER_INPUT_2'}
  cyc0 rgb   sel=['TEXEL1', 'TEXEL0', 'LOD_FRACTION', 'TEXEL0']
    native   INTERPOLATE s=TEX1,TEX0,PRIMARY      const=UNSUP   [OK ]
    referenceINTERPOLATE s=TEX1,TEX0,PRIMARY      const=none
  cyc0 alpha sel=['TEXEL1', 'TEXEL0', 'LOD_FRACTION', 'TEXEL0']
    native   INTERPOLATE s=TEX1,TEX0,PRIMARY      const=UNSUP   [OK ]
    referenceINTERPOLATE s=TEX1,TEX0,PRIMARY      const=none
  cyc1 rgb   sel=['COMBINED', 'ZERO', 'SHADE', 'ZERO']
    native   MODULATE    s=PREV,PRIMARY           const=UNSUP   [*** DIFFER]
    referenceMODULATE    s=PREV,PREV              const=none
  cyc1 alpha sel=['ZERO', 'ZERO', 'ZERO', 'SHADE']
    native   REPLACE     s=PRIMARY                const=UNSUP   [*** DIFFER]
    referenceREPLACE     s=PREV                   const=none

=== cc=13  G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_NONE ===
  reference INPUT assignment: rgb={'SHADE': 'SHADER_INPUT_1'}  alpha={'PRIMITIVE': 'SHADER_INPUT_1'}
  cyc0 rgb   sel=['TEXEL0', 'ZERO', 'SHADE', 'ZERO']
    native   MODULATE    s=TEX0,PRIMARY           const=UNSUP   [OK ]
    referenceMODULATE    s=TEX0,PRIMARY           const=none
  cyc0 alpha sel=['TEXEL0', 'ZERO', 'PRIMITIVE', 'ZERO']
    native   MODULATE    s=TEX0,CONSTANT          const=CPRIM   [*** DIFFER]
    referenceMODULATE    s=TEX0,PRIMARY           const=none
  cyc1 rgb   sel=['ZERO', 'ZERO', 'ZERO', 'COMBINED']
    native   REPLACE     s=PREV                   const=UNSUP   [OK ]
    referenceREPLACE     s=PREV                   const=none
  cyc1 alpha sel=['ZERO', 'ZERO', 'ZERO', 'COMBINED']
    native   REPLACE     s=PREV                   const=none   [OK ]
    referenceREPLACE     s=PREV                   const=none
```

## 3. §3 — the finding's dichotomy resolves to "constant lane unused, register named elsewhere"

The named NEXT offered two outcomes: *different word ⇒ the multiplicative lane has a name; identical ⇒ the
lane is the texel value*. The measurement gives a third, sharper result:

* **The folded constant WORD is unused on both band owners in the arm the reference actually runs.** The
  reference is the `env` TEV chain — for cc=12 and cc=13 (`usesI2` at most one input, `cyc1UsesI2` false,
  not a ZMODE_DEC decal) `chainSel` stays 0 = env
  ([`gfx_citro3d.cpp:2150-2158`](../../../port/fast3d/gfx_citro3d.cpp), `buildTev` first pass
  [`gfx_citro3d.cpp:824`](../../../port/fast3d/gfx_citro3d.cpp)). In env, every const-capable operand
  (`SHADER_INPUT_1` = `GPU_PRIMARY_COLOR`) is **not** a constant, so `recConst` records nothing and
  `stageConst` is the unused white default. The native `c3d_stage_const` likewise returns `UNSUP` (unused)
  for every band-owner stage **except** cc=13 cycle-0 alpha, which folds `CPRIM` — and there the reference
  folds something *different* (see §3.2). So "the word differs" is only true for the one stage where the
  reference does **not** fold a constant.

The two `*** DIFFER` rows are therefore **register-source** differences, not constant-word differences:

### 3.1 cc=12 cycle-1: the SHADE operand — native `PRIMARY`, reference `PREV`

Cycle-1 rgb is `COMBINED,0,SHADE,0` = `COMBINED * SHADE`. The native planner maps `G_CCMUX_SHADE` →
`C3D_S_PRIMARY` ([`tgfx_c3d.c:1160`](../../../port/src/tgfx_c3d.c)) → `GPU_PRIMARY_COLOR`, i.e. the
**interpolated shade**. The reference's env chain numbers SHADE as `INPUT_2` and, in cycle 1 with
`sBuildI2Const=false`, `tevSrc(SHADER_INPUT_2)` returns `GPU_PREVIOUS`
([`gfx_citro3d.cpp:666-668`](../../../port/fast3d/gfx_citro3d.cpp)) — the **cycle-0 result** — the documented
one-interpolant approximation (`COMBINED²`). So for the largest world combiner the two arms multiply cycle 0
by *shade* (native) vs by *itself* (reference).

### 3.2 cc=13 cycle-0 alpha: the PRIM operand — native `CONSTANT(prim)`, reference `PRIMARY` (shade)

`G_ACMUX_PRIMITIVE` is the first input-numbered token in the **alpha** pass, so it becomes
`SHADER_INPUT_1` in that pipe ([`gfx_pc.cpp:808-814`](../../../port/fast3d/gfx_pc.cpp) — note the alpha pass
uses its **own** `input_number` map, so `INPUT_1` in alpha is PRIMITIVE while `INPUT_1` in rgb is SHADE).
`tevSrc` is pipe-agnostic ([`gfx_citro3d.cpp:662-664`](../../../port/fast3d/gfx_citro3d.cpp)), so
`SHADER_INPUT_1` → `GPU_PRIMARY_COLOR` for **both** pipes: the reference reads the interpolated **shade
alpha**, while the native folds the actual **PRIM** constant. The native side here matches the recorded
device dump (`st0 … a MODULATE s=TEX0,CONSTANT(c=CPRIM) cv=ff000000`,
[`3ds6-the-light-set-is-refuted-and-the-cc13-plan-is-correct.md`](3ds6-the-light-set-is-refuted-and-the-cc13-plan-is-correct.md) §2),
i.e. the native is the faithful N64 `TEXEL0.a × PRIM.a`; the reference is the approximation.

## 4. Why this is invisible on most of the frame and visible in the band

Both differences are **register** divergences that fold to the **same value** on the bulk of the world:

* cc=12 cycle-1 `COMBINED*shade` vs `COMBINED*COMBINED`: identical where the per-vertex shade ≈ the cycle-0
  result, i.e. flat-lit, distant ground. They diverge exactly where the shade **gradient** is steep — the
  **near ground plane at the bottom of the frame**, which is where the residual band sits.
* cc=13 alpha `TEXEL0*prim.a` vs `TEXEL0*shade.a`: identical on opaque draws (`prim.a = shade.a = 255`, e.g.
  mat 29's `prim=000000ff`), divergent only on the **translucent** cc=13 draws (`blend=1 at=1/1`) where the two
  alphas differ.

This is the mechanism-level shape the residual needs: a difference that is zero across the flat-lit interior
and grows with the shade gradient / on translucent draws — the band, not a global gain.

## 5. Named next unit (one boot pair)

The finding's dichotomy is closed: **the constant lane is not the residual** (it is unused on the band
owners; the reference's cc=13 alpha "constant" is really the shade). The two live candidates are the register
sources in §3.1/§3.2. The next unit is a **native lever per candidate**, each scored with one frame-locked
`tools/ralph_3ds_ab.sh` pair against the env-chain reference:

1. `nativeshadeprev 1` — make the native cycle-1 second-multiply operand `PREV` instead of `PRIMARY` when the
   operand is `G_CCMUX_SHADE` and the cycle is 1 (mirrors the reference env chain). Predicted to move the
   **bottom band** if §3.1 is the band's multiplicative lane.
2. `nativeaprimshade 1` — make the native fold the cc=13 alpha `PRIM` stage to the **shade alpha** instead of
   the prim constant (mirrors the reference). Scoped to cc=13 translucent draws; predicted to move the
   **top-4 cc=13 family**.

Both are `turok.cfg`/`--set` levers (no shader change, byte-identical when off — the iter-165 §5 discipline).
Whichever pair moves `mae` names the lane; if neither does, the residual is the texel value and the next unit
is the native texture-byte census keyed by content hash (the 3DS twin of the PC `[texcensus]`).

## 6. Lesson

**"Compare the constant word" must first ask whether either arm reads a constant.** A `*** DIFFER` on a
stage's *constant register* can be entirely spurious when the divergent arm routes the same selector to a
non-constant source; here the reference's one-interpolant approximation and its pipe-agnostic `INPUT_1`
mapping make the two arms name different registers that happen to coincide on opaque flat-lit geometry. Read
the operand **source** per pipe, not the folded word, and separate the register from the value: the band is
where register-value identity fails, and that is a shade-gradient / translucent-alpha shape, not a sampling
shape. This also retires the cc=13 "folded-constant" family a second time, on a different axis: the fold was
never wrong — the reference simply never folded it.
