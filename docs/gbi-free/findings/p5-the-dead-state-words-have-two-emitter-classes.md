---
title: "P5: the ten dead RDP state words have TWO emitter classes — live C sites (12 left) and STATIC display-list data (not gateable by a compile-time flag)"
type: finding
status: active
created: 2026-12-03
updated: 2026-12-03
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, census]
---
# P5: the ten dead state words have two emitter classes

## Finding

Iter 317's implication ordered the next deletion as "the *emitters* of those ten RDP state words". This turn
census'd those emitters and found the ordering is only **half**-achievable by a compile-time emit gate:

1. **Twelve live C emit sites survive `TUROK_GBI_DL=0`** — those are gateable, one file at a time.
2. **Three of the ten observed words come from STATIC `Gfx` arrays in `src/PR/tengine/dlists.c`**, reached
   through `gSPDisplayList`. A preprocessor gate cannot delete *data*: those are a separate deletion class
   (trim the array, or gate the `gSPDisplayList` that submits it), and one of those submissions is
   explicitly **not** gateable (see below).

### The method, and the method that failed

**Backtraces from the walker do not attribute emits.** The natural instrument — make
`gfx_dead_state_word()` (`port/fast3d/gfx_pc.cpp:61`, inside the `#if !TUROK_GBI_RASTER` block at `:56-69`) print a `backtrace()` under an env flag — was
implemented and run on the `=0` EGL build. All ten words yield the *same* stack below `gfx_run_dl`:
`gfx_run → turokGfxRun → osSpTaskStartGo → scSendCommand → CEngineApp__SendGraphicsTask →
CEngineApp__UpdateGAME`. That is correct and useless: the display list was **built earlier in the frame**
(`CEngineApp__SetupDraw`/`InitDisplayLists`) and the walker only *consumes* it. The producer of a word is
the builder, not the consumer, so the consumer's stack names the scheduler, never the emitter.

**The census that works is the preprocessor.** Preprocess every game TU with the exact `=0` flags
(`-DPLATFORM_PORT=1 -D_LANGUAGE_C=1 -D_MIPS_SZLONG=32 -DF3DEX_GBI -DN_MICRO -D_FINALROM -DNDEBUG
-DSHIP_IT -DTUROK_GBI_DL=0`, the build's include set and force-include) and scan the result for the
**shifted opcode constant** the GBI macros expand to — the F3DEX-1.x `gDP*` macros compile to
`_g->words.w0 = ((unsigned int)((0x<op>) …) << 24)`, so `(unsigned int)(0xed)` with a `words.w0` on the
same line is the emit. Line markers (`# <n> "<file>"`) give the exact source site. This is exhaustive for
live emitters and costs seconds — no build.

### Result: the live emitter set at `TUROK_GBI_DL=0` (12 sites, 6 files)

| opcode | word | live site(s) |
|---|---|---|
| `0xed` | `G_SETSCISSOR` | `src/PR/tengine/camera.c:1165` |
| `0xff` | `G_SETCIMG` | `src/PR/tengine/tengine.c:962`, `:992`, `:1078`, `:1119` |
| `0xf7` | `G_SETFILLCOLOR` | `src/PR/tengine/tengine.c:962`, `:992` (×3), `:1078` |
| `0xfa` | `G_SETPRIMCOLOR` | `src/PR/tengine/onscrn.c:2250`, `:3229`, `src/PR/tengine/geometry.c:1774`, `src/PR/tengine/tengine.c:1119` |
| `0xfd` | `G_SETTIMG` | `src/PR/tengine/onscrn.c:2674`, `:2979`, `:4055`, `src/PR/tengine/geometry.c:1774` |
| `0xf5` | `G_SETTILE` | `src/PR/tengine/onscrn.c:2674`, `:2979`, `:4055`, `src/PR/tengine/geometry.c:1774` |
| `0xf2` | `G_SETTILESIZE` | `src/PR/tengine/onscrn.c:2674`, `:2979`, `:4055`, `src/PR/tengine/geometry.c:1774` |
| `0xf3` | `G_LOADBLOCK` | `src/PR/tengine/onscrn.c:2674`, `:2979`, `:4055`, `src/PR/tengine/geometry.c:1774` |

`geometry.c:1774` is the S7 shadow decal's texture-block + prim colour (its native twin is a staged
`TGFX_MF_*` material, so the GBI half is pure emit). `onscrn.c:2250/2674/2979/3229/4055` are the HUD
text/box path's tile loads; `tengine.c:962..1119` are `CEngineApp__ClearBuffers` / `__ClearZBuffer`'s
colour-image redirect + fill colour + prim colour, i.e. the frame clear's **stream state** (the fill
*rects* were already gated in iter 301).

### Result: the STATIC emitter class (dlists.c)

Two of the ten observed words have **zero** live emit sites at `=0` — `0xfe G_SETZIMG` (none anywhere in
the game's C at all) and `0xed G_SETSCISSOR` only one — because they are baked into `Gfx` **arrays**:

- `src/PR/tengine/dlists.c:44` `gsDPSetScissor(G_SC_NON_INTERLACE, 0, 0, SCREEN_WD, SCREEN_HT)` and
  `:55` `gsDPSetDepthImage(zbuffer)` inside `rdpinit_dl` (`:40`), submitted by
  `gSPDisplayList(pThis->m_pDLP++, RDP_ADDRESS(rdpinit_dl))` at `src/PR/tengine/tengine.c:3245` and by
  `src/PR/tengine/map.c:322`;
- `src/PR/tengine/dlists.c:64-79` (`mip_map_dl`) and `:87-100` (`mip_map_mirror_dl`) — the tile-size ramp
  `gDPSetTile`/`gDPLoadBlock`/`gDPSetTileSize` (×7 per level set) — submitted from
  `src/PR/tengine/textload.c:586`/`:591`.

So the observed `f5/f3/f2` stream is *mostly data*: one `mip_map*_dl` submission emits seven
`SETTILE`/`SETTILESIZE` pairs, which is why the frame's word count (~110) is far larger than the 12 live
sites suggest.

**And `rdpinit_dl`'s submission is the one thing in this set that must NOT be gated blindly.**
`CEngineApp__InitDisplayLists` carries the pre-existing classification
(`src/PR/tengine/tengine.c:3227-3231`): `rspinit_dl`/`rdpinit_dl` are "the frame's INITIAL RSP/RDP state,
and the interpreter's state survives across frames", and `rspinit_dl` is where the `geometry_mode` bits the
native marker reads (`G_FOG`/`G_LIGHTING`) come from. `rdpinit_dl` alone is RDP-only and *is* dead at `=0`
(scissor, depth image, tiles, othermode_h pieces with no reader once `gfx_dp_*` is compiled out) — but the
two submissions sit one line apart, so a "gate the init DL" edit has to distinguish them by name, not by
the function.

## Evidence

- `port/fast3d/gfx_pc.cpp:38-69` — the build-gate block + `gfx_dead_state_word()` (the alarm whose
  emission list is being explained); the function body is `:61-68` and its `#if` starts at `:56`.
- `port/fast3d/gfx_pc.cpp:4294` — the frame-open block's call to `tgfx_frame_clear_apply()` (declared
  `:1441`, rationale comment `:4288`); the only place a `=0` frame still touches the interpreter for the clear.
- **Failed instrument (recorded so it is not retried)**: with `TUROK_DEADSTATE_BT=1` the ten alarms all
  print the identical stack `gfx_run_dl → gfx_run → turokGfxRun → osSpTaskStartGo → scSendCommand →
  CEngineApp__SendGraphicsTask → CEngineApp__UpdateGAME → CEngineApp__Main → main` — i.e. the consumer
  path, resolved with `addr2line -f -e /tmp/tu_g0/turok`; the emitters never appear.
- **The census** (this turn): 77/77 game TUs preprocessed at `=0`; opcode hits, per site, are the table
  above. Files with zero hits: everything else, including `tengine.c`'s `DrawGAME`/`DrawTITLE` bodies
  (their fills were gated earlier) and `romstruc.c` (its nine real emits are markers + `gSPMatrix` +
  lights).
- `src/PR/tengine/dlists.c:40`, `:44`, `:55`, `:61`, `:64-79`, `:87-100` — the static arrays.
- `src/PR/tengine/tengine.c:3245` and `src/PR/tengine/map.c:322` — the two `rdpinit_dl` submissions;
  `src/PR/tengine/textload.c:586`, `:591` — the `mip_map*_dl` submissions.
- `src/PR/tengine/camera.c:1134-1192` — the pre-existing camera classification this refines: the scissor
  was kept because *the interpreter still draws*; at `=0` it does not, so that justification expires with
  the rasteriser (which iter 316/317 removed).
- Verification of this turn's non-change: `port/fast3d/gfx_pc.cpp` was restored to `HEAD` after the
  instrument run (`git checkout`), so the `=1`/`=0` arms are byte-identical to iter 317's; the `=0` w0
  frame-120 capture taken before the instrument (`/tmp/a0_pre.png`, 307528 B, rc=0) is the baseline the
  next turn's emitter gate must reproduce exactly.

## Applies to

`P5 cleanup` — it *reorders* iter 317's "next deletion" list: gate the 12 live sites first (they are the
gateable half), then handle the static DLs as their own class (trim `mip_map*_dl` / `rdpinit_dl` or gate
their submissions by name), and never gate `rspinit_dl`. Generalizes to any port deleting a GBI
interpreter behind a build flag: **a display list has producers the consumer's stack cannot name**, and a
compile-time flag can only reach the ones written in C — the ones baked into `Gfx[]` arrays need a data
decision (keep/trim/compile-out) made explicitly.

## Implications

- The census method (preprocess every TU at the `=0` flags, grep the shifted opcode, read the line
  markers) is the cheap, exhaustive way to answer "what still emits X" for any opcode class — it replaces
  guessing from `grep gDPSet*`, which over-counts commented-out and `#if`-excluded sites and under-counts
  macro *expansions* (`gsDPSetColorImage` inside `gDPLoadTextureBlock` emits four words from one source
  line).
- The word count is not a site count: `camera.c`'s one scissor is one word per frame, while one
  `mip_map_dl` submission is ~15 words. Measure both before claiming a deletion is "the big one".
- Next steps, in order: (1) gate the frame-clear stream state in `tengine.c` (4 sites, 1 word class each,
  nothing at `=0` reads `rdp.color_image_address`/`fill_color`/`prim_color` once the rasteriser is gone);
  (2) gate the `onscrn.c`/`geometry.c` texture-block sites (their native twins are staged materials);
  (3) gate `camera.c`'s scissor at `=0` only (its justification was the interpreter's own draws);
  (4) then decide the static DLs by name.
