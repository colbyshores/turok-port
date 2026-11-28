---
title: "Rewind the native staging list at END of frame, not start (PD failure-catalogue #7)"
type: finding
status: active
created: 2026-08-13
updated: 2026-08-13
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# Rewind the native staging list at END of frame, not start (PD failure-catalogue #7)

## Finding
The native marker/replay transport (`tgfx_native_stage` / `tgfx_native_replay`) keeps a
frame-scoped `s_native_draws[]` array. It was being rewound by `tgfx_native_begin_frame()`
at **start of frame** (from `turokGfxStartFrame` and once at init). That is only safe while
PC/GL consumes the list *within the same `gfx_run`* (GL draws immediately). Once the C3D
stereo backend lands, the interpreter **replays every staged native draw once per eye inside
`gfx_end_frame`**, and PD's hard-won rule is that the pool must be rewound **after both eyes
have replayed** (and, on real silicon, after the work behind a SYNCDRAW fence completes) — not
at start of the next frame. Renamed `tgfx_native_begin_frame()` → `tgfx_native_end_frame()`
and moved the one rewind into `turokGfxEndFrame()`, immediately after `gfx_end_frame()`.

## Evidence
- PD: `../perfect_dark/port/include/pdgfx.h:630-638` — "★ THE END-OF-FRAME PLACEMENT IS
  LOAD-BEARING AND MUST NOT BE 'TIDIED' TO start_frame (§41.2). The frame-scoped pools it
  rewinds are still referenced by GPU work that only completes at the SYNCDRAW fence, and both
  eyes must have replayed before anything is reused." `pdgfxFrameBegin` has exactly ONE caller,
  `gfx_citro3d.cpp:6104`, at the END of the backend's `end_frame`.
- PD catalogue #7 (`../perfect_dark/docs/gbi_removal/SPEC.md:105`): "If the game records before
  the interpreter runs, reset the frame-local array AFTER replay, not at start-of-frame."
- Turok staging is exactly the "record before the interpreter runs" case: `CGeometry__DrawSection`
  (build phase) stages + emits a `G_NOOP` marker; `turokGfxRun → gfx_run` replays it later.
- Change sites: `port/include/turok_gfx.h:277` (decl), `port/src/tgfx_common.c:105`
  (`tgfx_native_end_frame` = the rewind), `port/src/turok_gfx.c:101` (call in `turokGfxEndFrame`),
  and the removed start-of-frame calls at the old `turok_gfx.c:76,114`.

## Applies to
Any Fast3D→native port whose game builds the display list before the interpreter walks it and
whose backend replays per stereo eye in `end_frame` (this port, `../perfect_dark`,
`../gdx-3ds`'s retained-list path). It is the same rule as PD §41.2 / failure #7.

## Implications
- **Behavior-neutral on PC today, and proven so:** with `TUROK_NATIVE=0` the default path is
  pixel-identical to the golden `w0` (`compare -metric AE` = **0** px vs
  `docs/gbi-free/golden/w0.png`). The rewind is now adjacent to the old one in wall-clock terms
  (`turokGfxStartFrame` was called right after `turokGfxEndFrame` in `osViSwapBuffer`), so mono
  GL frames are unchanged — but the *semantics* are now the ones that survive a per-eye replay.
- **3DS unaffected for now** (`tgfx_native_draw_supported()` = 0 on c3d → nothing staged), so the
  emu gate is BOOT_OK; this removes a latent crash-class before the C3D native draw is turned on.
- **Caveat specific to this design:** our staging list holds only mesh handles + material copies
  (not GPU vertex memory — the VBO lives in the mesh), so a start-of-frame rewind would not have
  freed a live buffer here. The rewind move is therefore correctness-by-contract, not a present
  bug fix on PC; but keep it, because the moment per-record state grows to include GPU-referenced
  data (PD snapshots projection/palette/aspect/fog/texgen per record), start-of-frame rewind
  becomes a genuine use-after-free. Fix the contract now while it is one line.
