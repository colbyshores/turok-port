---
title: "3DS-6 — the uniform fog scale family is worth under one percent of the residual, the per-pixel projection is overfit, and the heavy-fog population is not homogeneous"
type: finding
status: active
created: 2026-12-02
updated: 2026-12-02
source: ralph
iteration: 163
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, fog, metric, tooling, ablation]
---

# 3DS-6 iter 163 — the ablation axis, and what it retires by arithmetic

**Box NOT ticked** (`mae 6.0475`, no renderer change). The unit is iter 162 §6's named NEXT: bucket the
residual by the fog stage's own per-pixel contribution `|B − B′|` and read the collapse test. Implementing
it produced a *second* instrument on the way (an exact linear model of the ablated arm), and between them
they retire **two families and one attribution method** — with numbers, and without spending a boot.

## 1. Artifacts — all three on the current tree, no C/C++ changed

| role | file | md5 | arm |
|---|---|---|---|
| A | `/tmp/iter161_A.ppm` | `d1faf4ce…` | `native 0` (reference) |
| B | `/tmp/iter161_B.ppm` | `9a9100fa…` | `native s1,s2,s3,s4,s5,s7` (shipped default) |
| C | `/tmp/iter162_fog0.ppm` | `4db069ea…` | the same as B with `nativefog 0` |

`git status --porcelain` for this iteration lists **no C/C++ file, no Makefile and no `port/` source**: the only
tracked non-docs modification is `tools/ppm_ab.py` (plus this iteration's own `docs/gbi-free/` files). The
renderer, both Makefiles and every compiled source are untouched, so the artifacts are from the same build the
PROGRESS digest calls green (`build_3ds/turok.3dsx`, `VERDICT: BOOT_OK` iter 162) and no re-link could have
changed either arm. The identity numbers reproduce exactly before any new code is believed: `6.0475 /
27.3875 %` (A↔B) and `14.1958` (A↔C).

## 2. The instrument that answers iter 162 §6 — `tools/ppm_ab.py --by-cond C.ppm`

`--by-luma` and `--by-grad` both condition on the **reference** image, which knows nothing about which
draws the native arm ran. `--by-cond` conditions on a **third arm's own per-pixel contribution**
`|B − C|` — the ablation axis. When C is B with one term removed, `|B − C|` is that term's share of the
pixel, so the question becomes *which population carries the residual*, which no reference-side axis can
answer.

Whole frame (240×400, buckets on `|B − C|` mean-channel luma; `mae` in this table is mean-channel, so the
frame `mae` is the n-weighted mean of that column):

| `|B−C|` | n | % frame | mean share | `C==B` | `mae` | `sdB/sdA` | resid `B−A` | % of budget |
|---|---|---|---|---|---|---|---|---|
| 0 | 25 350 | 26.41 % | 0.04 | 92.3 % | 2.68 | 0.903 | +0.42 | 11.72 % |
| 1 | 4 561 | 4.75 % | 1.32 | 0.0 % | 8.01 | 0.854 | +2.98 | 6.30 % |
| 2–3 | 8 696 | 9.06 % | 2.83 | 0.0 % | 8.73 | 0.910 | +2.62 | 13.07 % |
| 4–7 | 15 499 | 16.14 % | 5.89 | 0.0 % | **8.76** | 0.818 | +3.94 | **23.38 %** |
| 8–15 | 16 946 | 17.65 % | 11.19 | 0.0 % | 7.09 | 0.822 | +1.33 | 20.69 % |
| 16+ | 24 948 | 25.99 % | 28.69 | 0.0 % | 5.78 | **1.277** | −0.61 | 24.84 % |

**★ The collapse test fails, so iter 162 §6's prediction is refuted.** That §6 said: if the residual
collapses to ≈0 in the top fog-share bucket and carries the mass in the bottom one, the residual is the
*unfogged combiner output*. It does not collapse — the top bucket is `mae 5.78` over a 28.7-luma share and
the peak is in the **middle** (8.76 at share 4–7). The fogged population (73.6 % of pixels, share > 0)
carries **88.3 %** of the budget and the zero-share population **11.7 %**; per pixel that is 1.20× vs 0.44×
the average — a weighting, not the split §6 predicted. **Retracted before it cost a boot: "the residual is
the unfogged combiner output" is wrong as stated.**

**★ The contrast direction crosses over with fog share.** `sdB/sdA` is **< 1 in every bucket below share
16** (0.82–0.91: B has *less* contrast than A) and **1.277 in the top bucket** (B has *more*). One number
cannot fix a sign that flips with the term's own share, which is what §3 then proved by arithmetic.

**★ And the heavy-fog population is not one population** (the per-region table, `--partition`,
budget = share of that rect's own residual):

| region | top bucket (share ≈) | `mae` | `sdB/sdA` | % of the rect's budget |
|---|---|---|---|---|
| interior | 31.9 | **2.50** | 0.994 | 73.3 % |
| top band | 22.4 | **11.18** | 1.154 | 28.7 % |
| bottom band | 26.3 | **9.86** | 1.372 | 30.9 % |
| stripe | 20.5 | **4.03** | 1.128 | 2.5 % |

The interior's heavy fog is essentially exact (2.50, ratio 0.994) while the frame's vertical extremes at the
*same* fog share are 4× worse and carry a contrast **gain**. So the heavy-fog component is
**screen-position dependent, not fog-magnitude dependent** — a shape fact no previous iteration had, and the
named next unit below.

Two corrections to earlier readings come free:
* iter 162 §3b is confirmed and sharpened: the interior's near-exactness is a **no-fog** population
  (54.95 % of the rect at share 0, `mae 0.04`, `C==B` 99.5 %) — and the interior's remaining residual is
  entirely in its fog population, where it is still only 2.50.
* **Bucket 0 is not "the shared Fast3D content".** The bottom band's share-0 population is `mae 15.75` with
  `sdA 28.7` — that is the weapon/shade class iter 153 §3 measured as fog-invariant, not content both arms
  render with one code path. A `--by-cond` reading must therefore never be quoted as a coverage number.

## 3. The second instrument — `--sweep-scale`, an exact model of the ablated arm

The fog stage is a terminal TEV lerp, `B = T·(1−f) + F·f`, and C *is* `T`. Therefore the arm at
factor-scale `s` is, per pixel and per channel,

```
B(s) = B + (s − 1)·(B − C)          (clipped to [0,255])
```

`tools/ppm_ab.py --sweep-scale C.ppm` prints `mae`/`bad_pct` for that family, and it can be **validated
against a real device capture** — iter 153 §3's `nativefogscale 85` arm (`/tmp/iter153_fs85.ppm`):

| | `mae` | `bad_pct` |
|---|---|---|
| predicted at `s = 0.85` (this iteration, zero boots) | **6.9020** | 32.57 % |
| measured on the device (iter 153 §3) | **6.9632** | 31.19 % |

0.9 % apart on `mae`. Per pixel the predicted image is `mae 0.2993` from the captured one against a whole
ablation effect of `1.4558` — i.e. the model reproduces a fifth of the arm's own error, from two captures of
other arms. (Script, so it is a measurement and not a memory:

```python
for i in range(N*3):
    v = B[i] + (s-1.0)*(B[i]-C[i]); ps[i] = max(0, min(255, int(round(v))))
# |pred - /tmp/iter153_fs85.ppm| = 0.2993 ; |B - /tmp/iter153_fs85.ppm| = 1.4558
```
)

**★ So the whole uniform-scalar family is measurable by arithmetic, and it is worth almost nothing:**

| `s` | 0.90 | 0.95 | **1.00** | **1.05** | 1.10 | 1.15 | 1.20 |
|---|---|---|---|---|---|---|---|
| `mae` | 6.5663 | 6.2707 | **6.0475** | **6.0088** | 6.0772 | 6.2174 | 6.4074 |
| `bad_pct` | 30.83 | 29.69 | **27.40** | 28.44 | 27.87 | 27.78 | 28.26 |

The optimum is `s = 1.05` and buys **0.65 % of `mae`** (6.0475 → 6.0088) while making `bad_pct` *worse*
(27.40 → 28.44 %). The gain is real but small: `mae` reproduces to two decimals across boots and rebuilds
(iter 130's `0.00`, iter 161's `6.0475` twice), so 0.0387 is ≈4× the metric's reproducibility and 0.65 % of
the error, against a `bad_pct` that moves the wrong way.
**Retired with a number, not a region table: "the fog factor's magnitude is the residual's owner."** Iter 153
could only say a ×0.85 arm loses; this says the entire family spans 0.65 % and no boot on that lever can pay
for itself. Note the crossover in §2 explains *why* no scalar can win: the stripe wants `s < 1` and the top
band wants `s > 1`, and the sweep's optimum is the collision of the two.

## 4. The attribution method that has to be retired — a free parameter per pixel is nearly free

The obvious next question — *how much of the residual is aligned with the fog direction `B − C`?* — is a
per-pixel one-parameter L1 fit, and it looks decisive: over the stable population (share ≥ 8 luma, 43.7 % of
the frame) it takes `mae 6.31 → 1.28`, i.e. **79.7 % reachable**. **That number is meaningless**, and the
tool now proves it in the same call, because `--project` always prints two NULL arms in which the direction
`B − C` is taken from a **different pixel**:

| arm | n | `mae` before | after | reached |
|---|---|---|---|---|
| real direction | 41 978 | 6.31 | 1.28 | **79.7 %** |
| null `(+37,+91)` | 41 978 | 6.28 | 1.53 | 75.6 % |
| null `(+61,+13)` | 41 978 | 7.34 | 1.78 | 75.7 % |

**75.7 % of the error is recovered by a direction that means nothing.** Only the excess (≈4 pp) is evidence.
Rule for the rest of 3DS-6: *a per-pixel free parameter is never attribution — any projection fit must print
its null, and the null is designed into the tool so it cannot be omitted.* (This does not touch iter 154's
`--owner-rgb` `k`, which is one `k` fitted over a population of probes, not one per pixel.)

## 5. Retirements, non-claims, and the named next unit

**Retired:** the uniform fog-factor scale family (§3, 0.65 % ceiling); "the residual is the unfogged combiner
output" (§2, the collapse does not happen); the per-pixel projection as an attribution device (§4, null is
four-fifths of the effect).

**NOT claimed:** that the fog factor is *correct* — §3 bounds what a global scalar can achieve and §2 says
where the mass is, neither says the per-vertex factor is right. **NOT claimed:** that the interior's
heavy-fog 2.50 and the bands' 11.18/9.86 differ for any named reason — the fact is measured, the mechanism is
not.

**NEXT (named, one unit):** *what makes the same fog share exact in the interior and 4× worse at the frame's
vertical extremes?* The population is already bounded — top band share-16+ (`mae 11.18`, 2 232 probes) and
bottom band share-16+ (`mae 9.86`, 8 234 probes) — so the unit is: run the **existing** owner lattice
(`--owner`/`--owner-loser`, `ownermap.pgm`) restricted to those two populations and ask whether their owners
are the same materials as the interior's. If the owners differ, the heavy-fog split is *which draws* sit at
the frame's edges (a seam/coverage question, `--owner-loser`'s `over` group); if the owners are the same
material, it is the per-vertex fog factor varying across that material's triangles and the search moves to
the vertex stage. One boot only if the owner map has to be regenerated; the A/B pair is already on disk.
`cc=12/13` chain-vs-decode field precision — the reference's per-stage decode (`port/fast3d/gfx_citro3d.cpp:653`
`tevSrc`, `:715-800` the stage builder) against the native plan (`port/src/tgfx_c3d.c:1281` `c3d_plan_stage`,
`:1494` `c3d_plan_build`) — remains the standing programme and is *not* indicated by this iteration.

## 6. Durable artifacts

* `tools/ppm_ab.py --by-cond C.ppm` — residual conditioned on an ablation's own per-pixel share (§2).
* `tools/ppm_ab.py --sweep-scale C.ppm` — predicts the whole `B(s) = B + (s−1)(B−C)` family and marks the
  optimum, i.e. "can a boot on this scalar pay for itself" (§3).
* `tools/ppm_ab.py --project C.ppm` — the direction-alignment fit **with its nulls inseparable** (§4).
* `--partition` (iter 162) is what makes the per-region column of §2 one command.

Reproduce all of §2–§4 with three commands, no boots:

```
tools/ppm_ab.py /tmp/iter161_A.ppm /tmp/iter161_B.ppm --by-cond /tmp/iter162_fog0.ppm --partition
tools/ppm_ab.py /tmp/iter161_A.ppm /tmp/iter161_B.ppm --sweep-scale /tmp/iter162_fog0.ppm --region 0,0,240,400
tools/ppm_ab.py /tmp/iter161_A.ppm /tmp/iter161_B.ppm --project /tmp/iter162_fog0.ppm --region 0,0,240,400
```
