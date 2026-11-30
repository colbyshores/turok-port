---
title: "P5: the letterbox band clear reuses the 2-D fill transport, and the fill path was a silent no-op"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, citro3d, frame-clear]
---
# P5: the letterbox band clear reuses the 2-D fill transport, and the fill path was a silent no-op

## Finding

The last P5 transport gap named in iter 308 — the 2-3 band letterbox frame clear under
`TUROK_GBI_DL=0` — is closed by drawing the bands as opaque screen-space quads through the
SAME dynamic transport S10/S13 already use. It is not a new mechanism: `C3D_FrameBufClear`
(what `C3D_RenderTargetClear` inlines) is a `GX_MemoryFill` over the framebuffer's backing
memory, so it cannot clear a *band*, but a native quad carries its own state per command and
inherits nothing from the interpreter's raster state (`port/src/tgfx_c3d.c:5785`
`c3d_stage_frame_clear_bands`, `port/fast3d/gfx_citro3d.cpp`-side `c3d_dyn_submit`/`applyCmdState`).

Two facts made this a rewrite of one call, not a shader:

1. **The full-screen vs letterbox split is already made.** `tgfx_frame_clear_bands`
   (`port/src/tgfx_common.c:624`) returns ONE full-screen band for a plain frame and 2-3 bands
   for a letterbox. The full-screen case already rides `C3D_RenderTargetClear` via
   `gfx_citro3d_native_frame_clear_color` (iter 308). Only the `n > 1` case was left; it now
   stages each band with `tgfx_2d_fill` (`port/src/tgfx_c3d.c:5785`).
2. **`tgfx_2d_fill` was a silent NO-OP on C3D.** `c3d_2d_quad` passed `(const float *)0` as `mp`
   to `tgfx_draw_dyn_mvp`, whose top guard rejects a NULL `mp` (`port/src/tgfx_c3d.c:5659`), so
   every `tgfx_2d_quad`/`tgfx_2d_fill` did nothing. The `QUADS_NDC` branch never reads `mp` (it
   substitutes its own identity), so the fix is to pass an explicit identity to satisfy the guard
   (`port/src/tgfx_c3d.c:5757`). Nothing in the shipped build called the immediate path (the HUD
   stages through `tgfx_native_stage_dyn`; `tgfx_fullscreen_tint` is a stub on C3D), so fixing it
   changes no shipped rendering — but it is what lets the band clear reuse the fill path.

Three per-frame state hazards had to be neutralised at the staging site because
`c3d_native_stage_mat` (`port/src/tgfx_c3d.c:2955`) freezes the plan from the interpreter's LIVE
word while a frame-open call still reads the PREVIOUS frame's values:

- **depth test** — the 2-D render modes disable depth on GL (`port/src/tgfx_gl.c:1317-1320`) but
  the plan takes `p->depth_test` from `s_dp_test` (`port/src/tgfx_c3d.c:1804`), which at
  frame-open is stale. Forced off, restored (`port/src/tgfx_c3d.c:5793`).
- **viewport/scissor** — `c3d_dyn_submit` records the clip rect from the stored `s_vp`/`s_sc`
  (`port/src/tgfx_c3d.c:5635`), stale at frame-open. Set full-screen / no-scissor, restored.
- **cycle** — a fill rect is 1-cycle like the reference; `s_cycle_2cyc` forced to 0, restored.

The bands are drawn with `TGFX_RM_PASS_CLD_SURF_2D` (blend on, depth off) and **alpha 255**, so
src_alpha·1 + dst·0 == the band colour exactly — an opaque fill by arithmetic, not a coverage
compromise, and it cannot tint toward the black clear behind it.

## Evidence

- `port/src/tgfx_c3d.c:5785` `c3d_stage_frame_clear_bands` — the staged band loop.
- `port/src/tgfx_c3d.c:391` `tgfx_frame_clear_apply` — the `n==1 && full-screen` → colour-door vs
  `n>0` → band-transport split.
- `port/src/tgfx_c3d.c:5757` — `c3d_2d_quad` now passes a static identity instead of `(const float*)0`;
  the prior value made the fill a no-op because `tgfx_draw_dyn_mvp` returns on `!mp`
  (`port/src/tgfx_c3d.c:5659`).
- `port/src/tgfx_common.c:624` `tgfx_frame_clear_bands` — 1 band full-screen, else 2-3 letterbox bands.
- `port/src/tgfx_gl.c:1317-1320` — the GL 2-D modes disable depth; the C3D plan needed the same.
- `port/fast3d/gfx_citro3d.cpp:2743` `applyCmdState` — a native draw re-applies its own
  depth/blend/alpha per command, so a quad-emulated clear carries no inherited raster state (the
  iter-307 fact that made the QUADS_NDC band unsafe-looking actually safe).
- Build: 3DS `make -f Makefile.3ds` → `build_3ds/turok.3dsx` links; `tools/ralph_emu_check.sh
  --shot` → `BOOT_OK`. The band path is inert under the shipped `TUROK_GBI_DL=1`
  (`tgfx_frame_owned()==0`), so the boot proves compile/link, not the letterbox render.

## Applies to

- P5 cleanup, step 6 (the S4 frame clear). Companion to
  `p5-the-frame-colour-clear-rides-the-target-clear-and-the-effect-path-clears-a-second-target.md`
  (full-screen) and
  `p5-the-c3d-depth-reset-has-its-executor-and-the-band-clear-cannot-be-a-scissored-clear.md`
  (why a band cannot be a memory-fill clear).
- Any Fast3D/Citro3D port migrating an N64 frame clear off the GBI: the band case is the one that
  has no clear primitive, and the cheapest correct transport is the same screen-space quad the
  2-D layer already draws, staged at record time so it sits before the world.

## Implications

- **★ A `tgfx_2d_fill` call that silently does nothing is worse than a crash** — it looks
  implemented. The NULL-`mp` guard at the top of `tgfx_draw_dyn_mvp` versus the `QUADS_NDC`
  branch substituting its own identity is exactly the kind of mismatch a probe must catch. When a
  HAL "contract" path has no shipped caller (this one), it can rot silently; reusing it for a real
  feature is when the rot surfaces.
- **For a frame-open staged draw, freeze the interpreter state the plan reads.** Depth/cycle/VP
  are per-frame state that, at frame-open, still belongs to the PREVIOUS frame. Save, set the
  values the draw needs, stage, restore. This is the same discipline `port/src/tgfx_c3d.c:5123`
  already uses for the probe (`tgfx_set_depth_state(0,0,0,0,…)` then let the marker republish).
- **Named residual:** none for the band *transport*. The device acceptance still owed is a
  `TUROK_GBI_DL=0` + `native all` boot on a letterboxed cinematic (the P5 acceptance row), which
  is a separate box.
