---
title: "3DS-6 — the 'drawn twice' lead was the instrument having no clock (one call, 32 draws, 32 materials), the tex1 column reads the SECOND unit, and the frame band's population has no mip chain"
type: finding
status: active
created: 2026-12-02
updated: 2026-12-02
source: ralph
iteration: 157
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, instrumentation, mipmap]
---

# 3DS-6 — the lead is retired by a clock, and the largest population has a named mechanism

Baseline unchanged: `mae 6.0475`, `bad_pct 27.39 %` against the Fast3D reference arm `/tmp/iter130_A.ppm`.
Pair this iteration: `/tmp/iter130_A.ppm` (A) vs `/tmp/iter157_nat.ppm` (B), 240×400 portrait capture,
frame-locked at `capture_frame 300`, arm `native s1,s2,s3,s4,s5,s7`, `warp 2000`. One device boot
(`VERDICT: BOOT_OK`, 28 s).

## 1. The named probe from iter 156 §5, run: the duplication is the instrument's clock

The `vmd` / `bandd` / `NO PLAN` lines were capped by function-local `static int` counters
(`port/src/tgfx_c3d.c:3851`, `:3886`, `:3910` before this iteration) that nothing reset, so their eight
lines were the **first eight qualifying draws of the whole process** — with no frame column, so they could
not be attributed to a frame at all. They now draw from a file-scope per-frame ordinal + caps cleared at the
same boundary as every other census counter (`tgfx_c3d_native_frame_reset`, `port/src/tgfx_c3d.c:2568`), and
each line carries `d=` (the draw ordinal within the frame) and `f=` (the render frame), with the report
carrying `call=` / `staged=` / `mats=`:

```
[tgfx3ds] census f=300 call=1 staged=32 mats=32 draws=32 fullyOut=13 inPanel=19 verts=3723 …
[tgfx3ds] vmd #0 d=29 f=318 mat=29 cc=13 nst=3 fog=1 blend=0 at=0 lit=1 shade=0.607 … t1=0
[tgfx3ds] vmd #1 d=30 f=318 mat=30 cc=13 nst=3 fog=1 blend=0 at=0 lit=1 shade=0.523 … t1=0
[tgfx3ds] vmd #2 d=31 f=318 mat=31 cc=13 nst=3 fog=1 blend=0 at=0 lit=1 shade=0.728 … t1=0
[tgfx3ds] vmd #3 d=32 f=318 mat=32 cc=13 nst=3 fog=1 blend=1 at=1 lit=1 shade=0.976 … t1=0
```

Three facts, all from one boot:

- **`call=1`** — the 3DS-6 report runs once per frame. Two report passes is not what produced the eight
  lines.
- **`staged=32`, `mats=32`** — the frame's native list holds 32 draws and 32 retained plans, 1:1. There is
  no plan sharing and no doubled list: **one draw per lit material per frame**, verified by giving each
  frame its own eight-line budget (every frame prints exactly four `vmd` rows at four distinct ordinals).
- **the four `cc=13` rows are consecutive ordinals `d=29..32`** — one contiguous block at the END of the
  frame, which is the viewmodel being drawn last, not interleaved overdraw.

**iter 156 §4/§5 is retired as an instrumentation artifact**: a static counter that spans the process reads
like a per-frame one, and an unlabelled line set cannot be told from a doubled draw list. The second-draw
hypothesis ("a draw that re-issues no `G_SETTIMG` and gets flat-shaded") had no population.

## 2. The `t1` column reads the SECOND texture unit, so `t1=0` is the normal state

iter 156 §4 read `t1=0` on the duplicate rows as "a missing texture". The column is
`s_nat_mats[mi-1].mat.tex1` (`port/src/tgfx_c3d.c:3926`) — the **second** sampler unit. Both are
`TGFX_NULL` when unused ([`port/include/turok_gfx.h:256-260`](../../../port/include/turok_gfx.h)). These materials are
single-texture (`cc=13` = `TEXEL0 × SHADE` per `src/PR/tengine/geometry.h:128`), so `tex1` is 0 by
construction and `t1` says nothing about whether `TEXEL0` samples. The predicate that matters is `tex0`,
which the band/instrument already exercises (the `TEXCEN` probe resolves texel identity, iter 149). Both
halves of the iter-156 lead are closed; the column stays because a two-unit material would show up there.

## 3. The residual is deterministic across builds, so the attribution table is quotable

A fresh capture from a rebuilt binary (`iter157_nat.ppm`, md5 differs from iter 156's) reproduces the metric
and the whole per-material per-channel table to the printed digit — `mae 6.0475`, `bad_pct 27.3927`, mat 29
`d = −1.2,−0.7,−1.0` over 375 probes, mat 30 `−22.4,−18.9,−17.7` over 25, mat 31 `+15.5,+12.6,+7.7` over
150, world mats `|d| ≤ 2.1`. The instrument is deterministic run-to-run and build-to-build, which is the
precondition for ranking with it.

## 4. Overdraw is now measurable per material, and it is NOT the viewmodel's residual

`tools/ppm_ab.py --owner … --owner-loser …` splits each material's probes by whether the second-nearest
cover at that cell is the same material (a single surface) or a different one:

```
mat  n_same  mae_same  n_over  mae_over   losers(mat:cells)
 29      10     26.76       5     23.24    31:3 30:2
 30       1     20.99       0        --    -
 31       5     16.93       1      8.27    30:1
 10       0        --      98     10.53    11:98
```

mat 29's **single-cover** cells carry the *larger* residual (26.76) than its stacked ones — so the
viewmodel band is intrinsic to one surface, and the overdraw family is dead there too.
The one row that is pure overdraw is **mat 10: 98 of 98 cells are covered by mat 11** at the same
`nx`/`ny` and the same vertex count (144) — a coplanar pair at `nx = −0.24..2.38`, i.e. two draws of
the same screen-space slab with `fog=1, fsi=2, fc=505040`. Its `mae 10.53` with `sdB/sdA = 0.65` is a
stacking order / depth question, not a shading one, and it is now its own named lead.

## 5. The largest population has a mechanism: 24 of 32 draws ask for a mip chain and there are none

Weight by population, not by `mae`: mat 6/8/10 alone own ~8,000 sub-probes with `mae 6.3/6.7/10.5` and
**`sdB/sdA` 0.62 / 0.85 / 0.65** — the native arm has *less* contrast than the reference in every one, i.e.
lost detail, not a colour shift (means are `|d| ≤ 2.1`). The frame census names the mechanism:

```
[tgfx3ds] natmipc f=300 mip=24 of 32 native draws chains=0 uploads 34 tex slots linFreeKB=39219
```

24 of 32 draws carry the mip bit and **zero chains exist** — 3DS-4's deferred item (iter 116 §"not closed"
(b)). The native arm therefore samples level 0 with `GPU_LINEAR` on minified surfaces while the reference
arm samples a generated chain; that is exactly a detail-proportional, mean-preserving contrast loss, which
is also what `--by-grad` reported as the frame floor (iter 156 §3: `sdB/sdA` 0.83–0.93 in every gradient
bucket, residual growing with reference detail). The frame metric is dominated by this class by population,
so it is the next unit, ahead of the three viewmodel parts.

## 6. Playbook

- **"A per-draw line with no frame column belongs to no frame."** The 3DS-6 `vmd` set looked like a doubled
  draw list for two iterations because its cap was a process-lifetime function static. A per-frame ordinal
  (`d=`) and a frame stamp (`f=`) cost two format specifiers and turn "eight rows for four materials" into
  "four rows, four ordinals, one call".
- **"Read the unit index before reading a texture column."** `t1` is the second sampler, not "a texture";
  a single-texture material prints 0 there by construction. An absence column must name which binding it
  is absent from.
- **"Rank a residual table by population, then find the mechanism for the biggest population."** The three
  viewmodel parts have the largest `mae` and ~22 cells between them; the world materials have ~8,000 probes
  and a 4× larger share of the frame's `mae`. `natmipc … chains=0` was already in the census before this
  iteration — it only became the answer once the table was weighted by probes instead of by row order.

## Correction (iter 158, 2026-11-30) — §5's ranking is retired; the observation stands

§5's *observation* is intact and reproduced: at `f=300`, 24 of 32 native draws carry the `mip` bit and
zero chains exist, `natmipc … mip=24 of 32 native draws chains=0 uploads 34 tex slots` — the observation
stays as printed. Its *inference* ("the frame metric is dominated by this class by population, so it is
the next unit") is retracted, on two measurements that were not in hand when §5 was written:

1. **This file's own §4 already had the answer in a different column.** iter 147 measured those draws'
   texel density at `tpp = 0.85, 0.21` texel per capture pixel — they MAGNIFY, so every bilinear tap
   comes from level 0 and no chain can change them (`port/src/tgfx_c3d.c:552-556`). A `mip` bit is what
   the material *accepts*, not what the draw *minifies*.
2. **The lever was measured, and its effect size is sub-quantisation.** `nativemip 1` at this frame:
   `mae 6.0475 → 5.9146`, band sd `15.4 → 15.4`, 36 chains built. Its screen population is genuinely
   large — 18 606 px (19.38 % of the frame) change, 12 152 better / 5 706 worse — but the total error
   falls only 38 313 units over 18 606 × 3 samples = **0.69 luma per changed channel-sample**, below one
   8-bit step. A fifth of the frame moving by less than a quantisation step cannot own a `17.1 → 15.4`
   contrast loss.

Written up with the full table, the new arm-stamped device A/B tool, and the band's two-population
(dark-lift vs highlight-deficit) split in
[3ds6-arm-names-were-not-arms-the-mip-chain-moves-19-percent-by-0-7-luma-and-the-band-is-a-highlight-deficit.md](3ds6-arm-names-were-not-arms-the-mip-chain-moves-19-percent-by-0-7-luma-and-the-band-is-a-highlight-deficit.md).
The mip chain remains a default-off lever worth ~2 % of `mae` for 33 % more LINEAR; it is not the residual.
