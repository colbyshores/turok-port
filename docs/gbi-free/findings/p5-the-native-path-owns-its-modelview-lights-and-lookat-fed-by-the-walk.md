---
title: "P5: the native path owns its modelview, lights and lookat — fed by the WALK, not by a mirror"
date: 2026-12-04
tags: [gbi-free, p5, native, modelview, lighting, ordering, oracle, fast3d]
---

# P5: the native path owns its modelview, lights and lookat — fed by the WALK, not by a mirror

## What landed

The native renderer no longer reads the Fast3D interpreter's live state at the S2 marker. It keeps
its **own** modelview stack, light records and lookat axes, fed by the **same display-list walk**
that drives the interpreter, at the same moment. The native draw composes its MVP from that stack
and publishes its own light state.

Verified: the per-draw state oracle reports **PASS on every aligned draw (46 707)**, the pixel A/B
is **16/16 PASS**, and the clean 3DS native build still passes `tools/check_no_fast3d.sh`.

## ★ WHY THE FEED IS THE WALK — two MEASURED reasons

1. **`gSPMatrix` is a MOVEWORD that carries the matrix's ADDRESS.** The RSP copies the matrix's
   bytes out of that address **when the display list is walked**, not when the command was emitted.
   The game rebuilds its matrices every frame (`CGameStaticInstance__Draw` recomputes
   `m_mOrientation` per instance per frame), so an emit-time copy can be a frame stale.

2. **The game's display lists are NESTED.** A section's own display list carries its `gSPMatrix`
   commands, and the interpreter applies them when it descends into that list. A call-site mirror in
   the game's own code **never sees them**: measured, a build-time mirror diverged from the
   interpreter on **62 % of the draws**.

A mirror also cannot see the POPs, so the native stack only ever grew; its depth ran away from the
interpreter's, the native path's modelview became a **different level** of the stack, and the world
drew with the wrong transform. The per-draw oracle names that directly (`mvd`); a pixel diff could
only say "wrong".

## ★ THE INTERPRETER'S OWN SEMANTICS, REPRODUCED EXACTLY

The light coefficients are **cached** and invalidated by exactly the events the interpreter
invalidates them on (`lights_changed`, gfx_pc.cpp:1828-1834):

| event | invalidates the coefficients? | why |
|---|---|---|
| MODELVIEW LOAD/MUL | **yes** | the interpreter sets `lights_changed` in the MODELVIEW branch |
| **PROJECTION LOAD/MUL** | **no** | the interpreter sets the flag ONLY in the MODELVIEW branch |
| **POPMTX** | **no** | `gfx_sp_pop_matrix` does not set the flag — so the coefficients stay keyed to the modelview from BEFORE the pop |
| NUMLIGHT word | **yes** | the interpreter sets it there |
| lookat MOVEMEM | **yes** | the interpreter sets it there |

Getting the POP case wrong made **10 of 45 093 draws** disagree — the group that follows a pop.
Getting the PROJECTION case wrong would disagree on every draw after a projection op.

## ★ `sqrtf` IS `__builtin_sqrtf` HERE

`port/src/tgfx_common.c` deliberately does **not** include `<math.h>` (its own header note warns:
an implicitly declared float function becomes `int f()` and returns garbage — the `fabsf`/`fmodf`
lesson). The first version of this code called `sqrtf`, so the root was **truncated to an int** and
every light coefficient came out as inf/NaN. The builtin is the same IEEE single-precision sqrt the
interpreter's `sqrtf` performs, with no header and no implicit declaration.

## ★ THE INTERPRETER STILL PUBLISHES ITS OWN LIGHT STATE

Suppressing the interpreter's publication broke the **reference arm**: the Fast3D arm
(`TUROK_NATIVE=0`) draws from the interpreter's state, so every pixel differed because the
*reference* rendered unlit. The two publications coexist — the interpreter's for the Fast3D draws,
the native's for the native draw — and they carry the same values (the per-draw oracle asserts it,
field by field).

## ★ THE ORACLE HAD TO BE FIXED BEFORE IT COULD BE TRUSTED

`tools/state_trace_diff.py` compares the two arms' per-draw state field by field. Three defects
in the oracle itself produced **false confidence**:

1. **It compared the source with itself.** The single-file mode built both sides from the same
   combined dictionary, so one side's entries overwrote the other's (they share the `(frame, draw)`
   key) and the comparison reported PASS. It now splits by the `src` tag.
2. **It reported the SOURCE's local arrays, not what the draw is drawn with.** The native line now
   reads the **backend's** state (`tgfx_get_published_state`), because a draw is submitted against
   the backend's state.
3. **NaN != NaN** flagged every NaN field as a difference; and the vector fields are
   comma-separated lists, so a whole-field float parse fell back to string equality and flagged
   every vector field.

★ An oracle that cannot fail is worse than no oracle: it would have certified the broken build.

## ★ CORRECTION to the earlier finding

`p5-the-native-transform-captures-exactly-but-a-build-time-mirror-reads-stale-matrices.md` concluded
that the native path's modelview was "ONE FRAME STALE". **That conclusion was wrong**, and it came
from a bad diagnostic: the modelview was dumped at **replay** time (inside `tgfx_native_replay`),
when the shadow stack had already moved on to the LAST matrix op — not at the draw's own position.
The real causes were the missing POP feed, the truncated `sqrtf`, and the coefficient-cache
semantics. The earlier finding's MEASUREMENTS (the DL is byte-identical; the captured MP matches
element-for-element) remain valid; its DIAGNOSIS does not.

## What is left

The native path still takes these from the interpreter's publication at the marker (they are not
matrix-derived, and the native path does not own them yet):

- the fog colour / mul / offset;
- `geom_fog`, `draw_fog`, `cycle_2cyc` (the three combiner facts);
- the depth state (test / update / compare / special / ZMODE);
- the X-aspect triple.

Until those are published natively, the interpreter's state-only walker still has to run, so
Fast3D is still linked. The next step is to publish them natively (each has a natural source: the
DL's own state words, which the native path can read from the same walk), then move the state-only
walker into the port and unlink Fast3D entirely.

## Files

- `port/src/tgfx_common.c` — the native modelview stack, the light/lookat records, the coefficient
  cache, and the per-draw capture.
- `port/fast3d/gfx_pc.cpp` — the walk feeds (matrix, pop, reset, num-lights, light, lookat) and the
  native publication at the marker.
- `port/include/turok_gfx.h` — the native-walk API.
- `port/src/tgfx_gl.c`, `port/src/tgfx_c3d.c` — `tgfx_get_published_state`, so the oracle reports
  what the draw is drawn with.
- `tools/state_trace_diff.py` — the oracle.

## Vault notes applied

- `30-architecture/patterns/the-command-stream-is-the-ordering-authority.md` — the ordering
  authority is the command stream; replace the transport, don't remove emitters.
- `30-architecture/patterns/a-deletable-emit-needs-a-published-state-half-not-just-a-reader.md` — a
  native path that reconstructs GPU state must have a single, exported, write-through state source.
- `30-architecture/patterns/deleting-an-interpreter-is-a-compile-time-gate-per-file.md` — the finish
  line is a COUNT, measured on the preprocessed text.
- `30-architecture/patterns/census-resident-state-against-the-deleting-macro.md` — a deletion claim
  needs both the symbol intersection AND the residency map.
