---
title: "3DS-6 — the behind-camera fog rule is real, it is the wrong 1.3 %, and the bottom band is not a fog amount"
type: finding
status: accepted
created: 2026-11-29
updated: 2026-11-29
source: session
iteration: 165
project: turok
tags: [gbi-free, 3ds, citro3d, parity, fog, near-plane, instrument-fault]
---

# 3DS-6 — the behind-camera fog rule is real, it is the wrong 1.3 %, and the bottom band is not a fog amount

Iter 164 closed with a named NEXT and a prediction: the bottom band's residual is a **1.54× fog-AMOUNT
deficit** (`k = +0.538`, channel-consistent), caused by the reference's `winv < 0 → INT16_MAX` substitution
([`port/fast3d/gfx_pc.cpp:1754-1759`](../../../port/fast3d/gfx_pc.cpp)) which the native vertex shader has no
equivalent for; reproducing it should take the band's `mae` from **9.11 to < 3** and the frame off **6.0475**.

**That lever was implemented faithfully and measured. It is wrong by a wide margin, and the refutation is worth
more than the fix would have been:** the rule *is* real, but it fires on **1.3 % of the vertices in 3 of 32
draws**, and where it fires the reference is not "more fog" — the arm becomes **+14 luma too bright**. The
bottom band's untouched majority is meanwhile **zero-mean and contrast-matched**, i.e. it is a per-pixel value
difference, not a photometric one.

**Box still open** (`mae 6.0475`, unchanged — the lever ships OFF). Everything below is one unit: implement →
one frame-locked boot → three-arm offline analysis.

## 1. The arm, and the one thing that had to be got right

`turok.cfg nativefogwinv <0|1>`, default **0** (shipped). The shader's fog lane gained a second arm
([`tgfx_native.v.pica:243-281`](../../../port/fast3d/shaders/tgfx_native.v.pica)):

```
winv  = (w > 0) ? 1/w : 32767          ; slt + a negate-constant select (PICA has no `sub`)
z_clip = 2*z' + w                      ; the inverse of c3d_native_mvp's depth remap
f     = clamp(z_clip*winv*fog_mul + fog_off, 0, 255) / 255
```

and the `.else` branch keeps the pre-iter-165 expression **instruction for instruction** (`rcp(w)`, `z' * 1/w`,
with the upload's `(2*fm, fm+fo)` fold untouched), because the two arms consume different depth units: the
shipped arm needs the fold, the lever arm needs the raw pair, and no linear fold can carry a substitution on the
*reciprocal*. The upload branches on the same knob ([`tgfx_c3d.c:2313-2325`](../../../port/src/tgfx_c3d.c)) and
the per-frame line now names the arm (`... fscale=%d winv=%d`, [`tgfx_c3d.c:3760`](../../../port/src/tgfx_c3d.c))
so "the arm moved no pixel" can be told from "the arm was never taken" — the iter-153 lesson, applied before the
boot rather than after it.

**One documented deviation:** at `|w| < 0.001` the reference floors `w` to **+0.001** first, so `winv = +1000`
and the factor is **not** railed, while the strict `0 < w` test here rails that measure-zero band too. Recorded
so the next reader does not re-derive it as a bug.

## 2. Neutrality of the front path, proved by the capture itself

The shipped arm and the lever arm differ only where the rule fires:

| region | B_old → B_new `mae` | bit-identical | max delta |
|---|---|---|---|
| interior (96,40)–(240,280) | **1.32 → 1.31** | **88.1 %** | **1** |
| stripe (0,40)–(96,280) | 8.06 → 13.92 | 7.9 % | 90 |
| top band (0,0)–(240,40) | 9.04 → 11.48 | 49.4 % | 26 |
| bottom band (0,280)–(240,400) | 9.11 → 11.76 | 55.3 % | 98 |

Whole-frame B_old↔B_new = `mae 4.4045`, `bad_pct 25.63 %`, 44.8 % of pixels moved. The interior's `max delta 1`
on 88 % bit-identical pixels is the *rounding* difference between the two spellings; no front-camera vertex
changed by more than one luma. So the arm is behaviorally the old expression in front of the eye and the
reference rule behind it — which is what makes the result interpretable at all.

## 3. The rule's population is in the arm's own log, and it is tiny

From the same boot's `boot.log` at the captured frame (f=300):

```
census f=300 call=1 staged=32 mats=32 draws=32 fullyOut=13 inPanel=19 verts=3723 w<=0=1.3% ...
natnear f=300 skipped=0 straddle=3 of 32 native draws
natfogc f=300 pervertex=32 perdraw=0 off=0 pre=32 fscale=100 of 32 native draws
```

**1.3 % of 3 723 vertices are behind the eye; 0 draws are wholly behind it; 3 of 32 straddle it; all 32 world
draws fog per-vertex**, so the rule applies to every one of them. The lever changed **37 % of the frame**, i.e.
three straddling draws own more than a third of the pixels — the ground plane and the viewmodel.

## 4. Where it fired, it went the wrong way — and by how much

`tools/ppm_ab.py --by-cond /tmp/iter160_B.ppm` conditions the residual on the lever's **own footprint**
`|B_new − B_old|` (the ablation axis, iter 163's switch), so "did the arm move the pixels it claims to" is
answered per population instead of in aggregate:

| |B−C| bucket | % of frame | `mae` | mean signed (B−A) | sd ratio |
|---|---|---|---|---|
| 0 (untouched) | 63.03 % | 4.21 | −0.06 | 0.981 |
| 4–7 | 7.25 % | 16.06 | **+14.29** | 0.326 |
| 8–15 | 22.95 % | 15.72 | **+14.73** | 0.331 |
| 16+ | 4.30 % | 19.71 | **+13.87** | 0.419 |

Every population the rule touched acquired a **+14 luma bias** and **lost two thirds of its contrast**
(`sdB/sdA 0.33`) — exactly what "rail the factor to one end on one vertex of the triangle" does. Bottom band
alone: untouched 62.14 % at `mae 8.38` / signed **−0.20** / `sdB/sdA` **0.978**; touched 37.9 % at `mae` 12–24
with signed +2.8…+13.6. Whole frame: `mae 6.0475 → 8.4878`, `bad_pct 27.39 → 39.28 %`, all four named regions
worse.

**⇒ iter 164 §5's prediction is retracted**, on the one boot it asked for.

## 5. Why the prediction failed — three faults, all instructive

**(a) The band's residual is not photometric.** The band's **untouched** 62 % is zero-mean (−0.20) and
contrast-matched (0.978) yet sits at `mae 8.38`: a per-pixel *value* difference with no uniform component. And
the mean goes the *other* way from the prediction: with the fog stage fully ablated the band reads
**74.1/73.5/52.2**, the shipped native arm **73.8/73.3/53.6**, the reference **73.0/72.9/52.7**. The reference is
**darker than a completely unfogged native arm** — no fog amount can produce that, because the fog colour here is
`0x50,0x50,0x40` = (80, 80, 64), *brighter* than the band's content. The band wants **less** light, not more fog.

**(b) A fitted `k` is a direction, never an amount.** `k = ⟨A−B, B−C⟩/⟨B−C, B−C⟩` divides one scalar by the
norm of a *per-pixel* vector field; the numerator is a projection that iter 163 measured as 75.7 %-reachable
**with the direction taken from a different pixel**. A region-mean `k` therefore inherits the pixel-wise free
parameter: it reports "the residual points along the term" as if it were "the term is mis-scaled by 1.54×". Here
the two readings differ by 214 luma on the population the rule touched (+14 measured against the +0.54 fit
implied). **Rule: a `k` may select a *family*, never a *magnitude*; before a lever is built on one, print `k`
with the direction permuted (the null) beside it, exactly as `--project` already does.**

**(c) The census structurally could not see this population.** `c3d_census_patch`
(`port/src/tgfx_c3d.c:3324`, with the skip at `:3347`)
skips any triangle with a vertex at `cw <= 0` (`ok = 0; break;`), and its fog model of the *reference* lane was
`z/w` with a floored `w` — the very substitution the rule performs was missing from both sides. So 104 iterations
of census rows scored a population **defined to exclude** the straddling triangles, and the k-fit then read the
excluded population's residual out of the remaining pixels. Both models are now faithful
([`port/src/tgfx_c3d.c:3313`](../../../port/src/tgfx_c3d.c) `c3d_ref_zw` returns `z*winv` with the `INT16_MAX`
substitution; the per-vertex lane at [`port/src/tgfx_c3d.c:3423`](../../../port/src/tgfx_c3d.c) multiplies by `w*winv`),
which changes **nothing about the shipped frame** and makes the next census row able to see this class at all.

## 6. What shipped

- The lever, default OFF: shader `ifu fogwinv`, uniform, `turok.cfg nativefogwinv`
  ([`config.c:167`](../../../port/src/config.c), parse `:509`, save `:590`), arm named in `natfogc`.
- The two census-model repairs above (instrument only).
- 3DS build green (`make -f Makefile.3ds`, `build_3ds/turok.3dsx` 1 178 880 B; the shader's uniform table now
  carries `fogwinv`, shbin 848 → 1 076 B). **The default arm is the pre-iter-165 instruction sequence verbatim,
  so it is neutral by construction; no boot was spent re-proving the standing `mae 6.0475`** — it is the first
  thing the next boot can confirm for free, and `natfogc`'s new `winv=` field makes the reading unambiguous.

## 7. NEXT (named, one unit, zero boots)

**The bottom band's residual is confined, for 62 % of its pixels, to a population no lever has touched:**
`mae 8.38`, mean −0.20, `sdB/sdA 0.978`. Zero-mean + contrast-matched + per-pixel is the signature of a
**fetch/UV/sampling** difference, not a photometric one — the family iters 144/151 retired *frame-wide* and never
scoped to this band. Unit: add a **population mask** switch to `tools/ppm_ab.py` (`--cond-max N C.ppm`, i.e.
score only pixels whose ablation share `|B−C| <= N`, the mirror of `--by-cond`'s bucketing), then run the
existing `--shift 4` and `--by-grad` on the band's untouched population:

```sh
python3 tools/ppm_ab.py /tmp/iter161_A.ppm /tmp/iter160_B.ppm --region 0,280,240,400 \
        --cond-max 0 /tmp/iter162_fog0.ppm --shift 4 --by-grad
```

Identity remaining the global minimum re-retires displacement *for this population*; `sdB/sdA` falling with
gradient instead re-opens the sampling family **scoped**, which is the only form in which it is still legal.
