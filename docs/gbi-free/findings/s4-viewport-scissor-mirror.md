---
title: "S4 frame setup — mirror the N64 viewport/scissor into the HAL (one converter, applied at the native draw)"
type: finding
status: active
created: 2026-11-28
updated: 2026-11-28
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, s4, viewport, scissor, 3ds, pica, marker-replay]
---
# S4 frame setup — viewport/scissor mirror

Iteration 9 lands the **viewport + scissor half** of the S4 `PARTIAL` box (frame setup). The
projection half was mirrored in iter 5 (`camera.c:1128`). This turn adds the clip rect.

## Finding

1. **The native world draw must own its clip rect.** The Fast3D interpreter pushes
   `rdp.viewport`/`rdp.scissor` **lazily**, at the first drawn triangle
   (`gfx_pc.cpp` `gfx_sp_tri1`, the `if (rdp.viewport_or_scissor_changed)` block ~line 1764).
   Turok replaces each world section's `gSPDisplayList` with the native marker, so the world's
   **first native draw can precede any Fast3D triangle** — it inherits the *previous frame's*
   clip rect (correct only because the viewport is usually static; wrong on the first frame and
   on any cinematic letterbox change). This is exactly PD's §43.30 "native draw inheriting a
   stale scissor is silently clipped away" class
   (`../perfect_dark/docs/gbi_removal/44_kill_the_gbi_log.md:4246-4247`).

2. **One converter, not two.** The rect is computed by Fast3D's OWN
   `gfx_calc_and_set_viewport` / `gfx_dp_set_scissor` math, exposed as two `extern "C"`
   helpers (`turok_gfx_viewport_rect`, `turok_gfx_scissor_rect`, `port/fast3d/gfx_pc.cpp`).
   The game (`camera.c CCamera__DisplayListSetup`, after the `gDPSetScissor` emit) calls them
   under `TGFX_SEAM_S4` and feeds `tgfx_set_viewport`/`tgfx_set_scissor`. Same shape as PD's
   `gfx_pc_viewport_from_vp` / `gfx_pc_scissor_to_backend`
   (`../perfect_dark/port/fast3d/gfx_pc.cpp:22600-22630`). A second implementation would drift.

3. **Store at build time, apply at draw time.** `CCamera__DisplayListSetup` runs during DL
   *build*, before `gfx_run` opens/clears the frame. `tgfx_set_viewport`/`tgfx_set_scissor`
   therefore only **store** the rect; `tgfx_draw_mesh_mvp` (the marker replay) applies it
   (`glViewport`+`glScissor`) right before the draw. Because the stored rect equals what Fast3D
   would apply, Fast3D's own `rendering_state` shadow stays in sync and it re-asserts its state
   before its next draw — no handoff desync.

## Evidence

- `port/fast3d/gfx_pc.cpp` — `turok_gfx_viewport_rect` / `turok_gfx_scissor_rect` (new,
  immediately after `gfx_calc_and_set_viewport`); both call the shared
  `gfx_adjust_viewport_or_scissor`.
- `src/PR/tengine/camera.c` `CCamera__DisplayListSetup` — S4 block after `gDPSetScissor`,
  builds `vpr[4]`/`scr[4]` from `CameraVp[even_odd].vp` + the clamped `ScissorLeft/Top/Right/Bottom`.
- `port/src/tgfx_gl.c` — `s_vp`/`s_sc` statics; `tgfx_set_viewport`/`tgfx_set_scissor` store;
  `tgfx_draw_mesh_mvp` applies before `glDrawElements`.
- `port/src/tgfx_c3d.c` — stores `s_vp`/`s_sc` for the future native C3D draw (still deferred;
  `tgfx_native_draw_supported()==0`).
- `port/include/turok_port.h` — the two helper prototypes under `PLATFORM_PORT`.

## Verification

- **PC build green** (`tools/build_port.sh`, sdl2 + `GFX=egl`).
- **Inert when S4 off:** default-path `w0` capture is **byte-identical** to the golden
  (`e187e8a2…`, `compare -metric AE` = 0) — proves the change cannot perturb the Fast3D frame.
- **Native path renders:** `TUROK_NATIVE=s1,s2,s4` at `w0` draws the terrain/rocks natively,
  HUD/weapon still Fast3D, `rc=0` (not black).
- **3DS:** `tools/ralph_emu_check.sh` → `BOOT_OK` (frame 180, `texOOM=0`) — unaffected (S4 off,
  and the native C3D draw is still `supported()==0`).

## Applies to

S4 (frame setup) and every native draw that goes through the marker/replay transport (S2 and
later actors/sky). Generalizes to any Fast3D→native port: **a native draw that runs inside the
interpreter's walk must re-apply the viewport/scissor the interpreter would apply, because the
interpreter pushes them lazily at its first triangle — and the native draw may precede that.**
On PICA specifically the viewport IS a hardware clip rect (PD §43.30), so a stale scissor can
make geometry vanish silently.

## Implications / still open (S4 box)

- Remaining S4: `tgfx_begin_frame`/`tgfx_clear`/`tgfx_end_frame` (frame ownership — the clears
  are DL fill-rects today, so those couple to the interpreter owning the frame; land with the
  C3D native frame or Phase 5). `tgfx_set_projection` (float) vs `tgfx_set_projection_n64mtx`
  are both present.
- The rect is recomputed per frame; a `memcmp` skip would be a micro-opt, not needed yet.
