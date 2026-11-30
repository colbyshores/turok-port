---
title: "P5 scene.c: only 2 of its 38 GBI sites are draw emits — the other 36 are the interpreter's live state and are the LAST thing to gate"
type: finding
status: active
created: 2026-12-03
updated: 2026-12-03
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# P5 `scene.c`: only 2 of its 38 GBI sites are draw emits

## Finding

Classifying `src/PR/tengine/scene.c` for the P5 delete turns up a shape the first six files did not
show: **the file is almost entirely STATE, not draws.** Of its 38 `gSP*`/`gDP*` call sites, exactly
**two** are DRAW emits — the sky:

1. the per-triangle GBI fan `gSPVertex` + `gSP1Triangle` (`scene.c:4362-4367`), which is the `else`
   of the S6 native arm, and
2. the staging-failure fan (`scene.c:4429-4436`), the fallback when `tgfx_native_stage_dyn` returns 0.

Both are now inside `#if TUROK_GBI_DL`. **The other 36 sites stay ungated on purpose**, because they
are the state the *native* draws read back through the interpreter at their NOOP markers: the sky's
`gSPClipRatio(FRUSTRATIO_1)` and `#ifdef USE_FOG gSPClearGeometryMode(G_FOG)` + `gDPSetCycleType`,
the texture filter/perspective modes, the geometry-mode set/clear, the direct `gDPSetEnvColor`, the
identity matrix load and the pipe syncs.

This is the same rule `pause.c` taught from the other direction (a direct
`gDPSetRenderMode` leaves the engine's `current_render_mode` stale —
`docs/gbi-free/findings/p5-pause-c-is-the-first-file-that-needs-a-transport-before-the-delete.md`):
**the interpreter is still the live-state authority** (`port/fast3d/gfx_pc.cpp:3428`'s marker
handler hands the native draw the interpreter's live light + fog + MP), so deleting a state emit is
NOT neutral for the native arm even though it deletes no triangle. State emits leave with the
interpreter, not before it.

## Evidence

- `src/PR/tengine/scene.c:4362-4367, 4428-4429` — the two gated draw emits; `grep -cE '\bg[SDP][A-Z]'`
  on the file counts 38 sites, of which those 4 lines (+ their macro names) are the only draws.
- **Gate-neutrality where the native arm runs**: whole-tree `TUROK_GBI_DL=1` vs `=0` at
  `TUROK_NATIVE=all`, `w0` frame 120, `GFX` headless EGL 640x480 → `compare -metric MAE` = **0**
  (0/65535) — with the S6 native arm on, the gated fan was never emitted, so removing it cannot move
  a pixel.
- **Positive control (the pair is not vacuous)**: the same two binaries at `TUROK_NATIVE=0` differ by
  **MAE 12451.8/65535 = 48.5/255** — the deleted fan really was the sky on the GBI arm
  (`sky_g1_gbi.png` vs `sky_g0_gbi.png`), i.e. the gate deleted live drawing, not dead code.
  Vault: `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`.
- **Both gate values compile on both targets**: PC `tools/build_port.sh` (gate 1 and gate 0 both link,
  5,893,540 B vs 5,879,736 B) and ARM `arm-none-eabi-gcc -O2` on the TU alone (55,144 B → 54,984 B —
  the 160 B the two emits occupy).

## Applies to

Phase 5 (`P5 cleanup`) here, and to any GBI-removal port converting a display-list builder:
(a) **count draw emits, not macro sites** — a "117-emit" file like `geometry.c` and a "38-emit" file
like `scene.c` are not comparable work; (b) a state emit is not free to delete: if the native path
reads the interpreter's live state at replay (fog, light, MVP, clip ratio), the state emits are the
LAST removal, done together with the interpreter, not the first; (c) the neutral-where-native
measurement plus a positive control on the GBI arm is the cheap proof that a gate removed live
drawing without changing the native frame.

## Implications

- The remaining P5 draw-emit set is smaller than the macro counts suggest: `geometry.c` (S2, the
  section draws), `onscrn.c` (S10 leaves), `tengine.c` (S4/S13 fills) plus `pause.c`'s bar (no
  transport yet) are the real work; `scene.c` is done, and `camera.c` (6 sites: projection, persp
  normalize, viewport, scissor, lookat) / `mantis.c` (1: `gSPSetLights1`) are authority-only.
- A future `TUROK_GBI_DL=0` endgame needs each authority emit to have a native publisher first
  (`tgfx_set_projection_n64mtx` / `tgfx_set_viewport` / `tgfx_set_scissor` already mirror three of
  camera.c's six; `gSPLookAt`'s texgen axes and `gSPPerspNormalize` have no mirror yet).
