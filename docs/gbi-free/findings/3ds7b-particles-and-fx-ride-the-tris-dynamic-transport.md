---
title: "3DS-7b: S8/S9 ride the S6 TRIS dynamic transport — enabling two capability bits is the whole code change, and a per-seam control is what attributes the pixels"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, citro3d, particles, fx, dynamic, 3ds-7b]
---
# 3DS-7b: S8/S9 ride the S6 TRIS dynamic transport

## Finding

On the Citro3D (3DS) backend, the particle (S8) and FX-swoosh (S9) seams needed **no new GPU
transport**. Both stage `TGFX_PRIM_TRIS` lists (`src/PR/tengine/particle.c:3030` — one 6-vertex
quad per particle; `src/PR/tengine/fx.c:847` — the swoosh ribbon, world-space after the CPU bake of
its per-rung matrices), which is exactly the shape 3DS-7a's `tgfx_draw_dyn_mvp` already accepts in
`port/src/tgfx_c3d.c`. So the entire code change is two capability cases in
`tgfx_native_seam_supported()` (`TGFX_SEAM_S8`, `TGFX_SEAM_S9`), plus the comment block that names
which transport each seam owes. Everything downstream — expansion into the 10-float VBO layout,
`c3d_native_stage_mat` freezing the plan at record time, the queued `NATF_WORLD` cmd replayed in DL
stream order and per eye, the game's own viewport/scissor, MIRROR wrap and the `tex_q` quantiser —
is inherited from the world/sky path unchanged.

The interesting half of this turn is the **measurement**, because the device leg has no
`tools/golden_ab.sh --mask` equivalent: `tools/ralph_3ds_ab.sh` always compares `native 0` (arm A)
against `native <mask>` (arm B), so one row answers "does the whole native path match the GBI",
not "did THIS seam draw". The seam is attributed with a **second run of the same scene with the
seam removed from the mask** (a control B): if the two B captures differ, the seam executed and
moved pixels; if they are byte-identical the seam is inert (vault
`50-tooling/a-check-whose-threshold-is-orders-of-magnitude-from-its-value-is-unreachable-not-passing.md`
covers the adjacent trap: a lever whose input population is zero is not "neutral").

## Evidence

Device rows (`tools/ralph_3ds_ab.sh`, both arms `BOOT_OK`, capture 240x400 rotated, guest cfg
restored by the tool). Scene = the PC-leg oracle scenes' 3DS equivalents (`warp 6000`; the PC leg's
`particles` scene is vacuous for S8 — see `s8-particle-oracle-was-vacuous.md` — so the
seam-ownership scene `pflame` (frame 64) is used for S8, and `fx6000` (frame 190) for S9):

| scene | arm B mask | mae (A=native 0) | bad_pct | md5 B |
|---|---|---|---|---|
| pflame (w6000 f64) | `s1,s2,s3,s4,s5,s7,s8` | 16.7766 | 46.14 % | `1db11100` |
| pflame (w6000 f64) | `s1,s2,s3,s4,s5,s7` (control) | 13.5434 | 40.23 % | `cd0f233f` |
| fx6000 (w6000 f190) | `s1,s2,s3,s4,s5,s7,s9` | 15.3083 | 45.83 % | `aa6dc0ac` |

- **S8 executed, and it is attributable.** Control-B vs S8-B (same scene, same build, one mask
  bit): `mae 3.4190`, `bad_pct 7.26 %`, `max_delta 189`, and the two B md5s differ
  (`cd0f233f` vs `1db11100`). The delta is **spatially clustered**, not a frame-wide shading
  shift: a 20x20-cell residual map shows two blobs (capture cols ~180-240 / rows ~60-140 and cols
  ~0-60 / rows ~240-320, the second signed *positive*, the first *negative*) and every other cell is
  `mae < 1`. That shape is a handful of billboard draws painting/darkening their own patches, i.e.
  dynamic geometry entering the frame — not a global state change.
- **The S8 residual is far larger than the PC leg's** (`mae 1.13` on PC `particles`, `0.05` on
  `pflame`). That is expected on this backend: the device leg carries the whole parked 3DS-6
  material residual (its world-only arm B is `mae 6.09` at w2000) and a particle is a *translucent,
  per-vertex-alpha, depth-tested* draw, i.e. the blend/alpha/fog surfaces 3DS-6 has not closed. It is
  recorded, not chased here (3DS-6 is parked; its acceptance is not a prerequisite of 3DS-7b).
- **S9's row is recorded without attribution yet.** `mae 15.31` / `bad_pct 45.83 %` is A-vs-B for
  the whole native arm; a frame-190 control (mask without `s9`) was **not** run this turn, so "does
  the Campaigner ribbon own pixels in the 3DS capture at f190" is open. The code path is the same
  transport S8 has just been shown to execute, and `fx.c:847` stages TRIS over world-space verts, so
  the risk in the seam is shape-independent — but per the loop's own rule this must be measured, not
  asserted: see Implications.

## Applies to

- The Phase-3DS-7 transports (S8/S9 here, S10/S11/S13 next) and any port whose interpreter keeps a
  record/replay backend: **a new seam that stages the same primitive as an existing transport is a
  capability bit, not a renderer.** Check the staged prim/enum at the seam's own staging call before
  writing transport code.
- The measurement pattern generalizes to the 3DS leg of any A/B: on a backend where the tool can
  only toggle the *whole* native mask, a seam's contribution is isolated by a **control B run with
  the seam bit removed**, and "the two B md5s differ" is the execution evidence. A single A-vs-B row
  cannot attribute a seam — it measures the whole native path (vault
  `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`
  is the converse trap this avoids).

## Implications

1. **Next turn's cheapest verification:** run `tools/ralph_3ds_ab.sh --no-build --mask
   s1,s2,s3,s4,s5,s7 --set warp=6000 --set capture_frame=190` (the S9 control) and diff its B against
   `aa6dc0ac`. Also worth the same treatment: a `debug 1` boot with the S8 mask and a grep of
   `boot.log` for `[tgfx3ds] native dyn QUEUED` (its `nv`/`mat`/`cc` fields prove the staging call ran
   and show which combiner the particles carry) — the AB numbers already imply it, but a population
   line is the stronger record.
2. **The S8 pixel delta is a 3DS-6-material residual, not a transport bug** by construction (the
   transport is shared with the world, which is measured). If a future turn wants to close it, the
   levers are the parked 3DS-6 ones (blend/alpha/fog pre-multiply), not this seam.
3. S8's per-(texture,preset) batching remains open (spec row S8), on PC and 3DS alike: today one
   staged record + one replay per particle. That is a CPU win, not a parity one, and it belongs to
   the perf pass, not here.
4. Guest `turok.cfg` was restored by `tools/ralph_3ds_ab.sh` on every exit path; the guest's standing
   arm is still `native 0`, `warp 2000`, `capture_frame 300`.
