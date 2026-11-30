---
title: "3DS-6 — the engine-side texture-change stream is identical on both arms, so the arms draw the same content and the 36-vs-28 gap was an instrument artefact"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 171
confidence: high
project: turok
tags: [gbi-free, 3ds, parity, census, 3ds-6, retraction, measurement]
---

# 3DS-6 — same content, and the "different populations" reading is retracted

**Box NOT ticked** (no rendering change; the `mae 6.0475` residual is untouched). This is the named NEXT of
[`3ds6-the-uploaded-texel-bytes-and-the-pica-lane-are-identical.md`](3ds6-the-uploaded-texel-bytes-and-the-pica-lane-are-identical.md)
§4: census the **texture-change event itself** at the engine cache, which is code both arms run, to decide
between (i) "the native path creates at the same events" and (ii) "the arms draw different sections". The
answer is (i), and it is stronger than (i): **the two arms walk a byte-identical event sequence, frame for
frame**, so the §4 reading — that the arms do not agree on which world textures are live — was the two
arm-specific censuses counting different populations, not a scene-content difference.

## 1. The instrument — one line, in the one place both arms execute

`[gbitex]` at [`src/PR/tengine/textload.c:393`](../../../src/PR/tengine/textload.c) (block) /
[`:431-441`](../../../src/PR/tengine/textload.c) (print): the tail of `CTextureLoader__LoadTexture`'s
`if (loadBitmap || loadPalette)` branch, i.e. **on the engine's own decision**, before the `PLATFORM_PORT`
native-decode call. That decision is arm-independent — the reference arm reaches it to feed the display
list, the native arm to feed `tgfx_tex_create` (`[nattx]`, [`port/src/tgfx_c3d.c:923`](../../../port/src/tgfx_c3d.c))
— whereas `[gbitx]` ([`port/fast3d/gfx_citro3d.cpp:1567`](../../../port/fast3d/gfx_citro3d.cpp)) fires only
when Fast3D's own source-address texture cache misses at DRAW time. Those two populations cannot be compared,
which is the whole of §4's gap.

The line carries:

- `i=` the event index (unbounded, so the two runs are comparable by index and not only by count);
- `tok=` a hash of what identifies the texture **portably** — format, `m_WidthShift`/`m_HeightShift`,
  `nBitmap`/`nPalette` **index**, the two `load*` bits, and the first 4 bytes of the bitmap and palette blocks.
  The texture-set POINTER is deliberately excluded: cart addresses differ between arms;
- `h=` a cumulative FNV over every token so far, so **one** mismatched token shifts every later line and a
  divergence is located by index rather than inferred from a count.

Volume is bounded (every event for `i<64`, then every 8th) because the 3DS writes boot.log by
open/close-per-line: an unbounded per-event log would change the timing the capture depends on.

## 2. The measurement — one frame-locked pair, `warp 2000`, `capture_frame 300`

Same `build_3ds/turok.3dsx`, only `turok.cfg native` changed; the guest cfg was copied before any arm was set
and restored byte-for-byte after (`md5 2f7c616b…` before and after). Both arms reproduce the standing
capture md5s, which is the proof the census is render-inert:

| arm | `native` | PPM md5 | `[gbitex]` lines |
|---|---|---|---|
| A (reference) | `0` | `d1faf4ce184ad37ca05fdeff03834481` | 807 |
| B (native) | `s1,s2,s3,s4,s5,s7` | `9a9100fa63e0bcd313c47465b5ca1a13` | 751 |

**Every one of B's 751 lines is equal to A's line at the same position — token and running hash.** (A's
remaining 56 lines are the post-capture tail; see §3.) So the cumulative hash agrees at 751 checkpoints, not
just at the end: nothing was skipped early and re-joined later.

The frame-locked version of the same comparison uses the port's own `MEM frame=N` heartbeat (`memlog 1`):

| frame | A `i=` | B `i=` |
|---|---|---|
| 0 | 46 | 46 |
| 60 | 1120 | 1120 |
| 120 | 2200 | 2200 |
| 180 | 3280 | 3280 |
| 240 | 4360 | 4360 |

Identical at all five heartbeats — ~18 texture changes per frame in both arms, from the same sections in the
same order. The arms draw the same content.

## 3. Why the totals differ, and why that is not a result

A logged 56 more lines than B *after* B's last event. `capture_frame 300` writes the PPM and the process
keeps running until the harness kills it, so the number of events after the capture is a wall-clock
property of the run, not of the arm: A's log is 881 lines total against B's 4733 (B's per-frame native
`[nattx]`/seam lines dominate), and the two runs were not killed at the same game frame. Any conclusion
drawn from a *total* in this family is therefore drawn from post-capture noise; the frame-locked heartbeat
row above is the comparison that means something. This is the same trap as iter 170's first attempt
(arms stopped at frames 60 and 61), one level down: locking the captured frame does not lock the *end* of
the run.

## 4. What this closes, and what it re-opens

**Closed / retracted.** iter 170 §4's "the two arms do not agree on which world textures are live — a
scene-content parity question, not a shading one" is **withdrawn**. Its 36-vs-28 distinct-content gap is
fully accounted for by (a) the native census counting engine events and the reference census counting
Fast3D uploads (which are a subset: a Fast3D texture-cache hit uploads nothing, and a section drawn natively
never reaches Fast3D at all, so arm B's own `[gbitx]` sees only the sections still on the interpreter), and
(b) the unbounded post-capture tail. The 3DS-6 residual therefore continues to be measured on **the same
scene in both arms**, i.e. the `mae 6.0475` is a shading residual after all — the sampler family stays
exonerated (iter 170 §4) and the previously-retired lanes stay retired.

**Re-opened:** nothing about the texture population. What the run does add is a population number for the
shading work: **~18 texture changes per frame at `warp 2000`**, so a per-draw shade/const/fog lever's
*screen* effect must be read against roughly that many distinct material states per frame, not against the
"26-45 of 60 draws" figure iter 134 derived from the draw census (a different denominator — draws with a
native mesh vs texture-change events).

## 5. Process notes

- The census is diagnostic-only: it reads `pFormat`/`pBitmap`/`pPalette` **before** the decode call and
  writes nothing. The standing PPM md5s reproducing (`d1faf4ce…`, `9a9100fa…`) is the inertness proof.
- Both arms were run with `tools/ralph_emu_check.sh --no-build --capture-out`; each run's `boot.log` was
  copied out immediately after it finished, because the log is per-arm state and the next arm truncates it.
- Two build gates: PC `tools/build_port.sh` green, `make -f Makefile.3ds` green (both before any device run).
- ★ A `void *` (`pBitmap`, `pPalette`) cannot be indexed in C: the first build failed on
  `pBitmap[i2]` and needed an explicit `(const unsigned char *)` cast. Cheap, but it is why the PC compile
  gate runs before the device pair.

## 6. Lesson

**When two instruments disagree about a population, the first question is whether they instrument the same
event — not which one is right.** `[nattx]` (create at the engine's event) and `[gbitx]` (upload at the
interpreter's draw) are two different counters over two different sets by construction; comparing their
counts manufactured a scene-mismatch hypothesis that one line in the shared code refutes. The reusable half:
put the census at the **deciding** code (here `loadBitmap || loadPalette`), make the token portable
(no pointers), keep a **cumulative** hash so order information survives compaction, and compare at
**frame-locked** checkpoints — because "the capture is at frame N" does not mean "the run ended at frame N".
