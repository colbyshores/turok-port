---
title: "P5: the mid-frame depth reset rides the marker/replay transport as a staged OP — and the deletion is NOT pixel-neutral on every scene"
type: finding
status: active
created: 2026-12-09
updated: 2026-12-09
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, s4, depth, tengine, weapon]
---
# The mid-frame depth reset is a staged OP; the cross-build identity is scene-limited

## Finding

`CEngineApp__ClearZBuffer`'s fill (`src/PR/tengine/tengine.c:1114`) was the last emit in
`tengine.c` that a `TUROK_GBI_DL=0` build silently lost: it is the z reset that puts the
first-person weapon on top of the world, and it has to happen at ITS OWN position in the stream
(after the world's draws, before the weapon's). Two facts decided the design:

1. **It cannot be a call from the build phase.** `CEngineApp__ClearZBuffer` runs while the display
   list is being BUILT, before `gfx_run` has opened the frame, so an executor call there would
   clear the previous frame's target (vault
   `30-architecture/patterns/the-command-stream-is-the-ordering-authority.md`).
2. **It should not be a second mechanism.** The staging list already carries ops positioned by a
   `TGFX_NATIVE_TAG` marker and replayed in DL order, so the clear became one more staged op:
   `TGfxNativeDraw.kind` (`port/src/tgfx_common.c:532`) is either `TGFX_STAGE_DRAW` or
   `TGFX_STAGE_DEPTH_CLEAR`; `tgfx_native_stage_depth_clear()` (`port/src/tgfx_common.c:846`)
   pushes the op and `tgfx_native_replay` (`:943`) dispatches it to
   `tgfx_clear_depth_apply()`.

The executor is deliberately the SAME operation the interpreter performs for that fill, not the
rect the game asks for: `gfx_dp_fill_rectangle`'s z-buffer branch is
`gfx_flush(); gfx_rapi->clear_framebuffer(false, true)` (`port/fast3d/gfx_pc.cpp:3226-3229`), i.e.
a FULL-target depth clear. `tgfx_clear_depth_apply` (`port/src/tgfx_gl.c:628`) therefore does
`glDepthMask(TRUE); glClearDepth(1.0); glClear(GL_DEPTH_BUFFER_BIT)` with scissor + depth-mask
saved and restored (the GL context is shared with Fast3D). The recorded rect
(`tgfx_clear_depth_rect`, `port/src/tgfx_gl.c:614`) is kept for the trace only. Gating the fill
and staging the op are one act, and only when the native path owns the frame
(`!TUROK_GBI_DL && (g_turok_native & TGFX_SEAM_S4)`, `src/PR/tengine/tengine.c:1087`).

**★ The measurement got past "it renders" to "it matters".** `TUROK_NATIVE_NODCLEAR=1`
(`port/src/tgfx_common.c:952`) suppresses ONLY this executor — the control arm that separates
"the op was never needed" from "the deletion was safe". On `w0`/`w0-nohud`/`particles` the control
changes **nothing** (the weapon is over open space at spawn, so a depth reset cannot change a
pixel); on scenes where the player WALKS into geometry it changes 3,102–3,666 px confined to the
weapon region **x 443..568, y 381..479** — the documented weapon-wall-clip class.

**★ But the cross-build identity is NOT global.** `TUROK_GBI_DL=1` vs `=0` (both
`TUROK_NATIVE=all`, `GFX=egl`, 640x480) is `AE 0` on `w0`, `w0-nohud`, `particles`, `walk0`,
`walk2000` — and **`AE 3888` on `walk6000`** (`TUROK_WARP=6000 TUROK_FAKEINPUT=1`, frame 180),
a perfect 216x18 rectangle at x 214..429, y 62..79 (game space 108x9 px at the top centre) where
the `=1` build shows a world-coloured gradient and the `=0` build shows the backdrop. It is
**not** this turn's seam: with the staged clear disabled in the `=0` build
(`TUROK_NATIVE_MASKED=s4`) the band still differs, and with the frame-clear executor also
disabled (`TUROK_NATIVE_FRAMEOWN=0`) the same band is pure black while the `=1` build is terrain
— i.e. an element that `=1` renders is **missing** from the `=0` build and its region shows
whatever the clear left behind. Warp 6000 is the Campaigner arena, so the prime suspect is a
top-centre HUD graphic (boss bar) that the S10 texrect gating of a previous iteration
(`p5-onscrn-c-the-texrect-emitters-are-the-gateable-quarter.md`) dropped — that scene was never
in the parity set, so the earlier "pixel-identical" claims could not see it.

## Evidence

- Cross-build (same scene, same frame, `TUROK_NATIVE=all`, `GFX=egl`, 640x480, `Turok FPS=0
  TICK=0`), `compare -metric AE`:
  `w0`, `w0-nohud`, `particles` → **0**; `walk0` (`TUROK_WARP=0 TUROK_FAKEINPUT=1`, f200) → **0**;
  `walk2000` → **0**; `walk6000` (f180) → **3888**.
- Control arm, `=0` build with vs without `TUROK_NATIVE_NODCLEAR=1`: `w0`/`w0-nohud`/`particles`
  → 0 px; `walk0` → 3102 px, `walk2000` → 3132, `walk6000` → 3666, all inside
  `x 443..568, y 381..479` (the weapon), MAE over differing pixels 25–325. The suppression line
  `[tgfx] mid-frame depth clear SUPPRESSED` prints once per run, so the staged op IS replayed.
- Localisation of the `walk6000` band: `compare` bbox (214,62,429,79) exactly 216x18 = 3888 px,
  every row 216 differing; sample `g1 (160,116,78)` (terrain) vs `g0` executor-on `(38,38,38)`
  (fog wash) vs `g0` `FRAMEOWN=0` `(0,0,0)` (nothing) — so the band is a MISSING draw in the
  `=0` build, not a clear-colour difference.
- Determinism: rerunning the same build twice moves 41 px (game RNG), while the 3888-px band
  reproduces exactly on every run of each build — the band is the build flag, not noise.
- Both builds compile and link (`TUROK_OUT=/tmp/turok_ralph{,_g0} TUROK_GBI_DL={1,0} GFX=egl
  tools/build_port.sh`, rc=0).
- 3DS: `tgfx_clear_depth_apply` is a documented no-op (`port/src/tgfx_c3d.c:328`) for the same
  reason the frame clear is (`tgfx_frame_clear_apply`, `port/src/tgfx_c3d.c:341`): the C3D frame
  belongs to gfx_3ds/gfx_citro3d and PICA has no depth-only clear primitive — it needs the
  screen-space depth-far quad the reference arm already queues. The flag defaults to 1, so no
  shipped/CI build is affected.

## Applies to

Phase 5 (`P5 cleanup`), the `tengine.c` mid-frame-clear row, and generally to any port that has to
move a *mid-frame* GPU state reset into a recorded/replayed command list:

1. **A mid-frame reset belongs in the same recorded stream as the draws it orders against.** Its
   whole meaning is positional ("world, then reset, then weapon"); recording it as an op in the
   existing marker/replay list gets the ordering for free and needs no second mechanism.
2. **Match the interpreter's operation, not the game's request.** The game asks for a rect; the
   reference arm clears the whole depth buffer. Copying the reference is what keeps the two arms
   comparable — a "more faithful" scissored clear would have made every A/B diff meaningless.
3. **A control arm is mandatory for a delete.** Identity alone cannot distinguish "correct" from
   "the op was unnecessary"; an env switch that suppresses only the new executor, plus a scene
   where the effect lands on pixels, is what turned this into evidence.
4. **State the scene set with the identity claim.** "Pixel-neutral" measured on five scenes is a
   claim about five scenes; the sixth exposed a pre-existing regression in a *different* seam.
   Parity sets should include a gameplay scene with a walk (weapon near geometry) and a boss/arena
   scene (HUD graphics), not only spawn/menu/map.

## Implications

- `tengine.c` is now complete as classified: `ClearBuffers` (5 emits gated, step 1) and
  `ClearZBuffer` (fill gated, executor staged, step 2). The remaining emits in the file are
  interpreter state authority.
- **Named next step (a real regression, not a nit):** find the top-centre element that
  `TUROK_GBI_DL=1` draws and `=0` does not at `TUROK_WARP=6000 TUROK_FAKEINPUT=1` frame 180
  (bbox 214,62..429,79 at 640x480). Reproduce exactly:
  `env -u DISPLAY TUROK_CARTDATA=src/PR/cartdata.dat TUROK_ROM=baserom.us.v12.z64 TUROK_WIN_W=640
  TUROK_WIN_H=480 TUROK_FPS=0 TUROK_TICK_FPS=0 TUROK_NATIVE=all TUROK_WARP=6000 TUROK_FAKEINPUT=1
  TUROK_MAX_FRAMES=220 TUROK_CAPTURE_FRAME=180 TUROK_CAPTURE_PATH=/tmp/x.png <build>/turok`.
  Prime suspect: the S10 texrect gate (`onscrn.c`), whose parity evidence was the `pause`/HUD
  scenes only. Add `walk6000` to the A/B scene set so the class cannot recur silently.
- 3DS still owes both clear executors (`C3D_Clear` per band + the depth-far quad) before
  `TUROK_GBI_DL=0` can be a 3DS build; both are recorded as the P5-acceptance gap.
