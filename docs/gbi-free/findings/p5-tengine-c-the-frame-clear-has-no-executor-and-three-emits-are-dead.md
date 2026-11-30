---
title: "P5 tengine.c: three emits are dead by reader-enumeration, and the frame clear turns out to have no executor at all"
type: finding
status: active
created: 2026-12-07
updated: 2026-12-07
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, tengine, frame-clear, state-authority]
---
# P5 `tengine.c`: 3 of its ~64 live emits are deletable, and the reason the other 61 stay is a missing call, not caution

## Finding

`src/PR/tengine/tengine.c` is the thirteenth and last file in the P5 series
(`grep -cE 'g[SD]P[A-Za-z0-9_]*\('` = 74 hits, **~64 live** — the other 10 are commented-out
lines). It has **four** classes, and only one of them is a deletion:

| class | count | verdict |
|---|---|---|
| provably **dead on every backend** | 3 | **GATED this turn** (`TUROK_GBI_DL`) |
| the **frame clear / z clear** | 25 | kept — **the native executor is never called** (see below) |
| **interpreter state authority** (fog, texture filter, init DLs, DL terminators) | 21 | kept — the interpreter's own draws, and the S2 marker, read them |
| **no native transport exists** (pen-and-ink cheat ×2, letterbox row fix) | 19 | kept — gating would delete the effect, not move it |

### 1. The three dead emits (gated)

* `CEngineApp__SetupSegments` — `gSPSegment(dlp, 0, 0x0)`. It writes `segmentPointers[0] = 0`
  (`port/fast3d/gfx_pc.cpp:2677`), which is already that array's initial value
  (`static uintptr_t segmentPointers[16];` at `gfx_pc.cpp:309`, zero-initialised), and **nothing
  else in the tree ever sets segment 0** (`grep -rn gSPSegment src/PR/tengine` matches this line
  alone; the other hits are the N64 SDK sample trees). `seg_addr`'s identity fall-through
  (`gfx_pc.cpp:3340`, `return (void *)w1;`) means a zeroed segment is also the *resolution*
  default. So the command neither loads nor clears anything; it is kept only because the N64's
  real RSP wants the physical-addressing declaration.
* `gDPSetColorDither(G_CD_MAGICSQ)` and `gDPSetAlphaDither(G_AD_NOTPATTERN)` in
  `CEngineApp__SetupDraw`. They write the `other_mode_h` **COLORDITHER** / **ALPHADITHER** fields
  (`lib/ultralib/include/PR/gbi.h:580` — "unsupported in HW 2.0" — and `:569`), and an exhaustive
  reader enumeration finds **no consumer**: every `other_mode_h` test in `port/` masks a different
  field — CYCLETYPE (bits 20-21), TEXTFILT (12-13), TEXTLUT (14-15), TEXTDETAIL (16-17),
  `G_TP_PERSP`, `G_TL_LOD` (`gfx_pc.cpp:1912,2068,2073,2174,2278,2283,2306,2410,2953-2956,3098,
  3234,3290-3292`) — and the interpreter's only "dither" hit is `G_AC_DITHER`
  (`gfx_pc.cpp:2067`), which is an ALPHACOMPARE value, not these fields. The native HAL has no
  dither input at all (`port/include/turok_gfx.h`).

### 2. ★ The frame clear has no executor — `tgfx_frame_clear_apply()` is dead code

`CEngineApp__ClearBuffers` records the clear **intent** into the HAL (`tgfx_set_frame_clear`,
`src/PR/tengine/tengine.c:1005`, gated on `TGFX_SEAM_S4`) and the two clear functions own 25 of the
file's emits. The instinct is that the recording makes the fill rects redundant — it does not,
because only **half** of the S4 seam exists:

    $ grep -rn tgfx_frame_clear_apply --include=*.c --include=*.cpp --include=*.h .
    port/include/turok_gfx.h:333                  (declaration)
    port/src/tgfx_c3d.c:341                       (definition)
    port/src/tgfx_gl.c:636                        (definition)

**No call site, in either backend.** So today the RDP fill rectangles in `CEngineApp__ClearBuffers`
(colour + z + letterbox bands) and in `CEngineApp__ClearZBuffer` (the mid-frame z reset the
first-person weapon depends on) are the *only* clear either arm performs. Compiling them out under
`TUROK_GBI_DL=0` would leave the native arm drawing onto an uncleared buffer — which is exactly
what a `TUROK_NATIVE=all` + `TUROK_GBI_DL=0` frame would show, and it is why they are classified
"kept" rather than "deletable". **This is a concrete, headless-verifiable P5-acceptance blocker:
the gate cannot be turned off until `tgfx_frame_clear_apply()` has a caller in the frame-open path.**

### 3. What the interpreter still reads (so it is not a mirror)

* fog — `gSPSetGeometryMode(G_FOG)` + `gSPFogPosition` + `gDPSetFogColor`
  (`tengine.c:1479`-`tengine.c:1485`): the S2 marker publishes them **from the interpreter's live
  state** (`port/fast3d/gfx_pc.cpp:3469` `tgfx_set_fog(fog, rsp.fog_mul, rsp.fog_offset)`;
  `:3488` `tgfx_set_geom_fog((rsp.geometry_mode & G_FOG) ? 1 : 0)`). There is no other path from
  `m_FogStart`/`m_FogColor` into the C3D fog LUT / TEV fog stage — gating them deletes the native
  fog's *input*.
* texture filter — `gDPSetTextureFilter(G_TF_BILERP)`: resolved per draw by the interpreter
  (`gfx_pc.cpp:2174,2283,2306`) for every section it still draws this frame, and snapshotted into
  the native material. It also deliberately inverts the HUD's `G_TF_POINT` convention
  (`gfx_pc.cpp:3041`).
* `CEngineApp__InitDisplayLists`' `rspinit_dl`/`rdpinit_dl` — `rsp`/`rdp` are file-scope statics in
  gfx_pc.cpp, so their state **survives across frames**: these two lists are what a frame starts
  from, including `geometry_mode` bits that `SetupDraw` does not re-assert wholesale.
* `gDPFullSync` + `gSPEndDisplayList` (both lists) — **structural**: the S2 marker that carries
  every native draw lives *in* this list, so the list still has to terminate for `gfx_run` to walk
  it. They leave only when the DL build itself leaves (the P5 acceptance step).

### 4. Emits with no transport to move to

* `CHEATFLAG_PENANDINKMODE` (`CEngineApp__DrawTITLE` **and** `CEngineApp__DrawGAME`): a 7-emit
  full-screen fill — blend colour white, `G_ZS_PRIM` at prim depth max, `G_RM_VISCVG` — i.e. the
  S13 *family* but not the S13 *transport*: `tgfx_native_stage_tint` stages a `CLD_SURF` alpha
  blend with no prim-depth/depth-source control, so this cannot ride it without a new `TGfxRender`
  preset. Today the interpreter is its transport at **every** `TUROK_NATIVE` mask.
* the letterbox row fix (`tengine.c:1143`): two 1px `XLU_SURF` + `G_CC_PRIMITIVE` black rows drawn
  *after* the HUD, to kill aliasing on the letterbox edge. Not the tint, not line prims.

## Evidence

- **Cross-build neutrality on the native arm (the decisive measurement).** Same scene, same binary
  config, `TUROK_NATIVE=all`, two builds differing *only* in `TUROK_GBI_DL`:
  `w0`, `pause`, `map`, `tint` → ImageMagick pixel signature **IDENTICAL, `mae = 0`** on all four
  (`GFX=egl`, 640x480, deterministic `TUROK_TICK_FPS=0 TUROK_FPS=0`, capture frame from the
  `tools/golden_capture.sh` table).
- **The gate is live, not a no-op.** The same two binaries on the **GBI** arm (`TUROK_NATIVE=0`)
  differ by `mae 32.6/255` on `w0` — and that number is *not* evidence about this file: it is the
  whole-tree gate removing the twelve previously converted files' emits as well, i.e. a
  structurally broken configuration by construction (the same trap documented in
  `docs/gbi-free/findings/p5-camera-c-frame-level-state-has-an-interpreter-side-reader.md`).
- **Code really leaves.** `.text`: PC `tengine.o` 39382 → 39048 B; ARM (`arm-none-eabi-gcc -O2`,
  `Makefile.3ds` flags) `tengine.o` 78052 → 77604 B.
- Both gate values compile and link on PC (`GFX=egl tools/build_port.sh`, rc=0 each) and the TU
  compiles on ARM both ways.
- Reader enumeration: `grep -rn 'G_MDSFT_COLORDITHER\|G_MDSFT_ALPHADITHER\|CD_MAGICSQ\|AD_NOTPATTERN' port/`
  → no hits; every `other_mode_h` consumer listed above masks another field.

## Applies to

Phase 5 (`P5 cleanup`), the `tengine.c` row — with the file's remaining work now *classified*
rather than "74 sites to look at". Generalizes to any emit-by-emit GBI removal:

1. **"Dead" has a cheap, decisive proof: enumerate the readers of the state field the emit
   writes.** `gSPSegment(0,0)` and the dithers are deletable because no consumer masks their bits
   — a stronger statement than "the native path doesn't use them".
2. **A recorded HAL intent is not an executed one.** Check for a *call site*, not a definition,
   before assuming a mirrored effect is redundant: `tgfx_frame_clear_apply()` exists twice and is
   called zero times, and that single missing call owns 25 emits in the last file of the series.
3. **Cross-build pixel identity at `TUROK_NATIVE=all` is a better control than per-file isolation**
   for a cumulative gate: it measures exactly the property P5 needs ("the whole native frame is
   unchanged by the deletion") without having to bisect which file moved which pixel.

## Implications

- `tengine.c`'s conversion is **complete as classified**: 3 emits gated, 61 kept with the reason
  recorded in-file next to each site, so the next reader does not re-derive it.
- The next P5 step is **not another file** (there are none left) — it is the DL build itself, and
  its prerequisites are now named: (a) wire `tgfx_frame_clear_apply()` into the frame open so the
  25 clear emits can go, (b) add a `TGfxRender` preset for the VISCVG pass and one for the 1px
  letterbox rows, (c) then delete `CEngineApp__BuildDispList`'s emits together with the two
  `gSPEndDisplayList` terminators and the S2 marker's carrier.
