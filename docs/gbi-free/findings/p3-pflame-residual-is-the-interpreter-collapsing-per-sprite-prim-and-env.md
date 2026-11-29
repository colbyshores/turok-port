---
title: "P3/pflame residual: the reference collapses per-sprite PRIM *and* ENV into one per-flush value — the native per-particle draw is the N64-faithful arm, so this residual must not be 'fixed'"
type: finding
status: closed
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p3, s8, ab-parity, reference-artifact, divergence]
---
# P3/pflame: the residual is the *reference* losing per-sprite state

## 0. Summary

`pflame` (warp 6000, frame 64) is the S8 ownership scene and its residual (73 px, `max_delta` ~42,
`mae 0.05`) is **not a native-seam defect**. It is the Fast3D interpreter's own batching:
`sGfxSPTri1` accumulates triangles into one `buf_vbo` batch and reads `rdp.prim_color` / `rdp.env_color`
**at flush time**, so a flush that spans many particles (`gbiwatch`: `#2 flush tris=68`, one material
line, `prim=eff7e88c`) paints all 34 sprites with **one** PRIM and **one** ENV, while the native seam
stages one dyn draw per sprite carrying that sprite's own PRIM/ENV (`[dyn] f=64 … env=248,72,232,255`
then `env=115,248,110,255`, `env=149,248,99,255`, …).

On the N64 the RDP latches state **per triangle command**, so per-sprite PRIM/ENV is the correct
result. Parity here could only be bought by reproducing an interpreter bug. **P3 acceptance is
therefore closed on the PC leg with this recorded as a justified divergence**, and the real lever for
the residual class remains the perf one already named in the playbook: batch particles, do not chase
shading.

## 1. The measurements (all on one binary, `/tmp/turok_golden_build/turok`)

Re-measured this turn so the acceptance does not lean on an older report
(`tools/golden_ab.sh --only particles,pflame --mask all`, 640×480, same binary):

| scene | mae | bad_pct (>10/255) | max_delta | diff_pct | verdict |
|---|---|---|---|---|---|
| `particles` | 1.13 | 0.0000 % | 18.29 | 59.2887 % | PASS |
| `pflame` | **0.05** | **0.0010 %** | 41.88 | 11.4505 % | PASS |

Ownership (seam ablation, the iter-98 instrument — `TUROK_NATIVE=all` vs `all-minus-s8`, no new code):

| scene | mask | mae | bad_pct | max_delta | reading |
|---|---|---|---|---|---|
| `pflame` | all | 0.05 | 0.0010 % | **41.88** | S8 native owns the residual |
| `pflame` | all minus `s8` | 0.05 | **0.0000 %** | **2.00** | residual vanishes when S8 rides the GBI path |
| `particles` | all | 1.13 | 0.0000 % | 18.29 | — |
| `particles` | all minus `s8` | 1.13 | 0.0000 % | 18.29 | **identical → not falsifiable here** (iter-98 finding stands) |

The `pflame` pair is the whole story: with S8 on GBI, the scene is at `max_delta 2.00` / `0.0000 %`;
with S8 native it is `41.88` / `0.0010 %`. The delta is exactly the seam, and it is inside both gates.

## 2. Why the two arms must differ, from the code

* **PRIM/ENV are not per-vertex in the interpreter.** `grep -n 'prim_color' port/fast3d/gfx_pc.cpp`
  yields only the setter (`:2822-2827`), the combiner-input resolution (`:2291`, `:2304`) and the
  flush bookkeeping (`:335`, `:420`, plus the `:510` probe) — **nothing in `gfx_sp_tri1`'s
  `buf_vbo` packer** (`:2150-2266` pack position, uv, fog colour/factor only). The `Vtx` struct has no
  PRIM field either. So `g_gbiflush_prim` (`gfx_pc.cpp:420`) is by construction **one value per
  flush**, and a batch that spans 34 `gDPSetPrimColor`-ed sprites keeps only the last one.
* The same holds for ENV: the watched reference batch prints a single `env=` for all 68 tris, while
  the native dyn lines at the same frame carry five distinct `env=` values across five consecutive
  particles (`src/PR/tengine/particle.c:3015-3021` stages the per-particle colour into the material).
* The batch/flush boundary is *not* a state boundary for PRIM/ENV: `gfx_sp_tri1` flushes only on
  depth-mode, viewport/scissor and shader/combiner changes (`gfx_pc.cpp:1966-1988`, `:2025-2036`), so
  same-combiner particles coalesce.

Consequence: wherever two sprites of one batch overlap, the reference composites the **same** PRIM/ENV
twice, the native arm composites **two different** ones — the residual is confined to the dense overlap
region and is directional in neither arm's favour (iter-100 table: reference brighter at 6 of 7 sample
pixels).

## 3. What this means for the migration

1. **Do not "fix" this residual.** Matching it would mean publishing the last particle's PRIM/ENV onto
   the whole batch — i.e. porting an interpreter inaccuracy into the native path. The A/B gate exists to
   catch *seam* mistakes; a measured, code-explained reference artifact is a decision, not a failure.
2. **The real lever is batching** (already in the playbook): one dyn draw per particle is 34 draws where
   the interpreter issues 1. Since PRIM/ENV are per-draw uniforms in the HAL, batching cannot carry a
   per-sprite PRIM without a new per-vertex channel — so a batched draw would *reintroduce the same
   collapse deliberately*. This is a perf-vs-fidelity trade, to be made in Phase 6 with the number in
   hand (34 → 1 draws for one torch), not as a parity fix.
3. **The instrument gap iter-100 named stands, but is no longer on the critical path.**
   `TUROK_NATIVE_WATCH`'s `cover`/`uvfetch` still only sees mesh draws; that matters for the *next*
   staged-draw residual, not for this one, which is settled without coverage data.

## 4. 3DS leg (recorded BLOCKED, same treatment as P0.2 / P1's PROF leg)

Two independent reasons the hardware particle cases in `docs/3DS_PARTICLE_OPACITY_TODO.md` are not
reachable from the native path today, both verifiable in-tree without a device:

* **The native path cannot be armed on 3DS.** `tgfx_native_init` (`port/src/tgfx_common.c:63-97`) reads
  only `getenv("TUROK_NATIVE")`; 3DS has no environment, and no `turok.cfg` key feeds the mask
  (`grep -n native port/src/config.c` — only window/native-mode mentions). So `g_turok_native == 0` on
  hardware and every seam is inert by construction.
* **Even if it were armed, the staged-draw transport has no C3D backend.**
  `port/src/tgfx_c3d.c:371-377` stubs the whole dyn path (`tgfx_dyn_alloc` → NULL, `tgfx_dyn_draw` /
  `tgfx_draw_dyn_mvp` → no-ops), and S8/S9/S10/S11 all ride that transport
  (`particle.c:3030`, `fx.c:847`, `onscrn.c:3478/3577`, `map.c:518`). Arming S8 on 3DS today would blank
  particles rather than migrate them.

Therefore the shipped 3DS particle path **is** Fast3D, which already carries the PICA fix for exactly
those cases (`gfx_citro3d.cpp` `applyCmdState`: per-draw state dedup + the zero-coverage
`GREATER 0` alpha test, CLAUDE.md's Bug-C entry). The TODO's cases are unchanged by this migration, and
the workaround obligation is written next to the C3D stub in the playbook so it is not lost when the
dyn backend lands.

## Evidence

* `tools/golden_ab.sh --only particles,pflame --mask all` → `docs/gbi-free/ab/AB-REPORT.md`
  (particles 1.13/0.0000 %, pflame 0.05/0.0010 %, both PASS).
* `tools/golden_ab.sh --no-build --bin /tmp/turok_golden_build/turok --only pflame --mask
  s1,s2,s3,s4,s5,s6,s7,s9,s10,s11,s12,s13,s14` → `max_delta 2.00`, `bad_pct 0.0000 %`; the same for
  `particles` → identical to `--mask all` (vacuous there).
* `TUROK_GBI_WATCH=368,241 TUROK_GBI_WATCH_FRAME=64` (reference arm) →
  `#2 flush tris=68 … ccid=29 prim=eff7e88c` with a single material line.
* `TUROK_NATIVE=all TUROK_NATIVE_DYNLOG=1 TUROK_NATIVE_DYNFRAME=64` (native arm) → one `[dyn]` line per
  particle, `cc=29 rm=13` for all, `env=` different per particle
  (`248,72,232,255` / `115,248,110,255` / `149,248,99,255` / `56,248,129,255` / `37,248,136,255`).
* `port/fast3d/gfx_pc.cpp:2150-2266` (vbo packer: no PRIM/ENV), `:1966-1988`/`:2025-2036` (flush
  triggers), `:420` (`g_gbiflush_prim`, one per flush).

## Applies to

* P3 acceptance (closed this turn, PC leg) and S8 in `GBI_FREE_SPEC.md`.
* `docs/3DS_PARTICLE_OPACITY_TODO.md` — its cases are unaffected because the 3DS still renders particles
  through the Fast3D backend that carries the PICA workaround.
* Phase 6 perf — the 34-draws-per-torch number is a real target, with the fidelity trade named above.
* Any seam whose reference arm batches: **before treating an A/B residual as a seam bug, check whether
  the interpreter's own batching discards the state the native arm applies per draw.**
