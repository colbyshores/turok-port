---
title: "3DS-6 — the native world arm emits no visible fragments (and it is not fog)"
type: finding
status: accepted
created: 2026-11-29
updated: 2026-11-29
source: session
iteration: 123
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, measurement, attribution, 3ds-6]
---

# 3DS-6 — the native world arm emits no visible fragments (and it is not fog)

Iter 125 made the device capture **frame-locked**, so the A/B residual became a real, repeatable
number instead of a frame-phase artefact: at `warp 2000`, frame 300, the Fast3D arm and the native
(`s1,s2,s3,s5,s7`) arm differ by **mae 13.7138 / bad_pct 51.0906 %** (`docs/gbi-free/ab/png/iter125-*`).
This iteration did **not** close 3DS-6; it **re-attributed** the residual. The 13.71 is not a shading
or fog-parity delta. The native world arm is drawing **nothing the eye can see** — the frame it produces
is the Fast3D backdrop plus a narrow screen-space strip.

## The measurement that forces the conclusion

Three frame-locked captures of the same scene (`warp 2000`, `capture_frame 300`, top-left 240×400
framebuffer, PPM decoded with PIL/numpy):

| arm | `native` | `fog` | unique colours | mean luma | most-common colour | its share |
|---|---|---|---|---|---|---|
| A1 | `0` (Fast3D) | 1 | **7396** | 63.16 | (82,82,65) | 7.1 % |
| B1 | `s1,s2,s3,s5,s7` | 1 | **485** | 74.81 | (82,82,65) | **66.6 %** |
| C  | `s1,s2,s3,s5,s7` | **0** | **485** | 74.81 | (82,82,65) | **66.6 %** |

Three facts, each load-bearing:

1. **Fog is NOT the residual.** B1 (fog on) and C (fog off) are **bit-identical** — `mae 0.0000`,
   `bad_pct 0.0000 %`. Removing fog at the source (`turok.cfg fog 0` → `tengine.c:1425` stops emitting
   `gSPSetGeometryMode(G_FOG)`) changes not one pixel of the native arm. Whatever the 13.71 is, it is
   not the TEV fog stage painting the world the fog colour.
2. **The native frame is one flat colour.** 66.6 % of B1/C is the single backdrop colour (82,82,65);
   Fast3D's best colour covers only 7.1 % of A1. The native arm collapses 7396 colours to **485**.
3. **The little non-backdrop content is screen-space, not world.** Pixels differing from the backdrop by
   >8 (sum over RGB) in B1 are **18.5 %** of the frame and live almost entirely in one vertical strip:
   per-column share `[7, 0, 0, 0, 17, 86] %` over 40-px columns — i.e. a narrow band at the framebuffer
   edge (the shape a 2-D / screen-space element makes), **not** the world silhouette that fills 80.9 % of
   A1. So the native world geometry contributes essentially nothing; the flat colour is the Fast3D
   backdrop, and the strip is the Fast3D 2-D content that the native arm never took over.

## The draws ARE submitted — the failure is downstream

This is not "the queue is empty". The device trace (`sdmc:/3ds/turok/boot.log`, `debug 1`) for the same
run records the full record→replay round trip:

```
[tgfx] native mask = 0x00000057 draw_supported=1 path_supported=0x00000057
[tgfx3ds] native mp[0]: 0.477 0.000 -0.000 -0.000 | 0.000 0.795 0.000 0.000 | 0.000 0.000 0.353 0.350 | -834.881 -125.672 69.170 76.600
[tgfx3ds] native draw QUEUED mesh=1 nv=9 ni=24 mat=1
...
[c3d] replay native idx=1 cmd=2 verts=24 flags=00000004
[c3d] replay native idx=2 cmd=3 verts=6 flags=00000004
...
```

The staging path (`port/src/tgfx_c3d.c:1979`, `:1949`) queues real meshes with real index counts, and
`replayRange` (`port/fast3d/gfx_citro3d.cpp:3026`) calls `tgfx_c3d_apply_native_draw(...)` then
`C3D_DrawArrays(GPU_TRIANGLES, …)` for every queued command with `flags=00000004` (`NATF_WORLD`). The
capture is taken from `turokGfxEndFrame` *after* `gfx_end_frame`, i.e. after the replay that includes
these draws — so the frame B1 measures is one in which the native draws already ran. They ran and left
the backdrop untouched.

(Note: the trace only prints the first 8 of each — `s_nlog < 8` at `gfx_citro3d.cpp:3004`, `s_ok < 8`
at `tgfx_c3d.c:1976` — so "8" is a log cap, not the real per-frame draw count.)

## What this rules out, and what remains

**Ruled out this turn:** fog parity (B1==C bit-identical); "the mask/plumbing does nothing" (B1's flat
backdrop *is* different from a `renderstub` blank, and the trace shows real queued draws); frame timing
(iter 125's frame-lock).

**Remaining candidate mechanisms** (each is now a *draw-executes-but-emits-nothing* question, which is a
much smaller surface than "parity"):

* **Frustum/transform** — the composed clip matrix sends the object-space vertices outside `[-w,w]` so
  the PICA clips the triangles. The recorded `mp[0]` is non-degenerate
  (`mp[1,5,10,15] = 0.477, 0.795, 0.353, 76.600`), but the *composed* `mvp = tf·g` at replay
  (`port/src/tgfx_c3d.c:1574`, `:1887`) is what the vertex shader actually feeds to `dp4 … inpos`
  (`port/fast3d/shaders/tgfx_native.v.pica:97-100`); it has not been inspected per-vertex.
* **Depth / cull / alpha state** — a stale depth write window or a cull face rejecting every triangle.
  The native world branch deliberately disowns the global FogLut (`gfx_citro3d.cpp` §3DS-3c comment) but
  depth/blend come from `tgfx_c3d_apply_native_draw` and were not measured on this arm.
* **Material/combine** — a plan that resolves to the backdrop colour. Less likely than the first two,
  because a wrong *colour* would still show the world *silhouette* (80 % of the frame), and B1 shows
  almost no silhouette — so the geometry is absent, not merely mis-coloured.

**Immediate next unit (small, one build + one capture):** a debug-gated **clip-space census** at record
time in `tgfx_c3d.c` (where `s_exp` and `mp` coexist, next to the `native mp[]` log at `:1949`) —
compose `mvp = tf·g` with the mono transform and, for the first few meshes, count vertices with
`w <= 0`, `|x/w| > 1`, `|y/w| > 1`, `|z/w| > 1`. If nearly all vertices are out of NDC the residual is
**transform/clip**; if they are inside, it is **depth/cull/material**. That binary split is the next
slice of 3DS-6 and it costs one boot.

## Build / verification

* PC: green (no code changed this iteration — `build_3ds/turok.3dsx` from iter 125 is the binary under
  test; the only edit is this finding + the PROGRESS note).
* 3DS emulator: `tools/ralph_emu_check.sh --no-build --capture-out` at `warp 2000`, `capture_frame 300`,
  `fog 0` + `native s1,s2,s3,s5,s7` → `BOOT_OK` (one boot, the single expensive verification this turn).
* Artifacts: `/tmp/iter125_A1.ppm` (Fast3D, fog 1), `/tmp/iter125_B1.ppm` (native, fog 1),
  `/tmp/iter123_B_fog0.ppm` (native, fog 0).
