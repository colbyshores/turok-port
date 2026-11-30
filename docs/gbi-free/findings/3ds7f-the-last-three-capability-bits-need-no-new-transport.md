---
title: "The last three capability bits (S4/S12/S14) need no new transport — the gate was a truth claim, not a build step"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# The last three capability bits (S4/S12/S14) need no new transport — the gate was a truth claim, not a build step

## Finding
After 3DS-7a..7e the C3D backend owned a transport for eleven of the fourteen seams. The three it
still withheld — **S4** (frame setup), **S12** (sun/lens flare) and **S14** (title/attract) — needed
**no new GPU transport**. Each is either a *record-only* seam whose draw-time half already exists, a
*CPU-only* seam, or a *composition* of seams that are already native:

| seam | what it "needs" | already present before this turn |
|---|---|---|
| S4 frame setup | nothing of its own | records projection/viewport/scissor via `tgfx_set_projection_n64mtx`/`tgfx_set_viewport`/`tgfx_set_scissor` (`src/PR/tengine/camera.c:1141,1160`) and the frame clear via `tgfx_set_frame_clear` (`tengine.c:983`); the **draw-time consumer** is `tgfx_draw_mesh_mvp`, which re-applies that clip rect. The clear applicator is gated on `tgfx_frame_owned()` (`port/src/tgfx_c3d.c:349`), correctly 0 while Fast3D owns clear+present, so recording it is free. |
| S12 sun / lens flare | nothing GPU | `Sun__NativeOpacity` is a **CPU region-graph ray** (`src/PR/tengine/sun.c:372-386`); the z-readback it replaces is short-circuited at `sun.c:50`. |
| S14 title/attract | nothing of its own | the title frame is S4 (projection/clear) + S10 (2-D sprites) + S6 (backdrop sky); all native. **No code in the game consults the S14 bit at all** (grep: the only hits are the enum and the capability switch). |

So the "extend the gate" step is a **truth edit in one function** (`tgfx_native_seam_supported()`,
`port/src/tgfx_c3d.c`), not a feature. `tgfx_native_draw_supported()` already returned
`tgfx_native_seam_supported(TGFX_SEAM_S2)` = 1 (S2 landed in 3DS-3d), so there was no re-point to make.

## Evidence
- Change: `port/src/tgfx_c3d.c` `tgfx_native_seam_supported()` — `TGFX_SEAM_S4`, `TGFX_SEAM_S12`,
  `TGFX_SEAM_S14` added to the `return 1` group, with the per-seam reason in the header comment block.
- Device run (`tools/ralph_3ds_ab.sh --mask all`, guest cfg `warp 2000`, `capture_frame 300`,
  `tick 0`, `fps 0`): **both arms `BOOT_OK`**, row `2026-11-30T14:53Z` in `docs/gbi-free/ab/AB-3DS.md`
  — `mae 6.9673`, `bad_pct 29.4823 %`, `max_delta 193`, A md5 `a1541468` / B md5 `dfbbc1fb`.
- Attribution (same firmware, same arm-A md5 `a1541468`, all at `warp 2000`, frame 300):
  world-only `s1..s7` = `mae 6.0923` (row 13:56Z); world+sky `s1..s7,s6` = `mae 6.9948` (row 13:55Z);
  `native all` = `mae 6.9673`. The all-seams number lands **on the sky row, not above it**, i.e. S10
  (HUD), S11, S12, S13 and S14 add no measurable residual of their own on this scene — the whole
  delta over world-only is the standing 3DS-6 world-shading residual that the sky/HUD surface.
- No regression risk from S4/S12 turning on under `all`: S4's applicator cannot execute
  (`tgfx_frame_owned()==0`), and S12 replaces a z-readback that the emulator/port path cannot do
  anyway — both were already compiled and exercised on the PC leg (`AB-REPORT.md`: `sun` `mae 0.32`,
  `title` `mae 0.27` at `TUROK_NATIVE=all`).

## Applies to
Phase 3DS-7f and the capability-gate shape of **any** interpreter→native migration that keeps the
interpreter as the fallback: a per-seam capability query becomes misleading if the seams that need
no new backend work stay off, because then a "native everything" arm silently runs those seams on
the old path and its measurement describes a hybrid nobody asked for.

## Implications
1. **Separate "does this seam need a transport?" from "is this seam enabled?".** The three seams
   here are, respectively, *record-only*, *CPU-only* and *composition*. A capability table should say
   which of the three a seam is; only the first kind (a genuinely new GPU path) is a work item.
2. **A gate edit still deserves a device row.** The temptation is to tick the box on the edit alone;
   the value of the row is the *control comparison* (world-only vs sky vs all, same arm-A md5) which
   is what proves the newly-enabled seams contribute zero rather than hiding inside the residual.
3. **`native all` is now a legitimate 3DS arm.** `mae 6.97 / bad_pct 29.5 %` is not a pass — that is
   3DS-6's parked residual — but every transport now exists, which is exactly what 3DS-7f required
   and what P5 (delete the GBI from the 3DS game path) is allowed to build on.
4. **Carried forward:** the box's acceptance also asks for a whole-frame row **per scene**; only
   `w2000` was captured this turn. The remaining scenes are plain `--mask all --set warp=…/forcemap/
   forcetint` runs, none blocked, and they belong with P5 acceptance where they are read.
