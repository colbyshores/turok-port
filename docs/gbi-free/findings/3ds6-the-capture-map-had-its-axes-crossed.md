---
title: "3DS-6 — the census's NDC->capture map had its two axes crossed, and iter 148 mirrored the wrong one"
type: finding
status: accepted
created: 2026-11-29
updated: 2026-11-29
source: session
iteration: 149
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, measurement-instrument, capture-map, 3ds-6, contradiction]
---

# 3DS-6 — the census's NDC→capture map had its two axes crossed, and iter 148 mirrored the wrong one

**Box state: 3DS-6 still OPEN.** No rendered pixel changed this iteration: the only source edit is the
surveying map inside the `debug 1`-only census (`port/src/tgfx_c3d.c`), which is `#if defined(PLATFORM_3DS)`
and computes nothing in a play build. But every *attribution* the 3DS-6 census has made since iter 142 rests
on that map, and it was wrong in two independent ways at once.

---

## 1. The instrument and the map it rests on

`c3d_census_patch` / `c3d_census_draw` / `c3d_census_owner` project each staged draw into **captured image
pixels** themselves, so that a rect measured on the two A/B arms can be attributed to a draw. The projection
is a compose (`c3d_native_mvp`, `port/src/tgfx_c3d.c:2193-2219`) of the interpreter's MVP with the mono
panel rotation (`c3d_native_tf_mono`, `:2229-2236`), followed by an NDC→capture map.

The capture is **240 px wide × 400 px tall** (`plat3dsCaptureTopFB`, `port/src/sys_3ds.c:197`); the game's
landscape image is 400 × 240. So the capture is the landscape image rotated a quarter turn, and the map has
to say which landscape axis each capture axis carries and with which sign.

The map shipped as

```
capture_x = (0.5 - 0.5*ny)*240      capture_y = (0.5 + 0.5*nx)*400
```

after iter 148 (before that the `capture_x` sign was `+`, so this finding also *reverts* iter 148).

## 2. Two facts settle the axis pairing, and both are measurements on the artifacts

**(a) Which capture axis is the game's vertical?** The 240-wide capture axis holds 240 samples, and the game's
vertical axis is 240 rows, so capture_x *must* be the game's vertical (capture_y the horizontal). Measured on
the reference frame (`/tmp/iter130_A.ppm`, `warp 2000`, `capture_frame 300`), mean luma per 20-px bucket of
capture_x:

```
53.3 54.5 51.8 55.6 66.4 75.6 76.9 76.8 76.4 76.1 74.8 72.0
```

— a monotone climb from the near field to the fog colour `0x505040` (80,80,64) and then flat. That is
ground → horizon → sky, i.e. the game's **vertical** sweep, along capture_x. Mean luma per bucket of
capture_y is flat (63–72), which is what a horizontal sweep looks like. Pairing confirmed.

**(b) Which sign?** capture_x = 0 is the *near field* (luma 53, sd 17.7) and capture_x = 239 the sky (luma 72,
sd 6.65). The view's bottom is `N_y = -1`, so the map must be `+0.5*N_y`. iter 148's `-0.5*N_y` puts the sky
at capture_x = 0, which the pixels refute.

For capture_y the anchor is the frame's only saturated content: 750 px with `max-min > 60` and `max > 120`,
**636 of them inside the single 40×40 cell at capture `x 0..40, y 280..320`**. A weapon is at the view's
right (`N_x > 0`) and this sits in the `y > 200` half, so capture_y carries `+0.5*N_x`.

So the map is

```
capture_x = (0.5 + 0.5*N_y)*240      capture_y = (0.5 + 0.5*N_x)*400
```

## 3. And the code was crossing the two

`c3d_native_tf_mono` is `out.x = +c.y, out.y = -c.x` (`:2232-2233`) and `c3d_native_mvp` composes
`out = tf * g` (`:2205-2217`), so inside the census the local variable named `nx` (`mvp.r[0]`) is **+N_y** —
the *vertical* view component — and the one named `ny` (`mvp.r[1]`) is **-N_x**, the horizontal one.

The shipped code then did

```c
float cx = (0.5f - 0.5f * ny) * C3D_CAP_W;   /* = (0.5 +- 0.5*N_x) * 240  — horizontal */
float cy = (0.5f + 0.5f * nx) * C3D_CAP_H;   /* = (0.5 + 0.5*N_y) * 400  — vertical   */
```

i.e. capture_x carried the **horizontal** component and capture_y the **vertical** one: the transpose of the
truth. Same crossing in the patch-centre targets, in the owner lattice, and in the texel-per-pixel footprint
(`pxw`/`pxh` scaled by the wrong axis's extent, mis-scaling `tpp` by 400/240 in opposite directions).

## 4. Why iter 148's "artefact" evidence was self-confirming

iter 148 justified the mirror with a prediction: `pred = (77,78,61)` "matches the pixels at capture (218,300)
(`A 81,80,64`) and is impossible at (22,300), where the reference reads `185,142,91`, above the 143 ceiling
a 64 %-fogged surface cannot exceed".

Both halves of that argument dissolve once the crossing is known:

* with crossing **and** mirror, the point the census *tested* was the **antipode** of the rect it reported;
* an antipode of the near field is the **sky**, and the draws it named (`mat 10`/`mat 11`, unlit,
  `txl=0x484b39` neutral, `fogc=0x505040`, 64 % fogged) are a description of a fog-coloured sky, not of any
  world surface. Of course `pred` matched at `(218,300)` — that is where the instrument was aimed;
* `A = 185,142,91` at `(22,300)` was dismissed as "impossible for this draw", but it is not this draw: it is
  the near field, bright and lightly fogged, exactly as `A(300,22) = 185,142,91` / `B(300,22) = 104,63,27`
  says.

**The positional measurements are untouched** — every `mae`/`sd`/ablation figure was computed on rects in
*capture* coordinates and never involved the map. What moves is the *attribution*, and it moves back to where
iter 141 and iter 142 had already put it by an independent route.

## 5. What the rect actually is, once aimed correctly

With the corrected map, `C3D_PATCH 0,280,44,320` (and `C3D_VMRECT 0,280,48,344`) is `N_y ≈ -0.82,
N_x ≈ +0.5`: the **bottom of the view, right of centre — the first-person weapon**. That is the same region
iter 141 isolated by conditioning the residual on the *image* (its "viewmodel cells", form `B = 0.23*A + 44.4`,
a mix toward the ambient shade 57.6) and iter 142 named. Three routes, one answer:

| route | says |
|---|---|
| iter 141, image conditioning | the residual's worst cells mix toward the ambient shade constant |
| iter 149, corrected map | those cells are view-space (N_y ≈ −0.8, N_x ≈ +0.5) = the viewmodel |
| iter 149, saturated-blob test | 636 of the frame's 750 saturated px are in that cell |

The residual's shape also restates cleanly, per-pixel ref vs native over that rect
(`/tmp/iter130_A.ppm` vs `/tmp/iter148_B2.ppm`): means agree (94.3→94.1, 67.9→67.4, 34.8→34.4) while the
luma fit is `B = 0.66*A + 31.8` (R, corr 0.739) and 0.55/0.43 on G/B — the same mean, a third less
contrast, and a *per-pixel decorrelation*, on a surface that iter 147 measured at ≤1 texel/capture-pixel.
So the surviving family on this rect is **which texel / which texture**, not shading, fog or filtering.

Everything outside the viewmodel is *exactly* right: 22.5 % of the frame is bit-identical, and in the region
`capture x ≥ 100, y 110..270` it is 83.3 % bit-identical. Per-column `mae` still runs 11.5/10.0 at
`x < 40` down to ~4 at `x > 200` — the interior row.

## 6. What is retired, and the next named probe

* **Retired (contradiction recorded, iter 148's note stands as written):** "the census's owners describe the
  heavy edge, and the heavy edge is the *other* one"; "`tpp ≤ 1` / the coplanar unlit pair / `pred` matching
  A's neighbourhood" as statements about the *band*. They are true statements about a *sky* draw.
  Also retired: the `fa/fc` agreement as evidence about the viewmodel — it was measured on a sky material.
* **Changed and expected to show in the population:** `bandc` now tests the **view-vertical** component
  (`|N_y| ≥ 0.72`, local `nx`) instead of the horizontal, and the `tpp` axes are scaled by their own
  extents. Both change *populations* on the next boot, which is the check that the arm fired.
* **Live:** the viewmodel rect's residual is a per-pixel *texel* difference on a magnified unlit surface.
  **NEXT (named, one boot):** with the aim corrected, read the two columns iter 148 built and could not use —
  the sampled texel `txl` and the prediction `pred` — against `A(300,22) = 185,142,91`. `pred` now landing
  near `185,142,91` ⇒ the native sampling is faithful and the difference is *composite* (something over it);
  `pred` landing near `104,63,27` ⇒ the native draw's own state already differs from the reference pixel and
  the next question is which texture the reference's orange comes from.

## 7. The lesson worth keeping

A census that projects geometry into captured image coordinates is an instrument *aimed by a transform*, and
it was aimed with two independent errors (a transposed axis pairing and a mirrored sign) that a
prediction-matching check could not catch, because the check was run against the same misaimed point. What
did catch them was asking a question with an answer known independently of the census: **which end of this
image is the ground**, and **which end is the weapon**. Both are answerable from the reference frame alone —
luma ramps to the fog colour in one direction, and the only saturated content in the frame is in a known
screen corner. Aim a debug instrument with a fact that the instrument cannot produce.

## 8. First correctly-aimed reading (same iteration, one boot, `BOOT_OK`)

`tools/ralph_emu_check.sh --secs 180` reached stager-call 2100 and produced a well-formed census on
every arm. Facts worth keeping:

* **`vmrect f=300 vm=8 of 60`** — eight native draws' capture-px *bboxes* overlap
  `x 0..48, y 280..344`, while **`patchc f=300 cov=0`**: no triangle contains the rect's *centre point*.
  Bbox overlap and point coverage are different questions and the two lines answer different ones — do not
  read `cov=0` beside `vm=8` as a contradiction.
* **`bandc f=300 band=46 of 60`** on the corrected (view-vertical) axis, vs the previous run's population on
  the horizontal one — the arm fired, which is the check §6 asked for.
* The first covering triangle after the fix, at `f=360`:

  ```
  0: mat=29/cc=13/lit=1/sh=0.606/z=-0.07488/zw=0.850238/fa=0.0/fc=0.0/fg=1
     stp=-0.3923,0.3281->0,20/ tpp=0.61,0.19/ txl=ae8057@38,20/ pred=83314a/ cn=192,97,216/ fogc=505040
  ```

  **`txl = (174,128,87)`** — the texture sample at that pixel is warm orange, the reference's own family
  (`A(300,22) = 185,142,91`), at `tpp_v = 0.19` texel/px, i.e. magnified. So the *texture* half of the chain
  is faithful there, which retires the "wrong texture bound" family for this pixel.
  **`pred = (131,49,74)`** — but the native combiner's prediction is magenta, i.e. it loses G and B relative
  to its own texel. The pixel does not survive the *combine*, and the two columns the census prints for it
  are **`sh = 0.606`** and **`cn = 192,97,216`**: a non-neutral shade and a purple combiner constant.

* **Instrument defect, now measured not inferred:** the run reached fewer than 300 render frames in 180 s
  (~7 stager calls per frame, so `patchc f=2100` is ~300 frames of staging but `s_own_frames` < 300), so
  `capture_frame 300` never fired (`frame_capture.ppm` was 15 min stale) and `ownermap.pgm` was rewritten with
  the **frame-0** lattice again (`owner f=0 probes=0/960`). The report cadence (`s_calls`) and the capture
  index (`s_frame_no`) are different clocks, so no census line has ever described the captured frame. Fix =
  report on `turokGfxRenderFrame() == g_cfg_capture_frame`, and choose a `capture_frame` a 180-s run reaches.

## 9. The next named probe (sharper than §6)

§6 offered two branches; the reading above already selects the second one, and moves it one step: the texel
is right and the combine is wrong, for a draw the census reports as `lit=1` with `sh=0.606`. So:

> **Does the native path's `input1` (vertex shade) lane for material 29 carry the value Fast3D reads for the
> same vertex set?** `natshade` (which uses the vertex lane, not the interpolation) is the arm to read it with;
> it currently only prints a frame mean. Add per-material `sh` min/max/count for the covering material, and
> compare against the Fast3D arm's same-lane value on a frame-locked A/B.
