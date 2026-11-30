---
title: "3DS-6 — the arm names did not identify arms, the mip chain moves 19 % of pixels by 0.7 luma, and the residual's mass is a highlight deficit inside one band"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 158
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, measurement, mipmap, instrumentation]
---

# 3DS-6 — one instrument, one retired lead, one sharpened band

Baseline unchanged: `mae 6.0475`, `bad_pct 27.3927 %`, arm `native s1,s2,s3,s4,s5,s7`, `warp 2000`,
`capture_frame 300`, 240×400 portrait capture. **Two device boots this iteration** (~28 s each,
`VERDICT: BOOT_OK` both), produced by a NEW in-repo tool rather than by hand — that is §1.

## 1. The pair is now produced by a tool that stamps the arm, because a filename is not an arm

`tools/ralph_3ds_ab.sh` (new) boots the SAME `build_3ds/turok.3dsx` twice, changing only `turok.cfg`'s
`native` key: **arm A = `native 0`** (the GBI/Fast3D reference), **arm B = the native mask** plus any
`--set key=value` (`tools/ralph_3ds_ab.sh:77-84`). It reuses `tools/ralph_emu_check.sh`'s launch
hygiene (`--capture-out`, i.e. its stale-capture proving at `tools/ralph_emu_check.sh:115-119` and the
copy at `:220-222`) instead of starting a second emulator harness, then scores with
`tools/ppm_ab.py` — the one in-repo metric definition — and appends a row to
`docs/gbi-free/ab/AB-3DS.md` carrying **both PPM md5s and the arm description**
(`tools/ralph_3ds_ab.sh:123-142`).

Two guards, both from failures already in this loop's history:

- **ARM_INERT (exit 8).** If the two captures are byte-identical the tool prints
  `ARM_INERT` and reports **no metric** (`tools/ralph_3ds_ab.sh:108-113`). Identical captures mean the
  mask did nothing, and the vault's *absence is not zero* rule says that must not be read as `mae 0`.
- **The cfg is restored on every exit path** (`trap restore EXIT INT TERM`, `tools/ralph_3ds_ab.sh:88-89`)
  so a run cannot leave the device in an experiment arm — the same class of leak as an `A/B` that
  forgets which arm it ran.

One verification boot pair, and it settles an ambiguity that had been accumulating in `/tmp`:

```
3dsab: A=d1faf4ce184ad37ca05fdeff03834481 B=fea504910114d035e033bfb5efbd3794
  mae 6.0475   bad_pct 27.3927 %   max_delta 98
```

`d1faf4ce…` is `iter130_A.ppm` (the reference). `fea50491…` is `iter130_B.ppm` **and**
`iter145_A.ppm`, `iter146_A.ppm`, `iter146_own.ppm`, `iter155_frame.ppm`, `iter156_nat.ppm`,
`iter157_nat.ppm` — i.e. **those six files are all the native arm**, because in iters 145/146 "A/B"
meant the *lever off/on inside the native path* (`nativemip 0` vs `1`), not GBI-vs-native. Each of
those names was locally correct and cross-iteration meaningless. Nothing was mis-measured; the
**naming** was. From now on the arm is data on the row, not an inference from a filename.

## 2. The mip-chain lead from iter 157 §5 is retired by its own population

iter 157 §5 ranked the mip chain as the next unit ("24 of 32 draws ask for a mip chain and there are
none", `findings/3ds6-the-double-draw-lead-was-the-untimed-instrument-and-the-frame-band-has-no-mip-chain.md`
§5). The lever already existed — `c3d_mip_build` (`port/src/tgfx_c3d.c:675-710`, `C3D_TexInitMipmap`
at `:684`; comment block `:636-653`) gated on `turok.cfg nativemip` (`port/src/config.c:130`, `:490`, `:570`,
`port/src/tgfx_c3d.c:754-790`) — and it was measured at this exact frame in iter 146. What had never
been measured is the lever's **screen population**, and that is what decides the ranking:

| arm | md5 | `mae` | `bad_pct` | band `0,280,400,344` mae | band sd | `chains=` |
|---|---|---|---|---|---|---|
| A `native 0` | d1faf4ce | — | — | — | **17.1** | — |
| B `native s1..s5,s7` | fea50491 | 6.0475 | 27.39 % | 8.17 | **15.4** | 0 |
| B + `nativemip 1` | 7d0cb524 | **5.9146** | 26.52 % | 8.02 | **15.4** | 36 |

The chain really is built (36 textures) and it really does change the frame — **18 606 px = 19.38 %**
of the 96 000-pixel frame differ between the two chain arms; 12 152 px get *better*, 5 706 get *worse*,
748 change with equal error. But the size of the change is the point: the total absolute error falls
by `(6.0475 − 5.9146) × 3 × 96000 = 38 313` units spread over `18 606 × 3` channel-samples =
**0.69 luma per changed channel-sample**, i.e. below one 8-bit step. A chain that moves a fifth of the
frame by less than a quantisation step **cannot** be the mechanism behind a measured contrast loss of
`17.1 → 15.4` (1.7 luma of sd), which is what the three big-population materials show
(`sdB/sdA` 0.62/0.85/0.65, iter 157 §5). **Population ≠ pixels ≠ effect size**: the `mip=24 of 32`
census counts *draws that would accept* a chain, not draws that *minify*; at this frame those draws sit
on magnified surfaces where every bilinear tap comes from level 0 anyway — and this file already
MEASURED that: iter 147 left the band's owners magnifying at `tpp = 0.85, 0.21` texel per capture pixel
and retired the whole fetch-quality family on that basis (`port/src/tgfx_c3d.c:552-556`: "at <=1
texel/px every bilinear tap comes from level 0, so no mip level and no filter choice can lose energy
there"). §5 of iter 157 was written without that number in hand; with it, `mip=24 of 32` is a count of
draws that *accept* a chain, not draws that minify.

So the chain stays a default-off lever (it is a 2 % win at 33 % more LINEAR, not the residual), and the
next unit is NOT mips.

## 3. What the residual *is*: a highlight deficit inside one band, and a lifted dark mass

`tools/ppm_ab.py --cells 10` (`tools/ppm_ab.py:559`) puts the frame's signed mass in the first two
24-px columns only — `+9.2 +4.7`, `+6.2 +5.5`, `+7.6 +0.4`, `+9.9 +4.5`, `+9.8 +4.5`, `+8.0 +3.8`,
`+12.9 +5.7`, every other cell `|·| ≤ 1`:

```
rect                 n     A mean RGB      B mean RGB     sd A/B   eq%    mae
(0,    0,  48, 400)  19200  54.4/57.5/31.7  60.7/62.0/37.8  16.2/14.2  5.7  10.63
(48,   0, 240, 400)  76800  72.4/73.3/55.2  72.4/73.5/55.4  11.4/11.1  26.8  4.90
```

`--by-luma` inside that band (`tools/ppm_ab.py:563`) splits it into **two opposite-signed populations**:

```
A luma      n    resid B-A   resid sd
  0-24     634     +5.65      10.93
 25-49   12059    +10.13       9.49      <- the dark mass is LIFTED
 50-74    5559     -0.79      10.28
 75-99     496     -1.14      20.55
100-124    344    -24.87      20.88
125-+      108    -44.19      26.03      <- the highlights are CRUSHED
```

That is a *range compression*, and it is not diffuse: the bright pixels are 452 px, 92 % of them inside
`x < 48, y 280..320` — **the same band iters 144-157 have been attributing** — and there the
`A ≥ 120` cluster (143 px, A up to 210.7) renders with **B mean 90.4 against A's much higher mean**, while
B's maximum over the cluster is still 210.7. So the arm does reach full brightness somewhere in the band
and loses the *highlights* that sit there, on top of lifting the dark mass by 5-10 luma. A single
`mix(texel, constant, f)` does not fit both ends with one `f` (solving from the 42/109 buckets gives
`f ≈ 0.5`, which then over-predicts the 136 bucket and under-predicts the 13 bucket), so this is **not**
one fog term; it is more than one mechanism inside a 48-px band — which is consistent with the band
being a *composite* of a near-field surface (dark lift, fog-shaped) plus a small bright feature
(highlight deficit, shade/specular-shaped).

## 4. Applies to

- **3DS-6** (this box): the verdict metric now has a tool, and the chain lead is closed.
- **The loop's measurement discipline**: two rules, both cheap —
  (a) *stamp the arm into the record, never infer it from a filename*;
  (b) *a lever's population is draws/pixels, its effect size is `Δmae / changed-samples` — compute both
  before ranking it.* `nativemip 1` had 19 % pixel population and 0.69 luma of effect.
- **Any Fast3D→PICA port**: a mip chain requirement recorded per draw ("the material asked for LOD") is
  not evidence that the draw minifies. The pairing that matters is the material's `NO_MIP` bit **and**
  the draw's texel:px ratio, and this backend already had to reason about the second half for the
  copy-filtered path (`port/src/tgfx_c3d.c:552-556`).

## 5. Playbook

- **"A capture's filename is not its arm."** Six `/tmp` files from iters 145-157 are byte-identical to
  the native capture (`fea50491…`) because "A/B" meant lever-off/lever-on there. The fix is not
  discipline, it is a tool that writes the arm (`native` mask + cfg overrides + md5) into a repo table
  row: `tools/ralph_3ds_ab.sh` → `docs/gbi-free/ab/AB-3DS.md`.
- **"Retire a lead with its effect size, not its population."** `nativemip 1` changed 19.38 % of the
  frame by 0.69 luma/sample — a big population with a sub-quantisation effect. Before spending an
  iteration on a mechanism, divide the metric delta by the samples it moved.
- **"When two ends of a luma split move in opposite directions, you are looking at more than one
  mechanism."** The band's dark mass lifts (+5.6/+10.1) while its 452 bright pixels crush (−24.9/−44.2).
  One `mix(t, c, f)` cannot fit both with a single `f`; report it as two populations and instrument them
  separately instead of fitting a single constant for a third time.
