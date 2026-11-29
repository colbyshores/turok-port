---
title: "3DS-6 — the fog stage carries ~6 luma of the band residual, and the per-draw fog channel is empty"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 139
confidence: medium
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, fog, metric, ablation]
---

# 3DS-6 — the fog stage is the band's operator, the per-draw channel is empty, and the factor is exonerated

**Box NOT ticked.** Device parity is still `mae 6.05`. This iteration converts the previous note's
two survivors into one measured mechanism and kills one of them outright. The band residual was
described (`docs/gbi-free/findings/3ds6-the-residual-is-a-contrast-loss-in-the-viewmodel-band.md` §2)
as a *mix toward a constant* at a per-draw fraction. A per-draw fog factor is exactly that operator,
so the fog stage became the first thing ablated. It contributes, but not the way the hypothesis said:
the **per-draw channel is never used** (`perdraw=0` of 60 draws) and the **factor is provably the
reference's**, so what is left is *what the fog mixes toward* or *which draws are gated*, not how the
factor is computed.

## 1. The lever, and its neutrality asserted before any number

`turok.cfg nativefog <-1|0|1|2>` (`port/src/config.c:139`, parsed at `port/src/config.c:439`, saved at `port/src/config.c:515`, `-1` = the plan decides = shipped),
consumed at plan time in `c3d_native_stage_mat` (`port/src/tgfx_c3d.c:2292`): `0` = no fog stage at
all, `1` = ask for the per-vertex factor, `2` = force the per-draw factor on every fogged plan. A
per-frame population counter rides the census (`port/src/tgfx_c3d.c:2306` accumulate,
`port/src/tgfx_c3d.c:2642` print):

```
[tgfx3ds] natfogc f=9780 pervertex=9 perdraw=0 off=0 of 60 native draws
```

Neutrality, in the vault's byte-identical-pair form: with no `nativefog` key the device capture is
**`cmp`-identical** to the iter-130 native arm that all the recent numbers were taken from
(`/tmp/iter139_def.ppm` vs `/tmp/iter130_B.ppm`) — so the lever plus the counter moved no pixel.

## 2. The measurement

`/tmp/iter130_A.ppm` = Fast3D reference, `/tmp/iter130_B.ppm` = native default, `/tmp/iter139_fog0.ppm`
= the same binary with `nativefog 0`. All three are the frame-locked capture at
`warp 2000`, `capture_frame 300` (`sdmc:/3ds/turok/frame_capture.ppm`, copied by
`tools/ralph_emu_check.sh --capture-out`). Scored with `tools/ppm_ab.py` — `mae` is the gate.

| arm | whole frame `mae` | `bad_pct` | band `0,0,39,400` `mae` | band luma sd (ref 16.96) |
|---|---|---|---|---|
| native, fog as planned (`/tmp/iter130_B.ppm`) | **6.0475** | 27.39 % | **10.77** | 14.70 |
| native, fog stage removed (`/tmp/iter139_fog0.ppm`) | 14.1942 | 55.74 % | **9.68** | 16.07 |

So the fog stage is **load-bearing globally and wrong locally**: delete it and the frame more than
doubles its error, while the band improves 10 % and its contrast recovers most of the way back to the
reference's. Two mechanisms in one ablation — which is why the band number is the informative one.

The band conditioned on the reference's own luma (`--by-luma --region 0,0,39,400`) says *what* the fog
is doing there:

| A luma | n | resid, fog on | resid, fog off | fog's own contribution |
|---|---|---|---|---|
| 0–24 | 540 | +6.38 | +5.95 | +0.43 |
| 25–49 | 9 899 | **+10.76** | **+4.17** | **+6.59** |
| 50–74 | 4 277 | +0.88 | **−5.34** | **+6.22** |
| 75–99 | 457 | +1.26 | +1.26 | **0.00** |
| 100–124 | 326 | −23.70 | −23.70 | **0.00** |
| 125+ | 101 | −42.63 | −42.63 | **0.00** |

Three facts:

1. **The fog only touches the dark half of the band.** The rows at luma 75+ are *bit-identical*
   between the two arms — the bright cells the previous note named (the 3-D viewmodel at
   `192-216,288-312`, the right-edge surface) carry **no fog stage at all**. The −23/−42 residuals
   there are a different defect and fog cannot move them.
2. **What fog contributes is a lift toward grey**: +6.6 at luma 42, +6.2 at luma 62, +0.4 at luma 13
   — it raises the darks and, in the 50–74 bucket, overshoots them past the reference. That is a mix
   toward a constant, confirming the previous note's *shape* while moving its owner.
3. **Removing it improves the band, so on these draws the native fog is over-applied relative to the
   reference**, by roughly half of what it applies.

## 3. The per-draw channel is empty — the previous survivor list loses a member

Previous note §4 survivor 1 was "the viewmodel's combiner constants", and §2's fit was a per-draw
fraction. Both point at fog mode 2, the per-draw average `c3d_plan_fog` selects when the material's
alpha pipe reads the shade (`port/src/tgfx_c3d.c:1313`). Measured at warp 2000: **`perdraw=0`** in
every frame sampled, and all eight band owners report `fog=1`:

```
[tgfx3ds] bandd #0 mat=1  cc=12 nst=3 fog=1 blend=0 6/7 at=0/0 dep=1/1 ny=0.90..4.54 …
[tgfx3ds] bandd #2 mat=3  cc=13 nst=3 fog=1 blend=1 6/7 at=1/1 dep=1/1 ny=0.99..1.64 …
```

`pervertex` swings 1 → 29 of 60 draws across frames (the level streams sections in and out), so the
fogged population is a *moving* share of the frame — worth knowing before any fixed-cost conclusion.

## 4. The factor is exonerated, and the obvious "fix" would have doubled the error

The shader computes `z/w` from the vertex-shader clip position, and `c3d_native_mvp` folds the PICA
depth remap into that position (`port/src/tgfx_c3d.c:2032`, `g[2][j] = 0.5*(g[2][j] - g[3][j])`), so
the value read is `(z/w − 1)/2`, **not** the interpreter's `z/w` at `port/fast3d/gfx_pc.cpp:1759`. That
reads like a systematic over-fog and was this iteration's first fix — it is not one: the uniform
upload already compensates, `fogv = (2·fm, fm+fo, 0, 0)` at `port/src/tgfx_c3d.c:2098`, so the shader
line evaluates exactly `fm·z/w + fo`. Recorded in the shader beside the expression
(`port/fast3d/shaders/tgfx_native.v.pica:204`) because the next reader will otherwise "fix" it.

Two side lessons from the attempt: picasso rejects a `constf` as **source2** of an `add` (`error:
invalid source2 register: onevec` — the attempted `add r7.x, r7.x, onevec.x` is not expressible), so
an in-shader `+1` is not even writable the obvious way — and the C-side per-draw path had already written the
same compensation down (`c3d_nat_fog_alpha`, `port/src/tgfx_c3d.c:2229`), i.e. the answer was in the
file the whole time.

**A defect this iteration did cause and then found: `s_fog_off`.** The new counter was first named
`s_fog_off`, which is *also* the interpreter's raw fog offset (`port/src/tgfx_c3d.c:398`). Two
uninitialised `static int` declarations of one name at file scope are a **tentative definition**, not a
redeclaration, so C silently shares one object: the counter's per-frame reset zeroed the fog offset and
the census printed `off=-15743`. Renamed `s_nfog_*` (`port/src/tgfx_c3d.c:2266`); the run above is the
renamed build.

## 5. What is left, in order

1. **Name what the fog mixes toward, per draw.** Print the frozen `plan.fog_rgba` (and `fog_mul`/
   `fog_off`) on the `bandd` line and compare with the reference's `stFogColor` for the same draw
   (`port/fast3d/gfx_citro3d.cpp:2272-2300`, the `stFogColor` fold). A fog colour that is too bright produces exactly §2's
   "lifts the darks and overshoots the mids" without any factor error.
2. **Audit the fog GATE, not the factor.** `c3d_mat_wants_fog` (`port/src/tgfx_c3d.c:1788`) answers
   `s_fog_valid && (s_fog_geom || s_fog_draw)` — two *recorded* bits — while the reference gates per
   draw on the interpreter's `G_FOG` plus its combiner's `opt_fog`. A native draw that gets a fog stage
   the reference does not is over-application with a correct factor. One census line (per band draw:
   native gate vs the interpreter's live bits at that command) decides it.
3. **Do not re-run the whole-frame ablation** — it is two mechanisms and its total is dominated by the
   far field (`mae 6.05 → 14.19`); only band-restricted, luma-conditioned numbers are interpretable
   here.

## Applies to

* **An ablation that improves one region and wrecks the frame is two mechanisms, not one.** The
  informative reading is the region (or the conditioning variable), never the total: here deleting the
  fog stage moved the whole-frame `mae` from 6.05 to 14.19 and the band's from 10.77 to 9.68.
* **Before hunting a "per-draw constant" defect, count the per-draw population.** The per-draw fog
  channel is a real hypothesis only if some draw uses it; `perdraw=0 of 60` retired it in one line and
  cost one boot. A population counter is cheaper than a decomposition.
* **A "the matrix was remapped under this expression" suspicion must be checked at the uniform upload
  before the shader is edited.** A remap folded into the MVP is compensated somewhere by whoever folded
  it; un-remapping in the shader double-corrects. (And a `constf` cannot be source2 of `add` in
  picasso, so the naive edit does not even assemble — the compiler was the cheaper reviewer.)
* **Never name a new file-scope `static` after an existing one.** Two uninitialised `static int`s of the
  same name are a tentative definition and share storage in C, with no diagnostic; the symptom is a
  counter that goes negative *and* a silently zeroed piece of interpreter state.
