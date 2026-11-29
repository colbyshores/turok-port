---
title: "3DS-6 — the world's own vertices fill the panel in flat green, so the material plan is the surface"
type: finding
status: accepted
created: 2026-11-29
updated: 2026-11-29
source: session
iteration: 128
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, measurement, attribution, 3ds-6]
---

# 3DS-6 — the world's own vertices fill the panel in flat green, so the material plan is the surface

Iter 126 ruled the transform out with the clip census and left a two-way question: the native world arm
submits its draws, the vertices are in-panel and in depth range, and the frame is still 72 % one flat
colour — so is the **material plan** erasing the fragments, or is the **vertex stream / queue** not
reaching the GPU at all? This iteration built the one instrument that separates those two, and the answer
is not close.

## The instrument: `nativedrawprobe 5`

`gfx_citro3d_native_requeue_world()` (`port/fast3d/gfx_citro3d.cpp`) appends, at the very end of the
frame's command list, **one extra `DrawCmd` per world native draw of that frame**, each *copy-pointing at
the world draw's own `sVbo` span* and reusing its own `mp`, `vboOffset`, `vertCount` and viewport — and
changing exactly one thing: the material becomes `NATF_PROBE_REPLACE`, i.e. `nativeProbeState`'s flat
`REPLACE(CONSTANT)` with the depth test and cull off. No vertex is rewritten or duplicated, so the probe
cannot perturb anything it does not measure.

That is a clean two-way split, because *everything except the plan* is the world's:

* panel fills green ⇒ the vertices, the composed `mvp`, the viewport and the stream order all reach the
  rasterizer → the plan is the surface;
* panel stays backdrop ⇒ the vertex stream/queue is the surface.

`nativedrawprobe 5` is the only thing needed to run it (`port/src/tgfx_c3d.c`, `tgfx_c3d_probe_queue`).

## The measurement

Frame-locked capture (`warp 2000`, `capture_frame 300`, `native s1,s2,s3,s5,s7`, top 240×400
framebuffer), same scene and same frame as iter 125/126:

| arm | what it draws | non-backdrop | pure green | unique colours |
|---|---|---|---|---|
| A1 (Fast3D, `native 0`) | everything | **80.9 %** | — | 7396 |
| mode 5, world's **first** draw only | 24 verts, flat | 14.4 % | **0.06 %** (59 px) | 484 |
| mode 5, **all 64** world draws | world's full span, flat | 87.3 % | **80.3 %** | 118 |

The all-draws arm covers **80.3 %** of the panel in flat green against the Fast3D arm's **80.9 %** world
coverage. The world's silhouette is there, at the right size, in the right place, from the world's own
vertices and transform. Geometry, transform, viewport, buffer and stream order are **exonerated by
measurement**.

★ The single-draw variant is why this had to be measured rather than reasoned about: one section of the
world is a 59-pixel sliver at that frame's view. "The world's own geometry under a flat fill paints
almost nothing" would have been a false, and very misleading, conclusion — the same class of error as
reading a fog shadow instead of the silicon. Requeue **the population**, not a sample of one.

## What the plan resolves to (and why the plan is now the place to look)

New per-draw log in `tgfx_c3d_apply_native_draw` (`port/src/tgfx_c3d.c`), first three world draws,
`debug 1`:

```
[tgfx3ds] natdraw mat=1 cc=12 nst=3 unsup=0 oob=0 blend=0 6/7 dep=0/1 cull=0 at=0/0 zc=0 fog=2 tex=1
[tgfx3ds] natdraw mat=2 cc=12 nst=3 unsup=0 oob=0 blend=0 6/7 dep=0/1 cull=0 at=0/0 zc=0 fog=2 tex=1
[tgfx3ds] natdraw mat=3 cc=13 nst=3 unsup=0 oob=0 blend=1 6/7 dep=0/1 cull=0 at=1/1 zc=0 fog=1 tex=1
```

`cc=12` is `TRILERP_MODULATERGB` (the standard lit world combiner), `cc=13` `LIGHTED_TEXTURE_NONE`. Each
resolves to **3 TEV stages, no unsupported selector, no over-budget, no alpha test on the opaque one, the
texture resolved (`tex=1`) and the depth test off** (the iter-126 TEMP). A plan in that state should paint
the world. It paints nothing. So the defect is in what the plan *programs*, not in what it *decides* —
and the three candidates the previous finding listed (depth map, alpha, blend) are only the start: the
uniform block `c3d_native_upload` writes (lights / texgen / fog / uv quantiser) rides the same call and is
the other half.

★ **The two TEMPs left in `c3d_mat_plan_build` (`depth_test = 0`, `cull = GPU_CULL_NONE`) must be
restored before any parity number is believed.** They were arms of the cull/depth experiments and they
are still in the tree; they make `dep=0` in every log line and they mean the measured residual is *not*
the shipped plan. Restoring them is a separate, cheap A/B (`iter129_A/B`) and it changes what the next
probe must explain — do it before drawing conclusions from a `mae`.

## Next unit (one boot)

**Mode 6: the world's own draws, the world's own plan *state*, a flat TEV.** Apply the retained plan
(`c3d_mat_apply` + the texture bind + the uniform upload — i.e. exactly what
`tgfx_c3d_apply_native_draw` does) and then overwrite stage 0 with `REPLACE(RED)` + pass-through, then
draw the world's own vertices. That splits the remaining surface once more, and for the last time:

* red world silhouette ⇒ the plan's *render state and uniforms* are fine and the **TEV chain** is what
  erases it (then dump the resolved `c3d_stage_const`/`rgb_src`/`rgb_op` per stage for `cc=12` and read
  it against `g_turok_cc_selectors[12]`);
* still nothing ⇒ the plan's state/uniform path itself is the cause (`C3D_DepthMap` never being
  programmed by the native arm is the named suspect from iter 126, and it is still open).

## Build / verification

* PC: green — `TUROK_OUT=/tmp/turok_iter128_pc tools/build_port.sh release`. (`tgfx_c3d.c` and
  `gfx_citro3d.cpp` are not in the PC build; no shared header changed.)
* 3DS: green — `make -f Makefile.3ds` → `build_3ds/turok.3dsx`.
* Emulator (`tools/ralph_emu_check.sh --no-build --capture-out`): two frame-locked arms, both `BOOT_OK`
  — `/tmp/iter128_worldprobe.ppm` (single draw) and `/tmp/iter128_worldprobe_all.ppm` (all 64 world
  draws). The one expensive verification this turn was the pair of boots.
* Reference arm: `/tmp/iter125_A1.ppm` (Fast3D, same scene/frame).
