---
title: "P5 romstruc.c: every one of its 9 real emits is the native marker's MP or light input — the matrix emit is not a duplicate of the native mirror, it is the transport"
type: finding
status: active
created: 2026-12-06
updated: 2026-12-06
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, romstruc, state-authority, matrix]
---
# P5 `romstruc.c`: 9 real emits, 0 deletable — and the reason is structural, not cautious

## Finding

`src/PR/tengine/romstruc.c` is the twelfth file in the P5 series and the first one whose **whole
draw-emit set is the native path's own input**. Its 24 `gS[PD]*` grep hits reduce to **9 live
emits** (the other 17 are inside the `#ifdef BOUNDS_HULKS` probe block at `romstruc.c:2426-2526`,
and `BOUNDS_HULKS` is commented out at `romstruc.c:51`):

| # | site | emit | role |
|---|---|---|---|
| 1 | `romstruc.c:1726` | `gSPMatrix(MODELVIEW, LOAD\|NOPUSH)` — simple-instance orientation | MP authority |
| 2 | `romstruc.c:8916` | `gSPMatrix(MODELVIEW, LOAD\|NOPUSH)` — animated-instance orientation | MP authority |
| 3 | `romstruc.c:9210` | `gSPSetLights1(glareLight)` — the FX glare light | light authority |
| 4 | `romstruc.c:9276` | `gSPSetLights1(thelight)` — the actor's own light | light authority |
| 5-8 | `romstruc.c:10435,10441,10453,10459` | `gSPMatrix(... LOAD/MUL, NOPUSH/PUSH)` — the `CGameObjectInstance__DoDraw` node matrix | MP authority |
| 9 | `romstruc.c:10497` | `gSPPopMatrix(MODELVIEW)` — the matching pop | MP authority |

The instinct from eleven earlier files ("the game computes the same matrix a few lines later and
mirrors it into the HAL, so the emit is a duplicate") is **wrong here, and it is wrong for a
source-level reason, not a hunch**: the native draw does not consume the HAL's matrix stack at all.
`port/include/turok_gfx.h:455` states the contract and `port/fast3d/gfx_pc.cpp:3524` implements it —
the `G_NOOP` marker calls `tgfx_native_replay(idx, (const float *)rsp.MP_matrix)`, i.e. **the native
draw transforms with the interpreter's LIVE MP**, and `tgfx_native_stage(TGfxMesh, const
TGfxMaterial *)` (`port/include/turok_gfx.h:544`) carries a mesh and a material and **no matrix**. So
the `gSPMatrix`/`gSPPopMatrix` emits are not a mirror of anything: they are the only thing that puts
the modelview where the native draw reads it. The two `gSPSetLights1` are the same story on the light
channel (`tgfx_native_set_lights`, `port/include/turok_gfx.h:558`, is called *by the interpreter*
from its live light state, which `gfx_pc.cpp` parses out of these very emits).

Measured, not argued (see Evidence): gating the 9 sites breaks the frame; gating either half of
them breaks it by the same amount, because each half independently destroys the same draw (the
first-person viewmodel); gating none of them — i.e. only the eleven already-converted files — is
pixel-exact.

## Evidence

Isolation A/B, `TUROK_NATIVE=all` (the native arm), w0 frame 120, 640x480 headless EGL, one binary
per gate configuration (`GFX=egl TUROK_OUT=/tmp/turok_ralph_g{0,1,…} tools/build_port.sh release`,
each rc=0):

| configuration | mae (0-255) | px differing | >10/255 | max_delta | `.text` of `romstruc.o` |
|---|---|---|---|---|---|
| gate 1 (all 9 live) | — reference — | — | — | — | 40139 |
| gate 0, all 9 gated | **0.79** | 8884 (2.89%) | 6663 (2.17%) | 158 | 39435 (−704 B) |
| gate 0, 4 orientation/lights gated | **0.79** | 8884 (2.89%) | 6663 (2.17%) | 158 | 39691 (−448 B) |
| gate 0, 5 `DoDraw` node matrices gated | **0.80** | 8914 (2.90%) | — | 158 | 39883 (−256 B) |
| **gate 0, romstruc untouched (11 files only)** | **0.0000** | **0** | **0** | **0** | 40139 |
| gate 0, all 9, `fxglare` scene | **2.05** | 8884 (2.89%) | 8671 (2.82%) | **227** | — |

- The **last-but-one row is the decisive control**: the eleven already-converted files' gates are
  still exactly neutral on the native arm (mae 0, AE 0) — so the 0.79 above is `romstruc.c`'s alone,
  and the earlier per-file conversions did not quietly become unstable.
- The three non-zero rows being *the same* (8884 px) is expected, not noise: the viewmodel is drawn
  through `CGameObjectInstance__Draw` → `DoDraw`, so removing the orientation emit **or** the node
  matrices leaves it untransformed; removing both does not double the broken area. `fxglare` only
  adds the light channel (max_delta 158 → 227), i.e. `gSPSetLights1` is authority too.
- Both gate values compile and link on PC (4 builds above, rc=0 each) and the gate really removes
  code from the object (table, last column).
- Reader proof, not just black-box: `port/fast3d/gfx_pc.cpp:3524` (marker → `tgfx_native_replay(idx,
  rsp.MP_matrix)`), `port/src/tgfx_common.c:862-903` (`tgfx_native_replay` forwards `mp` straight
  into `tgfx_draw_mesh_mvp` / `tgfx_draw_dyn_mvp`), `port/include/turok_gfx.h:544` (the staging
  record has no matrix field).

## Applies to

Phase 5 (`P5 cleanup`) — the `romstruc.c` row, which is now **classified rather than pending**, and
it fixes the ordering for the file that is left:

- The P5 remaining draw-emit set is now **`tengine.c` only** (74 grep sites), then the `Decompress`
  display-list build. `camera.c`'s four frame-level emits still cannot follow `tengine.c` until
  `tengine.c` is done (see `p5-camera-c-frame-level-state-has-an-interpreter-side-reader.md`), and
  neither can `romstruc.c`'s nine — nor `mantis.c`'s `gSPSetLights1`.
- **A `TUROK_GBI_DL=0` endgame therefore needs a transport change before those ten sites can go:**
  the staging record must carry its own MP (and the light set) so a native draw stops reading
  `rsp.MP_matrix`. Concretely: a per-draw MVP override on `tgfx_native_stage` (or a staged
  `load`/`mul`/`push`/`pop` record replayed in DL order), consumed at `tgfx_native_replay`
  (`port/src/tgfx_common.c:862`) instead of its `mp` argument. That is an S3 sub-step, measurable
  with the same gate-vs-gate A/B used here.
- Generalizes to any GBI-removal port that keeps the interpreter as the state machine while
  migrating draws: **a game-emitted matrix is the interpreter's MP, and the native draw inherits the
  interpreter's MP — so matrix emits are not "duplicated state to delete", they are the input
  channel.** The complementary claim (a native object must leave the state its display list left)
  is `30-architecture/patterns/a-native-object-must-leave-the-state-its-display-list-left.md`; this
  is the other direction of the same coupling and is written up as
  `30-architecture/patterns/a-native-draw-that-reads-the-interpreter-state-makes-the-emits-the-transport.md`.

## Implications

- Do **not** gate `romstruc.c`'s emits. All 9 stay; the file joins `mantis.c` in the
  "not gateable, it feeds the marker" class.
- The next P5 turn is `tengine.c` (74 sites) — the last emitting file, and the one that also owns
  the frame setup, so it must land before the `camera.c` frame-level four.
- Before (or with) `tengine.c`, land the MVP/light-in-the-record transport change; otherwise the
  remaining ~83 sites across `tengine.c`/`romstruc.c`/`camera.c`/`mantis.c` are all blocked by the
  same structural reason and P5 acceptance cannot be reached.
- Method note: when a per-file gate produces a *localized* residual (2-3% of the frame, mae < 1,
  max_delta ~150), that is a broken draw, not a shading drift — the whole-frame authority failures
  (`camera.c`'s 44.54) look completely different. Use the "gate none of this file" control build to
  prove the residual is the file's and not the earlier conversions'.
