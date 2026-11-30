---
title: "3DS-6 — both register-source lanes are refuted: PREV is a global darkening and the cc=13 alpha PRIM is inert, so the residual is the texel VALUE"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 169
confidence: high
project: turok
tags: [gbi-free, 3ds, parity, combiner, tev, shade, 3ds-6, lever, refuted]
---

# 3DS-6 — both register-source lanes are refuted; the residual is the texel value

**Box NOT ticked** (the arm's `mae 6.0475` residual is unchanged by either lever). This unit is the named
NEXT of
[`3ds6-the-band-owner-const-lane-is-unused-and-the-difference-is-the-cycle-1-shade-operand.md`](3ds6-the-band-owner-const-lane-is-unused-and-the-difference-is-the-cycle-1-shade-operand.md)
§5: implement the two candidate register-source levers as `turok.cfg` switches, score each with one
frame-locked `tools/ralph_3ds_ab.sh` pair, and let the numbers pick the lane. **The numbers picked neither.**

## 1. The levers

Both are plan-time substitutions in
[`port/src/tgfx_c3d.c:1284`](../../../port/src/tgfx_c3d.c) (`c3d_plan_stage`, which now takes the N64 cycle
index), declared and documented in [`port/src/config.c`](../../../port/src/config.c)
(`g_cfg_nativeshadeprev`, `g_cfg_nativeaprimshade`). Each skips its substitution entirely when 0, so an arm
that does not ask for it cannot move a bit (the iter-165 §5 discipline), and both are frozen into the plan so
replay stays pure playback.

| lever | substitution | predicted to move |
|---|---|---|
| `nativeshadeprev 1` | cycle ≥1, an operand classified `C3D_S_PRIMARY` (from `G_CCMUX_SHADE`) reads `GPU_PREVIOUS` instead of `GPU_PRIMARY_COLOR` | the **bottom band** (steep shade gradient); flat-lit interior unchanged |
| `nativeaprimshade 1` | alpha pipe, `C3D_S_CPRIM` folds to the interpolated **shade alpha** instead of the PRIM constant | the **translucent `cc=13`** draws only (opaque `prim.a == shade.a == 255`) |

## 2. The measurements (one frame-locked pair each, `warp 2000`, frame 300)

Arm A is the GBI/Fast3D reference and its md5 `d1faf4ce184ad37ca05fdeff03834481` reproduces the standing
arm byte-for-byte across all three boots this iteration, so the pairs are comparable.

| arm B | mae | bad_pct | stripe | interior | top band | bottom band |
|---|---|---|---|---|---|---|
| standing (`native s1,s2,s3,s4,s5,s7`) | **6.0475** | 27.77 % | 8.06 | 1.32 | 9.04 | 9.11 |
| `+ nativeshadeprev=1` | **13.5811** | 54.35 % | 22.81 | 2.24 | 17.82 | 18.39 |
| `+ nativeaprimshade=1` | **6.0452** | 27.43 % | 8.06 | 1.31 | 9.05 | 9.11 |

`mae` is mean |d| over three channels; the four region columns are the `--partition` table of
[`tools/ppm_ab.py`](../../../tools/ppm_ab.py). Rows appended to
[`docs/gbi-free/ab/AB-3DS.md`](../ab/AB-3DS.md) with their md5s.

## 3. `nativeshadeprev` — refuted, and the size of the refutation is the point

The lever does not perturb the band, it **darkens the whole frame**: the region means DROP (stripe
`52.5/58.9/34.9 → 28.0/30.7/20.2`, interior `76.6/75.8/59.9 → 74.7/74.1/58.8`), `sd` FALLS everywhere
(stripe `10.8 → 13.2` only because the reference's own bright areas are being crushed against a dark floor),
and every one of the four regions is worse. Multiplying cycle 0 by its own result is not a band-shaped
perturbation — it is a multiplicative loss of the shade term, i.e. `COMBINED²` instead of `COMBINED·SHADE`.

So the reference's cycle-1 `SHADE` operand is **not** `GPU_PREVIOUS` for these draws, and the prior note's
§3.1 reading — correct as a reading of `tevSrc`
([`port/fast3d/gfx_citro3d.cpp:666-668`](../../../port/fast3d/gfx_citro3d.cpp)) — does not describe the arm
that runs. The reason is in the same file's **chain-selection** rule:
`tevSrc`'s `SHADER_INPUT_2` has three branches chosen per draw by `sBuildI2Const`/`sBuildSwap`, and for
non-decal geometry the selector
([`gfx_citro3d.cpp:2151-2177`](../../../port/fast3d/gfx_citro3d.cpp)) picks **`envS`** whenever the cycle-1
second input VARYS across the batch — and `envS` maps `INPUT_2 → GPU_PRIMARY_COLOR` with `INPUT_1` folded.
A world section's `cc=12` cycle-1 operand is `SHADE` ([`src/PR/tengine/geometry.c:243-247`](../../../src/PR/tengine/geometry.c), the `gDPSetCombineMode(G_CC_TRILERP, G_CC_MODULATERGB2)` emit), which varies
per-vertex by construction, so the reference lands on `envS` = the interpolated shade, i.e. **the same
register the native planner already uses**. The prior note compared against the `env` chain, which these
draws do not select.

## 4. `nativeaprimshade` — refuted by being inert

`mae 6.0475 → 6.0452` and the interior `1.32 → 1.31`; stripe, top band and bottom band move by ≤0.01, which
is the run-to-run band this instrument has shown all along. The `cc=13` alpha `PRIMITIVE` register is
therefore not a residual owner — the population it can touch (translucent `cc=13` draws, `blend=1 at=1/192`,
e.g. `mat 3` in the `natdraw` census) is too small to appear in `mae` at all.

## 5. Conclusion and the named next unit

With the constant lane closed (iter 168) and both register lanes closed here, all three branches of the
iter-168 §5 dichotomy are exhausted: **the two arms agree on the operand register AND on the folded
constant for every band owner, so the residual must be the VALUE the register carries — the sampled texel.**

Next unit, one boot, no new lever design: the **native texture-byte census keyed by content hash** — the 3DS
twin of the PC `[texcensus]` (`sum=` over the uploaded tile,
[`port/src/tgfx_gl.c:945`](../../../port/src/tgfx_gl.c)) — printed beside the reference's own `[gbitex]` sum
([`port/fast3d/gfx_opengl.cpp:751`](../../../port/fast3d/gfx_opengl.cpp)) for the same material, for the band owners' textures. That separates "the same bytes are
uploaded and the PICA reads them differently" from "different bytes were uploaded", which is now the only
axis left. If the bytes match, the residual is the fetch (wrap/filter/lane), and the two wrap and half-texel
levers already measured at their optimum bound that family to ≲0.03 texel — which would then point at the
**lane** (which of `rgba` lands in the PICA channel) rather than the position, and the census must print a
per-channel sum, not a scalar, so a channel permutation is visible.

## 6. Lesson

**A register-source A/B is only as good as the arm you compare against — and a static reading of the other
arm's source is not that arm.** `tevSrc`'s `SHADER_INPUT_2` has three branches, and the one that runs is
chosen by a per-draw selector two thousand lines below it; quoting the branch that the selector does not pick
produces a prediction (`PREV`) that costs 7.5 `mae` to falsify. The cheap insurance is to make the lever's
prediction DIRECTIONAL and large — "a multiplicative lane is a global darkening, a band-shaped one is not" —
so one boot distinguishes them beyond dispute instead of landing inside the noise. And note which failure
mode each outcome was: a refuted lever that moves the frame a lot (darkening) tells you the reference is
somewhere else; a refuted lever that moves nothing (`aprimshade`) tells you the axis is empty. Both are
answers, and neither needs a second boot.
