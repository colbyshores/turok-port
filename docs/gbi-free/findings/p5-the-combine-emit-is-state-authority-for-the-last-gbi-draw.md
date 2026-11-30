---
title: "P5: the combine emit is not gateable while ANY GBI draw survives — the boss bar proved it (AE 3888 → 0)"
type: finding
status: active
created: 2026-12-09
updated: 2026-12-09
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, s10, s2, combine, onscrn, geometry]
---
# The combine emit is state authority for the last GBI draw, not just interpreter noise

## Finding

`CGeometry__SetCombineMode` (`src/PR/tengine/geometry.c:216`) was gated by `TUROK_GBI_DL` on the
reasoning that *the native marker handler never reads the interpreter's combine word*
(`port/fast3d/gfx_pc.cpp` reads lights/lookat, fog, `geometry_mode`, two `other_mode_l` bits and
the cycle type instead). That reasoning is correct about the **native** consumer and wrong about
the **file**: `COnScreen__DrawBarGraphic` (`src/PR/tengine/onscrn.c:2544`) is deliberately still a
raw GBI texrect (`src/PR/tengine/onscrn.c:2611`) because its native fold renders the PRIM→ENV ramp flat, so it
CONSUMES the interpreter's combine word. With the emit compiled out, the bar's
`G_CC_MULTIBIT_ALPHA`/`G_CC_PASS2` pair never reached `rdp.combine_mode`, Fast3D drew the bar with
a stale combiner, and the **boss bar vanished** from a `TUROK_GBI_DL=0` build (its alpha came out
0, so the region fell through to whatever was behind it).

**The rule this establishes:** an emit may be deleted when every consumer of it has been migrated;
an emit consumed by a *surviving* GBI draw is state authority no matter how few readers it has
left. Converted files must therefore be classified by *who reads the interpreter state*, not by
which seam the emitting file belongs to. The last delete of `src/PR/tengine/geometry.c`'s combine emit is
coupled to the bar's staging (or to Fast3D's unlink in P5 acceptance) — not to that file's own
conversion.

## Evidence

- The gate: `src/PR/tengine/geometry.c:197` is now unconditional
  (`#define turokEmitCombineMode(p, a, b) gDPSetCombineLERP((p)++, a, b)`); before this turn it was
  `#if TUROK_GBI_DL … #else ((void)0) #endif`. The mode table itself (`src/PR/tengine/geometry.c:345`,
  `G_CC_MULTIBIT_ALPHA__G_CC_PASS2`) was never the issue.
- The surviving consumer: `src/PR/tengine/onscrn.c:2544` (`COnScreen__DrawBarGraphic`) sets
  `G_CC_MULTIBIT_ALPHA__G_CC_PASS2` at `:2553` and emits the texrect at `:2611`; the note over it
  (`src/PR/tengine/onscrn.c:2588-2610`, incl. the new `CONSEQUENCE (iter 303)` paragraph) records both the flat-
  fold defect that keeps it on GBI and this dependency.
- **Measurement (the regression, reproduced on the pre-fix build, `GFX=egl`, 640x480):**
  `TUROK_NATIVE=all TUROK_WARP=6000 TUROK_FAKEINPUT=1 TUROK_FPS=0 TUROK_TICK_FPS=0
  TUROK_CAPTURE_FRAME=180`, gate 1 vs gate 0 → `compare -metric AE` = **3888** (MAE 4066/65535),
  and a per-pixel scan (max channel delta > 20) localises **3884 of them to bbox (214,62)-(429,79)
  = 216x18** — exactly the bar's texrect, since `BOSS_XPOS = 160 - 128/2 = 96` and the fill sits at
  `BOSS_XPOS+11 = 107 → x2 = 214`, `BOSS_YPOS+15 = 31 → y2 = 62`, `BAR_HEIGHT 9 → 18 px`,
  `ACTUALBAR_WIDTH 108 → 216 px` at `health = 100%`. Sample (320,70): gate 1 = `(168,128,84)` — the
  bar's `PRIM (139,78,59)` → `ENV (193,172,106)` ramp — gate 0 = `(0,0,0)`.
- **After the fix (rebuilt `TUROK_GBI_DL=0 GFX=egl`):** the same scene is **AE 0 / MAE 0** against
  the gate-1 binary, and the two previously-clean scenes are still `AE 0` (`w0`, `w2000`
  `TUROK_FAKEINPUT=1` frame 180). So the cross-build identity now holds on
  `w0`, `w2000`, `walk6000` — the scene that broke it is closed, and nothing moved.
- No default-build movement: for `TUROK_GBI_DL=1` the macro expands to the *same*
  `gDPSetCombineLERP`, so the gate-1 object is unchanged. The sharpest statement of the fix is the
  object size: `geometry.o` text at gate 0 goes **18006 → 19453 B**, i.e. *identical to the gate-1
  object* (`size` on both `.o`s), so the two builds now compile the same TU for this file. 3DS default
  build is therefore unchanged; `tools/ralph_emu_check.sh` still `BOOT_OK`.

## Applies to

Phase 5 (`P5 cleanup`), the `src/PR/tengine/geometry.c` combine row, and the general seam-deletion rule for
GBI→native migrations. The companion cases are
`p5-camera-c-frame-level-state-has-an-interpreter-side-reader.md` (frame-level state),
`p5-romstruc-c-all-nine-real-emits-are-the-markers-mp-and-lights.md` (marker/MP/lights) and
`p5-the-mid-frame-depth-reset-is-a-staged-op-and-one-scene-is-not-neutral.md` (which first named
this regression as the "top-centre missing element" and mis-guessed the S10 texrect *gate* rather
than the combine *emit* behind it).

## Implications

1. **Classify emits by their readers, not by their file.** "The native path doesn't read X" is
   necessary but not sufficient; the question is "does *anything* still drawing read X".
2. **A leftover GBI draw drags its whole state set along.** The bar needs the combine word, the
   render mode (`G_RM_XLU_SURF`, already ungated) and the `G_TF_POINT`/`G_TP_NONE` setup
   (`COnScreen__Init16BitDraw`, drawn from class 3 of the onscrn census). Any future gating pass
   over those must check the bar first.
3. **A partial build is the only instrument that finds this class.** `TUROK_NATIVE=all` hides it;
   only the `TUROK_GBI_DL=1` vs `=0` pair per scene exposes a state write that a surviving GBI
   draw needed. Keep the per-scene cross-build pair (not just the native-vs-GBI A/B) in the P5
   gate, and keep `walk6000` in the scene set — it is the only scene with a boss bar.
4. **The delete is now correctly ordered:** stage the bar (fix the flat fold) → then delete this
   emit. Deleting the emit first is what this turn had to undo.
