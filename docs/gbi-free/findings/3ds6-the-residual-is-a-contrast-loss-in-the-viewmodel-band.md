---
title: "3DS-6 — the residual is a contrast loss localised to the bottom-of-screen band (the viewmodel), not a per-region photometric lift"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 139
confidence: medium
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, metric, contrast, blend]
---

# 3DS-6 — the residual is a contrast loss in one band, and that band is the viewmodel

**Box NOT ticked.** Device parity is still `mae 6.05`. This iteration buys a *different question*: the
residual is not a per-region photometric lift that scales with coverage or depth (iter 138's live
hypothesis) but a **value-dependent operator** — a contrast loss — whose spatial mass sits in one
band, and that band is the bottom of the screen.

## 1. What is now a tool: `--by-luma`

`tools/ppm_ab.py` gained `--by-luma` (docstring + `by_luma_stats`, `tools/ppm_ab.py:103-160`). It
reports, per 25-level bucket of the **reference's own** luma: `n`, both arms' mean luma, the mean
signed residual `(B - A)` and the residual's sd. Repeatable with `--region`:

```
tools/ppm_ab.py /tmp/iter130_A.ppm /tmp/iter130_B.ppm --by-luma
tools/ppm_ab.py /tmp/iter130_A.ppm /tmp/iter130_B.ppm --by-luma \
    --region 0,0,39,400 --region 39,0,240,400 --region 111,112,240,256
```

This is the instrument iter 138 §4 item 1 asked for, one step earlier than a device census: it
separates the two mechanisms a per-region table cannot. **A per-draw additive constant is luma-blind**
— it shifts every bucket by the same amount. **A blend toward a constant** (`(1-f)·A + f·C`, which is
fog, a combiner stage constant, or any mixed pass) produces a residual that is a *decreasing* function
of the pixel's own value, and is **exactly zero where the pixel already sits at the constant** — i.e.
it is invisible in flat regions and largest where local contrast is largest.

## 2. The measurement (same artifacts, same frame, no new boot)

`/tmp/iter130_A.ppm` = Fast3D reference, `/tmp/iter130_B.ppm` = native arm (`s1,s2,s3,s4,s5,s7`,
`nativemip 0`), warp 2000, `capture_frame 300`. Region rects are **capture** pixels (the capture is
the top panel transposed: capture x = landscape y, so `capture x < 39` is the **bottom 40 rows of the
screen**).

| rect | n | A mean RGB | B mean RGB | luma sd A/B | eq % | mae |
|---|---|---|---|---|---|---|
| whole frame `0,0,240,400` | 96 000 | 68.8/70.2/50.5 | 70.0/71.2/51.9 | **14.63 / 12.94** | 22.5 | 6.05 |
| band, bottom 40 rows `0,0,39,400` | 15 600 | 55.0/57.5/31.8 | 62.4/62.8/38.9 | **16.96 / 14.70** | 6.9 | 10.77 |
| everything else `39,0,240,400` | 80 400 | 71.4/72.6/54.2 | 71.5/72.8/54.4 | 12.14 / 11.67 | 25.6 | 5.13 |
| flat sky patch `111,112,240,256` | 18 576 | 78.9/78.3/62.3 | 79.0/78.3/62.3 | 3.30 / 3.26 | **89.7** | **0.15** |

Residual conditioned on the reference's luma:

| A luma | n (frame) | resid `B-A` | resid sd | n (band) | resid `B-A` (band) |
|---|---|---|---|---|---|
| 0–24 | 642 | **+5.70** | 10.9 | 540 | +6.38 |
| 25–49 | 19 752 | **+8.18** | 9.2 | 9 899 | **+10.76** |
| 50–74 | 56 539 | +0.64 | 7.2 | 4 277 | +0.88 |
| 75–99 | 18 468 | −3.77 | 8.8 | 457 | +1.26 |
| 100–124 | 491 | **−24.89** | 18.4 | 326 | −23.70 |
| 125+ | 108 | **−44.19** | 26.0 | 101 | −42.63 |

Three facts, each of which retires something:

1. **The flat sky patch is 89.7 % bit-identical at `mae 0.15`** and its residual is `+0.03` with sd
   `0.72` — the two arms are the same renderer there. Its luma sd is 3.3. So the residual **vanishes
   where there is no local contrast**, which no additive/per-draw term can do.
2. **The whole frame's luma sd falls 14.63 → 12.94 (−11.6 %)** and the band's falls 16.96 → 14.70
   (−13.3 %) while the rest of the frame falls only 12.14 → 11.67 (−3.9 %). The residual is a
   **contrast loss**, not a lift.
3. **The residual crosses zero** (band: `+10.8` at luma 42, `+0.9` at luma 56, `−23.7` at luma 109).
   An additive constant cannot cross zero. A blend toward a constant `C ≈ 55-60` explains the crossing
   and the bucket magnitudes in one line.

### Retraction (second one, same premise)

Iter 138 §1 reported the band's contrast as "unchanged (`sd 14.5 → 14.4`)" and concluded "the same
image with an additive term". Iter 138 §5 already qualified it to one band; the table above retires the
**inference**: the sd is unchanged only in the rect iter 138 happened to pick, the whole frame's sd
falls 11.6 %, and the luma-conditioned residual is a slope through zero. **Keep the means and the
notes lower in the family; drop "additive".** The live family is a *mix* toward a constant `C` at a
fraction `f` that varies per draw (band `f` ≈ 0.13-0.20, flat sky `f` ≈ 0).

## 3. The band has a name: it is the viewmodel

The 599 px above luma 100 (frame-wide) are not spread over the frame — they cluster into a handful of
24×24 cells, and the clusters behave oppositely. Cells below are **landscape** `(y,x)` — the rotated
view of the same files, `landscape y = 239 - capture x`, `landscape x = capture y`:

| cell (landscape y,x) | n | A mean RGB | B mean RGB | |
|---|---|---|---|---|
| bottom-LEFT `192-216, 72-96` | 20 | 171.2/151.0/88.2 | **identical** | 2-D HUD (S10, not native) |
| bottom-LEFT `192-216, 96-120` | 28 | 156.9/131.4/68.8 | **identical** | 2-D HUD |
| bottom-RIGHT `192-216, 288-312` | 141 | 152.7/110.9/67.8 | 105.1/68.3/31.7 | 3-D, native — 32 % darker |
| bottom-RIGHT `216-240, 288-312` | 184 | 165.6/122.0/73.9 | 127.2/87.7/44.4 | 3-D, native — 23 % darker |
| right edge `72-96, 360-384` | 17 | 110.4/108.1/87.9 | 78.2/77.6/62.1 | 3-D, native — 29 % darker |

So the bright end of the residual is a **3-D warm/bright surface at the bottom of the screen** (plus a
second one at the right edge), drawn by a native seam and rendered 23-32 % darker, while the 2-D HUD
right next to it is bit-identical. Combined with §2's band (bottom 40 rows, sd −13 %), the mass of the 3DS-6 residual is
the **first-person viewmodel pass** — the one pass that Turok draws after redirecting the colour image
to the z-buffer and clearing depth mid-frame (CLAUDE.md §10, the "weapon clips through walls" seam;
the same mid-frame clear is `3ds6-depth-remap-and-the-clip-census.md`'s subject).

## 4. Candidates, and one refuted in the writing of this note

**Refuted: `G_MODULATE_EXT`.** Both native arms hardcode one blend law for every blended material —
C3D assigns `p->blend_src = GPU_SRC_ALPHA; p->blend_dst = GPU_ONE_MINUS_SRC_ALPHA` *after* a
`switch (render_mode)` that only decides **whether** to blend (`port/src/tgfx_c3d.c:1412`), and GL uses
the same pair at all six of its blend sites (`port/src/tgfx_gl.c:1254-1282`); `tgfx_c3d.c`'s `zero_cov`
comment records that `G_MODULATE_EXT` is not in the material key at all. That looked like the defect —
**but the game never sets the flag**: `grep -rn G_MODULATE_EXT src/PR/tengine` finds **no publisher**,
only the reader at `port/fast3d/gfx_pc.cpp:1981`. `use_modulate` is therefore permanently false for
Turok and alpha-over is the correct law for every blended mode the game actually emits. Recorded so the
next reader does not spend the boot on it.

**Refuted: the per-vertex lighting block.** The viewmodel is a lit *model*, so a lighting mismatch would
be model-only — exactly the residual's shape. Compared the PICA program's block
(`port/fast3d/shaders/tgfx_native.v.pica:172-193`) against `gfx_sp_vertex`'s
(`port/fast3d/gfx_pc.cpp:1541-1554`): ambient + `max(n·l,0)·colour` per light, clamp to 255, /255 — term
for term, including the 4-light limit and the missing lower clamp (safe: every term is ≥ 0). Faithful.

**Survivors, in order:**

1. **The viewmodel's combiner constants.** The residual is a mix toward `C ≈ 55-60`, and the surface is
   warm (165/122/74). A `(PRIM-ENV)*TEXEL0+ENV`-family combiner folded to the wrong member of the pair
   gives precisely a mix toward that member — and `c3d_plan_stage` records such a collision as
   `const_collide` and resolves it **first-wins** (`port/src/tgfx_c3d.c:1228-1231`), while the
   reference picks its constant from **vertex 0 of the draw** (`port/fast3d/gfx_citro3d.cpp:2272-2286`)
   by `SHADER_INPUT` index. Where the two picks disagree, the two arms mix toward different colours.
   `[tgfx3ds] natmat … collide=14 of 72` is already printed — the next boot should name which draws.
2. **A second, unrepeated pass the native arm does not emit** (the class `p3-m101-is-the-torch-and-the-
   native-arm-omits-an-additive-pass.md` records for the torch): a brighten/glow pass over the same
   surface would leave the native's brights low and its darks high, i.e. the same compression.

Both are decided by one census line, not by another frame statistic.

## 5. Next lever, in order

1. **Census the viewmodel draw.** Its combiner id, `const_collide`, `nstages`, `fog` and blend from the
   `natmat` line, plus the section's material flags — one boot, and §4's survivor 1 is confirmed or
   retired. Add the draw's screen bbox so the census can be tied to the band rects in §2.
2. **Seam-ablate the band, not the frame.** A/B `native s1,s2,s3,s4,s5,s7` against the same arm minus
   `s2` and score `--region` on the band rects in §2 — it says whether the band's owner is the section
   draw at all.
3. **Do not re-run the region table alone.** §2's numbers and iter 138 §5's are the same artifacts; the
   new information is the *conditioning variable*, so any further decomposition must name it.

## Applies to

* **Any port comparing two renderers per pixel: condition the residual on the reference's own value
  before characterising it.** "Mean lifted, sd unchanged" over a hand-picked rect called a *blend toward
  a constant* an *additive term* for two iterations. The `--by-luma` table costs nothing and gives the
  discriminator directly: additive is flat across buckets and cannot cross zero; a mix toward a
  constant is a slope through zero and vanishes on flat content.
* **A residual whose magnitude tracks the reference's local contrast is a filtering or a blend-law
  difference, never a geometry difference.** The tell is a flat region that is bit-identical while its
  neighbours are not: geometry would not spare it.
* **A backend that assigns its blend function once, outside the `switch (render_mode)`,** cannot
  distinguish alpha-over from modulate/additive. That is only a defect if the game *publishes* the
  flag — check the publisher before writing the fix (here `G_MODULATE_EXT` has none, so the hardcoded
  pair is correct and the grep saved a boot).
