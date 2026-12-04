---
title: "P5: the native path's transform can be captured exactly — but NOT by a build-time mirror"
date: 2026-12-04
tags: [gbi-free, p5, modelview, native, transform, ordering]
---

# P5: the native path's transform can be captured exactly — but NOT by a build-time mirror

## What was tried

The native path's transform was made independent of the Fast3D interpreter's live
`rsp.MP_matrix` (gfx_pc.cpp's S2 G_NOOP handler). The plan was the one the vault prescribes:
the game mirrors each `gSPMatrix`/`gSPPopMatrix` into a HAL-side modelview stack, the native
draw captures the composed MP when it is STAGED, and the interpreter is no longer load-bearing
for the native renderer's transform.

The mirror was implemented as macros over the stock GBI calls (src/PR/tengine/defs.h), so the
GBI emission stays byte-identical — **verified**: the DL census (`TUROK_NATIVE_DLCOUNT=1`) is
identical before and after at both flag settings:

| build | cmds | words | opcode census |
|---|---|---|---|
| `TUROK_GBI_DL=0` | 492 | 984 | identical |
| `TUROK_GBI_DL=1` | 890 | 1780 | identical |

The captured MP was compared element-by-element against the interpreter's live MP at the S2
marker: **all 16 elements match exactly**, for every draw in the map scene (240 frames).

## Why it still failed the A/B

> ★★ CORRECTION (2026-12-04): the "ONE FRAME STALE" diagnosis below was **WRONG**. It came from
> a bad diagnostic — the modelview was dumped at REPLAY time (inside `tgfx_native_replay`), when the
> shadow stack had already moved on to the LAST matrix op, not at the draw's own position. The real
> causes were: the mirror could not see the POPs (so the native stack only ever grew and its
> DEPTH ran away from the interpreter's, putting the native path on a different LEVEL of the
> stack); an implicitly declared `sqrtf` (int return) truncating the coefficient root; and the
> interpreter's light-coefficient CACHE semantics (a PROJECTION op and a POP do not invalidate it).
> The MEASUREMENTS here remain valid — the DL is byte-identical and the captured MP matches
> element-for-element — but the DIAGNOSIS does not. See
> `p5-the-native-path-owns-its-modelview-lights-and-lookat-fed-by-the-walk.md`.

The A/B (`tools/golden_ab.sh --mask all`) went from 16/16 PASS to 0/16 PASS. The cause is NOT the
transform: the modelview the native path holds at the draw differs from the interpreter's by
exactly ONE FRAME:

```
[MV] idx=1 int = 0.5000 0.0000 0.0000 0.0000 | ... | 5.8794 4.9081 9.4407 1.0000
[MV] idx=1 nat = 0.5013 0.0000 0.0000 0.0000 | ... | -6.4927 34.9227 17.6542 1.0000
```

## ★ THE ROOT CAUSE — the RSP READS MATRIX CONTENTS AT WALK TIME

`gSPMatrix(pkt, m, p)` is a **MOVEWORD**: it carries the matrix's ADDRESS, not its value. The RSP
copies the matrix bytes out of that address **when the display list is walked**, not when the
command was emitted. The game's matrix is rebuilt every frame (`CGameStaticInstance__Draw`
recomputes `m_mOrientation` per instance per frame), so the bytes at that address CHANGE between
the build and the walk.

A build-time mirror therefore captures the value as of the BUILD; the interpreter reads the value
as of the WALK. They differ by a frame's worth of world motion — and the native draw lands in the
wrong place. That is why the captured MP still matched (both stacks were fed the same ops in the
same order) but the world was wrong.

★ This is the vault's ordering rule, applied to matrix DATA rather than to draw ORDER:
`30-architecture/patterns/the-command-stream-is-the-ordering-authority.md` — "the command stream is
the ordering authority... Replacing it — not removing emitters — is the migration." A mirror that
copies a VALUE at emit time is exactly the "removing emitters" failure: the value's freshness is
part of the ordering.

## What the fix must be

The native path needs its own ORDERED COMMAND STREAM, replayed in DL order, carrying the matrix
OPS (address + flags) rather than the matrix values:

```
native stream:  MATRIX(addr, flags) | POP | MATRIX(addr, flags) | ... | DRAW(idx)
```

At the S2 marker the native path replays the stream's matrix ops into its own modelview stack —
reading each matrix's CONTENTS at that moment, exactly as the RSP does — and then draws. That
makes the native path independent of the interpreter for its transform AND reproduces the RSP's
timing.

## Also measured (and reusable)

- The N64 `Light_t` is **12 bytes**, not the 16 a 4-byte-aligned compiler would pick, and
  `Ambient_t` is 8. The display list carries the RSP's layout, so reading the block with the
  host's idea of the struct size reads the WRONG bytes for the second light. Measured with a
  sizeof probe, not assumed.
- The light block is read BY ADDRESS by the RSP (a MOVEWORD), so the game's light — updated DURING
  the frame by `CScene__SetupRealTimeLight` / `CEngineApp__UpdateSpiritMode` — must be read at the
  same point the RSP reads it, not copied at the light-set site. A copy captures a STALE light.
- The `Light_t` direction is at byte offset 8 of the record; `LookAt` is TWO `Light_t`s (x at byte
  8, y at byte 20).
- The light coefficients are `normalize(transpose(modelview) * (dir / 127))` — the interpreter's
  `calculate_normal_dir` (gfx_pc.cpp:1611-1615). The transpose is why the direction is dotted with
  the modelview's ROWS.
- The RSP's modelview stack base is level 1 and its CONTENT survives across frames
  (`gfx_sp_reset` sets the size to 1, not the value); a POP is floored at the base.
- `gSPMatrix`/`gSPPopMatrix`/`gSPSetLights1`/`gSPLookAt` use their `pkt` argument MORE THAN ONCE,
  so the display-list cursor advances by the number of WORDS the macro emits. A mirror macro must
  NOT hoist the pointer into a local — that advances it by one and silently corrupts the display
  list.

## Census of what is left to remove

`tools/gbi_census.sh` (new) counts the GBI commands each game TU still emits, from the
PREPROCESSED text at a given flag. At `TUROK_GBI_DL=0`:

- **zero GBI draw commands** survive anywhere in the game source (no vertex/triangle/texrect);
- the only surviving draws are **4 fill-rects** in tengine.c (the letterbox 2-px correction and the
  pen-and-ink cheat mode) — they are CLEAR operations, not geometry;
- everything else that survives is STATE (render mode, geometry mode, cycle type, texture filter,
  pipe sync, prim colour, fog) plus the 15 `gDPNoOpTag` native markers.

`tools/gbi_sites.py` (new) names the source lines whose GBI calls are NOT behind a
`#if TUROK_GBI_DL` gate — i.e. the sites still to convert.

## Files

- `tools/gbi_census.sh` — the per-TU GBI command census (the P5 finish-line metric).
- `tools/gbi_sites.py` — the per-line inventory of ungated GBI call sites.
- `tools/check_gbi_flags.sh` — asserts the F3DEX `G_MTX_*` values a mirror would decode, so a GBI
  variant change cannot silently desync it.

## Vault notes applied

- `30-architecture/patterns/the-command-stream-is-the-ordering-authority.md` — the ordering
  authority is the command stream; replace the transport, don't remove emitters.
- `30-architecture/patterns/deleting-an-interpreter-is-a-compile-time-gate-per-file.md` — the
  finish line is a COUNT per file, measured on the preprocessed text.
- `30-architecture/patterns/a-batched-interpreter-must-be-flushed-at-the-seam-before-a-direct-draw.md`
  — the seam is where the state changes hands over.
