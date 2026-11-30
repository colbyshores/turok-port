---
title: "3DS-6 — the live light set is REFUTED as the residual (0 of 4 lit draws would have changed), the `cc=13` plan is correct stage-by-stage, and the lit materials now show up TWICE in the frame census with two different texture handles"
type: finding
status: active
created: 2026-12-02
updated: 2026-12-02
source: ralph
iteration: 156
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, lighting, combiner, census]
---

# 3DS-6 — three measurements, one refuted family, one retired question, one new lead

Baseline to beat (unchanged since iter 129): `mae 6.0475`, `bad_pct 27.39 %` against the Fast3D
reference arm `/tmp/iter130_A.ppm`. Reference/native pair this iteration:
`/tmp/iter130_A.ppm` (A) vs `/tmp/iter156_nat.ppm` (B), 240×400 (portrait capture), frame-locked at
`capture_frame 300`.

## 1. §1 — the light-set hypothesis: correct seam, ZERO population (family refuted)

The premise was real and I verified it in the reference: `calculate_normal_dir`
([`port/fast3d/gfx_pc.cpp:1435`](../../../port/fast3d/gfx_pc.cpp)) transforms `light->dir` by the
**current modelview**, and the coeffs are recomputed lazily at the next lit vertex when
`rsp.lights_changed` is set — which any `G_MTX` does ([`gfx_pc.cpp:1531`](../../../port/fast3d/gfx_pc.cpp)),
consumed at [`gfx_pc.cpp:1646`](../../../port/fast3d/gfx_pc.cpp). So the coeffs are **modelview-dependent
and per-draw**. The GL leg applies the staged draw inline inside the `gfx_flush()` that follows the marker
([`port/src/tgfx_common.c:902`](../../../port/src/tgfx_common.c) → `tgfx_draw_mesh_mvp`), i.e. with its own
draw's coeffs; the 3DS leg is record/**replay**, so `tgfx_c3d_apply_native_draw`
([`port/fast3d/gfx_citro3d.cpp:3139`](../../../port/fast3d/gfx_citro3d.cpp)) runs at end of frame and read the
live globals — i.e. the **last** marker's coeffs. Same class as the plan freeze.

The seam is now frozen at record time (`C3dLitSet` in `port/src/tgfx_c3d.c`, filled by
`c3d_native_stage_mat`, read by `tgfx_c3d_apply_native_draw` for both the LIGHTS block and the TEXGEN
lookat axes). And the instrument says how much that mattered:

```
[tgfx3ds] natlitc f=300 litdraws=4 frozen_ne_live=0 lk_stale=0 of 32 native draws live n=2 amb=4d4428 dir=-0.8712,0.3006,-0.3882
```

**`frozen_ne_live=0`**: for all four lit draws the frozen set *equals* the live set, because all four are
parts of the one viewmodel sharing one modelview — the last light publication of the frame IS theirs. The
capture confirms it is behaviour-neutral: `iter156_nat.ppm` is byte-identical (md5 `fea50491…`) to the
pre-change frame, and `mae`/`bad_pct` did not move. **Refuted as the residual, kept as a seam** (it matters
whenever two lit objects with different modelviews share a frame — the mantis boss sets its own lights — and
on the stereo second eye).

## 2. §2 — iter 155 §5 answered: the `cc=13` plan is correct, stage by stage

iter 155 asked whether cycle 1's `(0,0,0,COMBINED)` folds a constant the reference does not. The first
three draws the plan dump sampled never contained a `cc=13` draw, so the sample was widened to them; the
resolved chain for mats 29/30/31 is (decode: `GPU_REPLACE=0`, `MODULATE=1`, `INTERPOLATE=4`;
`PRIMARY=0`, `TEXTURE0=3`, `CONSTANT=14`, `PREVIOUS=15`):

```
mat prim=000000ff env=ffffffff fog=000000 fa=-1 cyc2=1 lit=1 texgen=0
  st0 rgb f=1 MODULATE s=TEX0,PRIMARY    a f=1 MODULATE s=TEX0,CONSTANT(c=CPRIM) cv=ff000000
  st1 rgb f=0 REPLACE  s=PREVIOUS        a f=0 REPLACE  s=PREVIOUS           cv=00000000
  st2 rgb f=4 INTERPOLATE s=CONST,PREVIOUS,PRIMARY o=SRC_ALPHA  a REPLACE(PREVIOUS)
```

- st0 = `TEXEL0 × SHADE`, alpha `TEXEL0.a × PRIM.a` — exactly cycle 0 of
  `G_CC_ROB_LIGHTED_TEXTURE` ([`src/PR/tengine/geometry.h:128`](../../../src/PR/tengine/geometry.h)).
- st1 = `REPLACE(PREVIOUS)` on both pipes with `cv=00000000`, i.e. the `(0,0,0,COMBINED)` cycle of
  `G_CC_FXMODE_NONE` ([`geometry.h:48`](../../../src/PR/tengine/geometry.h)) as an exact **pass-through**
  whose constant nothing reads.
- st2 = the appended fog stage, `lerp(PREVIOUS, fog colour, PRIMARY.a)` = per-vertex fog carrying the factor
  in the shade alpha (fog mode 1, `fa=-1`).

No constant lands in the wrong lane; cycle 1 folds nothing. **Iter 155 §5's folded-constant family is
retired.**

## 3. §3 — the residual's *form*, on 10–100× the population iter 154 had

`tools/ppm_ab.py --owner … --owner-rgb` per material, per channel (probes in the thousands for world mats,
25–375 for the viewmodel parts):

| mat | probes | A r,g,b | B r,g,b | d r,g,b | mae | signed |
|-----|--------|---------|---------|---------|-----|--------|
| 29 | 375 | 97.4, 72.6, 39.2 | 96.3, 71.9, 38.3 | −1.2, −0.7, −1.0 | 25.59 | −0.84 |
| 30 | 25 | 140.3, 99.6, 58.3 | 117.9, 80.8, 40.6 | −22.4, −18.9, −17.7 | 20.99 | −19.80 |
| 31 | 150 | 70.7, 48.6, 20.2 | 86.2, 61.2, 27.9 | +15.5, +12.6, +7.7 | 15.48 | +12.88 |
| world (10, 6, 8, 22, 15…17) | 2450…600 | — | — | |−2.1…+1.3| | ≤10.5 | ±2 |

Two facts that change the picture:

1. **mat 29's mean is exact (−1.2, −0.7, −1.0) while its `mae` is the frame's largest (25.59).** A
   photometric explanation (wrong stage, wrong constant, wrong shade scale) cannot be mean-preserving *and*
   25 luma off; this one is. That also means iter 154's "the two outlier signs disagree" argument — which is
   what promoted the overdraw family — was reading a 1-probe and a 6-probe sample; at 375 probes mat 29 is
   *not* signed.
2. **It is not a registration offset.** Shifting B by ±1/±2 px *increases* the residual in both regions
   (viewmodel rect x0..50 y270..350: **15.67** at (0,0) vs 15.9–17.8 at ±1/±2; world x60..240: **3.36** at
   (0,0) vs 3.56–3.73). The viewmodel band is 4.7× the world's residual with no sub-pixel shift available to
   explain it.

`--by-grad` over the whole frame gives the frame's *floor* signature: `sdB/sdA` is 0.83–0.93 in **every**
gradient bucket with a residual that grows with reference detail (+0.06 at |grad|=0 → +1.75 at 8–15) — a
small frame-wide contrast loss proportional to detail (sampling/lod-shaped), which is the ≤2 world band, not
the viewmodel's 15.

## 4. §4 — NEW LEAD (not yet a diagnosis): the four lit materials appear **twice** in the frame census, the
second time with `t1=0`

`c3d_census_report` prints the viewmodel owners as **eight** lines for **four** materials
([`port/src/tgfx_c3d.c:3890`](../../../port/src/tgfx_c3d.c), `t1` = `s_nat_mats[mi-1].mat.tex1`,
[`:3903`](../../../port/src/tgfx_c3d.c)):

```
vmd #0 mat=29 … shade=0.606 … ndc=-1.92..-0.62,-0.98..-0.39 t1=15242328
vmd #4 mat=29 … shade=0.606 … ndc=-1.92..-0.61,-0.98..-0.39 t1=0
vmd #7 mat=32 … shade=0.978 … ndc=-1.78..-0.95,-0.43..-0.22 t1=0        (was -1.79..-0.95 at #3)
```

The report runs once per frame, from `tgfx_c3d_native_frame_reset`
([`:2542`](../../../port/src/tgfx_c3d.c)), which `gfx_citro3d` calls at the end of `end_frame`
([`port/fast3d/gfx_citro3d.cpp:3623`](../../../port/fast3d/gfx_citro3d.cpp)) — so eight lines means the
frame's recorded native draw list genuinely contains **two draws per lit material**: one with a bound texture
handle, one with `tex1 = 0`, at *slightly* different ndc (so not the same transform). Whatever the second draw
is, it is confined to exactly the band that carries the residual.

**Why that matters if it is a real second draw:** on the N64/RDP — and in Fast3D, where `rdp.texture_image`
persists — `TEXEL0` always samples the **currently bound** texture; a draw that re-issues no `G_SETTIMG`
samples the *previous* one. A native realization that reads `tex1 == 0` as "no texture" and pushes
`REPLACE(PRIMARY)` would therefore be a **semantic error**, not a missing-texture fallback, and it would show
up as a flat-shaded overdraw of an already-textured part: same silhouette, same mean-ish luma, decorrelated
per pixel — the exact shape §3 measures for mat 29.

**Not claimed as the cause.** Eight `vmd` lines could equally be two report passes over one list with
`mat.tex1` cleared in between; that is a five-line check.

## 5. Named next probe (one boot, one unit)

Log, per census call, `(call#, rf, sNatDrawCount, s_nat_mat_count)` and print the draw index (not only the
material index) on the `vmd`/`natdraw` lines. Then the reading is a fact: one report call with 8 draws ⇒ two
draws per material ⇒ check what the second draw carries (`nd->flags`, `mat.tex1` provenance in
`tgfx_c3d_apply_native_draw`'s bind); two report calls ⇒ the duplicate is instrumentation and the lead is
dead in one measurement.

## 6. Playbook

- **"A freeze that ablated to zero is still worth landing — but report the population."**
  `frozen_ne_live=0` is the number that turns "this looked like the bug" into "this cannot be the bug on this
  scene", and it costs one line on an instrument you already run. Without it the byte-identical capture would
  have read as "the fix silently did nothing".
- **"Re-read a signed/unsigned inference when the population grows."** iter 154's two-outlier sign argument
  rested on 1 and 6 probes. At 375 probes the largest-`mae` material's signed residual is −1.2/375ths. A
  mean-preserving residual is a *different physics* from a photometric offset, and only the per-channel table
  at scale says which one you have.
- **"In an aliasing port, absence of a texture handle is not absence of a texture."** N64 combiners sample
  whatever is bound; a native plan keyed on "did this draw set a texture" is not the same predicate as "does
  TEXEL0 read a texture".
