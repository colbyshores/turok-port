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

## §5 (iter 288) — `textload.c` (S2): the emit block with NO decision half, and the deletion's own positive control

`src/PR/tengine/textload.c` — `CTextureLoader__LoadTexture` — is the **second conversion class**: unlike
`fx.c` there is no decision buried in the emit block, so the whole upload half can go. The engine's own
`loadBitmap || loadPalette` test (textload.c:388-391) is the decision, and it is *already* shared: it updates
the Fast3D cache statics (`rp_current_textureset`/`currentBitmap`/`currentPalette`/tile flags) for both arms
and triggers the native decode (`turokNativeDecodeTexture` under `g_turok_native & TGFX_SEAM_TEXTURE_USERS`,
textload.c:449-453). Everything from `tileU = …` down is emit-only: the per-format `gDPLoadTextureBlock*` /
`gDPSetTextureLUT` switch, the `detail`/`pDL` mip-map `gSPDisplayList` (MM16RGBA), the `else gDPPipeSync`, and
the trailing `gSPTexture(MultU, MultV, …)` tile scale. The native material derives its tile scale from the
**same** `MultU/MultV` the function receives (`geometry.c:842-853`), so gating the `gSPTexture` cannot change
a native draw. The `CIndexedSet__Destruct` calls stay ungated — they release views of a block that is still
the cache authority for both arms (PD-revision 4).

**The new trap this file exposed: a compile-time gate can absorb a closing brace.** The first cut put
`#if TUROK_GBI_DL` at the top of the emit half, which included the `}` closing `if (loadBitmap || loadPalette)`
(whose `{` is outside the `#if`) — so `TUROK_GBI_DL=1` compiled and `=0` failed with
`expected declaration or statement at end of input` at end of file. **Therefore both values of the gate must be
compiled, not just the default**; a one-value build proves nothing about the deletion. Converted shape: the
`#if` starts at the `switch`, closes after its `}`, and is reopened around each of the two later emit groups,
so every brace it spans is owned *inside* the gate.

**The verification, with the deletion as its own positive control.** Two binaries from the same tree
(`TUROK_OUT=/tmp/tr_dl1` with `TUROK_GBI_DL=1`, `/tmp/tr_dl0` with `=0`), `GFX=egl`, `TUROK_FPS=0
TUROK_TICK_FPS=0`, 640x480:

| arm | scene / frame | mae | AE (px) |
|---|---|---|---|
| `TUROK_NATIVE=all` | w0 @ 120 | **0.00** | **0** |
| `TUROK_NATIVE=all` | w6000 @ 120 | **0.00** | **0** |
| `TUROK_NATIVE=0` (control) | w0 @ 120 | **48.11** | — |

The native arm is byte-identical, i.e. the deletion is neutral *where the native path draws the textures*.
The third row is what makes that pair non-vacuous **without a debug tint**: run the arm the deletion actually
touches (`TUROK_NATIVE=0`) on both builds — gate 1 renders the textured world (362 KB PNG), gate 0 renders it
untextured (108 KB PNG), `mae 48.11`. So the emits were live before and are gone after, and the native arm's
`mae 0` is a genuine transfer of responsibility, not two copies of the same empty frame
(vault: `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`).
That is the cheapest positive control available for a *deletion* — cheaper than `fx.c`'s tint lever, because
deleting an emit already has a differential arm, and it needs no per-seam debug hook.

**Still open in this file (P5 acceptance's business, not this box):** the compile-time `Gfx` mip-map display
lists (`mip_map_dl`/`mip_map_detail2x2_dl`/… built with `gsSP*` at file scope) are now unreferenced data in a
`TUROK_GBI_DL=0` build, and `detail`/`pDL`/`tileU`/`tileV` are assigned-but-unused there (silent: the build
uses `-w`). Removing the static DLs is a separate deletion; leave them until the last file that could reference
them is converted.

Promoted to a pattern: `30-architecture/patterns/a-compile-time-deletion-must-be-compiled-at-both-values.md` (the brace trap + the two-claim deletion verification).

## §6 (iter 289) — `particle.c` (S8): the third conversion class — "an emit that is also an INPUT" — and the isolated-TU control that makes the deletion causally attributable

`src/PR/tengine/particle.c` (`CParticleSystem__Draw` + `CParticle__Draw`) is the third class, after
`fx.c` (emit + a DECISION half) and `textload.c` (pure emit). Here one *emit* is also an **input to the
native path**: `gSPMatrix(CParticle__GetOrientationMatrix)` at the top of `CParticle__Draw`
(`particle.c:2951`) writes the interpreter's live MP, and the S2 marker replays with that live MP
(`port/fast3d/gfx_pc.cpp` `case G_NOOP`: "replay it here with the interpreter's LIVE MP matrix"). Gating
it away would have left every particle at the *previous* object's matrix on **both** arms — a silent,
seam-wide transform bug that no compile error and no "does it render" check would catch. It is kept
ungated with a comment naming it the MVP authority; `gDPNoOpTag` (the marker itself) is likewise not an
emit. Everything else in the file is GBI-only and gated: the `CParticleSystem__Draw` prologue (pipe
sync / dithers / cycle type / `gSPClearGeometryMode`) and epilogue, and per particle
`gSPTextureL`/`gDPSetEnvColor`/`gSPVertex`/`gDPSetPrimColor`/`gSP2Triangles` — each of which the native
material recomputes from the same locals (`tex_scale_s/t` from `multU/multV`, `env` from `m_BlackColor`,
`prim` from `m_WhiteColor`+`alphaValues[i]`), which is *why* they are safely deletable. The two MATRIX
BUILDS inside the same prologue (`CQuatern__ToMatrix`/`CMtxF__RotateY` into `mf_particle_facescreen`)
are computations, not emits, and stay outside the `#if`.

**The isolated-TU control (the reusable half).** The whole-tree `TUROK_GBI_DL=1` vs `=0` pair can only
prove "the accumulated deletion is neutral", not "THIS file's emits were live" — `textload.c` and `fx.c`
are already gated in both binaries. So the non-vacuity arm was built by recompiling **one TU** and
relinking: copy the `=1` object dir, recompile `particle.c` with `-DTUROK_GBI_DL=0`, relink `obj/*.o`.
That isolates the causal file exactly, with no new code.

Measured (`GFX=egl`, 640×480, `TUROK_FPS=0 TUROK_TICK_FPS=0`, scene `pflame` = `TUROK_WARP=6000`
frame 64, the S8-owning scene per `s8-particle-oracle-was-vacuous.md`):

| arm | comparison | mae | AE (px) | reading |
|---|---|---|---|---|
| `TUROK_NATIVE=all` | whole tree `=1` vs `=0` | **0.00** | **0** | the accumulated deletion is byte-identical where the native path draws |
| `TUROK_NATIVE=0` | particle.c-only `=1` vs `=0` | **0.99** | **55** | the emitted quads/texture painted 55 px in the reference — the emits were LIVE |
| `TUROK_NATIVE=all` | particle.c-only `=1` vs `=0` | **0.00** | **0** | the native particles are unaffected, as the gate intends |

**The trap that nearly manufactured a false pass.** The first isolated build compiled with
`-o /tmp/tr_iso/particle.o` while the link consumed `/tmp/tr_iso/obj/*.o`, so the relinked binary was
*byte-identical to the reference* and both arms reported `mae 0` — an "equivalence" between a binary and
itself. Rule: an isolated-TU arm must `cmp` its binary against the reference (must DIFFER) **before** its
numbers are read, and the rebuilt object must be written to the directory the link glob actually reads.
Same family as `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`,
one layer up: the instrument can quietly be the thing being measured. (Note also that the particle
census — `TUROK_NATIVE_DYNLOG=1 TUROK_NATIVE_DYNFRAME=64` — showed `cc=29` billboards at `wmin≈477` at
that frame, so the scene *did* stage particles; the ownership number still comes from the differential,
not the census.)

**Both gate values compile on both targets**, and the ARM `=0` object was compiled explicitly
(`make -f Makefile.3ds TUROK_GBI_DL=0 …` prints the line, then compile it by hand to `/tmp`) because the
3DS make keys objects by path, not by defines — a stale `.o` would otherwise hide a brace/structure error in
the `=0` arm. 3DS emu gate after the conversion: `BOOT_OK`.

## §7 (iter 290) — `map.c` (S11): the file whose MVP authority is a PROJECTION load, and the census that found a vacuous golden scene

`src/PR/tengine/map.c` is the fourth conversion class after `fx.c` (emit + decision), `textload.c` (pure emit)
and `particle.c` (an emit that is also an input). Its distinguishing feature: the map's two dynamic batches are
replayed at their NOOP markers under the interpreter's **live MP**, which for the automap is set by **three**
matrix loads in this file —

- `map.c:320` `gSPMatrix(&mtx_map, G_MTX_PROJECTION | LOAD | NOPUSH)` in `CEngineApp__DrawMap`;
- `map.c:642` `gSPMatrix(&mMap[even_odd], G_MTX_MODELVIEW | LOAD | NOPUSH)` in `DoDrawMap`;
- `map.c:1010` `gSPMatrix(&mIdent[even_odd], …)` — the compass scope, which is why `MapNativeFlush` is called
  twice (once per scope, `map.c:1007`/`1054`).

All three stay **ungated**. A `MODELVIEW` load is the same "emit that is also an INPUT" as particle.c's
orientation matrix; the `PROJECTION` load is the same hazard one level *up* — gate it and every map batch
replays under whatever projection the world left behind. Nothing in the native material compensates: the
material is fully self-describing (`MapNativeFlush` hard-codes `G_CC_SHADE__G_CC_SHADE` + the TEX_EDGE net
effect precisely *because* the map writes its DL by hand and the geometry.c mode cache says nothing about it).

What IS deleted: the `CEngineApp__DrawMap` prologue — `rspinit_dl`/`rdpinit_dl` display lists,
`gDPSetColorImage`, pipe sync, cycle type, `gDPSetRenderMode`/`gDPSetCombineMode`, the geometry-mode
clear/set, `gSPTexture(G_OFF)`, `gSPClipRatio` (`map.c:303-318`, now inside `#if TUROK_GBI_DL`) — and, at the
macro level, the two `gspL3DEX` emits:

```c
#if TUROK_GBI_DL
#define MAP_VTX(...)  do { if (!s_mapNativeOn) { gSPVertex(...); } } while (0)
#define MAP_LINE(...) do { if (s_mapNativeOn) { MapNativeVert(..); } else { gSPLine3D(...); } } while (0)
#else
#define MAP_VTX(...)  ((void)0)          /* the native accumulation is the only consumer */
#define MAP_LINE(...) do { if (s_mapNativeOn) { MapNativeVert(..); } } while (0)
#endif
```

`s_mapNativeOn` is deliberately **not** forced on in the `=0` build: with the native seam off there is then
no map renderer at all, which is a named hole with a visible consequence (see the measurement below), not a
silent Fast3D fallback that P5 acceptance would have to keep alive.

**Measurement (isolated-TU control, `GFX=egl`, 640×480, `TUROK_FPS=0 TUROK_TICK_FPS=0`, warp 0 frame 200,
`turok.cfg forcemap 1` so the automap is actually open):**

| arm | comparison | AE (px) | mae | bad_pct |
|---|---|---|---|---|
| `TUROK_NATIVE=0` | map.c gate1 vs gate0 — **positive control** | **2058** | **0.706** | 0.670 % |
| `TUROK_NATIVE=0` | gate0, map OFF vs map ON — *is anything left?* | **0** | 0.00 | 0 |
| `TUROK_NATIVE=all` | gate1 vs gate0 — **the gate** | **0** | **0.00** | 0 |
| `TUROK_NATIVE=all` | gate1, map OFF vs map ON (the seam owns pixels) | 2058 | 0.706 | 0.670 % |
| `TUROK_NATIVE=all` vs `=0` | S11 parity on a real map frame | 153740 | **0.722** | **0.0000** |

Read together: the GBI emits owned exactly 2058 px (0.67 % of the frame — the automap is a thin line overlay,
so a whole-frame `diff_pct` would have been a terrible detector of "was it live?"), deleting them removes
**all** of those pixels from the Fast3D arm, and the native arm is byte-identical. The last row is the parity
gate on a frame that really contains the map: `mae 0.722`, visible-coverage **0.0000 %** — PASS, and
indistinguishable from the map-OFF residual (0.722), i.e. the native map costs no residual of its own.

**Both gate values compile on both targets** (PC: whole-tree `TUROK_GBI_DL=0` links, `/tmp/tr_dl0/turok`; ARM:
`map.c` compiled by hand at `=0` and `=1`, 13456 vs 14404-byte objects, i.e. the gate really removes code).

**The trap this file exposed — a golden scene that does not contain the seam it names.** The `map` scene in
`tools/golden_capture.sh` is `map|200|240|TUROK_WARP=0 TUROK_FAKEINPUT=10` (walk 180 frames, then hold L). A
`TUROK_NATIVE_DYNFRAME=200` dynamic-draw census on that run stages **31** draws at frame 200 and **none of them
is a `TGFX_PRIM_LINES` batch** (every one is a particle/HUD `nv=4/6/18`); the same census with `forcemap 1`
shows the two map scopes (`nv=34` and `nv=12`, `tex=0`, `wmin=32` — the map's ortho `w=32`, not `w=1`) on every
frame. So the recorded `map` A/B row (`mae 0.82`) and the whole P4/S11 "map parity" claim were measuring the
**world**, not the automap — the same vacuity class as the S9 `verts=0` frames in §3, caught the same way (a
census, not a screenshot). The scene row needs re-pointing at a frame where the map is up; see
`the-golden-map-scene-does-not-contain-the-map.md`.

**Open in this file / next turns:** the 2-D leaves in `map.c` are already dead code (the `gDPSetScissor` and the
`gDPFillRectangle` backdrop block are commented out in the leak, `map.c:323-337`), so nothing else here emits.
Remaining files in the risk order from §1: `sun.c` (S12) → `pause.c` 2-D leaves → `onscrn.c` (S10) →
`geometry.c` (S2) → `tengine.c`/`scene.c` (S4/S5).

## §8 (iter 291) — `sun.c` (S12): the fifth conversion class — a block the PORT CAN NEVER REACH, proved by
reachability + codegen identity, where a pixel A/B would be vacuous by construction

`src/PR/tengine/sun.c` (`CSun__ReadZDepth`) carries the N64's z-readback: it points the RDP colour image at an
off-screen `pDest` (`m_DepthData`) and copies an 8x1 block of the z-buffer there with a `G_CYC_COPY`
`gSPTextureRectangle`, then restores the frame buffer (`sun.c:409-441`). On the port that block is
**unreachable twice over**:

- the S12 native arm returns before it (`sun.c:371-387`: `tgfx_native_seam(TGFX_SEAM_S12)` →
  `Sun__NativeOpacity()` CPU ray, "nothing is emitted into the display list");
- the Fast3D arm returns before it too (`sun.c:391-404`, `#ifdef PLATFORM_PORT`): Fast3D does not honour the
  colour-image redirect, so the N64 readback texrect lands in the REAL frame buffer as a black 8x1 rectangle at
  the top of the 4:3 band; the port instead marks the 8 depth samples far (`0xffff`) and returns.

So this file's conversion is **neutral by reachability**, and the honest instrument is not a capture but the two
checks that falsify the opposite claim:

| check | gate 1 | gate 0 | reading |
|---|---|---|---|
| `gcc -E sun.c` line count | 9532 | 9499 | 33 lines of GBI emit really disappear from the TU |
| PC object, `-O0` / `-O1` | 7392 B / 6752 B | 7392 B / 6752 B | codegen **identical** — the tail was already dead |
| ARM object, `-O2` (`arm-none-eabi-gcc`) | 7304 B | 7304 B | same on the real target |

The identical object sizes are the *prediction* of the reachability argument, not a null result: a compiler
cannot keep code after an unconditional `return` in the same block, so gating code that both port arms return
before cannot move a byte of codegen. That is also why **no pixel A/B was run** for this file — both arms of such
a pair would be identical for a reason unrelated to the gate, which is exactly the vacuity the vault warns about
(`30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`).
Reporting "mae 0" here would have been an instrument reading its own input.

**The gate still earns its keep** even for unreachable code: with `TUROK_GBI_DL=0` the port has no GBI text left
to accidentally resurrect (a future edit that re-enables the Fast3D readback would now have to add the emit back,
not just drop a `return`), and it is the only way to reach the end state of P5 — "Fast3D not linked into the 3DS
release build" — in which such a block would not even compile.

Kept outside the gate: `CTextureLoader__InvalidateTextureCache()` (`sun.c:441`) — a cache decision, not an emit
(the `textload.c`/`fx.c` rule). Kept ungated above it: `alignedX` / `pSunFrame->m_DepthPos` (state
`CSunFrameData__RDPComplete` reads on the N64 arm).

**Open in `sun.c`:** nothing else emits — the sun sprite / lens flare themselves are `COnScreen__*` draws
(`onscrn.c`, S10), converted separately. Remaining files in the §1 risk order: `pause.c` 2-D leaves →
`onscrn.c` (S10) → `geometry.c` (S2) → `tengine.c`/`scene.c` (S4/S5). ★ Note for `pause.c`:
`CPause__InitPolygon`/`CPause__DrawBar` (`pause.c:1619-1871`, the animated selection bar, also used by
`cheats.c:816`/`options.c:917`) has **no native transport** — `COnScreen__DrawBarGraphic` is listed as
"GBI, NOT staged" in `s10-solid-2d-fills-staged-and-the-text-parity-was-vacuous.md` — so a wholesale gate there
would delete visible pixels on the native arm. That file needs its S10 leaf transport FIRST (or an explicit,
documented hole); converting it blind would be the one mistake this whole series is written to prevent.
