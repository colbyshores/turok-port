---
title: "P5's GBI delete is a compile-time gate; one converted file (fx.c/S9) proves the deletion is pixel-neutral where the seam is visible"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# P5's GBI delete is a compile-time gate; one converted file (fx.c/S9) proves the deletion is pixel-neutral where the seam is visible

## Finding

Phase 5 ("delete Fast3D from the game path") cannot be a runtime mask, because the runtime mask is the
thing that *keeps* the GBI arm alive for the A/B instrument. It has to be a **compile-time** gate, and
the unit of conversion has to be the **file**, not the seam. This turn established both, plus the
verification recipe that makes a file's conversion falsifiable.

1. **The gate exists now: `TUROK_GBI_DL`** (`port/include/turok_port.h`, UNCONDITIONAL — PC, 3DS and
   N64). Default `1` = every existing instrument still works (the game keeps emitting display lists,
   `TUROK_NATIVE=0` remains the reference arm). `TUROK_GBI_DL=0` compiles a converted file's
   `gSP*`/`gDP*` emits away. It is passed through by both build systems
   (`tools/build_port.sh:50`, `Makefile.3ds:65`), so `TUROK_GBI_DL=0 make -f Makefile.3ds` works.
   ★ It must be defined **unconditionally**: the game source may test it in a TU the N64 build also
   compiles, and an undefined macro reads as `0` in `#if` — which would silently delete the N64's only
   renderer. Verified: `make -f Makefile.3ds -n` expands to `TUROK_GBI_DL=1` by default and
   `=0` with the variable set.

2. **The emit half and the DECISION half are separable — and the native path depends on the decision
   half.** `CFxSystem__Draw` (`src/PR/tengine/fx.c:1510`) emits a state prologue
   (`gDPPipeSync`/`SetRenderMode`/`gDPSetCycleType`/`SetCombineMode`/`gSPTexture`/`gSP*GeometryMode`)
   and then draws the swooshes. `FxSwooshNative` **copies** the engine's `current_combine_mode` /
   `current_render_mode` into the native material (`fx.c:917-918`) — it never re-decides the mode. So
   gating the prologue out wholesale would have silently changed the S9 material to whatever the last
   world section left behind. The converted form keeps the two **assignments** and drops only the
   emits (`fx.c:1513-1527`). Keep `CTextureLoader__InvalidateTextureCache()` live in both arms: it is
   a decision, not an emit.

3. **The verification recipe that is not vacuous.** Deleting a seam's GBI branch can only be proven
   neutral by a pixel comparison *in an arm where the seam owns visible pixels*. Two captures are not
   enough — a frame the ribbon does not reach is byte-identical for the wrong reason (vault:
   `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`).
   The cheap positive control already exists for S9: `TUROK_NATIVE_FXTINT=1` paints every staged
   ribbon vertex magenta. Recipe, all on `TUROK_NATIVE=all`, `GFX=egl`, `TUROK_FPS=0 TUROK_TICK_FPS=0`:
   - **scene selection from the census, not from a guess.** `TUROK_NATIVE_FXLOG=1` prints
     `[fx] frame=N native=1 gbi=0 verts=V`; `verts=0` means the swoosh existed but had no live edges,
     i.e. the frame cannot test anything. At warp 6000 the census is `verts=0` at frames 190-240 and
     `verts>0` from 170-260 (6 -> 66 verts), so the earlier "fx6000 @ frame 200/240" captures were
     **vacuous for this seam** even though they looked like a clean equivalence.
   - **positive control first:** tint vs no-tint at the same frame, same build. At frame 175 this moves
     `mae 513.9` (~0.78 % of range) — the seam owns pixels there.
   - **then the equivalence:** tinted-on-build vs tinted-off-build = `mae 0 (0)` at frames 175, 200 and
     240, and untinted-on vs untinted-off = `mae 0 (0)` at warp 6000 frame 200. So removing `fx.c`'s
     GBI emits changes **no pixel** on the arm where the native path draws the ribbon.

4. **A named hole, not a silent fallback.** With `TUROK_GBI_DL=0`, a ribbon `FxSwooshNative` declines
   (wider than `FX_SWOOSH_MAX_RUNG`, or an early stage overflow) draws **nothing** instead of falling
   back to Fast3D. That is the intended semantics of the gate and it is commented at the gate site
   (`fx.c:1063-1068`) — a P5 hole must be a visible TODO, not a hidden Fast3D dependency.

## Evidence

- `port/include/turok_port.h` — `TUROK_GBI_DL` block (unconditional, with the "undefined macro reads
  as 0" warning and the file-by-file conversion plan).
- `src/PR/tengine/fx.c:1510-1535` — `CFxSystem__Draw`, both arms.
- `src/PR/tengine/fx.c:1059-1075` + the `#endif /* TUROK_GBI_DL */` at the end of
  `CFxSystem__DrawSwoosh`'s GBI body — the swoosh emit block.
- `src/PR/tengine/fx.c:917-918` — the material copies `current_combine_mode`/`current_render_mode`
  (the reason the decision half must survive).
- `tools/build_port.sh:47-51`, `Makefile.3ds:65` — the flag plumbing.
- Captures: `TUROK_GBI_DL=1` vs `=0`, `TUROK_NATIVE=all`, `GFX=egl`, warp 6000 — `mae 0 (0)` at
  frames 175 (tinted & untinted), 200 (untinted), 240 (tinted); positive control (FXTINT on/off, frame
  175, same build) `mae 513.9`. Census: `[fx] ... verts>0` frames 170-260, `verts=0` frames 190-240.
- Opcode inventory by file (`gSP*`/`gDP*` emit sites, `dosvers/` excluded): geometry.c 105,
  onscrn.c 85, tengine.c 74, scene.c 34, particle.c 28, map.c 28, romstruc.c 26, textload.c 19,
  fx.c 14 (**converted this turn**), sun.c 10, pause.c 8, camera.c 6, options.c 5, mantis.c 1,
  loadsave.c 1.

## Applies to

Phase 5 (P5 cleanup/acceptance) here; and every Fast3D/F3DEX→native port that keeps the interpreter as
a permanent fallback: the delete is a build flag, the conversion unit is the file, the decision half of
an emit block is not an emit, and the A/B must be run at a frame where a **positive control on the
same seam** moves the pixel.

## Implications

- Next turns: apply the same pattern file by file, in increasing risk order — `particle.c` (S8),
  `map.c` (S11), `sun.c` (S12), `pause.c`/`map.c` 2-D leaves, then `onscrn.c` (S10), `geometry.c` (S2),
  `tengine.c`/`scene.c` (S4/S5). Each turn: census the seam, convert, prove with positive control +
  cross-build `mae 0`, record the row.
- Budget expectation: ~14 files × 1 turn each. Do not attempt `geometry.c`/`tengine.c` before the
  2-D/effect files, and do not start `P5 acceptance` (the `TUROK_NATIVE=all` golden set with
  `TUROK_GBI_DL=0`) until every file that emits is converted — a half-converted tree passes
  `TUROK_NATIVE=all` for a hybrid reason.
