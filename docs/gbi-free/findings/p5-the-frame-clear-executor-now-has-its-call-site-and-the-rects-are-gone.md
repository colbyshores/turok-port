---
title: "P5: the frame-clear executor has a call site, so the five clear fill rects are gated — and the ownership switch is now the build flag itself"
type: finding
status: active
created: 2026-12-08
updated: 2026-12-08
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, frame-clear, s4, tengine]
---
# P5: `tgfx_frame_clear_apply()` now executes the frame clear, and the fill rects are gated

## Finding

The previous turn's finding named the P5 blocker precisely: `tgfx_frame_clear_apply()` was
defined in both backends and **called from nowhere**, so the 25 emits in
`CEngineApp__ClearBuffers`/`CEngineApp__ClearZBuffer` were the only clear either arm performed and
could not be gated. This turn closes the first half of that:

1. **The executor has a call site.** `port/fast3d/gfx_pc.cpp:4099` calls
   `tgfx_frame_clear_apply(gfx_current_dimensions.width, gfx_current_dimensions.height)` inside
   the existing `#ifdef PLATFORM_PORT` frame-open block — i.e. *after* that backend's own
   colour+depth clear and *before* the frame's first draw. Both halves of that position are
   load-bearing: earlier and Fast3D's black clear erases the fog wash; later and the wash lands on
   top of the world (the wash is behind every draw, so it must be first in stream order).
2. **Ownership is now the build flag, not an env var.** `tgfx_frame_owned()`
   (`port/src/tgfx_common.c:576`) defaults to `TUROK_GBI_DL ? 0 : 1`. Compiling the fill rects out
   and taking ownership of the clear are therefore ONE act — a build cannot compile the clear away
   and still believe Fast3D performs it. `TUROK_NATIVE_FRAMEOWN` remains as an override for
   debugging the executor itself (with the rects still in the DL both clears run; the rects win,
   being later in the stream).
3. **The five frame-clear fill rects are gated.** `turokFrameClearFill`
   (`src/PR/tengine/tengine.c:957`) is `gDPFillRectangle` at `TUROK_GBI_DL=1` and `((void) 0)` at 0;
   the five call sites are the z fill (`tengine.c:983`), the three letterbox fills
   (`tengine.c:1026`, `:1029`, `:1037`) and the full-screen fog fill (`tengine.c:1047`).

**What deliberately stays OUT of the gate**, in the same function, because it is not "the clear":

- `gDPSetColorImage` (zbuffer ↔ framebuffer redirects) and the `gDPSetCycleType` toggles — these are
  stream state the frame *ends* in (colour image back on the framebuffer), and the interpreter reads
  `rdp.color_image_address`.
- `CEngineApp__ClearZBuffer`'s fill (`tengine.c:1095`) — the mid-frame z reset the first-person
  weapon depends on. On the port that fill is not a no-op: `gfx_dp_fill_rectangle`'s
  `rdp.color_image_address == rdp.z_buf_address` branch (`port/fast3d/gfx_pc.cpp:3213`) routes it to
  `gfx_rapi->clear_framebuffer(false, true)`. Its native equivalent (`tgfx_clear_depth_rect`) is
  *recorded* and never executed, so gating this rect would silently delete the weapon's z reset.
  It is the named next step for this file.

The 3DS backend's `tgfx_frame_clear_apply` (`port/src/tgfx_c3d.c:341`) records the band
decomposition and still returns without touching the GPU (its `C3D_Clear` body is unwritten), so the
**GL/PC leg is complete and the C3D leg is not** — see "Implications".

## Evidence

- **Cross-build neutrality at `TUROK_NATIVE=all` (the decisive measurement).** Same scenes, same
  frame, `GFX=egl`, 640x480, `TUROK_FPS=0 TUROK_TICK_FPS=0`; the ONLY difference between the two
  binaries is `TUROK_GBI_DL` (1 vs 0, `tools/build_port.sh`):
  `w0`, `pause`, `map`, `tint` → `mae 0.00`, `max_delta 0.00`, `AE 0`, ImageMagick pixel signature
  **identical** on all four. So deleting the rects and letting the executor clear changes no pixel.
- **The executor is load-bearing, not decorative (the control that makes the above non-vacuous).**
  The same `TUROK_GBI_DL=0` binary with `TUROK_NATIVE_FRAMEOWN=0` (executor disabled, rects already
  compiled out) on `w0`: `mae 6.75/255` and **21,666 of 307,200 pixels (7.1%)** differ from the
  executor-on frame, frame mean 48.34 vs 54.61. That is the fog wash (and the letterbox bands)
  missing — i.e. the frame would have been drawn onto Fast3D's bare black clear.
- **The path really runs** in the gated build: the one-shot line `[tgfx] frame clear owned by the
  native path (TUROK_GBI_DL=0); the interpreter still emits the same fill rects`
  (`port/src/tgfx_common.c:578`) appears on stderr. A probe that prints nothing would have meant the
  executor never armed.
- **Code really leaves.** `tengine.o` `.text` 39,382 → **38,842 B** between the two builds.
- Both builds compile and link (`TUROK_OUT=/tmp/turok_ralph{,_g0} TUROK_GBI_DL={1,0} GFX=egl
  tools/build_port.sh`, rc=0 each). Scenes are not black: frame means 39.1-54.6, and `w0`/`tint`
  land within 0.5 of the GBI golden's mean.
- The build systems now pass the flag to the PORT TUs (which do not take the game force-include):
  `tools/build_port.sh:73` and `Makefile.3ds:101` (`PORT_CFLAGS`), with a safe
  `#ifndef TUROK_GBI_DL #define TUROK_GBI_DL 1` fallback at `port/src/tgfx_common.c:556`.

## Applies to

Phase 5 (`P5 cleanup`) — the `tengine.c` frame-clear row — and generally to any HAL "record the
intent now, execute it later" seam on a port that keeps two renderers live:

1. **An ownership switch should BE the compile-time gate.** While ownership was an env var that
   defaulted to 0 it was unreachable-by-default; an executor nobody can enable is indistinguishable
   from a missing feature. Tying it to the same flag that removes the old path makes the migration
   self-consistent by construction and removes a class of "forgot to flip it" bugs.
2. **The executor's position in the frame is part of its contract, not an implementation detail.**
   A clear must run after the backend's own clear and before the first draw of the frame; state that
   in the call site's comment or the next reader will move it into `start_frame` or `end_frame` and
   get a black or overwritten result.
3. **Prove the deletion with a control arm.** Cross-build pixel identity alone is also what you get
   if the executor does nothing and the fills were never needed. The `FRAMEOWN=0` arm (7% of the
   frame moves) is what turns the identity into evidence.
4. **Distinguish "the frame clear" from "the rest of the function".** Colour-image redirects and
   cycle-type toggles look like part of the clear but are stream state; and a *second* fill in the
   same file (`CEngineApp__ClearZBuffer`) is a different seam (a mid-frame depth reset with its own
   missing transport). Gating by function rather than by intent would have broken the weapon pass.

## Implications

- `tengine.c`'s `CEngineApp__ClearBuffers` is now **complete as classified**: 5 emits gated, stream
  state kept, proof recorded. `CEngineApp__ClearZBuffer` remains the file's last gated-out candidate.
- Next P5 steps, in order: (a) give `tgfx_clear_depth_rect` an executor in the native weapon path
  so `CEngineApp__ClearZBuffer`'s fill can go (it is the last emit in this file that a native build
  silently loses); (b) implement the C3D band clear (`C3D_Clear` + scissor per band, depth clear
  first) so the 3DS leg is not `TUROK_GBI_DL=0`-broken; (c) the `TGfxRender` presets the
  pen-and-ink / letterbox-row emits need; (d) then delete `CEngineApp__BuildDispList`'s emits
  together with the two `gSPEndDisplayList` terminators and the S2 marker's carrier.
- **Known 3DS gap, stated plainly:** with `TUROK_GBI_DL=0` the C3D build loses its frame clear
  (the executor is a stub). The flag defaults to 1, so no shipped/CI build is affected; this must
  be closed before P5 acceptance on 3DS.
