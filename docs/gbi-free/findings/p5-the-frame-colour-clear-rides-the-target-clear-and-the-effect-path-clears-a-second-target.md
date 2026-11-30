---
title: "P5: the native frame-COLOUR clear rides the C3D backend's own target clear (full-screen case), and the effect path clears a SECOND target that needed it too"
type: finding
status: active
created: 2026-12-10
updated: 2026-12-10
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, s4, citro3d, frame-clear]
---
# P5: the frame-colour clear is now executed on C3D — by colour, not by band

## Finding

`p5-the-c3d-depth-reset-has-its-executor-and-the-band-clear-cannot-be-a-scissored-clear.md` closed the
S4 **depth** half on C3D and left the **colour** half named-but-unbuilt, with the measurement that a
scissored `C3D_FrameBufClear` cannot exist (it is a `GX_MemoryFill`). This turn builds the half that needs
no new primitive at all, and finds the second target that the same clear was silently missing.

### 1. The full-screen case needs no new mechanism — only the COLOUR

`tgfx_frame_clear_bands()` (`port/src/tgfx_common.c:624`) returns **one** band covering the whole screen
when there is no letterbox (`:633`), and two/three bands when there is (`:638`-`:650`). The 3DS frame owner
already issues exactly that clear every frame: `gfx_citro3d_end_frame` calls
`C3D_RenderTargetClear(left, C3D_CLEAR_ALL, BK_CLEAR_COLOR, 0xFFFFFFFF)`
(`port/fast3d/gfx_citro3d.cpp:3908`). So for the single-band case the native arm does not need a clear
mechanism — it needs that clear's **colour** to be the game's fog colour instead of black.

The plumbing is the same shape as the depth half, and for the same reason (the frame is owned by a C++
TU, the HAL is C):

* `port/fast3d/gfx_citro3d.cpp:4155` — `extern "C" void gfx_citro3d_native_frame_clear_color(uint32_t
  rgba8)` stores the colour in `sNativeFrameClearRGBA8` / `sNativeFrameClearSet` (`:633`), declared above
  `end_frame` because `end_frame` is earlier in the file than the door.
* `:3903` — `end_frame` consumes it once (`const uint32_t clearRGBA8 = sNativeFrameClearSet ?
  sNativeFrameClearRGBA8 : BK_CLEAR_COLOR; sNativeFrameClearSet = false;`), so a frame that records no
  intent still clears black.
* `port/src/tgfx_c3d.c:386` declares the door; `:403` calls it from `tgfx_frame_clear_apply` when
  `s_fcbandn == 1` and the band is the whole 320x240 (`x1 >= TGFX_SCREEN_WD && y1 >= TGFX_SCREEN_HT`).
  Called through the existing call site at `port/fast3d/gfx_pc.cpp:4099` (frame-open, before the first
  draw and before `end_frame`), i.e. **record time**, which is why the verb is "store" and not "draw".

Packing: `C3D_RenderTargetClear` takes RGBA8 as `R<<24 | G<<16 | B<<8 | A` (the existing
`BK_CLEAR_COLOR = 0x000000FF` is opaque black), and `c3d_fill5551_to_rgba8` (`port/src/tgfx_c3d.c:380`)
expands the game's 5-bit channels the same way the GL backend's band loop does
(`port/src/tgfx_gl.c:719`-`:721`), so the two backends' fog washes agree to the LSB.

### 2. ★ The effect path clears a SECOND target, and it was hard-coded black

`gfx_citro3d_end_frame` has two render shapes (`useIndirect`, `port/fast3d/gfx_citro3d.cpp:3876`: true on
any frame carrying a `copy_framebuffer` op, a blur sample, or the fb test — i.e. lens flare, scope, motion
blur). In that shape the scene is rendered into `sGameFbRT` and blitted to the eye, and the clears happen
inside `renderEyeIndirect`, which had `0x000000FF` hard-coded twice — `sGameFbRT`
(`:3813`) and the eye (`:3837`). A stored frame-clear colour would have been consumed by `end_frame` and
then dropped on exactly the cinematic/effect frames where the fog wash is most visible.

Fix: `renderEyeIndirect` takes the colour as a parameter (`:3804`), both of its clears use it, and the two
call sites (`:3906`, `:3919`) pass the once-consumed `clearRGBA8`. Passing it (instead of re-reading the
stored intent) keeps exactly **one consumption per frame**.

### 3. What is still NOT transported, stated so it is not silent

The letterbox shapes (2-3 bands) remain unexecuted on C3D: a banded clear needs either an 8-row-aligned
sub-rect memory fill (the letterbox animates, so rows are not aligned) or the `QUADS_NDC` band transport
that iter 307's note costed out (`port/src/tgfx_c3d.c:5720` `c3d_2d_quad`, `:5751` `tgfx_2d_fill`, whose native draws re-apply
their own state per command). Under `TUROK_GBI_DL=0` a letterboxed cinematic therefore still clears black;
the GBI arm draws the fog band. This is a **named residual**, not a silent one — and it is the next unit,
not this one.

## Evidence

* Band shape: `port/src/tgfx_common.c:624`-`:652` (1 band full-screen at `:633`; 2-3 bands at `:638`/`:646`).
  The self-test that pins it: `tgfx_frameclear_selftest` (`:658`), cases `{0,240}`→1 band, `{48,192}`→3.
* Executor + door: `port/src/tgfx_c3d.c:387`-`:404`; `port/fast3d/gfx_citro3d.cpp:4155`; consume at
  `:3903`; direct clears at `:3908`/`:3921`; effect-path clears at `:3813`/`:3837`.
* Call site (record time, frame-open): `port/fast3d/gfx_pc.cpp:4099`, extern at `:1372`.
* "Scissored clear cannot exist" — re-confirmed this turn, not inherited:
  `arm-none-eabi-ar x /opt/devkitpro/libctru/lib/libcitro3d.a framebuffer.o` then
  `arm-none-eabi-objdump -d --section=.text.C3D_FrameBufClear framebuffer.o` shows two
  `bl GX_MemoryFill` (offsets `0x84`, `0xb4`) and no scissor paths.
* PC is untouched by construction: `tools/build_port.sh:91` links only
  `gfx_pc gfx_cc gfx_opengl $GFX_SRC`, so `gfx_citro3d.cpp` is not in the PC build.
* Builds/boot: `TUROK_OUT=/tmp/turok_ralph tools/build_port.sh` → rc=0;
  `tools/ralph_emu_check.sh --shot` → `VERDICT: BOOT_OK` (twice: before and after the effect-path change).

**What is NOT exercised at runtime:** the shipped 3DS build is `TUROK_GBI_DL=1`, where `tgfx_frame_owned()`
is false and the whole path is inert, so the boot proves compile+link+no-regression, not the colour. A
runtime proof needs a `TUROK_GBI_DL=0` + `TUROK_NATIVE=all` 3DS boot on a fogged level — stated as such,
and it is a device acceptance, not a source question.

## Applies to

P5 step 3 (S4 frame clear, colour half) and any Fast3D→PICA backend; the effect-path half applies to any
backend that renders into an offscreen scene target for framebuffer effects.

## Implications

1. **A "clear" that the backend already performs is a COLOUR seam, not a clear seam.** Before writing a
   band/quad clear, check whether the frame owner already clears the whole target — if so the entire
   transport is one stored value plus one consumer, and the mechanism you were about to build is a
   liability (vault `30-architecture/patterns/quad-emulated-clear-inherits-the-raster-pipeline.md`).
2. **A frame intent must be threaded through EVERY render shape the frame owner has.** Here the intent was
   correct in the direct path and silently dropped in the `useIndirect` path, because that path had its
   own hard-coded clears in a helper one call down. Grep the target clears, not the call site.
3. **Consume per-frame state exactly once.** The door stores; `end_frame` reads and clears the flag; the
   helper takes the value as a parameter. Re-reading the flag inside the helper would have made "one
   intent" mean two consumers and would break the frame after an aborted frame.
