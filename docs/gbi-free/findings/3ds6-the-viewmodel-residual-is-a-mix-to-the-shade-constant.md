---
title: "3DS-6 — the viewmodel band's residual is a MIX TO A CONSTANT whose value is the ambient shade (B = 0.23·A + 44), not a darkening, and not a displacement"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 141
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, shade, lighting, metric]
---

# 3DS-6 — the viewmodel residual is a mix to a constant, and that constant is the ambient shade

**Box NOT ticked** (device parity is still `mae 6.05`; no new frame was taken this iteration). What changed is
*what the residual is*. Iter 138 called the bright cells "23-32 % darker" and iter 140 handed the family's next
lever to "the shade". This iteration measures the cells' *form* on the existing artifacts and gets a number with
a named owner: the native arm's pixels there are a **linear mix** `B = A + f·(C − A)` with `C = 57.6` and
`f = 0.77`, i.e. **`B ≈ 0.23·A + 44.4`**. A `(PRIM−ENV)·TEXEL0 + ENV` combiner with `ENV = 58` and
`shade = 0.23` produces exactly that, and `0.23 ≈ 58/255` is the **ambient/255** — so the native arm's SHADE
for those draws behaves like the ambient term alone.

## 1. The form, measured (`warp 2000`, `capture_frame 300`, `/tmp/iter130_A.ppm` vs `_B.ppm`)

Per-cell, the arms' **ceiling** differs while their *means* nearly agree — the fact that decides the mechanism:

| cell (capture `x0,y0` 24×24) | A max luma | B max luma | A p90 / B p90 |
|---|---|---|---|
| viewmodel bottom-right `24,288` | **146** | **124** | 117 / 93 |
| viewmodel bottom-right `0,288` | **157** | **125** | 137 / 111 |
| right edge `144,360` | **109** | **104** | 97 / 89 |
| flat sky `111,112` | 80 | 80 | 80 / 80 |

Residual conditioned on the **reference's** luma *inside* the cell (the `--by-luma` population restricted to it,
buckets of 20 luma, `n` in parentheses):

| A-luma bucket | `24,288` resid | `0,288` resid | `144,360` resid |
|---|---|---|---|
| 0–19 | +0.5 (95) | +1.4 (57) | — |
| 20–39 | +12.8 (73) | +7.7 (9) | — |
| 40–59 | **+13.6 (113)** | +27.9 (85) | +15.7 (1) |
| 60–79 | +11.5 (55) | **+21.6 (102)** | **+3.2 (278)** |
| 80–99 | **−21.9 (53)** | +8.3 (107) | **−12.7 (266)** |
| 100–119 | −38.2 (146) | −10.6 (85) | −25.3 (31) |
| 120–139 | −48.3 (36) | −36.3 (88) | — |
| 140+ | −67.3 (5) | −60.1 (43) | — |

Three facts:

1. **The residual crosses zero and is monotone in A.** No additive per-draw constant can do that (a constant is
   luma-blind, iter 139 §1), and no multiplicative darkening can either — a scale would keep the sign.
2. **The crossing point is the same in both viewmodel cells** (`+13.6 → −21.9` brackets it near 57-60 in
   `24,288`; `+21.6 → +8.3 → −10.6` brackets ~78 in `0,288`), and the arms **agree exactly** there. A pixel that
   already sits at the constant is left alone: that is the definition of a mix toward it.
3. **`B`'s ceiling in those cells is 124-125** while the reference reaches 146-157. A mix `0.23·A + 44` predicts
   `0.23·157 + 44 = 80` at the top, so the mixture is not global: `f` is per draw (the 77 % solved below is the
   *cell-average*, dominated by whichever surface carries most of the cell).

**The two-point solve.** `B = A + f·(C − A)` with `(A=45, resid=+13.6)` and `(A=120, resid=−48.3)`:

```
13.6 = f·(C − 45)      −48.3 = f·(C − 120)
  ⇒ 13.6·(120 − C) = 48.3·(C − 45)  ⇒  C = 57.6 ,  f = 0.77
  ⇒  B = 0.23·A + 0.77·57.6 = 0.23·A + 44.4
```

**Why `C ≈ 58` and `0.23` are one number, not two.** `(PRIM − ENV)·TEXEL0 + ENV` evaluated with `ENV = 58` and
`shade = TEXEL0`'s coefficient `= 0.23` gives `B = 0.23·A + 0.77·58`. And `58/255 = 0.227`, i.e. **the ambient
colour (0..255) read as a unit-range shade**. One hypothesis — "these draws' shade is the ambient term with no
directional contribution" — produces both the intercept and the slope. That is the whole finding.

*(Honest limit: the algebra only requires that the constant the mix pulls toward numerically equals the shade's
own value is `amb/255`. It does not prove the constant is `ENV` rather than `PRIM`/fog colour; what it does prove
is that the two are equal to within the fit, and `ENV`/`amb` are the pair a Turok viewmodel combiner and a
lighting block share.)*

## 2. A displacement was tested and retired first

A 1-4 px shift of the viewmodel between the arms would manufacture exactly this pattern (each bright pixel
replaced by a darker neighbour, cell means preserved, `eq%` ~4). Exhaustive shift search, `mae` of A against B
sampled at `(x+dx, y+dy)`, `dx,dy ∈ [−4,4]`:

| rect (capture) | `mae` at (0,0) | best | at |
|---|---|---|---|
| viewmodel `0,264,60,336` | **14.98** | 14.98 | (0,0) |
| right edge `120,340,180,400` | 11.25 | 11.04 | (−1,3) |
| whole frame `0,0,240,400` | **6.05** | 6.05 | (0,0) |

The minimum is the identity shift, so the difference is **shading, not placement** (the right edge's 0.2 gain at
(−1,3) is inside the noise floor of a 60×60 rect whose neighbours gain 0.02 each).

## 3. What this retires

* **"23-32 % darker" is a description, not a mechanism** — it is the *averaged* effect of a mix whose sign flips
  at the constant. Any fix aimed at "brighten the viewmodel by 30 %" would be wrong at the dark end.
* **The fog stage, in every form** (iter 140): a fog placement that moved no unit of the bright cells cannot
  produce a residual that changes sign about 58; and iter 140 measured `fc=000000` / `fg=1 fd=1` on all eight
  band owners.
* **Blend law `G_MODULATE_EXT`** (iter 138 §4): still no publisher in the game tree.
* **The shading formula** (iter 138 §4): term-for-term faithful. What is left is its **input**.

## 4. The instrument this adds (built, not yet booted)

`port/src/tgfx_c3d.c`: `c3d_census_shade` (`:2551`) is a CPU replica of the PICA program's shading block — the
same `int8` reinterpretation (`c<128 ? c : c-256`, then `/127`), the same `max(n·l,0)` per light, the same
clamp-to-255 — run over the *staged mesh's own vertices* with the *recorded* `s_lit_coeff/s_lit_col/s_lit_amb`,
and reported once a second by `c3d_census_report` as:

```
[tgfx3ds] natshade f=… lit=<n> of <draws> native draws shade=… amb=… dir=… nl=… ambc=RRGGBB
```

`shade` is the mean unit-range shade the program computes, `amb` the mean ambient-only shade over the same
vertices, `dir` the mean best `n·l`, `lit` the population (an empty arm cannot be misread as a null result).
The decision table it feeds:

| shade vs amb | dir | reading | next lever |
|---|---|---|---|
| `shade == amb` (Δ < 0.02) | > 0.2 | the directional COLOURS are zero / not this draw's | `s_light_n` / `s_lit_col` plumbing |
| `shade == amb` | ≈ 0 | the light COEFFICIENTS are zero (wrong modelview transform) or the normals are a colour | coefficient transform at the marker |
| `shade ≫ amb` | any | the shading is live here → the residual's owner is a *different* draw in those cells | the 2nd additive pass (iter 138 survivor 2) |

It is `g_cfg_debug`-gated and writes no GPU state, so it cannot move a pixel; the neutrality check that would
prove it is the `cmp`-identical capture of the next boot, not this one.

## 5. Next lever, in order

1. **One boot with `debug 1`**, `native s1,s2,s3,s4,s5,s7`, `warp 2000`, `capture_frame 300` → read `natshade`.
   If `shade == amb` with `dir > 0`, the viewmodel's directional light is not reaching the native draw and the
   fix is in the state handed over at the marker (`port/fast3d/gfx_pc.cpp:3343-3371`), not in the shader.
2. **Name the cells' owners by RECT, not by band.** `bandd` (`port/src/tgfx_c3d.c:2862`) already prints owner
   `mat/cc/nst/fog/blend`; giving `c3d_census_draw` a rect predicate instead of the two-pole band would make the
   viewmodel's own material — and therefore its combiner — a logged fact for the next boot. Only worth its boot
   if (1) comes back `shade ≫ amb`.
3. **If the shade turns out live**, take iter 138 survivor 2 seriously: a second additive pass the native arm
   omits is the only remaining mechanism that both preserves the darks and adds at the top.

## Applies to

* **A residual that changes sign, and whose crossing point is a value the pixel already has, is a MIX, and the
  crossing point names the constant.** Fit two points, don't fit a line over a narrow range (the regression over
  these cells returns slopes from −1.4 to +0.35 with sd 9-15 — the ill-conditioning the `ppm_ab.py` docstring
  already warns about); `resid = 0 at A = C` and `d(resid)/dA = f − 1` are the two robust numbers.
* **Measure the ceiling, not only the mean.** "Same mean, lower max" is the fingerprint of a mix toward a
  constant; a global darkening lowers both together.
* **Rule out displacement by exhaustive shift before believing a shading difference.** It costs one script and
  removes the entire geometric family (the same 1-px-offset class as `s6-sky-residual-is-the-tile-shift.md`).
* **A constant that equals another part's value in the same units is the strongest lead you can get for free.**
  Here `C ≈ 58` and `amb ≈ 58` are the same integer, which is what turned "the shade" from a suspicion into a
  number to census.
