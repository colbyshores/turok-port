---
title: "3DS-6 — the plan's TEV chain is what erases the world, and an end-of-frame probe answers the wrong question"
type: finding
status: accepted
created: 2026-11-29
updated: 2026-11-29
source: session
iteration: 127
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, tev, measurement, attribution, 3ds-6]
---

# 3DS-6 — the plan's TEV chain is what erases the world

Iter 126 left a two-way question after the clip census exonerated the transform: the native world arm
submits its draws, its vertices are in panel and in depth range, and the frame is still 66.6 % one flat
backdrop. Is the **material plan** erasing the fragments, or is the **plan's state / uniform path** not
reaching the GPU at all? This iteration answered it — but only after the first three probes it built gave
the *wrong* answer, because they asked the question in the wrong place in the frame. Both facts are worth
keeping.

## Also done: the two 3DS-6 TEMPs are gone

`c3d_plan_build` (`port/src/tgfx_c3d.c`) carried two experiment arms from iter 123 —
`p->depth_test = 0` and `p->cull = GPU_CULL_NONE`. Both are restored to the shipped decisions
(`p->depth_test = dp_test;`, `p->cull = (m->key.flags & TGFX_MF_CULL_BACK) ? GPU_CULL_BACK_CCW :
GPU_CULL_NONE;`), so every number below is about the plan that actually ships. The boot log confirms it:
`natdraw … dep=1/1 cull=2` where the TEMP versions printed `dep=0 … cull=0`.

## The four probes, in the order they were run

The requeue instrument (`gfx_citro3d_native_requeue_world*`) appends, at the end of the frame's command
list, one `DrawCmd` per world native draw, each copy-pointing at that draw's own `sVbo` span, `mp`,
viewport and `matIdx`, changing only what the probe is isolating.

| mode | what it applies | what changes | result |
|---|---|---|---|
| 5 (iter 126) | probe state (`nativeProbeState`) + native uv uniforms | TEV = flat green, state = no depth/cull/alpha | **80.3 %** of the panel pure green |
| 6 | the **plan** (`tgfx_c3d_apply_native_draw`: TEV, blend/depth/cull/alpha, uniform block, texture bind) | TEV then replaced by `REPLACE(red)`/pass-through | **0.00 %** red — identical frame to the failed arm |
| 7 | mode 6 | + `CULL_NONE` | **0.00 %** yellow — still nothing |
| 8 | mode 7 | + `C3D_DepthTest(false, …)` | **80.32 %** of the panel pure blue |
| 9 | the **world's own draws, in stream order** — same plan, same uniforms, same texture | TEV replaced by `REPLACE(red)`; cull+depth relaxed | **79.13 %** of the panel pure red |

Capture arms: `warp 2000`, `capture_frame 300`, `native s1,s2,s3,s5,s7`, top 240×400 framebuffer, all
`BOOT_OK` (`tools/ralph_emu_check.sh --no-build --capture-out`).

## What mode 8-vs-7 proved, and why it is a trap

Mode 7 relaxed the cull face and stayed empty; mode 8 relaxed the depth test as well and the world's whole
silhouette appeared. The tempting reading — "the depth test rejects the native world" — is wrong as a
statement about the world arm, and the next capture shows it:

* the **shipped plan with no probe** (`nativedrawprobe 0`, TEMPs restored) is `485` unique colours,
  `66.6 %` backdrop — unchanged from iter 126, i.e. depth-on did not make it worse;
* iter 126 already measured the same arm with depth **off** (`TEMP`) — also nothing.

So the depth test cannot be the eraser in stream order. What mode 8 actually measured is a property of the
**instrument**: a requeued probe is drawn at the *end* of the frame, after the arm's own Fast3D content has
written the target's depth buffer, so an end-of-frame probe with the depth test enabled loses to geometry
the real draw never had to pass. ★ A probe that appends at the end of the stream cannot answer a
stream-order question once the state under test interacts with what is already in the target. That is the
generalizable mistake here, and it cost three boots.

## The measurement that answers the question

Mode 9 asks it where the world draws: the replay applies the real plan for every `NATF_WORLD` cmd (as it
always does) and then, for the probe, replaces only the six TEV stages with `REPLACE(CONSTANT red)` +
pass-through, relaxing cull and depth so nothing can reject the fragment first.

**79.13 % of the panel is pure red, modal colour `(255,0,0)` at 65.5 %** — the world's own silhouette, at
the right size and place, from the world's own vertices, `mp`, viewport, uniforms, texture bind and
state. Against Fast3D's 80.9 % world coverage and mode 5's 80.3 %, that is the same silhouette three times.

⇒ **Everything except the TEV chain is exonerated in stream order.** The plan's depth/cull/blend/alpha,
the uniform block (MVP, uv scale/bias/quantiser, lights, texgen, fog), and the material texture bind all
reach the GPU correctly. The world is erased by what `c3d_mat_apply` *programs into the six TEV stages* for
the materials the world uses.

The arm's resolved plans are already logged by iter 126's per-draw line, first three world draws:

```
[tgfx3ds] natdraw mat=1 cc=12 nst=3 unsup=0 oob=0 blend=0 6/7 dep=1/1 cull=2 at=0/0 zc=0 fog=2 tex=1
[tgfx3ds] natdraw mat=2 cc=12 nst=3 unsup=0 oob=0 blend=0 6/7 dep=1/1 cull=2 at=0/0 zc=0 fog=2 tex=1
[tgfx3ds] natdraw mat=3 cc=13 nst=3 unsup=0 oob=0 blend=1 6/7 dep=1/1 cull=0 at=1/1 zc=0 fog=1 tex=1
```

`cc=12` is `TRILERP_MODULATERGB`, the standard lit world combiner, resolving to 3 stages with no
unsupported selector and no over-budget stage. So the defect is not in *what the planner decides* — it is
in what those three stages, once written to PICA, actually compute. `fog=2` is common to the first two
draws and `fog=2` is the per-draw factor mode that rides `GPU_CONSTANT.alpha`; that is the first thing the
next probe should read, because a fog stage whose `INTERPOLATE` operand is zero writes the fog colour, and
a fog-coloured fragment on a fog-coloured backdrop is exactly the flat 66.6 % this arm produces.

## Next unit (one boot)

Dump the **resolved per-stage state** for the world's first draws instead of only the decision summary:
for each of `nstages`, print `rgb_func/rgb_src[0..2]/rgb_op[0..2]/rgb_const`, the same for alpha, and the
**`C3D_TexEnvColor` word** `c3d_stage_const` folded (`s_applied_env[i][4]` / `consteval` — the value that
goes into the hardware stage constant), for `cc=12` and `cc=13`. Read that against
`g_turok_cc_selectors[12]` (`src/PR/tengine/geometry.c`) and the reference's decoded combiner
(`gfx_pc.cpp:2719-2728` for `cm=`). The three candidates, in the order the data now points:

1. the appended **fog stage** (`fog=2`) mixing toward a constant instead of the fog colour — a wrong
   `GPU_CONSTANT.alpha` operand makes the stage output the fog colour everywhere;
2. `TRILERP_MODULATERGB`'s three-stage decomposition: a `C3D_S_CLIT`/`C3D_S_CZERO` fold that lands in the
   wrong lane writes 1 or 0 where a texel belongs (a 0 factor composites the fragment away entirely);
3. the per-stage constant **collision** 3DS-2 counted across the game (14 combines collide on one
   constant) — mat=1/2 are `cc=12`, so if `12` is one of the colliding ones, the folded value is wrong for
   the RGB pipe even though the rank is.

The same boot can carry the confirmation: with the per-stage dump in hand, flip exactly one stage's
constant to white and see whether the panel changes (the one-variable discipline mode 7/8 used).

## Build / verification

* PC: green — `TUROK_OUT=/tmp/turok_iter_pc1201 tools/build_port.sh release`. (`tgfx_c3d.c` and
  `gfx_citro3d.cpp` are not in the PC build; `port/include/turok_gfx.h` gained flag/prototype declarations
  only, and the PC translation units that include it do not reference them.)
* 3DS: green — `make -f Makefile.3ds` → `build_3ds/turok.3dsx`.
* Emulator: **five** frame-locked arms, all `BOOT_OK` — `/tmp/iter_m6.ppm` (red, plan+flat TEV),
  `/tmp/iter_m7.ppm` (yellow, +cull relaxed), `/tmp/iter_m8.ppm` (blue, +depth relaxed),
  `/tmp/iter_native_plan.ppm` (the shipped plan, no probe), `/tmp/iter_m9.ppm` (red, **in stream order**).
  Reference arm: `/tmp/iter125_A1.ppm` (Fast3D, same scene/frame).
* The boot log confirms the instrument fired: `[c3d] planflat probe replayed (mode 6/7/8)` once, and
  `[c3d] planflat-in-stream probe armed (mode 9)` once — a null capture can no longer be confused with a
  probe that never ran.
