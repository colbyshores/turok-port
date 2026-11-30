---
title: "3DS-6 — the per-draw fog factor carries a real ramp (72/123/255 at mid-range means), the one sub-1/255 draw is fog-free, and the whole lane choice touches 0.88 % of the frame in one top row"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 174
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, fog, measurement, instrumentation]
related:
  - 3ds6-the-reference-fog-lane-can-be-mirrored-and-it-moves-no-pixel.md
  - 3ds6-the-fog-lane-populations-disagree-and-the-reference-is-the-approximating-arm.md
  - 3ds6-the-fog-stage-is-required-in-every-region-and-the-interior-is-native-after-all.md
---

# 3DS-6 — the fog-factor spread census: the hypothesis is falsified, the lane retires anyway

Baseline unchanged: `mae 6.0475`, `bad_pct 27.39 %`, arm `native s1,s2,s3,s4,s5,s7`, `warp 2000`,
`capture_frame 300`, 240×400 portrait capture. Two device boots (~28 s each, `VERDICT: BOOT_OK`
both), one PC build, one 3DS build. This unit implements the instrument iter 173 named as its
falsifiable next step (`ab/AB-3DS.md` iter-173 note; the finding's §6) and reads it.

## 1. The instrument — the factor's spread, from the reduction that already exists

`c3d_nat_fog_alpha` (`port/src/tgfx_c3d.c:2532`) already reduces a draw's vertices to ONE byte for
the per-draw fog lane (plan fog mode 2). The amount of gradient that byte throws away is exactly
`max(f) − min(f)` over the same sampled vertices, so the function now returns it through a new
`int *spread_out` (`:2532`, accumulation `:2552-2559`, emission `:2564`). Nothing about the value it
returns changed: the reduction is the same running mean, so an armed spread census cannot move a
pixel.

Two readers:

- **`natfogspread`** (frame census, `port/src/tgfx_c3d.c:3963`) — a histogram of the mode-2
  population in 1/255 units: `le1` / `le4` / `le16` / `le32` / `gt32` plus the frame maximum. Printed
  unconditionally when the census prints, so `perdraw=0` reads as an empty population rather than a
  missing instrument.
- **`natfogd`** (per draw, `port/src/tgfx_c3d.c:2786-2801`) — `ord`, the factor it wrote
  (`alpha`), the spread, and the vertex count, capped at 8/frame and **selected by the same
  `capture_frame` predicate the census uses** (`:2792-2795`). The cap alone was not enough: the
  harness runs 300 frames, so an unselected per-draw line is 4 × 300 lines through the per-line
  `fopen`/`fflush` SD path (CLAUDE.md's per-line-`fopen` cost) and would bury the frame it describes.

Per-frame tallies live beside `s_nfog_pre` (`:2669-2681`) and are cleared in
`tgfx_c3d_native_frame_reset` with the rest of the frame counters.

**Inertness proof (the same one iter 158 established):** the pair is
`tools/ralph_3ds_ab.sh --no-build --set nativefogref=1`, and both captures reproduce their standing
md5s to the digit — A `d1faf4ce184ad37ca05fdeff03834481`, B `68014ba244d54454f70c308d5a0e23ab`,
`mae 6.0611`, `bad_pct 27.4354 %`, i.e. exactly iter 173's numbers with two new debug lines in the
build. The new lines changed the log, not the frame.

## 2. The measurement

```
[tgfx3ds] natfogc f=300 pervertex=28 perdraw=4 off=0 pre=32 of 32 native draws
[tgfx3ds] natfogspread f=300 perdraw=4 le1=1 le4=0 le16=0 le32=0 gt32=3 max=255 (1/255 units)
[tgfx3ds] natfogd ord=3  alpha=127 spread= 72 nv=48
[tgfx3ds] natfogd ord=4  alpha=117 spread=123 nv=96
[tgfx3ds] natfogd ord=28 alpha=128 spread=255 nv=6
[tgfx3ds] natfogd ord=32 alpha=  0 spread=  0 nv=6
```

Reading it against iter 173's dichotomy ("if the four draws sit in the sub-1/255 bucket the lane is
value-neutral here; if they carry a wide spread the flat lane really discards gradient"):

- **The sub-1/255 bucket is occupied by the ONE draw that has no fog at all.** `ord=32` is
  `alpha=0`, `spread=0` — a draw whose fog factor is zero at every vertex. Counting it as
  "value-neutral" would be a population-class error of the
  `30-architecture/patterns/a-census-on-the-arm-where-the-feature-is-disabled-measures-the-disable-not-the-population.md`
  kind: the lane cannot discard gradient from a factor that is uniformly zero, so that draw says
  nothing about whether the lane is safe. The bucket is *vacuous*, not *value-neutral*.
- **The other three carry a real ramp at a real weight.** `alpha=127` @ `spread=72`,
  `alpha=117` @ `spread=123`, `alpha=128` @ `spread=255` — mid-range fog weights (≈50 %) with 28 %,
  48 % and 100 % of the factor range across the draw. These are not "small translucent instances that
  span no fog distance" (iter 173's unmeasured guess, explicitly labelled as such).

So the iter-173 hypothesis is **falsified**, and in the informative direction: the per-draw lane
genuinely collapses a gradient on 3 of its 4 draws.

## 3. And yet the lane moves 0.88 % of the frame — the effect size, not the population

The falsification above would suggest the lane choice matters on the pixels those draws cover.
It does not, and that is measurable without a new boot because both captures already exist:

```
tools/ppm_ab.py /tmp/ab3ds_202313/B.ppm /tmp/ab3ds_000251/B.ppm --cells 10
  (standing arm 9a9100fa  vs  the nativefogref arm 68014ba2)
  mae 0.0238   bad_pct 0.0031 %   diff_pct 0.8792 %   max_delta 11
  signed cells: every cell +0.0 except col 4 row 0 (−1.1) and col 6 row 0 (−0.4)
```

- The lane swap touches **844 px = 0.88 %** of the 96 000-pixel frame (`diff_pct`), by
  **2.7 luma per changed channel-sample** (`0.0238 × 3 × 96000 / (843 × 3)`), with a peak of 11.
- The whole population is **one 24-px-tall row band at the very top**, in two cells
  (`x ∈ [96,144)` and `[144,192)`). Every other cell in the frame is unchanged to the printed
  precision.
- For scale: the residual it was proposed to explain is `bad_pct 27.39 %` with per-region `mae`
  8.06 / 1.32 / 9.04 / 9.11.

**So the ramp is real, the lane is real, and the lane's pixels are 0.88 % of the frame in one edge
row.** Two facts that look contradictory only if "a ramp exists" is confused with "the ramp is on
screen": at this frame the three ramp-carrying draws are mostly off-panel — the band census's own
`nx` ranges show it (`bandd #1 nx=1.84..4.98`, `#4 nx=-0.24..10.18`, i.e. far outside the NDC
`[-1,1]` panel) — and where they do land, the fog colour `fc=505040` is close enough to the surface
that the mix weight barely changes the sample. *Which* of those two causes dominates is NOT measured
here; what is measured is that the lane's on-screen population is 0.88 % of the frame, which is the
number that retires it as a candidate for a 27 % bad-pixel residual.

## 4. Why this closes a 3DS-6 sub-thread rather than the box

The fog lane had three branches, and all three are now measured and closed:

| branch | lever | `mae` | verdict |
|---|---|---|---|
| the stage itself | `nativefog 0` (ablate) | 6.0475 → **14.1958** | load-bearing, keep (iter 162) |
| the lane's *position* | `nativefogpre` | — | not indicated; interior recovered by the stage (iter 162) |
| the lane's *rule* + register fold | `nativefogref 1` + `nativeaprimshade 1` | 6.0475 → **6.0611** | engaged, approximating side, ships OFF (iter 173) |
| the lane's *value cost* | **this iteration** | 6.0611 (0.88 % of the frame) | real ramp, negligible pixels, retired |

The one thing the spread census rules OUT for the stripe/band residual is the fog lane. The one
thing it cannot rule out is the fog lane's *placement under a different owner*: the draws carrying
the wide ramps are the same `cc=12`/`cc=13` family the band census already names
(`bandd #0..#7`, `mat 6/7/10/11/12/14/15/17`), but the *stripe* (`x 0..96`, `y 40..280`, `mae 8.06`)
has never had its owner draws enumerated — `bandc`/`bandd` select on `|ny|` thresholds only, so a
region that is a vertical strip gets no owner list from any existing instrument.

## 5. Named next unit

**The stripe overlap census.** Add `stripec`/`striped` beside `bandc`/`bandd`
(`port/src/tgfx_c3d.c:4029-4030`, `:4225`) selecting on NDC **x** (`|nx| < 0.2` for the left
stripe, full y) and print the same per-draw metadata columns (`mat`, `cc`, `nst`, `fog`, `fsi`,
`blend`, `at`, `dep`, `nx/ny` range, `verts`). One boot, no lever, render-inert by construction.

Falsifiable, two ways, and either answer redirects the hunt:

- **If the stripe's owner list is EMPTY** (no staged 3-D plan overlaps `x < 96`), then the stripe is
  not 3-D shading at all — it is the 2-D path, the frame clear, or the viewport remap — and every
  shading-family refutation (constant lane, register lanes, texel bytes, fetch, fog) applies to a
  region that is not the residual's owner. That would be the largest correction this box has had.
- **If it is the same `cc=12/13` family as the bands**, then all three residual regions are one draw
  family and one mechanism, and the next lever is chosen once for all of them instead of per rect —
  with the fog lane excluded by this iteration's measurement.

## 6. Lessons

- **A factor can be real, wide, and still off-screen.** `spread=255` on `ord=28` reads like a huge
  loss until the same census prints `nv=6` and the band census prints its `nx` range
  (`-0.24..10.18`). Print the population's *screen* extent beside its *parameter* extent, or a
  ramp in a parameter reads as a ramp in the image.
- **A sub-threshold bucket is not evidence of neutrality when its occupant is degenerate.**
  `le1=1` was the `alpha=0` draw — the bucket proved "one draw has no fog", not "one draw's lane is
  safe". Classify a bucket by whether the mechanism is *engaged* in it, not by the bucket's width.
  (Vault pattern: `30-architecture/patterns/a-census-on-the-arm-where-the-feature-is-disabled-measures-the-disable-not-the-population.md`.)
- **Compute `Δmae ÷ changed-samples` before ranking a lever.** 0.88 % of the frame at 2.7 luma is
  not a candidate for a 27 % bad-pixel residual, no matter how large the lever's parameter deltas
  are. This is iter 158 §5's rule applied to a second lever (`nativemip` was 19 % @ 0.69 luma).
