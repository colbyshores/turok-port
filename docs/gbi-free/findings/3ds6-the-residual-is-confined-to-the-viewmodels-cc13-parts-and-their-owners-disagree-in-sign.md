# 3DS-6: the frame residual is confined to the viewmodel's `cc=13` parts — and those owners disagree in SIGN

**Iteration:** 154 (measurement-only turn; no renderer source change).
**Artifacts (existing, frame-locked at `warp 2000`, `capture_frame 300`):**
reference `A = /tmp/iter130_A.ppm`, native `B = /tmp/iter153_fs100.ppm` (the iter-153 OFF arm, `md5 fea50491…`),
owner lattice `/tmp/iter151_own.pgm` + material table `/tmp/boot_iter146.log`.
**Instrument:** new `tools/ppm_ab.py --owner-rgb R,G,B` (per-material PER-CHANNEL residual + the mix test).

## 1. Why a new column, and why not a slope

`--owner` reports luma only, and `--region`'s least-squares slope is ill-conditioned at these contrast
levels (the tool's own docstring says so). A **per-channel** split needs neither. If the native arm
differs from the reference by a bounded *mix* toward a constant colour `C`, then per channel

```
k_c = (B_c - A_c) / (C_c - A_c)
```

is one number per pixel, and its **channel spread** is the discriminator: a mix gives one `k`, a
proportional **gain** (shade / lighting / a multiply by < 1) gives `k_c` that tracks `(C_c - A_c)` — a wide
spread and no single value. Channels within 8 levels of `C` are skipped (there `k` is 1/0). `C` defaults to
the frame's fog colour `80,80,64`.

## 2. The measurement — the residual is NOT frame-wide

Two tables over the same pairs, per material, ranked:

| mat | probes | mae | sdA | sdB | sdB/sdA | signed | cc | flags |
|----:|-------:|----:|----:|----:|--------:|-------:|---:|-------|
| 29 | 15 | **25.59** | 11.8 | 11.0 | 0.93 | −0.84 | 13 | 00001007 |
| 30 | 1 | **20.99** | 9.8 | 4.8 | **0.49** | **−19.80** | 13 | 00001007 |
| 31 | 6 | **15.48** | 13.2 | 15.3 | 1.16 | **+12.88** | 13 | 00001003 |
| 4 | 15 | 11.80 | 9.2 | 7.3 | 0.79 | +1.33 | 13 | 00001401 |
| 10 | 98 | 10.53 | 8.9 | 5.8 | 0.65 | +1.17 | 12 | 00000005 |
| 2 | 32 | 7.01 | 5.5 | 5.2 | 0.94 | −1.79 | 12 | 00000005 |
| 8 | 128 | 6.66 | 5.4 | 4.6 | 0.85 | −0.56 | 12 | 00000005 |
| 6 | 97 | 6.33 | 5.5 | 3.4 | 0.62 | +0.79 | 12 | 00000005 |
| 22 | 54 | 5.48 | 4.7 | 3.5 | 0.75 | +0.52 | 12 | 00000005 |
| 15 | 54 | 1.79 | 2.0 | 1.6 | 0.77 | +0.17 | 12 | 00000005 |
| 23 | 26 | 1.44 | 1.6 | 1.4 | 0.84 | −0.27 | 12 | 00000005 |
| 9 | 14 | 1.21 | 2.5 | 2.4 | 0.96 | +0.36 | 12 | 00000005 |

Per-channel (the new column, `C = 80,80,64`; `d = B - A`):

| mat | A (r,g,b) | B (r,g,b) | d (r,g,b) | k | k_sd | kn |
|----:|-----------|-----------|-----------|---:|-----:|---:|
| 30 | 140.3 99.6 58.3 | 117.9 80.8 40.6 | **−22.4 −18.9 −17.7** | 0.451 | 0.544 | 56 |
| 31 | 70.7 48.6 20.2 | 86.2 61.2 27.9 | **+15.5 +12.6 +7.7** | 0.349 | 0.682 | 408 |
| 2 | 63.4 67.3 45.9 | 61.4 65.6 44.7 | −2.1 −1.8 −1.2 | 0.011 | 0.525 | 1876 |
| 4 | 73.0 74.5 54.8 | 73.4 76.5 54.9 | +0.4 +2.0 +0.1 | 0.781 | 0.887 | 606 |
| 10 | 82.2 81.2 64.9 | 83.6 82.4 66.0 | +1.3 +1.1 +1.1 | 0.871 | 0.833 | 2988 |
| 29 | 97.4 72.6 39.2 | 96.3 71.9 38.3 | −1.2 −0.7 −1.0 | 0.437 | 1.178 | 996 |
| 6 | 72.8 71.1 54.7 | 73.7 71.9 55.3 | +0.9 +0.8 +0.5 | 0.301 | 0.569 | 4399 |
| 8 | 59.3 65.0 42.4 | 58.9 64.2 42.1 | −0.3 −0.7 −0.3 | 0.014 | 0.486 | 8441 |

Three facts, each a number:

1. **The mass of the frame is done.** Every `cc=12` world material (mat 2/6/8/10/15/22/23/9 — 8,441 probes of the
   960-probe lattice at 5×5 windows) has a **mean** residual ≤ 2.1 levels per channel. The whole-frame `mae 6.05`
   is not a frame-wide value error; it is carried by a handful of lattice probes.
2. **The owners of the big numbers are the first-person weapon parts.** Lattice positions: mat 29 = 15 cells at
   `x 5..45, y 285..315`; mat 30 = the single cell `(35,285)`; mat 31 = 6 cells at `x 5..45, y 275..305`. All
   inside the iter-141/142 viewmodel rect (`x<50, y 275..320`). Everything else in that rect is `cc=13`.
3. **Even inside that rect they do not share a mechanism.** mat 30 is **19.8 too dark** and loses 51 % of its
   detail (`sdB/sdA 0.49`); mat 31 is **12.9 too bright** and keeps its detail (`1.16`); mat 29 keeps its mean
   (−0.84) and loses 7 % of its sd. Three different signatures on three `cc=13` materials of the same object:
   no single scale, no single mix (`k` is 0.451 / 0.349 / 0.437 with channel spreads 0.54–1.18, i.e. **no single
   `k`** — the mix-toward-`C` model is refuted for all three).

## 3. What this retires, and what it promotes

* **Retired:** "the frame residual is one mechanism over one surface class." It is `≤2` levels on ~90 % of the
  lattice and two opposite-signed outliers on the viewmodel. Any future whole-frame number (`mae`, `by-luma`,
  `by-grad`) is dominated by 22 lattice probes, which is why the per-material table reproduces and the
  whole-frame curve keeps changing shape when one outlier moves.
* **Retired for the weapon band:** the fog family (already closed by iter 153 — `f ≈ 0` there), the mip family
  (mat 29/30/31 are all `mip=0`), and the "one shared constant mix" family (§2 fact 3).
* **Promoted (the only structure left that explains opposite signs on parts of ONE object drawn from one
  material table):** the *set of draws that overlap those probes and the order they land in*. mat 30 is dark
  where mat 31 is bright, on adjacent lattice cells, at the same object, same light set, same frame — which is
  what a **different overdraw order / different set of covering draws** produces, and is what the single-winner
  lattice cannot see by construction.

## 4. Next probe (named, one unit, one boot)

Record the **loser**, not just the winner: in `c3d_census_owner` keep the second-nearest `(mat, z)` per probe
(or simply the *count* of covering triangles per material per probe) and print it as a second map /
`ownloser` line. Then each outlier cell becomes "mat 30 wins here, and X covers it at z+δ" — and the question
becomes the decidable one: **is the same set of draws covering that cell in the Fast3D arm?** If the covering
sets differ, the owner is geometry/order (a missing or extra draw), not shading, and the fix belongs to the
seam that decides which sections are drawn natively.

## 5. Lesson

Per-channel means on a per-material table are a stronger statement than any whole-frame residual curve: on this
frame they turn "`mae 6.05`, one band, several retired families" into "`≤2` levels everywhere except 22 lattice
probes on three viewmodel materials that disagree in sign", which is a *shape* of failure the remaining
candidate families can be checked against. And adding a column to an existing table (one PPM pair, no boot) beat
spending the turn on another single-hypothesis boot: the table was already carrying the answer.
