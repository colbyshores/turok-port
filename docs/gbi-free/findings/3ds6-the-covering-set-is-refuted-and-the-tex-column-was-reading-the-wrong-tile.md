---
title: "3DS-6 — the covering-set/overdraw family is REFUTED (the residual is as strong with no second cover), the `ownmat tex=` column was reading the second tile, and the four largest residuals are exactly the four `cc=13` materials"
type: finding
status: active
created: 2026-12-01
updated: 2026-12-01
source: ralph
iteration: 155
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, census, overdraw, combiner]
---

# 3DS-6 — overdraw is not the residual, and the outlier materials are a combiner family, not a surface

**Box NOT ticked** (device parity still open). This iteration built the exact probe iter 154 §4 named —
the second-nearest cover per owner-lattice cell — ran one boot, and used it to **retire the family iter
154 promoted**. It also caught a bad column in the instrument that had been quietly mis-read as evidence.

## 1. The instrument (behaviour-neutral, proven)

* `port/src/tgfx_c3d.c c3d_census_owner` now keeps, per lattice cell, the **second-nearest cover** (any
  material) beside the winner: a new winner pushes the old winner into slot 2, a non-winning triangle beats
  slot 2 if nearer. It also keeps a 64-bit **material bitmask** per cell (the set of materials covering it).
* `c3d_owner_dump` writes `sdmc:/3ds/turok/ownloser.pgm` (same 24×40 lattice, second-nearest value) beside
  `ownermap.pgm`, and logs:
  * `ownloser f=<n> overdraw_cells=<k>/960` — the population (so an empty arm cannot be read as "no
    overdraw");
  * `owncell px,py win=<m> z=<z1> los=<m2> z2=<z2> nmats=<n>` for the viewmodel rect (lattice `px 0..4,
    py 27..32`, the iter-141/142 rect);
  * `ownover px,py win=<m> los=<m2> dz=<z2-z1> nmats=<n>` for every overdraw cell outside that rect (capped 40).
* `tools/ppm_ab.py --owner-loser OWNLOSER.pgm` (needs `--owner`) splits each winner material's cells into
  `same` (no other material behind, or `los=0` = only one covering triangle) vs `over` (a different
  material behind) and prints each group's probe count, `mae`, and the loser histogram.

**Neutrality, measured rather than asserted:** the new `ownermap.pgm` is **byte-identical** to iter 151's
(`cmp /tmp/iter155_own.pgm /tmp/iter151_own.pgm` → identical), and the native arm's frame is
`mae 0.0708 / bad_pct 0.0479 %` vs iter 153's frame — the same frame up to a handful of ±1-rounding pixels.
The added bookkeeping touches no GPU state.

## 2. The measurement (`warp 2000`, `capture_frame 300`, `native s1,s2,s3,s4,s5,s7`)

Per-material overdraw split (5×5 window; `los=0` counted as `same`):

| mat | n_same | mae_same | n_over | mae_over | cc | losers behind |
|----:|-------:|---------:|-------:|---------:|---:|---------------|
| 29 | 10 | **26.93** | 5 | 23.72 | 13 | 31:3 30:2 |
| 30 | **1** | **21.56** | **0** | — | 13 | — |
| 31 | 5 | 17.95 | 1 | 9.97 | 13 | 30:1 |
| 4 | 5 | 14.11 | 10 | 10.65 | 13 | 6:10 |
| 10 | 0 | — | 98 | 10.53 | 12 | 11:98 |
| 2 | 32 | 7.01 | 0 | — | 12 | — |
| 8 | 124 | 6.73 | 4 | 4.56 | 12 | 5:2 9:2 |
| 6 | 95 | 6.41 | 2 | 2.49 | 12 | 16:2 |
| 22 | 52 | 5.50 | 2 | 5.00 | 12 | 16:2 |
| 15 | 52 | 1.80 | 2 | 1.96 | 12 | 16:2 |
| 23 / 16 / 5 / 9 / 17 | — | ≤1.5 | — | ≤1.5 | 12 | — |

`ownloser` reads **overdraw_cells = 127/960** — overdraw is common (12.7 % of the frame), so the probe has
teeth. But it is **not where the residual lives**:

1. **mat 30 — the single 20-level-dark cell — has `n_over = 0`.** It is covered by exactly one material (a
   single surface, `los=30`/`nmats=1`), and it still loses 20.99 luma. There is no second draw to blame.
2. **mat 29's residual is *stronger* with no cover** (`mae_same 26.93` vs `mae_over 23.72`); mat 31's too
   (`17.95` vs `9.97`). The overdraw cells are the *quieter* ones.

So the iter-154 §3 promotion — "opposite signs on adjacent cells of one object = a different set of covering
draws" — is **refuted**. The covering sets are not the difference; the three outlier materials each differ in
their *own* realization, sign and all.

## 3. A column that was lying: `ownmat tex=` was the SECOND tile

The old `ownmat` line printed `mat.tex1` under the label `tex=`, and since virtually every one-tile material
has `tex1 = 0`, the column read "tex=0" for exactly the `cc=13` outliers — which looked like *unbound texture*.
But `tgfx_c3d_apply_native_draw` binds **`mat.tex`** (`port/src/tgfx_c3d.c:2628-2651`), not `tex1`. Corrected
to print both fields, the outliers are textured:

| mat | tex (bound) | tex1 | dims | mip |
|----:|------------:|-----:|------|----:|
| 29 | 31 | 0 | 64×64 | 0 |
| 30 | 32 | 0 | 32×64 | 0 |
| 31 | 33 | 0 | 16×32 | 0 |
| 4  | 3  | 18636096 | 64×64 | 0 |
| 2 / 10 / 11 | 1 / 5 / 5 | 18636096 | 32×32 | 1 |

The high handles (31/32/33) say these textures are allocated late in the frame; the low handles (1/3/5) are the
world's. So the "unbound unit 0" hypothesis dies here — it was an artifact of the wrong tile, not a defect.

## 4. The structure that survives: the four largest residuals are exactly the four `cc=13` materials

Ranking the table by `mae`, the **top four are `cc=13`** — mats 29, 30, 31, 4 — and every one of them is
`cc=13`; the `cc=12` world is ≤ 10.5 and mostly ≤ 2. Decoding the ids against the game's own selector table
(`src/PR/tengine/geometry.c:641`):

* `cc=13` = `[G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_NONE]` = `TUROK_CC(G_CC_ROB_LIGHTED_TEXTURE, G_CC_FXMODE_NONE)`
  — **two combiner cycles** (lighted texture, then FXMODE_NONE) + the fog stage = `nst=3` (correct, not an
  oddity), `TGFX_MF_NO_MIP` (level-0 sampler), `TGFX_MF_LIGHTING`.
* `cc=12` = `[G_CC_TRILERP__G_CC_MODULATERGB2]` = `TUROK_CC(G_CC_TRILERP, G_CC_MODULATERGB2)`.

So the residual's owner is a **combiner family** (`ROB_LIGHTED_TEXTURE → FXMODE_NONE`) plus its per-material
data, not a spatial region and not an overdraw order. That is a shape three retired families could not have
predicted and the next probe can be aimed at directly.

## 5. Named next probe (one unit, one boot)

The `natdraw` line already prints the resolved plan (stages, blend, depth, folded constant) — but only for the
first three draws of the frame, none of which are a `cc=13` owner. Extend it (or a dedicated `ownplan` line) to
print, **for each owner material the lattice names**, the per-stage folded `C3D_TexEnvColor` WORD and its
`rgb_const`/`a_const` classes (`c3d_stage_const`). Then the question is decidable the same way iter 154 made
the overdraw question decidable: **does `cc=13`'s cycle-1 (`G_CC_FXMODE_NONE`) fold the same constant in the
native arm as Fast3D's `gfx_generate_cc` does for that combiner?** A fold landing in the wrong lane (CZERO vs
a real PRIM/ENV) on cycle 1 is a dark/bright split with no overdraw and no texture change — exactly the three
signatures measured above.

## 6. Lesson

An instrument column can be the false lead. `ownmat tex=` printed `tex1`, so every one-tile material read
`tex=0` and the outlier family looked unbound — a hypothesis that survived two iterations of reasoning before
a one-field correction killed it. **Print the field you actually bind, not its sibling.** And when a per-material
table ranks a phenomenon, sort it and read the FAMILY at the top (`cc=13`, `cc=12`) rather than the region it
happens to sit in: the outlier set here is a combiner family whose members disagree in sign, which is what tells
you the difference is per-draw data (a folded constant), not a shared covering/geometry property.
