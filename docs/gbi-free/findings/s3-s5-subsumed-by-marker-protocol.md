---
title: "S3 node transforms and S5 scene orchestration need no separate seam — the S2 marker protocol already carries both (measured: 75–174 actor draws/frame go native)"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
related: ["30-architecture/patterns/gbi-interpreter-native-gpu-migration-seams.md", "10-projects/turok/findings/native-draw-seam.md", "10-projects/turok/findings/adversarial-draw-order-inversion.md", "10-projects/turok/findings/s4-viewport-scissor-mirror.md"]
---
# S3 node transforms and S5 scene orchestration need no separate seam — the S2 marker protocol already carries both

## Finding

`GBI_FREE_SPEC.md` files S3 (node transforms: `gSPMatrix`/`gSPPopMatrix` → `tgfx_*matrix`)
and S5 (scene orchestration / draw order) as independent seams, to be built after S2. They
are **already satisfied by the S2 marker protocol**, and building the HAL matrix mirror they
describe would be dead code:

1. **Every kind of geometry in Turok reaches the native draw through one function.**
   `CGeometry__DrawSection` (the S2 staging site, `src/PR/tengine/geometry.c:862`) is called
   from exactly one place — `CGeometry__DrawPart` (`geometry.c:845`) — and `DrawPart` is the
   single draw entry for **all three** instance classes:
   - world terrain / grid statics → `CGameStaticInstance__Draw` → top-level `DrawPart`
     (`src/PR/tengine/romstruc.c:2539`),
   - actors (enemies, devices, the player, **per skeleton node**) →
     `CGameObjectInstance__DoDraw` → `DrawPart` (`romstruc.c:10467`),
   - pickups / props / warp+door simples → `CGameSimpleInstance__Draw` → `DrawPart`
     (`romstruc.c:1749`, `:1754`).
   So S2's staging is not world-only; it covers the actor node hierarchy too.

2. **The node transform is already in the matrix the replay receives.** The marker is emitted
   *in place of* the section's `gSPDisplayList` (`geometry.c:1353` vs the `gDPNoOpTag` at
   `geometry.c:1345`), i.e. textually **inside** the caller's `G_MTX_MODELVIEW | G_MTX_MUL |
   G_MTX_PUSH` … `gSPPopMatrix` scope (`romstruc.c:10435-10497`) and inside the caller's sort
   order. The `G_NOOP` handler replays with `(const float *)rsp.MP_matrix`
   (`port/fast3d/gfx_pc.cpp:3188`), and `MP_matrix` is recomputed **eagerly at every G_MTX** —
   on both the push/mul path (`gfx_pc.cpp:1417`) and the pop path (`:1450`). It is *not* a
   lazily-materialised value like viewport/scissor (which is why S4 genuinely did need a
   mirror, `findings/s4-viewport-scissor-mirror.md`). Therefore the MP at the marker is exactly
   the matrix the interpreter would use to transform that section's own vertices.

3. **Draw order is preserved by construction, per triangle-batch** — after iter 20's
   `gfx_flush()` before `tgfx_native_replay()`, and only because of it
   (`findings/adversarial-draw-order-inversion.md`). The interpreter remains the ordering
   authority; the native path re-places each draw 1:1 into the stream.

## Evidence

Per-frame stage census, new `TUROK_NATIVE_STAGELOG=1` (`geometry.c`, `turokStageTally`), mask
`s1,s2`, 640x480, `TUROK_TICK_FPS=0 TUROK_FPS=0`, PC EGL, frame 60+:

| warp | world (static) | actor (DoDraw node) | simple instance | total staged/frame |
|---|---|---|---|---|
| 0    | 231 | **96**  | 15 | 321 |
| 2000 | 171 | **174** | 18 | 363 |
| 6000 | 54  | **51**  | 21 | 126 |

Actor geometry is 16–48 % of every level's native draws, so S3's path is exercised, not
theoretical. The totals also cross-validate two independent earlier censuses that were taken
with different instruments: warp 2000 = **363/frame** vs iter 15's "364 staged draws/frame",
warp 6000 = **126** vs iter 13's near-clip "12 straddle + 35 behind of 126".

Second corroboration: warp 6000 is the Campaigner boss arena; if node transforms were missing
or stale every actor part would collapse to the world origin and the frame would be dominated
by a giant smear. Measured A/B there is `mae 3.65 / max_delta 143`
(`docs/gbi-free/ab/AB-REPORT.md`), the same order as actor-free warp 0 (`4.46`) — i.e. no
outlier population anywhere in the actor path.

**Residual, kept honest:** the HAL *does* have a modelview stack (`tgfx_load_matrix` /
`mul` / `push` / `pop`, `port/include/turok_gfx.h:282-288`) and `CGameStaticInstance__Draw`
mirrors `m_mOrientation` into it under `TGFX_SEAM_S3` (`romstruc.c:2535`). **That mirror is
inert** — no backend consumes `s_mvstack` on the draw path, because the draw takes its MVP
from the interpreter's live `MP_matrix`. It is kept only as the seed for a future
C3D/stereo path that wants to build its own MVP without an interpreter in the loop (PD does
exactly that: `../perfect_dark/port/include/pdgfx_model.h`).

**Harness fact (cost 10 min this turn):** a stale `/tmp/.../turok` binary produced a
*self-consistent but wrong* census (21 distinct meshes, 21 draws/frame at warp 0, identical
numbers for warp 0 and warp 6000) — which reads exactly like "the world stopped staging" and
sent me chasing a non-existent staging bug. `tools/golden_ab.sh` warns about this; ad-hoc runs
do not. Rebuild before trusting any `*LOG` census.

## Applies to

S3, S5 of the Turok GBI-removal; the general seam inventory of any port using the NOOP-marker
record/replay bridge (vault
`30-architecture/patterns/gbi-interpreter-native-gpu-migration-seams.md` Seam 1). Perfect
Dark's equivalent is `pdgfx_model.h` + its own matrix stack, because PD's native path builds
MVP from game-fed model data rather than from a live interpreter replay — **the divergence is
the transport, not the semantics**: any port that replays *inside* the interpreter gets node
transforms for free and must not build a mirror; a port that batches or defers draws (PD,
gdx-3ds' retained lists) must.

## Implications

- Do not implement the spec's S3 matrix-mirror sub-step as a *draw* feed; there is nothing to
  feed. The S3 box closes on the census + the eager-MP argument.
- S5's "keep ordering" is satisfied by in-place markers + the iter-20 flush; its
  "make the opaque/transparent split explicit" is a **Phase 5** concern (it only matters when
  native draws own the frame instead of the interpreter), not Phase 2.
- Any future seam that adds a *deferred* native pass (batching, sorting, stereo second eye)
  breaks this free ride and will need the mirror — that is the tripwire to watch.
