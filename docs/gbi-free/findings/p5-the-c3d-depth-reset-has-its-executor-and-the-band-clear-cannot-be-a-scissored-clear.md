---
title: "P5: the C3D half of the S4 z reset gets its executor (a one-line door into the record/replay backend), and the colour-band half is blocked by a measured fact — C3D_FrameBufClear is GX_MemoryFill and ignores the scissor"
type: finding
status: active
created: 2026-12-09
updated: 2026-12-09
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, s4, citro3d, frame-clear]
---
# P5: C3D z-reset executor landed; the band clear's blocker is now a measurement

## Finding

`docs/gbi-free/PROGRESS.md`'s P5 item named a 3DS gap twice, most recently in
`p5-the-frame-clear-executor-now-has-its-call-site-and-the-rects-are-gone.md`: *"with `TUROK_GBI_DL=0`
the C3D build loses ... the mid-frame z reset (the executor is a stub)"*. This turn closes that half and
*measures* the other half instead of guessing at it.

### 1. `tgfx_clear_depth_apply()` is implemented on C3D (was `{ }`)

The PICA has no depth-only clear primitive, so the reference arm realizes Turok's mid-frame z fill as a
full-screen **depth-far quad recorded into the command stream** — `gfx_dp_fill_rectangle`'s
`rdp.color_image_address == rdp.z_buf_address` branch (`port/fast3d/gfx_pc.cpp:3213`) calls
`gfx_rapi->clear_framebuffer(false, true)`, which on this backend is
`gfx_citro3d_clear_framebuffer` (`port/fast3d/gfx_citro3d.cpp:4058`). That is the CLAUDE.md §10
weapon-wall-clip mechanism, i.e. hardware-proven — it just was **unreachable from the HAL**: the function
is `static` inside the record/replay backend and takes no argument the C file can supply.

The missing piece was therefore one line of plumbing, not a new mechanism:

* `port/fast3d/gfx_citro3d.cpp:4115` — `extern "C" void gfx_citro3d_native_depth_clear(void)
  { gfx_citro3d_clear_framebuffer(false, true); }` (placed after the static definition it wraps).
* `port/src/tgfx_c3d.c:341` — `tgfx_clear_depth_apply()` now calls it, gated on `tgfx_frame_owned()`
  (which is `TUROK_GBI_DL == 0`, `port/src/tgfx_common.c:574`).

**Why the call belongs at the marker and not at the emit site:** `CEngineApp__ClearZBuffer` runs in the
DL-**build** phase; the staged-op transport (`tgfx_native_stage_depth_clear` + the `TGFX_NATIVE_TAG`
marker, `src/PR/tengine/tengine.c:1089`) already existed, and `tgfx_common.c`'s replay calls the executor
from inside `gfx_run`. A native draw queued there is appended to `sCmds` **at that position**, so the
recorded depth-far quad replays after the world's native draws and before the weapon's — exactly the stream
position the fill rect occupied (vault
`30-architecture/patterns/the-command-stream-is-the-ordering-authority.md`).

The rect the game passes is deliberately unused, exactly as on GL (`port/src/tgfx_gl.c:628`): the
reference clears the *whole* depth buffer for this op, and matching that — rather than the smaller rect —
is what keeps the two arms identical.

### 2. ★ The colour half cannot use a scissored clear — measured, not assumed

The frame clear's remaining half is per-band colour (letterbox: black / fog / black). The obvious PICA
primitive is `C3D_FrameBufClear` (what `C3D_RenderTargetClear` calls). **It cannot be banded**, and the
reason is a fact about citro3d rather than a preference:

```
$ arm-none-eabi-ar x /opt/devkitpro/libctru/lib/libcitro3d.a framebuffer.o
$ arm-none-eabi-objdump -d --section=.text.C3D_FrameBufClear framebuffer.o
   ...
   48:  ands  lr, lr, #2            @ clearDepth?
   ...
   84:  bl    GX_MemoryFill         @ ← the whole implementation
```

`C3D_FrameBufClear` is a **`GX_MemoryFill` over the framebuffer's backing memory**, with the extents
computed from `fb->width`/`fb->height` (`framebuffer.o`, `C3D_FrameBufClear` prologue). It writes linear /
tiled memory directly and therefore **ignores `C3D_SetScissor` entirely** — so it clears the whole target
or nothing. That leaves two shapes for the letterbox bands, and both are their own unit:

* a **sub-rect memory fill**: possible in principle because a PICA colour buffer is 8×8-Morton tiled, so a
  full-width band whose rows are a multiple of 8 is a contiguous run of tile rows — but the letterbox
  top/bottom animate (`m_LetterBoxTop`/`Bottom`), so the rows are not 8-aligned in general and the address
  math would have to be derived per band. High risk, no reference implementation to copy.
* a **quad transport**: stage each band as a screen-space quad through the existing `QUADS_NDC` transport
  (`tgfx_draw_dyn_mvp`, the S10/S13 path). This is the shape the reference arm already uses on this
  backend — Fast3D's fill rects are recorded as *draws* here, not clears — but it needs its own device
  acceptance: the plan's depth test/write come from the interpreter's live state
  (`port/src/tgfx_c3d.c:1750`), so a clear quad must be shown not to be discarded by, or to disturb, the
  depth the frame just cleared.

So the honest state is: **the depth reset is complete on both backends; the fog-wash/letterbox colour clear
is GL-complete and C3D-blocked on a transport that does not exist yet.** Both remain inert in every shipped
build (`tgfx_frame_owned()` defaults to 0 because `TUROK_GBI_DL` defaults to 1).

## Evidence

* `C3D_FrameBufClear` is `GX_MemoryFill`: the disassembly above (`framebuffer.o` from
  `/opt/devkitpro/libctru/lib/libcitro3d.a`); the same object confirms `C3D_RenderTargetClear` is only the
  inline `C3D_FrameBufClear(&target->frameBuf, ...)` wrapper
  (`/opt/devkitpro/libctru/include/c3d/renderqueue.h:72`).
* The transport it wraps exists and is the reference's own depth reset: `gfx_dp_fill_rectangle` z branch
  (`port/fast3d/gfx_pc.cpp:3213`) → `clear_framebuffer(false, true)` → `gfx_citro3d_clear_framebuffer`
  records a 6-vertex clip-space quad with `c->clearDepth = true` (`port/fast3d/gfx_citro3d.cpp:4094`), which
  `replayRange` executes as `C3D_DepthTest(true, GPU_ALWAYS, GPU_WRITE_DEPTH)` over a full-target viewport
  (`port/fast3d/gfx_citro3d.cpp:3231-3238`).
* Builds: PC `GFX=egl tools/build_port.sh` rc=0 (`/tmp/turok_ralph`); 3DS
  `tools/ralph_emu_check.sh --shot` → **BOOT_OK**, boot.log ending in `[gbdraw] o=20 f=66 …` (the native
  draw path live). Both at the default `TUROK_GBI_DL=1`, i.e. the new code is compiled in and inert, which
  is the regression question for a shipped build.
* **Not verified (stated plainly):** the executor has never *executed* on hardware/emulator, because that
  needs a `TUROK_GBI_DL=0` + `native all` 3DS build with the weapon drawn — the same flag combination the
  C3D frame-colour gap is blocked on. What is verified is that the mechanism it calls is the one the
  shippped 3DS weapon fix already depends on, and that the call is positioned by the same staged-op
  protocol the GL arm uses (`tgfx_gl.c:628` proves the protocol).

## Applies to

P5 cleanup (the S4 row), and to any Fast3D→Citro3D port that must reproduce an N64 **scissored or banded
clear**:

1. **`C3D_FrameBufClear` / `C3D_RenderTargetClear` are memory fills, not rasteriser clears.** They ignore
   the scissor, the viewport and every raster state — which makes them the *right* primitive for a
   full-target clear (and immune to the "quad-emulated clear inherits the raster pipeline" class, vault
   `30-architecture/patterns/quad-emulated-clear-inherits-the-raster-pipeline.md`), and useless for a
   sub-rect one. Read the symbol before designing a banded clear around it.
2. **When the reference backend already implements an effect as a recorded draw, a HAL executor for it is
   one door, not a new mechanism.** The whole change is a two-line extern plus the call — because the
   record/replay backend had solved it years earlier for the Fast3D path.
3. **An executor's position is the marker's position.** A record/replay backend cannot execute at
   DL-build time; the staged-op + marker protocol is what puts the op in stream order, so the executor must
   be called from the marker replay (`tgfx_common.c:955`), never from `tgfx_*_rect`/`stage` itself.

## Implications

* `PROGRESS.md`'s P5 note: the C3D z-reset gap is closed; the C3D **frame colour** gap is now precisely
  characterised (needs a band transport with its own acceptance) rather than "the executor is a stub".
* Next P5 steps, re-ordered by what is now cheapest: (a) the band transport for the fog wash (either the
  8-row-aligned memory fill or the QUADS_NDC quad, each with a device A/B on a letterboxed frame);
  (b) the `TGfxRender` presets the pen-and-ink (`G_RM_VISCVG`) and letterbox-row emits need; (c) then
  delete `CEngineApp__BuildDispList`'s emits together with the two `gSPEndDisplayList` terminators and the
  S2 marker's carrier.
