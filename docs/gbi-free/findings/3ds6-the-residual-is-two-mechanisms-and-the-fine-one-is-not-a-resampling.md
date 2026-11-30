---
title: "3DS-6 — the residual is TWO mechanisms, and the fine one is not a resampling of the reference's detail (fine-band correlation 0.222) — it is different content"
type: finding
status: active
created: 2026-12-03
updated: 2026-12-03
source: ralph
iteration: 182
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, instrument, sampling, content]
---

# 3DS-6 — split the residual by BAND, then by SHAPE: one affine half, one content half

**Box NOT ticked, no renderer change, no new default** (a tool and a measurement only). The standing row
stands: `mae 6.0475` / `bad_pct 27.3875 %` ([`docs/gbi-free/ab/AB-3DS.md:12`](../ab/AB-3DS.md)). What this
iteration adds is the question no ablation could ask: **what relationship are the two arms' pixels in?** Every
lever since iter 156 tested one *axis*; this tests the *shape* of the thing the axes were supposed to explain.

## 1. The instrument

`tools/ppm_scale_split.py` — new this iteration. It splits the A/B pair three ways and returns one of three
named verdicts:

| verdict | meaning | predictor |
|---|---|---|
| `POSITION` | B ≈ A displaced | the fine band decorrelates **and** a shift search removes >50 % of the low-band mae |
| `RESAMPLING` | B ≈ A re-filtered | the fine band keeps correlating (≥0.5): a blur/LOD/filter/uv-phase change preserves the fine structure |
| `CONTENT` | B's fine band is a different image | fine correlation <0.5 **and** no shift explains the mae |

Three statistics, two bands: `COARSE` = a 17×17 box low-pass + its affine fit (`slope`, `r²`); `FINE` =
`luma − box(luma, 3)` + its sd ratio, correlation, and per-axis lag-1 autocorrelation.

**The instrument is shown able to say all three** (`--selftest`, rc 0): a synthetic displacement →
`POSITION` (fine corr −0.146, shift removes 91.8 %), the same detail low-passed → `RESAMPLING` (corr 0.810,
shift removes 0.0 %), the same coarse picture with other detail → `CONTENT` (corr 0.315, shift removes 0.0 %).
★ The **first cut of that selftest FAILED two of the three cases**, and the failure is the reason it is worth
keeping: it (a) compared a *low-band* shift mae against the *raw* mae, so a pure blur scored as a "93.7 % shift
win", and (b) built the `RESAMPLING` control from *white* detail, which a second blur turns into a different
image (corr 0.492 — misread as content). A control has to be the kind of input for which the property under
test *can* hold; white noise cannot carry "same detail, filtered".

## 2. Result — the standing pair

`/tmp/iter181/A.ppm` (`d1faf4ce…`, arm A `native 0`) vs `/tmp/iter181/B.ppm` (`9a9100fa…`, arm B
`native s1,s2,s3,s4,s5,s7`), 240×400, verbatim:

```
  raw        mae   5.9480
  COARSE  r=8 mae   2.6444   slope  0.830   r2 0.887   after-affine   2.4752
  FINE    r=3 sd A   6.059 B   4.552  ratio 0.751  corr  0.222   ac-x  0.16/ 0.48   ac-y  0.53/ 0.69
  SHIFT  low-band mae   3.4391 ->   3.4391 at (+0,+0)  removes   0.0 %
VERDICT: CONTENT
```

Four things follow, and the first two are new measurements rather than new arguments.

1. **The coarse half is an affine relation with a measured gain.** Above ~17 px, `B = 0.830·A + c` with
   `r² = 0.887`: **89 % of the coarse variance is one pure contrast scale, the native arm 17 % short.** This is
   the first clean estimate of that gain — every earlier affine fit was frame-wide and therefore polluted by
   the fine difference, which is why it read `slope 0.69, r² 0.63` (§4 table below). A per-vertex mix lane
   (fog factor, shade) has exactly this signature, and it is 2.6 mae of the 5.9.
2. **The fine half is not the same detail.** Correlation 0.222 with sd ratio 0.751 — the native arm's
   pixel-to-pixel detail is **of different material**, not the reference's detail attenuated. 44 % of the raw
   mae survives a 17×17 low-pass and 56 % does not, so the residual is genuinely two mechanisms, not one.
3. **It is not a displacement.** The ±4 px integer search over the low band returns `(+0,+0)` and removes
   **0.0 %** — and a per-block ±5 px search (60 blocks) found no coherent field either (best shifts are
   incoherent and buy 0–30 % on a handful of blocks). Geometry, projection, zoom and viewport are out, joining
   iter 167's half-texel result on a different axis.
4. **The reference's own fine band is whiter than the native arm's.** lag-1 autocorrelation along the
   panel's short axis: A 0.16, B 0.48. Whichever way that is read, the two arms are not sampling the same
   image at the same rate — and since both arms read byte-identical texture data (iter 170/171), the *content*
   difference is in which texels each arm's pipeline ends up fetching.

## 3. What this retires, and what it promotes

**Retired by shape, not by ablation** — `POSITION` and `RESAMPLING` are the two shapes the whole sampling
family predicts, and neither holds:

| family | members already measured inert | shape it predicts | measured |
|---|---|---|---|
| sampling / resampling | per-draw filter (iter 181), LOD ceiling (iter 181, 2.2 %), half-texel uv (iter 167), uv quantiser (never ablated) | `RESAMPLING` | corr **0.222** |
| position | viewport (iter 132), depth remap + clip census (iter 126), half-texel sampling grid (iter 167), wrap/clamp (iter 130) | `POSITION` | shift removes **0.0 %** |
| value / mix | combiner rule, chain selector, stage constant, prim/env register, shade lane (iter 152, 169), fog lane (iter 153, 165, 174), texedge (iter 160) | `RESAMPLING` at gain 1, i.e. corr ≈ 1 with `mae` moving | corr 0.222 |

The value/mix family is the one that *did* show up — as the coarse half (§2.1) — which is why so many of its
members were inert individually: each was being asked to explain the whole 6.05 while owning at most the 2.6.

**Promoted, and this is the next unit:** if the fine difference is *which texels are fetched*, the arms may be
binding **different textures to the same draw**, and nothing in three iterations of census work has compared
the per-draw binding — iter 170 compared uploaded *contents* across the whole cache, iter 171 compared the
engine's texture-change *events*. Neither answers "for draw N of frame 300, which content did each arm bind?".
That is one line per draw on each side (`[gbdraw]` in `port/fast3d/gfx_citro3d.cpp`, `[natdraw]` in
`port/src/tgfx_c3d.c`), keyed by draw ordinal + texture content hash + `cc`, and it is decidable by diffing
two boot logs of a frame-locked pair — no new lever, no new default.

## 4. The frame-wide fit, for the record (why earlier slopes disagreed)

```
  ch0  B =  0.710*A + c   r2 0.630   mae after  6.2681
  ch1  B =  0.625*A + c   r2 0.485   mae after  5.9249
  ch2  B =  0.749*A + c   r2 0.716   mae after  4.9116
```

Frame-wide slope 0.63–0.75 with `r²` 0.49–0.72 and 4.9–6.3 mae *left over*. Fitting an affine to the whole
frame mixes a real 0.83 gain with an uncorrelated half, so it lands between them and explains nothing. **A
gain must be fitted on the band that carries it.** That is the same class of error as scoring a seam with
`diff_pct`: the statistic has to be applied to the population it describes.

## 5. Playbook

**"Ask what relationship the residual is in before ablating another axis."** Twenty-five single-axis levers
all came back inert because none of them could be the *whole* residual, and nothing in the record said the
residual was one mechanism. A band split plus a three-way shape test — position / resampling / content, each
reachable on synthetic input — took one afternoon and replaced a queue of hypotheses with a falsifiable
statement: 44 % of the mae is a 0.83-gain coarse mix, 56 % is detail the native arm does not fetch. **And fit
a gain on the band that carries it**: a frame-wide affine between two arms whose fine halves are uncorrelated
lands at `slope 0.69, r² 0.63` and describes neither the coarse 0.83 nor the fine 0.22.
