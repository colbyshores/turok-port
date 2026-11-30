---
title: "P5: the shadow decal's texture-block + prim-colour pair is pure emit — the native material rebuilds the same constants, so it leaves with the rasteriser"
type: finding
status: active
created: 2026-12-03
updated: 2026-12-03
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, s7]
---
# P5: the shadow decal's state pair is pure emit

## Finding

`CGeometry__DrawShadow` (`src/PR/tengine/geometry.c:1816`) opened with a
`gDPLoadTextureBlock` + `gDPSetPrimColor` pair emitted **unconditionally** — on the native arm too,
where `turokNativeStageShadow()` had already put the same information into the staged
`TGfxMaterial`. Under `TUROK_GBI_DL=0` those eight words (`0xfd 0xf5 0xe6 0xf3 0xe6 0xf5 0xf2 0xfa`)
had **no consumer at all**: the two readers (`gfx_dp_set_texture_image` and `gfx_dp_set_prim_color`,
plus the `gDPLoadTextureBlock` expansion's tile/tilesize/loadblock sequence) are inside the
`TUROK_GBI_RASTER == 0` bodies the iter-317 gate compiles out, and the walker's dead-word alarm named
exactly this run. The pair is now behind `#if TUROK_GBI_DL` (`geometry.c:1831`, closing `:1842`).

The classification is *not* "it looked redundant": the native twin is a field-for-field rebuild, which
is the test that separates a deletable emit from state authority:

| the emit | where the native material carries it |
|---|---|
| `gDPLoadTextureBlock(shadow_texture, I8, 16x16, CLAMP/CLAMP)` | `mat.tex = turokNativeShadowTex()` (`geometry.c:1775`) + `TGFX_MF_CLAMP_S \| TGFX_MF_CLAMP_T` (`:1774`) |
| `gsSPTexture(0x8000, 0x8000)` (inside the block's LOD words) | `mat.tex_scale_s/t = (0x8000/65536)/32/16`, `mat.tex_q_s/t` (`:1781-1783`) |
| `gDPSetPrimColor(256,256, 255,255,255, Alpha)` | `mat.prim[0..2] = 255`, `mat.prim[3] = Alpha` (`:1776-1777`) |

What stays is the one word that is **state authority, not a copy**: the `gSPMatrix(pmShadow)` at
`geometry.c:1844`. The S7 marker reads the interpreter's *live* modelview matrix as the shadow's MP,
so removing that emit would silently decal every shadow with whatever matrix the previous draw left.
Same class as `camera.c`'s projection/viewport/scissor and `mantis.c`'s `gSPSetLights1` — a P5 gate is
decided per emit by "does anything read this", never per function.

## Evidence

- `src/PR/tengine/geometry.c:1816` — the function; the gate opens at `:1818` (`#if TUROK_GBI_DL`),
  the tex block is `:1831-1840`, the prim colour `:1832-1841`, the `#endif` is `:1842`.
- `src/PR/tengine/geometry.c:1751-1786` — `turokNativeStageShadow()`: the material constants above,
  including the comment recording that dropping `TGFX_MF_FOG` would change the look (so the fog flag
  is not part of the emit's information — the emit never carried it).
- `port/fast3d/gfx_pc.cpp:38-69` — the `TUROK_GBI_RASTER` gate and `gfx_dead_state_word()`; the
  `#if !TUROK_GBI_RASTER` body is `:56-69`.
- **Census (this turn, the iter-318 method)**: preprocess `geometry.c` at the `=0` flags and scan for
  the shifted opcode constant. Before the edit the census site was `geometry.c:1774` and carried `0xfd,0xf5,0xe6,0xf3,0xe7,0xf5,0xf2,
  0xfa` plus the kept `gSPMatrix`/`gSPDisplayList`. After: `geometry.c`'s `=0` live emits are only
  `:488` (a `gDPSetOtherMode` table), `:935`, `:1614` and `:1844` (`G_MTX` + `G_DL`) — the texture
  pair is gone from the preprocessed text.
- **The `=1` arm is unchanged by construction**: the edit lies entirely inside `#if TUROK_GBI_DL`, and
  `gcc -E` of `HEAD`'s file vs the tree at `TUROK_GBI_DL=1` differs only in blank lines.
- **The `=0` build still renders**: `TUROK_OUT=/tmp/t_320g0 TUROK_GBI_DL=0 GFX=egl
  tools/build_port.sh` links (77 game + 105 libaudio TUs), then `TUROK_WARP=0 TUROK_NATIVE=all
  TUROK_TICK_FPS=30 TUROK_FPS=30 TUROK_MAX_FRAMES=200 TUROK_CAPTURE_FRAME=120` → rc=0, PNG 307528 B,
  centre px `(83,91,109,255)`.
- **A caution recorded from this turn**: the warp-0 frame-120 capture is *not* reproducible
  run-to-run at this build (two runs of the SAME `=0` binary gave `8a51a185…` vs `4e60102b…`), so a
  PNG comparison cannot be this gate's proof — the proof is the preprocessed-text equality at `=1`
  plus the `=0` compile + render. Treating that PNG diff as signal would have "measured" a
  regression that does not exist (and any future `=0` pixel gate needs a deterministic scene first).

## Applies to

`P5 cleanup`, seam S7, and the iter-318 emitter ordering (its next-step list item 2, partially: this
is the `geometry.c` half; the `onscrn.c` HUD text sites and the static `mip_map*_dl` class are still
open). Generalizes to any GBI-interpreter deletion: **an emit is deletable when (a) no consumer body
survives the build flag and (b) the native path rebuilds its information from the same source
constants** — printing or diffing the state is *not* a substitute for that per-field table, because
"the native arm looks the same" can hide a value the native material never had.

## Implications

- Next in the census: `onscrn.c:1249/1588/2233/2250/2674/2979/3229/4055` (HUD text/border tile loads +
  env/prim colours; their native twins are the staged `tgfx_2d_*` quads) and then the static-DL class
  in `src/PR/tengine/dlists.c:64-79` / `:87-100` (`mip_map*_dl`), which a preprocessor flag cannot
  reach — `rdpinit_dl` (`dlists.c:40`) must keep its submission while `rspinit_dl` must never be
  touched.
- The remaining `=0` dead words in a warp-0 frame are `f2/f3/f5/fd` (HUD tiles + the static mip
  ramps), `0xed` (the camera scissor, whose own gate is measured-blocked), `0xfc` (combine tables in
  `geometry.c:488`) and `0xfe` (the static `rdpinit_dl`'s depth image). So the alarm is now a
  to-do list of five named classes rather than a smear.
