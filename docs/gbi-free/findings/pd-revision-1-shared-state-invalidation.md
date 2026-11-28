# Finding — PD-revision 1: Fast3D ⇄ native shared-GPU-state invalidation

**Seam:** GBI-free HAL, coexistence of two renderers on ONE GPU context (S2 world replay).
**Iter:** 10 (branch `experimental/gbi-free`).
**Status:** implemented + verified on PC (EGL) and 3DS build. Not yet device-run.

## The problem

The native backend (`port/src/tgfx_gl.c`, and later `tgfx_c3d.c`) keeps a shadow of
"what I last programmed on the shared GPU context" — a material key (`s_bound_key` /
`s_bound_valid`, `tgfx_gl.c:65`) and, after this change, the shader program
(`s_native_prog_bound`). It skips a bind when the shadow says the state is already there.

But the native path and the Fast3D interpreter share ONE GL/PICA context. When a frame
flips between them, whoever programs last wins, and the other backend's shadow goes
**stale**: the next native draw renders with Fast3D's depth/blend/alpha/program/texture
still bound. This is the classic "two renderers, one context" bug.

## Reference: Perfect Dark

PD already solved it with two HAL entry points (`../perfect_dark/port/include/pdgfx.h:506/515`):

- `pdgfxMatCacheInvalidate()` — clears only the material shadow (`pdgfx_c3d.cpp:4150`).
- `pdgfxNotePipelineLost()` — clears the material shadow AND the "my program is bound"
  flag (implies the invalidate; `pdgfx_c3d.cpp:535`).

PD calls `pdgfxMatCacheInvalidate()` from `applyCmdState` (interpreter → native direction)
and, after each native draw, `cmdStateInvalidate()` (`gfx_citro3d.cpp:10109`) which itself
runs `sStValid = false; sTevPrg = nullptr; pdgfxMatCacheInvalidate();`. `setupPipeline()`
(`gfx_citro3d.cpp:10282`) re-binds the interpreter's program and calls
`pdgfxNotePipelineLost()`.

## The port (Turok)

`listable` surface added to `port/include/turok_gfx.h`:

```c
void tgfx_mat_invalidate(void);      /* drop "the material I bound is still current"   */
void tgfx_note_pipeline_lost(void);  /* drop that AND "my shader program is bound"     */
```

Both are **unconditional** symbols on every backend (gl + c3d), so a call site never has
to be `#ifdef`-gated in step with the definition (perfect_dark §43.8 — a missing call is a
wrong pixel; a spare one costs a re-bind).

### Native backend (`tgfx_gl.c`)

- `s_native_prog_bound` tracks whether the native program is the one on the context.
  `set_frame_uniforms()` (called from `tgfx_bind_material`) sets it; `tgfx_draw_mesh_mvp`
  binds the program only when `!s_native_prog_bound`.
- `tgfx_mat_invalidate()` → `s_bound_valid = 0`.
- `tgfx_note_pipeline_lost()` → `s_native_prog_bound = 0; s_bound_valid = 0`.

### Interpreter side (`gfx_pc.cpp`)

A single validity flag was added to the interpreter's `RenderingState` shadow:

```c
bool valid;  /* false => re-program EVERY field on the next draw */
```

- `gfx_interp_state_invalidate()` (defined under `PLATFORM_PORT`, next to the struct for
  declaration-order reasons) sets `rendering_state.valid = false`, zeroes the cached
  viewport/scissor (so the `memcmp` cannot accidentally match), forces
  `rdp.viewport_or_scissor_changed` + `rdp.textures_changed[0/1]` (a texture-cache **hit**
  only re-binds; it does not re-select, so the native texture would otherwise survive),
  and calls `tgfx_mat_invalidate()`.
- `gfx_sp_tri1`'s state block now guards each comparison with `!rendering_state.valid ||`
  (depth, viewport, scissor, sampler params, program, alpha/modulate) and sets
  `rendering_state.valid = true` after the block.
- Called after every native replay in the `G_NOOP` marker handler
  (`tgfx_native_replay(...); gfx_interp_state_invalidate();`).
- `tgfx_note_pipeline_lost()` is called where Fast3D binds its own program
  (`gfx_rapi->load_shader`); `tgfx_mat_invalidate()` where it programs depth / alpha.

Mirrors PD's `cmdStateInvalidate()` (interpreter shadow) + `pdgfxMatCacheInvalidate()`.

## ★ Deliberate non-change: no frame-start reset

An earlier cut also set `rendering_state.valid = false` at `gfx_start_frame`. That is
**wrong for parity**: the existing frame-start code only resets viewport/scissor, and
Fast3D deliberately carries depth/program/alpha shadows across frames. Forcing them
re-applied made the default path differ from the golden (**1809 px / 0.59 %**, signature
`985c8d42…` vs golden `e187e8a2…`). Once the renderers-only interleave is what invalidates,
the frame-start reset is unnecessary: native draws always leave the shadow invalid and the
interpreter re-purposes the interleave invalidation. Reverted.

## Verification

Order matters — **must capture with the EGL build**, not the `build_port.sh` default
(`GFX=sdl2`, a hidden-window X path).

- `GFX=egl TUROK_OUT=/tmp/turok_ralph_egl tools/build_port.sh` → green.
- `TUROK_NATIVE=0` w0 capture pixel-sha256 = `e187e8a294fca22b…` = **golden, byte-identical**.
- `TUROK_NATIVE=s1,s2` w0 = 515 colours, w6000 = 3489 colours → native path still renders.
- `make -f Makefile.3ds` → links `build_3ds/turok.3dsx` (only pre-existing enum/stack warnings).

### Harness gotcha found

`tools/golden_capture.sh --bin <b>` uses whatever backend `<b>` was built with; the
`build_port.sh` default `GFX=sdl2` renders ~0.6 % different from the EGL golden purely
from the GL path. **When oxide-comparing to a golden, always build `GFX=egl`.**

## Portability to PD / other Fast3D→Citro3D ports

Any port that keeps the GBI interpreter live alongside a native renderer on one context
needs this handshake. The invariant: *after either backend programs GPU state, the other's
cached view is invalid.* PD's pair (`pdgfxMatCacheInvalidate` / `pdgfxNotePipelineLost`) is
the canonical shape; the interpreter-side shadow needs an explicit "invalid" flag rather
than per-field sentinels because the fields are booleans that can coincidentally still match.
