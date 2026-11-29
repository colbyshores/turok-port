---
title: "S4 frame clears: record the intent at build time, execute only by the frame owner"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, s4, clear, frame-ownership, citro3d]
---
# S4 frame clears: record the intent at build time, execute only by the frame owner

## Finding

1. **A `tgfx_begin_frame()` clear cannot know this frame's colour.** Turok builds the entire
   display list during `CEngineApp__BuildDispList` and submits it afterwards
   (`UpdateGAME` → `CreateGraphicsTask` → `BuildDispList` → `turokGfxRun` → `gfx_run`), while
   the port's GL/C3D frame is opened by `gfx_start_frame()` at the END of the *previous*
   present (`port/src/turok_gfx.c` `turokGfxEndFrame`/`turokGfxStartFrame`). The colour that
   `CEngineApp__ClearBuffers` will use (`CEngineApp__GetFogColor`, masked `&0xf8`, letterbox
   dependent) is only known *after* the build. So the clear must be **recorded at build time**
   and executed by whoever owns the frame — never at frame start.

2. **Ownership is a switch, not a flag to sprinkle.** `tgfx_frame_owned()`
   (`port/src/tgfx_common.c`) is 0 while Fast3D executes the clear fill rects. While it is 0,
   `tgfx_set_frame_clear()` only stores and `tgfx_frame_clear_apply()` returns immediately, so
   the whole S4-clear landing is inert and the golden frames stay byte-identical.

3. **On PICA the clear must be a real clear op, not a full-screen quad.** The 3DS z-fill
   (`gfx_dp_fill_rectangle` → `clear_framebuffer(false, true)`, see CLAUDE.md §10
   weapon-wall-clip) is already a *service quad*. A quad rasterizes through the alpha test /
   TEV / cull the previous draw left bound; that exact class silently no-oped PD's gun depth
   reset in one room (`30-architecture/patterns/quad-emulated-clear-inherits-the-raster-pipeline.md`).
   `C3D_Clear`/`glClear` ignore raster state; where a band needs a colour fill (letterbox), the
   executor must force blend off, alpha-test off, cull off, depth-mask off, then restore.

4. **The band decomposition belongs in ONE implementation** (`tgfx_frame_clear_bands`,
   `port/src/tgfx_common.c`) so GL and C3D cannot drift: the game fills black above/below the
   letterbox band and the fog colour inside it
   (`CEngineApp__ClearBuffers`, `gDPFillRectangle` ×2–3).

## Evidence

* `src/PR/tengine/tengine.c` `CEngineApp__ClearBuffers` — z-buffer fill to `G_MAXFBZ`, then
  `CEngineApp__GetFogColor` (`&0xf8`), then letterbox black + fog band, or one full-screen fog
  fill. `CEngineApp__ClearZBuffer` — the mid-frame partial z reset (weapon on top).
* New `S4` mirror at both sites, `#ifdef PLATFORM_PORT`, gated on `TGFX_SEAM_S4`:
  `tgfx_set_frame_clear()` / `tgfx_clear_depth_rect()`. Store-only.
* `TUROK_NATIVE_FRAMETEST=1` → `[frametest] 5 cases, 0 failures: PASS`
  (the first cut FAILED 2 cases — the probe is falsifiable, and both failures were real bugs in
  my own expectations: total coverage must reach 240 even when the fog band ends at 192, and
  `lb_top==0` yields 2 bands, not 3).
* Inert proof: `TUROK_NATIVE=0` and `TUROK_NATIVE=s4` at warp 0 / frame 120 / 640x480 are both
  `compare -metric AE` = **0** against `docs/gbi-free/golden/w0.png` (`e187e8a2…`).
* Live intent trace (`TUROK_NATIVE=s4 TUROK_NATIVE_FRAMELOG=1`, warp 0):
  `[frameclear] f=31 fill=4adf depth=1 band=0..240 owned=0` — the fog colour the goldens show,
  full-screen band, and `owned=0` confirming Fast3D still owns the clear.

## Applies to

All GBI-removal ports that co-exist with the interpreter, and specifically S4/S13/S7 (frame
clear, full-screen tint, shadow/decals) on either backend. Sibling precedent: Perfect Dark's
`pdgfxFrameBegin` clear ownership and the service-quad rule above.

## Implications

* Do not migrate the clear before the frame owner changes; recording is free, executing is not.
* When the C3D/native frame lands (Phase 5), the executor is
  `tgfx_frame_clear_apply(target_w, target_h)` + `C3D_Clear` per band with `C3D_SetScissor`;
  the partial z reset (`tgfx_clear_depth_rect`) needs the same treatment for the weapon pass.
* Open: the letterbox path is exercised only by the band self-test (no live cinematic capture
  yet — `TUROK_KILLSELF` at warp 0 did not reach letterbox within 260 frames).
