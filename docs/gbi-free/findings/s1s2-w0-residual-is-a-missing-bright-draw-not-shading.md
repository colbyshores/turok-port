---
title: "The w0 S1/S2 residual is a MISSING bright draw at the fire-pit spawn, not a shading/combine error"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: medium
project: turok
tags: [finding, gbi-free]
---
# The w0 S1/S2 residual is a missing draw, not mis-shading

## Finding
`w0`'s 132 `>40`-delta pixels (91 clusters) are **not** one shade/combine substitution on a
drawn object — they are a thin, bright structure that the **reference draws and the native arm
does not**. Confirmed by comparing each failing pixel against its own 3x3 neighbourhood:

| sample | ref | native | native 3x3 | ref 3x3 |
|---|---|---|---|---|
| (233,147) | 36,53,36 | 41,60,38 | 46,64,41 | 64,76,63 |
| (240,164) | 69,71,79 | 33,47,34 | 47,66,39 | 55,72,49 |
| (212,146) | 80,82,90 | 43,67,39 | 65,80,66 | 70,83,73 |

Two readings follow, both of which exclude "the same surface, wrong colour":

1. Over the 75 failing pixels inside the window `x[138,172] y[205,250]`, the **reference** mean is
   `[87.1, 95.2, 87.2]` — roughly **2x brighter than the reference's own neighbourhood** — i.e. the
   reference paints a bright object there.
2. The **native** value at every sample sits *at its own neighbourhood mean* (`41,60,38` vs a
   `46,64,41` 3x3), i.e. the native arm shows **background**, not a darkened object.

So iter 51's "grey vs green = colour/combine source" reading is **retracted as an inference** (the
observation stands: the colours really are grey vs green — but grey is the object and green is the
ground behind it). This is the same class as S7-under-a-native-world was: *a draw present on one arm
and absent on the other*, and it must be attributed before any shading theory is considered.

## What is excluded
* **Coverage rules.** The native GL shader's texture-edge rule (`if (c.a > 0.19) c.a = 1.0; else
  discard;`, `port/src/tgfx_gl.c:358`) is *character-for-character* the interpreter's
  (`port/fast3d/gfx_opengl.cpp:538`), and the alpha-mask discard (`c.a < 8/256`,
  `port/src/tgfx_gl.c:359`) is the `G_AC_THRESHOLD` value the interpreter applies
  (`port/fast3d/gfx_pc.cpp:1862/1887`). A coverage difference is not available as an explanation.
* **A failed native stage.** `CGeometry__DrawSection` falls back to `gSPDisplayList` whenever
  `tgfx_native_stage` returns 0 (`src/PR/tengine/geometry.c:1493-1507`) — a stage *failure* cannot
  remove a draw, it can only leave it on the GBI path (which is the reference). So the draw **is**
  staged natively and something about *that* draw is wrong (geometry, depth or coverage), not missing
  from the list.
* **Seam bisection below S2.** `--mask s1` alone on `w0` is `mae 0.00 / max_delta 0.00`: S2 is the
  staging gate (`geometry.c:1476/1486`), so S1 alone stages nothing and the arm is vacuous. The
  `s1`/`s2` split cannot localise this further by mask.

## Next instrument (named, not yet run)
The staged draw's own record is the only arm with the information: print, per staged draw, the
projected screen bbox + `key.combine`/`key.render`/`flags`/texture id, and keep only the draws whose
bbox intersects `x[138,172] y[205,250]`. Two candidates then separate cleanly:
* **wrong depth** (the draw is staged but lands behind the ground that follows) — the `zw` handed to
  the shader differs from the interpreter's for that section;
* **wrong geometry** (morph section staged from a stale static mesh — PROGRESS already carries
  "morph sections stale" as open under the combiner-fidelity box). A morph section would draw the
  *rest* pose, i.e. displaced, exactly a thin bright object vanishing.

`TUROK_NATIVE_MULTIPARTLOG=1` (the old `TUROK_NATIVE_MORPHLOG` census was folded into it in iter 35)
already counts morph builds and morph re-uploads — a hit at the fire pit would settle it without new
code.

## Applies to
P1 world parity, and the general method: once `mae` is ~1 LSB, "a localized max_delta blob" must be
attributed by **comparing each failing pixel to its own neighbourhood on both arms** before any
shading/combine hypothesis is drafted — a pixel that equals its own neighbourhood on one arm and is
2x brighter than its neighbourhood on the other is a *missing draw*, and the residual wording in
PROGRESS ("colour/combine source") was the wrong frame for it.
