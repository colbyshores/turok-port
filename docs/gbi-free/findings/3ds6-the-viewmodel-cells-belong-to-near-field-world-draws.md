---
title: "3DS-6 — the 'viewmodel' cells belong to near-field WORLD draws (none of them a weapon), the ambient-shade hypothesis dies, and the mix's arithmetic is the two-tile combiner with an unbound unit 1"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 142
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, census, tev, texture-unit]
---

# 3DS-6 — the cells iters 138–141 called "the viewmodel" are owned by world sections, and not one of
# those draws is a weapon

**Box NOT ticked** (device parity is still `mae 6.05`). iter 141 §5 asked for one boot: name the draws that
reach the cells its residual was conditioned in, with *their* shade rather than the frame's mean. That boot ran,
the instrument is behaviour-neutral (`cmp`-identical capture), and it answers the question by killing the
hypothesis instead of confirming it: **the cells are near-field world geometry, the dominant owners do not run
the lighting path at all, and the ones that do are not ambient-only.**

## 1. The instrument and its neutrality

`c3d_census_draw` gained a **capture-pixel bbox** and a rect predicate (`port/src/tgfx_c3d.c`, `C3D_VMRECT_*`),
`c3d_census_shade` gained the **last call's per-draw means** (`s_shd_dr_*`), and the stager logs the first eight
owners of the rect as

```
[tgfx3ds] vmd #n mat= cc= nst= fog= blend= at= lit= shade= amb= dir= px=x0..x1,y0..y1 ndc=… verts=
[tgfx3ds] vmrect f=… vm=<n> of <draws> native draws (capture px x 0..48 y 280..344 of 240x400)
```

`vm=` is the population line, so an empty arm cannot be read as "the predicate never fired".

**Neutrality asserted, not assumed:** the arm's frame-locked capture is byte-identical to iter 130's
(`cmp /tmp/iter130_B.ppm /tmp/iter142_B.ppm` → identical; `tools/ppm_ab.py` prints
`mae 0.0000 / bad_pct 0.0000 % / max_delta 0`). Everything below is therefore a measurement of the *same* frame
every earlier 3DS-6 number came from, and the census wrote no GPU state.

## 2. The NDC→capture map, derived and then checked

The rect has to live in the same pixel space `pp_ab` reports in, so the map is written down and checked against
two facts already measured from the artifacts rather than inferred from the matrices alone:

```
capture_x = (0.5 + 0.5*ny) * 240        capture_y = (0.5 + 0.5*nx) * 400
```

* check (a): the near-ground residual band — `tools/ppm_ab.py --region 0,0,39,400`, called "the bottom 32 rows
  of the panel, the nearest ground" in iter 134 — sits at `capture_x < 34`, so `capture_x = 0 ↔ ny = −1`
  (screen bottom).
* check (b): iter 141's cells sit at `capture_y > 288`, i.e. the screen's right edge (the side the weapon is
  drawn on), so `capture_y = 400 ↔ nx = +1`.

Both follow from `buildTransform`'s rotation (`port/fast3d/gfx_citro3d.cpp:2495`: `out.x = +in.y`,
`out.y = −in.x`) plus `applyViewport`'s "portrait-X ← landscape-Y, no flip" (`:2844`). The owner line prints the
px bbox it measured, so a flipped map would read as `vm=0` with the band owners on the wrong pole.

## 3. The owners (`warp 2000`, `capture_frame 300`, `debug 1`)

| # | mat | cc | lit | shade | amb | dir | capture-px bbox | NDC bbox |
|---|-----|----|-----|-------|-----|-----|-----------------|----------|
| 0,1 | 10, 11 | 12 | **0** | — | — | — | −20..47, 153..676 | −0.24..2.38, −1.17..−0.61 |
| 2 | 22 | 12 | **0** | — | — | — | 47..72, 163..571 | −0.18..1.85, −0.61..−0.40 |
| 3 | 34 | 13 | 1 | 0.477 | 0.242 | 0.267 | 7..59, 229..466 | 0.14..1.33, −0.94..−0.51 |
| 4 | 35 | 13 | 1 | 0.474 | 0.242 | 0.257 | 25..67, 181..286 | −0.09..0.43, −0.79..−0.44 |

`vm` reads **4–6 of 60** across the boot (`f=60` 5, `f=120` 5, `f=180` 4, `f=240` 6, `f=300` 6) and the same five
materials recur, so this is a stable, small population: **the rect is covered by foreground world sections whose
projected bboxes are several times the rect's own size** (mat 10/11 span 153..676 px vertically — off the
capture entirely). No draw in the population has a viewmodel-shaped bbox (small, wholly inside the rect), and no
material class appears that the band census did not also report. ⇒ *the region iters 138–141 conditioned is the
screen's bottom-right corner, and "viewmodel" named the location, not a draw.* The residual there belongs to the
nearest world geometry — which is the same geometry iter 134 characterised independently as the
max-magnification regime ("blurred, half the local gradient energy, ~11 % brighter").

## 4. What this does to iter 141's hypothesis (it removes it, with numbers)

iter 141 solved the cells' residual form as `B = 0.23·A + 44.4` (two-point solve: `C = 57.6`, `f = 0.77`) and read
`57.6/255 = 0.227` as the ambient shade, i.e. "these draws' shade is the ambient term alone". Its own decision
table then said: `shade ≫ amb` ⇒ the residual's owner is a *different* draw. That row is what fired — the
frame-wide census printed `shade=0.551 amb=0.242 dir=0.348 nl=2 ambc=4d4428` (`natshade f=300`, `lit=75` of 300
cumulative draws) — and this iteration names the owner. Two results, both against the hypothesis:

* the **dominant** owners (mats 10, 11, 22 — the ones covering the whole rect height) are **unlit**
  (`lit=0`), so their shade is the model's own `cn` byte, exactly the input the Fast3D arm interpolates. There is
  no directional term to be missing because there is no lighting evaluation at all on those draws.
* the two **lit** owners (mats 34, 35, `cc=13`) compute `shade = 0.477` against `amb = 0.242` with `dir = 0.26`:
  **1.97× ambient, not ambient.** *"The native draw's shade is the ambient term alone" is refuted for every
  draw in the region.*

## 5. The arithmetic that survives — `(TEXEL1−TEXEL0)·LOD + TEXEL0` with an unbound unit 1

The mix form stands (iter 141 measured it; this iteration did not re-derive it). What changes is which factor can
produce it. `B = 0.23·A + 0.77·57.6` is *exactly* the shape of Turok's two-cycle detail/LOD combiner,

```
(TEXEL1 − TEXEL0)·LOD + TEXEL0   =   (1 − LOD)·TEXEL0 + LOD·TEXEL1
```

with `LOD = 0.77` and `TEXEL1 = 57.6`, i.e. **a constant per draw** rather than the reference's second tile.
That is not a coincidence of algebra alone — the backend has the corresponding hole, in code:

* `c3d_plan_stage` maps `C3D_S_TEX1 → GPU_TEXTURE1` whenever the material carries `TGFX_MF_TEX1`
  (`port/src/tgfx_c3d.c:1220`, flag resolved once at `:1407`);
* the native path's **only** texture bind is `C3D_TexBind(0, …)` (`port/src/tgfx_c3d.c:2469`), which the file
  itself states at `:1184` ("`C3D_TexBind` is called for unit 0 only").

So for any material with a second tile, the plan programs a TEV stage that samples a unit nothing bound. iter 129
closed the *other* half of this defect (a material with **no** `TGFX_MF_TEX1` must not read unit 1 at all: the
plan substitutes `GPU_TEXTURE0`, mirroring the GL arm's `t1 = u_useTex1 ? texture(u_tex1) : t0`); the half where
the flag **is** set still has no bind.

*(Stated honestly: `LOD = 0.77` and `TEXEL1 = 57.6` are fit constants from iter 141's two-point solve, and no arm
has yet read `TGFX_MF_TEX1` for these five materials. The instrument for that is in the tree and un-booted — see
§6 — so this section is arithmetic plus a verified code hole, not a measurement.)*

## 6. Instrument extended (built, not yet booted)

The `vmd` line now also prints the material's key `flags=` and its second-tile handle `t1=`
(`port/src/tgfx_c3d.c`), which makes the next boot a one-grep answer to "do these draws actually declare a second
tile": `flags` bit `TGFX_MF_TEX1` plus a non-`TGFX_NULL` `t1` on mats 10/11/22/34/35 confirms §5, and the fix is
then the iter-130/iter-135 pattern applied to texture units — resolve the second handle into `C3dMatPlan`, bind
`C3D_TexBind(1, …)` immediately before the draw when the plan says `TEX1`, and A/B the same rect.

## 7. Next, in order

1. **One `debug 1` boot** reading the new `flags=`/`t1=` fields (the cfg is already
   `native s1,s2,s3,s4,s5,s7`, `warp 2000`, `capture_frame 300`). `TEX1` set ⇒ §5 is the residual's owner.
2. **Bind unit 1** when the plan says `TEX1` (per draw, before the bind — the `C3D_Tex` is shared by content hash,
   exactly the wrap/mip lesson: a create-time decision is overwritten per draw), then score `mae` **and** the
   rect-restricted `mae` (`--region 0,280,48,344`), since that is where the population lives.
3. If `TEX1` is clear on all five, the LOD term is the next candidate: what the plan uses for `C3D_S_LOD` on
   these draws versus the reference's per-draw LOD fraction, then `cc=12/13` stage precision.

## Applies to

* **A region label is not a draw.** "The viewmodel band" survived four iterations as a name for a screen corner;
  one rect census turned it into five materials — and none of them is a weapon. When a residual is conditioned on
  a rectangle, name the draws that *own* the rectangle before fitting a mechanism to it: a label inherited from
  where a defect is *visible* will otherwise silently stand in for a hypothesis about *what draws it*.
* **A census average over a frame cannot settle a per-draw hypothesis.** `shade=0.551 vs amb=0.242` looked like
  "the shading is live somewhere", and the conclusion drawn from it (iter 141: "the owner is a different draw")
  was right — but useless until the owner was named, and the naming then refuted the mechanism the average had
  been collected for. Report the population *and* the per-item value on the same line.
* **A fit constant that also appears as an operator's coefficient is a lead.** `B = 0.23·A + 0.77·C` reproduces
  `(TEXEL1−TEXEL0)·LOD + TEXEL0` with `LOD = 0.77`; the arithmetic is free and it points straight at an input the
  backend is documented as never supplying. Do the algebra before building the next instrument.
