---
title: "P5: the health/boss/air bar is staged — the last 2-D GBI draw is gone, and its previous failure was a missing state half, not the fold"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, s10, p5]
---
# P5: the bar is staged, and the GBI 2-D layer is complete

## Finding

`COnScreen__DrawBarGraphic` (`src/PR/tengine/onscrn.c:2544`) — the health / boss / air bar, the
**last remaining raw-GBI 2-D draw** — now stages a native quad, and its GBI body
(`gDPPipeSync` … `gSPTextureRectangle`, `src/PR/tengine/onscrn.c:2599`-`2668`) is gated by
`TUROK_GBI_DL`.

The bar needed **no new machinery**: it is the same two-tile `G_CC_MULTIBIT_ALPHA` pair the font
uses (`src/PR/tengine/geometry.h:102-104`), so it rides the existing two-unit stager —
`onfont_tex2` (`onscrn.c:3530`) for the texture pair, `s_on16_tex1` (`onscrn.c:326`) for the
pending tile 1, `on16_stage_uv(..., u1)` (`onscrn.c:3594`) for the clipped-left rect.

**★ The iter-95 failure ("the folded quad is FLAT at ~40 across all 108 px") was NOT a defect of
the fold. It was a missing STATE HALF.** `COnScreen__DrawBarGraphic` re-sets
`gDPSetPrimColor(0,0, 139,78,59, 255)` and `gDPSetEnvColor(0,0, 193,172,106, opacity)`
(`onscrn.c:2627`-`2634`) but had never published them to the native latches
(`s_on16_prim`/`s_on16_env`, `onscrn.c:281`/`:221`), so a staged bar inherited whatever
`COnScreen__Init16BitDraw` left behind — `on16_env(255,255,255,opacity)`
(`onscrn.c:3897`) — i.e. a **white** `(ENV-PRIM)*TEXEL1+PRIM` ramp instead of PRIM→ENV. Latching
the bar's own pair (`onscrn.c:2575`-`2576`) fixes it with no other change; this is the same class as
`p5-options-c-the-gate-carries-a-missing-state-half-and-the-file-local-latch-is-the-seam.md`
(the emit and the latch are one act).

**Which block is which tile is not a guess.** `_gDPLoadTextureBlock_4b` takes the TMEM address as
its 4th argument (`lib/ultralib/include/PR/gbi.h:3762`): the first call parks `BarGradient` at
TMEM 256, the manual `gDPSetTile(…, tmem 256, tile 1, …)` (`onscrn.c:2611`) re-declares tile 1 on
that same address, and the second load (the plain `gDPLoadTextureBlock_4b`, TMEM 0) lands
`GradientOverlay` in tile 0. Fast3D indexes loaded images **by TMEM address**
(`rdp.loaded_texture[tmem]`, `port/fast3d/gfx_pc.cpp:1384`), so the reference's TEXEL0 is
`GradientOverlay` (the coverage / alpha row) and TEXEL1 is `BarGradient` (the rgb ramp) — exactly
the `onfont_tex2(GradientOverlay, BarGradient, …)` argument order.

## Evidence

* Staged: `TUROK_NATIVE=all TUROK_WARP=6000` frame 120,
  `TUROK_NATIVE_HUDLOG=20000` logs `[hud] tex=104 px=(107,31 108x9)` — one **stable** texture id
  across the fade-in, i.e. the content-keyed two-unit cache answers every frame (no per-frame
  create). Geometrically the rect matches the reference's own numbers: `BOSS_XPOS+11 = 107`,
  `BOSS_YPOS+15 = 31`, `width = 108*pos = 108`, `BAR_HEIGHT 9`.
* **Pixel-identical to the draw it replaces**: same binary, `TUROK_NATIVE=all` with the bar staged
  vs `TUROK_NATIVE=all TUROK_NATIVE_FONT=0` (bar left on the GBI texrect) → `AE 0` on `w6000`
  frame 120, full frame. (The two-unit glyph path was already pixel-identical, iter 104, so the
  frame agrees end to end.)
* Default-build parity unchanged: reference (`TUROK_NATIVE=0`) vs native (`=all`) on `w6000`
  frame 120 → `AE 33749`, `mae 0.048/255`, matching the recorded `0.05` in
  `docs/gbi-free/ab/AB-REPORT.md`.
* **Gate neutrality** (`TUROK_GBI_DL=1` vs `=0`, both `TUROK_NATIVE=all`, same frame):
  * `w0`: `AE 0`, `mae 0`.
  * `w6000`: `AE 65029`, `mae 0.070/255`, `max_delta 1/255` (PAE 257 in ImageMagick Q16),
    visible coverage at >10/255 = **0 px**. It is a global ±1 LSB rounding difference spread over
    24 % of the frame (`bbox 640x452+0+0`), so it is **not** the bar — the bar is drawn by the
    staged path in *both* arms. Recorded as an open, imperceptible residual of emits gated in
    earlier iterations (prime suspect: `tengine.c:1492`'s colour/alpha dither pair); it passes the
    acceptance gate (`mae ≤ 2`, visible coverage ≤ 0.5 %) either way.
* `tools/ralph_emu_check.sh --shot` on the 3DS target: see PROGRESS (verdict recorded there).

## Applies to

* P5 (this seam), S10, and any Fast3D→native port with an N64 **two-tile** `MULTIBIT_ALPHA` bar:
  the two-unit stager written for glyphs is the general transport, and the bar's TMEM-256 / TMEM-0
  tile split is expressed by the `_gDPLoadTextureBlock_4b` TMEM argument, not by the load order.
* The generalizable lesson (state half): **staging a draw requires publishing every DL value the
  folded material reads — not just the texture.** A previous attempt at this exact bar measured
  "the fold runs but the ramp is flat" for 200 iterations because only the texture half existed.

## Implications

* The GBI 2-D layer is now **complete**: every `COnScreen__*` texrect/fill consumer is staged, so
  `CGeometry__SetCombineMode`'s emit (`src/PR/tengine/geometry.c:216`, un-gated in iter 303
  precisely because this bar survived) and `COnScreen__Init16BitDraw`'s
  `G_TF_POINT`/`G_TP_NONE`/`G_CYC_2CYCLE` emits (`onscrn.c:3904`-`3921`) are the next deletable
  group — they existed only for this texrect. Reproduce for that step:
  `TUROK_GBI_DL=1` vs `=0` on `TUROK_NATIVE=all` must stay `AE 0` on `walk6000` (the iter-303
  regression scene), `w0` and `pause`.
* Fast3D's unlink (the rest of P5) is now blocked only by the 3-D GBI draws the earlier
  classifications deferred, not by the 2-D layer.
