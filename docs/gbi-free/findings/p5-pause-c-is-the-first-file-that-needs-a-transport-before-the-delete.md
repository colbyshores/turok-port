---
title: "P5 pause.c: the first file whose delete needs a NEW transport first — and the stage that records but never replays"
type: finding
status: active
created: 2026-12-02
updated: 2026-12-03
source: ralph
confidence: medium
project: turok
tags: [finding, gbi-free]
---
# P5 `pause.c`: the first file whose delete needs a NEW transport first — and the stage that records but never replays

## Finding

`src/PR/tengine/pause.c` is the sixth file in the P5 risk order and it breaks the pattern of the
first five: `fx.c` (emit + a decision half), `textload.c` (pure emit), `particle.c` (an emit that is
also an input), `map.c` (the MVP authority is a PROJECTION load) and `sun.c` (unreachable) could all be
converted as they stood. `pause.c` **cannot**, because its only GBI draw has no native transport yet.

1. **The prologue converts; the draw does not.** `CPause__InitPolygon` (`pause.c:1619`) emits
   `gDPPipeSync` / `gDPSetRenderMode(G_RM_XLU_SURF…)` / `gDPSetCycleType` / `gSPClearGeometryMode` /
   `gSPSetGeometryMode` and then the two matrix loads. The emits are now inside `#if TUROK_GBI_DL`
   (both values compile: PC object 141,100 B at `=1` vs 139,868 B at `=0`, i.e. 1.2 KB of emit really
   leaves the TU). The **`CGeometry__SetCombineMode(ppDLP, G_CC_SHADE__G_CC_SHADE)` call stays
   ungated** (a decision) and **both `gSPMatrix` loads stay ungated** (MVP authority — the same rule
   `map.c`'s PROJECTION load and `particle.c`'s orientation matrix established).

2. **A native material for this bar must name `XLU_SURF` literally.** The prologue sets the render
   mode with a *direct* `gDPSetRenderMode`, which never goes through `CGeometry__SetRenderMode`, so
   the engine's `current_render_mode` is **stale** here. This is the one place in the series where
   "copy the engine's mode global into the material" (the `fx.c`/`S2` rule) is wrong; copy the
   combine id (that call *does* go through `CGeometry__SetCombineMode`) and name the render id.

3. **The transport shape is clear and needs no new HAL primitive.** The bar is 8 `G_CC_SHADE` vertices
   per call, emitted as 3 columns × 6 `gSP2Triangles` under the pause ortho. `TGFX_PRIM_TRIS` (the
   S8/S9 particle transport) replays under the interpreter's LIVE MP, which at that point in the DL
   *is* the pause MVP (the two matrix loads above), so staging the bar's own pixel-space coordinates
   with per-vertex `cn` colour is a one-function change: 18 triangles, `TGFX_CC_SHADE`,
   `TGFX_RM_XLU_SURF`, no texture. That was implemented and it **records correctly**:
   `TUROK_FAKEINPUT=9` stages 28 bars over 150 frames, `nv = 54` each, in the `gSPVertex` position.

4. **…but the marker never reaches the interpreter's replay.** With the stage in place the pause
   frame's `TUROK_NATIVE_DYNLOG=1` census lists every other dynamic draw (HUD `nv=4`, particles
   `nv=6`, …) and **no `nv=54` line at all**, while `TUROK_NATIVE_INDEXLOG=1` reports **no** index
   desync (so the staging list is consistent). Two candidate readings, neither proven:
   the pause overlay's display list does not pass through `gfx_run` on this arm, or the pause screen
   is emitted outside the walked list. Note that `tgfx_native_stage_dyn` **only records** — the draw
   happens at the `gDPNoOpTag(TGFX_NATIVE_TAG_MASK|idx)` the stager emits (the first cut forgot the
   marker entirely and the bar simply disappeared, which is how the contract was re-learned). With the
   marker present the draw still does not fire, so the failure is upstream of the record.

5. **The `pause` golden scene does not contain the bar — the A/B row is vacuous for it.** The
   recorded row is `mae 0.88 / bad_pct 0.0000 % / max_delta 18 / diff_pct 48.1904 %`; after the stage
   landed (and even with the stage's `return` in place) the measurement is **byte-identical including
   `diff_pct`**, which a staged-then-deleted 2058-px-class overlay could not be. `[hud] box` lines
   prove the pause *menu* is up (`px=(70,30 180x1)` borders), so the scene has the menu but not the
   selection bar. Same vacuity class as the automap scene
   (`docs/gbi-free/findings/the-golden-map-scene-does-not-contain-the-map.md`) and the S9 `verts=0` frames: **a golden scene
   named after a feature is not evidence that the feature's pixels are in it.**

**Therefore the stage is backed OUT and `CPause__DrawBar`'s emit stays ungated** (a documented hole,
not a silent Fast3D fallback): a staged draw whose marker never replays draws *nothing*, which is
strictly worse than the GBI arm's measured 0.88. The tree is left at "prologue gated, bar untouched",
which is honest and buildable at both gate values.

## Evidence

- `src/PR/tengine/pause.c:1619-1660` — `CPause__InitPolygon`, both arms (emits gated, combine +
  two `gSPMatrix` ungated), and the block comment above `CPause__DrawBar` recording this measurement.
- `src/PR/tengine/pause.c:1855-1870` — the `gSPVertex` + 3×`gSP2Triangles` emit that remains ungated.
- `port/src/tgfx_common.c:789-809` — `tgfx_native_stage_dyn` **records only**; `:862-916` —
  `tgfx_native_replay` is what calls `tgfx_draw_dyn_mvp`, driven by the NOOP tag
  (`port/fast3d/gfx_pc.cpp:3428`, `words.w1 & 0xFFFF0000 == 0x74520000`) — a stage call without its
  tag is a silent no-op.
- `port/include/turok_gfx.h:464` — `TGFX_NATIVE_TAG_MASK`; `onscrn.c:3718,3817` — the two existing
  stagers that emit it.
- Measured, `GFX=egl`, 640×480, `TUROK_FAKEINPUT=9`, `TUROK_WARP=0`, `TUROK_FPS=0 TUROK_TICK_FPS=0`:
  `[pausebar] nv=54 idx=430` ×28 over 150 frames; `TUROK_NATIVE_DYNFRAME=150` census has no `nv=54`
  and no `cc=28` draw; `[hud] box px=(70,30 180x1) rgba=(0,0,0,120) cmb=25 rm=21` proves the menu is
  up; `tools/golden_ab.sh --mask all --only pause` → `mae 0.88 bad_pct 0.0000 max_delta 18.00
  diff_pct 48.1904` (identical to the standing row).

## Applies to

Phase 5 (`P5 cleanup`) here; and to any GBI-removal port converting a 2-D/hand-written display list:
(a) an emit that sets state **directly** (not via the engine's mode setter) makes the engine's mode
globals stale — a native material for it must name the state literally; (b) `stage` ≠ `draw` — the
NOOP marker in the DL is the draw, and a stage without one is invisible; (c) before converting a file
whose draw has no transport, census the *golden scene* for that draw, not just the code path.

## Implications

- Next turn on `pause.c`: first census the `pause` golden scene for the bar (the `map` fix's recipe).
  Then answer whether the pause overlay's DL is walked by `gfx_run` at all (`TUROK_NATIVE_INDEXLOG`,
  `TUROK_NATIVE_RANGE` bisect on a frame where the bar is provably in frame). Only then re-add the
  stage, which is otherwise complete and needs no new HAL primitive.
- Do **not** gate `CPause__DrawBar`'s emit until that draw is seen on the native arm; it is the one
  file where a mechanical conversion produces a visible hole.
- Cheaper alternative if the pause DL turns out to bypass `gfx_run`: stage the bar on the *2-D*
  transport (`QUADS_NDC`, 18 quads per bar) which the HUD path already proves works, at the cost of
  more staged records per bar.

## See also (the method this file is one instance of)

- `docs/gbi-free/findings/p5-the-gbi-delete-is-a-compile-time-gate-and-one-file-proves-the-method.md`
  — the compile-time-gate method and the §8 "a file whose draw has no transport must not be gated" rule.
- `docs/gbi-free/findings/the-golden-map-scene-does-not-contain-the-map.md`
  — the same golden-scene vacuity, measured first on the automap.
