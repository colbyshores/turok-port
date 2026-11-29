---
title: "S8 particles ride the S2 dynamic marker transport — and the golden scenes cannot see them (far-plane depth rejection)"
type: finding
status: active
created: 2026-08-06
updated: 2026-08-06
source: ralph
confidence: medium
project: turok
tags: [finding, gbi-free]
---
# S8 particles ride the S2 dynamic marker transport — and the golden scenes cannot see them

## Finding

`CParticle__Draw` now draws each particle through the **same dynamic arm of the S2 marker protocol the
S6 sky fan uses** (`tgfx_native_stage_dyn` + a `gDPNoOpTag` marker) instead of `gSPVertex`/`gSP2Triangles`,
behind `TUROK_NATIVE & TGFX_SEAM_S8`. No new transport was needed: a particle is exactly the sky fan's
shape — a constant 4-vertex quad under a per-particle model matrix — so the seam cost one consumer.

Two structural facts make it cheap and faithful:

1. **The quad is constant.** `particle_vtxs[4]` (`src/PR/tengine/particle.c:574`, filled at `:876`) is
   `ob = ±1`, `tc = 0` or `64<<7`, built once at construct time. Only the *orientation matrix* and the
   texture/prim/env state change per particle, so nothing needs a dynamic VBO of varying geometry.
2. **The matrix arrives for free.** The draw is `gSPMatrix(LOAD|NOPUSH)` immediately before the quad
   (`particle.c:2926`), and the marker handler replays with the interpreter's **live `rsp.MP_matrix`**
   (`port/fast3d/gfx_pc.cpp:3188`) — a `G_MTX_LOAD` is materialised eagerly at `gfx_pc.cpp:1417`, so the
   native draw gets exactly the orientation matrix the GBI path would have used. This is the S3/S5 free
   ride documented in [s3-s5-subsumed-by-marker-protocol.md](s3-s5-subsumed-by-marker-protocol.md).

**And the verification result is honest but weak: the A/B is byte-identical, not because the seam is
proven, but because the golden scenes' particles own no visible pixels.** `w0`, `w2000` and `w6000`
(native `s8` vs `native 0`) all report `diff_pct 0.0000 / max_delta 0.00 / mae 0.00`. `TUROK_NATIVE_DYNLOG=1`
shows the draws happening (below), with `zw = 0.99989..0.99990` — i.e. the quads sit within 1e-4 of the
far plane, where the world has already written closer depth and `ZMODE_INTER` (`LEQUAL`) rejects them in
BOTH arms. So the scene set cannot falsify the seam; a capture where a particle provably owns pixels is
still needed (see Implications).

## Evidence

- Sample `[dyn]` line at warp 0 (fire-pit sparkles), capture frame 120:
  `nv=6 tex=117 32x32 texA=0..255 shadeA=255..255 cc=29 rm=13 fl=000000c0 env=10,65,120,255
  depth=1,0,1,0,2 blend=1 opaque=0 ndc=(0.50..0.51, -0.28..-0.27) wmin=2984.585 zw=(0.999895..0.999895)`
  — 6 verts, `combine 29` = `G_CC_ROB_PSEUDOCOLOR_PRIMALPHA`, `render 13` = `G_RM_ZB_CLD_SURF`, env =
  the effect's `m_BlackColor` (the CI4_IA `gDPSetEnvColor` at `particle.c:2874`), a 2-pixel on-screen box
  at the far plane.
- `w6000` stages 12–26 particles/frame per capture window with distinct env colours
  (`224,186,31` / `248,102,140` / `248,140,24` / …), i.e. the seam is exercised broadly, not just once.
- A/B (`tools/golden_ab.sh --mask s8 --only w0,w2000 --no-build`, EGL 640x480, frame 120): both
  `PASS` at `diff_pct 0.0000`.
- Ad-hoc paired captures, same binary, `TUROK_FAKEINPUT=6` (fire) and `TUROK_FAKEINPUT=7` (patrol) at
  warps 0 and 6000: `compare -metric AE` = 0 and `MAE` = 0 for every pair.

## Applies to

S8 (this seam), and by reuse S9 (`fx.c` swooshes are the same shape: per-strip matrix + dynamic verts)
and S11 (line strips). Cross-project: any Fast3D→native port that keeps the interpreter as the ordering
authority — the pattern this rides is the vault's
`30-architecture/patterns/gbi-interpreter-native-gpu-mapping-seams.md` Seam 1 (NOOP-marker
record/replay bridge). Two vault patterns were applied deliberately:

- `30-architecture/patterns/a-per-subject-check-consumed-at-its-first-marker-misreads-a-subject-rendered-twice-per-frame.md`
  — **particles are the canonical "rendered twice per frame" subject**: `PARTICLE_BEHAVIOR_CROSSFADE`
  sets `nUseFrames = 2` and the loop emits TWO quads for ONE particle, with two textures and two alphas
  (`particle.c:2693` sets `nUseFrames = 2`; the loop at `:2966-3041` emits one quad per anim frame). Our instrument is keyed per STAGED DRAW, never per particle id, so neither
  draw is dropped or double-consumed. Any census or batching keyed on `CParticle*` would misread this.
- `30-architecture/patterns/a-native-object-must-leave-the-state-its-display-list-left.md` — the draw is
  replayed mid-DL, so the interpreter's shared GL state is invalidated after it
  (`gfx_interp_state_invalidate()`, `gfx_pc.cpp:3191`).

## Implications

1. **The transport was already general; S8 needed only a consumer.** Do not build a second dynamic path
   for S9/S11 — call `tgfx_native_stage_dyn` and emit the tag. What is missing for S8's *own* row is
   **batching per (texture, preset)** (spec row S8: "batched per texture/preset"): today each particle is
   one staged record + one replay, which is no cheaper than the GBI path in CPU terms until the flock of
   same-texture particle draws collapses into one record.
2. **A "byte-identical A/B" is not a proof when the subject owns no pixels.** The measurement to demand
   next is a scene where a particle owns a *known* pixel: a close muzzle flash / impact spark / torch
   flame, or the same two arms with the particle pass forced in front (depth-test off for BOTH arms —
   a scene change applied to both, like `TUROK_FXFORCE`). Until then this seam is *structurally*
   faithful (same matrix, same texture, same combine/render ids, same prim/env, same quad winding) but
   not *observationally* verified.
3. **Winding/triangulation choice worth keeping:** the emit reproduces `gSP2Triangles(0,1,2, 2,3,0)` as
   six explicit verts rather than a 4-vertex triangle strip, because a strip's second triangle has the
   opposite winding — the same class of trap as the near-clip quad fan
   ([near-clip-quad-fan-triangle-list-alignment.md](near-clip-quad-fan-triangle-list-alignment.md)), but
   here it would show up as back-face culling, not as a missing half.
4. **3DS is unaffected by construction:** `tgfx_c3d.c` reports `tgfx_native_draw_supported() == 0`, so
   `particleNative` is always FALSE there and the GBI quad is emitted exactly as before.
