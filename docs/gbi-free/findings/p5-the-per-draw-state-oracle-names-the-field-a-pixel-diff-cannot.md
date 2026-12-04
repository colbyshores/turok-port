---
title: "P5: the per-draw state oracle names the field a pixel diff cannot"
date: 2026-12-04
tags: [gbi-free, p5, native, state, oracle, statetrace, measurement]
---

# P5: the per-draw state oracle names the field a pixel diff cannot

## The problem this solves

The native path's state ownership is moving off the Fast3D interpreter (the interpreter's live
`rsp`/`rdp` at the S2 marker). The FIRST attempt at that migration — mirroring the game's
`gSPMatrix` calls into a HAL-side modelview stack at BUILD time — produced:

- a display list that was **byte-identical** to the reference (DL census: 492 cmds / 984 words at
  `TUROK_GBI_DL=0`, 890 / 1780 at `=1`, identical opcode censuses);
- a captured MP that matched the interpreter's live MP **element-for-element**, every draw;
- and an A/B that went **16/16 PASS → 0/16 PASS**.

The cause was a one-frame-stale modelview (see
`p5-the-native-transform-captures-exactly-but-a-build-time-mirror-reads-stale-matrices.md`): the
pixel diff said "wrong", and it took a long bisection to find that ONE field out of ~40 was off.

★ A pixel diff has a resolution of "the frame differs". A state diff has a resolution of "draw
412, field `mv`, these two values". The second one is a fix; the first one is a search.

## What was built

**`port/include/turok_statetrace.h` + `port/src/turok_statetrace.c`** — a per-draw GPU state
trace. At the S2 marker (gfx_pc.cpp), the interpreter's live state AT THAT DRAW is recorded: the
MP, the modelview and projection it is composed from, the light set (count, coefficients,
colours), the lookat axes, the fog (colour, mul, offset), the three combiner facts
(`geom_fog`, `draw_fog`, `cycle_2cyc`), the depth state (test/update/compare/special + ZMODE),
and the X-aspect triple.

The trace is OFF unless `TUROK_STATETRACE` names a file, so it costs nothing in a normal build.
`TUROK_STATETRACE_MAXLINES` caps it.

**`tools/state_trace_capture.sh`** — captures the REFERENCE oracle for the same scenes the pixel
A/B uses (the golden scene table), so the two compare the same frames. Output lands in
`docs/gbi-free/statetrace/<scene>.ref.txt` (gitignored — it is ~100 MB per scene and is DERIVED,
so a committed copy would be a stale second source of truth).

**`tools/state_trace_diff.py`** — compares two traces field-by-field and names the offending
field for each draw. With one trace it prints a field census.

## Why the trace is aligned by (frame, draw), not by line

The game's own state can diverge between runs in a late, time-dependent frame (the title/legal
animation). Two runs of the same scene differed from line 71643 of 72934 — a whole frame's worth
of draws, not a state bug. A line-aligned diff would then report every later draw as different
when only the frame itself moved. `gfx_start_frame` therefore advances a frame index, and the
diff aligns on (frame, draw).

## Measured

- The trace is **byte-identical across runs** for a fixed frame budget (46 536 draw records, two
  runs, `cmp` clean) — so it is a usable oracle.
- The diff tool catches the exact failure it was built for. Feeding it a deliberately
  one-frame-stale `mv`:
  ```
  RESULT: FAIL — 46410 of 46536 aligned draws differ
    differing fields (count of draws):
      mv                       46410
      frame=10 draw=108: mv
          mv  ref=0.5013275,...  nat=0.5,...
  ```
  One field named, 46 410 draws localised, with both values — the diagnostic the pixel A/B could
  not produce.

## Field set — and why each one is here

The set is exactly what the interpreter publishes at the marker, so a native implementation that
reproduces it reproduces the reference draw. `mv` and `prj` are kept SEPARATE from `mp` because
the light coefficients are derived from the MODELVIEW (the interpreter's `calculate_normal_dir`
dots the light direction with the modelview's ROWS) — a diff that only compared `mp` would miss a
modelview error whenever the projection happened to compensate.

## Verification

- `tools/golden_ab.sh --mask all` — 16/16 PASS with the trace facility in the tree (the trace is
  inert when `TUROK_STATETRACE` is unset).
- The clean 3DS native build still passes `tools/check_no_fast3d.sh`.

## Files

- `port/include/turok_statetrace.h` — the snapshot struct + the trace API.
- `port/src/turok_statetrace.c` — the writer.
- `tools/state_trace_capture.sh` — capture the reference oracle for the golden scenes.
- `tools/state_trace_diff.py` — the field-by-field diff.

## Vault notes applied

- `30-architecture/patterns/the-command-stream-is-the-ordering-authority.md` — the ordering
  authority is the command stream; replace the transport, don't remove emitters.
- `30-architecture/patterns/a-deletable-emit-needs-a-published-state-half-not-just-a-reader.md` —
  a native path that reconstructs GPU state must have a single, exported, write-through state
  source; this trace is the census of what that source must carry.
- `30-architecture/patterns/census-resident-state-against-the-deleting-macro.md` — a deletion
  claim needs both the symbol intersection AND the residency map.
