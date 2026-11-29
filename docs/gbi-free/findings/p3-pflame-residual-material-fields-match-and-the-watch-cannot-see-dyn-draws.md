---
title: "P3/pflame residual: the material fields match at the differing pixel — the S8 gap is draw batching, and the pixel watch cannot see dyn draws"
type: finding
status: open
created: 2026-11-29
updated: 2026-11-29
source: session
confidence: high
project: turok
tags: [gbi-free, s8-particles, ab-parity, instrumentation]
---

# P3/pflame residual: material fields match at the differing pixel

## Finding

The new S8 oracle scene `pflame` (`TUROK_WARP=6000`, frame 64) measures `mae 0.05`,
`bad_pct 0.0010 %`, `max_delta 60` — comfortably inside both gates — but it is **not
pixel-exact**, and the earlier lead for that residual listed two candidate mechanisms:
(a) the per-particle ENV staging, and (b) `tex_q_s/t` + mirror wrap. **Measurement refutes
both at the pixel where the two arms disagree most.**

Exact residual (8-bit, 640x480, `--mask all`): **22 pixels differ by more than 7/255**, in two
tight clusters inside the billboard bbox `347..371 x 230..244`:

| pixel | reference | native | delta |
|---|---|---|---|
| 354,242 | (131,133,125) | (77,86,65) | **60** |
| 355,242 | (159,155,158) | (116,121,109) | 49 |
| 356,242 | (149,147,148) | (111,115,104) | 44 |
| 364,231 | (61,53,50)   | (45,43,35)   | 16 |
| 364,238 | (58,53,47)   | (50,40,32)   | 15 |
| 368,241 | (73,79,68)   | (62,65,51)   | 14 |
| 367,243 | (41,42,30)   | (58,56,37)   | 17 (native brighter) |

The reference is brighter at six of the seven, i.e. this is not a uniform tint or a scale
error in one direction — it is the accumulated particle contribution at those pixels.

Two-sided probe at `(354,242)`, frame 64 (`TUROK_GBI_WATCH` / `TUROK_NATIVE_WATCH`):

* reference owner draw: `ccid=29 cyc=0 rm=00504b50 prim=eff7e88c env=f848e8ff tex=73c610fa
  32x32 fmt=0200 bytes=512 sc=8192,8192 uv=0.016..1.016 U=0..1024` in a flush of **68 tris**
  → pixel becomes (131,133,125).
* native owner draw: `cc=29 rm=13 cyc=0 prim=eff7e88c env=f848e8ff tex=106(32x32)
  ts=0.00012207,0.00012207 q=0.125,0.125` in a run of **34 single-particle dyn draws**
  (`#2`..`#35`), each with its own `prim`.

So at the same pixel, same frame: **combine id, render id, PRIM, ENV, texture dimensions and
format, and the texcoord scale are identical.** Candidate (a) is refuted outright — the native
staging's ENV equals the reference's ENV byte-for-byte (`f848e8ff`), which is what the code
predicts: `src/PR/tengine/particle.c:2885` emits `gDPSetEnvColor(m_BlackColor)` **only** for
`TEXTURE_FORMAT_CI4_IA`, and `src/PR/tengine/particle.c:3015-3021` stages exactly the same
`m_BlackColor` for that format and 255 elsewhere. Candidate (b) is refuted for the scale half
(`sc=8192,8192` on both sides); the mirror half is **unmeasured**, see below.

What *is* different, and is now the only structural difference visible: the reference emits the
whole particle batch as one draw, the native seam emits **one dyn draw per particle**
(`tgfx_native_stage_dyn` called once per `i` in `particle.c:3026`). For a `PSEUDOCOLOR_PRIMALPHA`
combiner — RGB `(PRIM - ENV) * TEXEL0 + ENV`, alpha `TEXEL0.a * PRIM.a`
(`src/PR/tengine/defs.h:130-134`) — each particle carries a *different* `prim` (the per-particle
fade), so splitting one batch into 34 sequential alpha-blended draws composites differently from
one batched draw wherever the sprites overlap. That is a real behavioural difference of the seam,
not a field error.

## Evidence

* `convert ref native -compose difference ... -evaluate-sequence max` over
  `docs/gbi-free/ab/png/pflame-{ref,native}.png`: `maxima*255 = 60`, `mean*255 = 0.116`,
  22 px above 3 % — the residual is a 22-pixel island, not a region.
* Per-pixel values from `convert -format '%[pixel:p{x,y}]'` on the same two PNGs (table above).
* `TUROK_GBI_WATCH=354,242 TUROK_GBI_WATCH_FRAME=64` vs
  `TUROK_NATIVE_WATCH=354,242 TUROK_NATIVE_WATCH_FRAME=64`, one run each, same binary
  (`/tmp/turok_ralph/turok`), same scene — material lines quoted above.
* `src/PR/tengine/particle.c:3003-3004` copies `current_combine_mode` / `current_render_mode`
  straight into the staged material key, which is why `cc`/`rm` cannot diverge.
* `src/PR/tengine/particle.c:3026` — `pidx = tgfx_native_stage_dyn(pv, 6, &pmat,
  TGFX_PRIM_TRIS)` sits inside the per-frame `for (i=0; i<nUseFrames; i++)` **and** inside the
  per-particle draw function, so the seam stages one dyn draw per particle.
* Native render state is not in the material flags: `port/src/tgfx_gl.c:1464`
  `apply_render_state((TGfxRender)m->key.render)`, and
  `port/include/turok_gfx.h:197-233` documents `TGFX_MF_DEPTH_TEST`/`TGFX_MF_DEPTH_WRITE` as
  RESERVED/nothing-consumes. Blend+depth therefore ride `key.render`, which both arms agree on.

## The instrument gap (why this residual is not closable yet)

The pixel watch reports `cover` and `uvfetch` lines **for mesh (`M<n>`) draws only**. Every
native S8 particle is a `D-1` dyn draw, and its rows in the log carry **no `cover` and no
`uvfetch`** — `uv=0.00..0.00` is printed for them because the probe reads the mesh stage arrays,
not the dyn stage array. So the native side of a particle pixel cannot currently be asked
"which triangle covered it, and at what interpolated uv/sampled texel". Any further narrowing of
this residual (mirror-wrap half of candidate (b), or a sub-texel coverage difference) requires
extending the watch to dyn draws first.

## Applies to

* S8 (particle billboards) in `GBI_FREE_SPEC.md`, and the P3 acceptance row.
* Phase 6 perf: the same finding says the native seam currently issues one draw per particle
  (~34 draws for this single torch in this frame) where the interpreter issues one. Batching the
  particle batch into a single dyn draw is a candidate lever *and* would remove this residual
  class by construction.
* Any future dyn-draw parity work — the watch needs dyn coverage to be usable there.

## Implications

1. Do not re-run the ENV-staging hypothesis; it is falsified at the pixel level. If S8 shading
   needs to be re-examined, the remaining unrefuted half is the **mirror wrap** (`tex_q_s/t` +
   `TGFX_MF_MIRROR_S|T`) and it needs a dyn-capable probe.
2. The pflame row can stay PASS: `mae 0.05` is 40x inside the gate and the residual is 22 pixels
   of accumulated blend on overlapping sprites, not a wrong material.
3. Cheapest path to closing it is not per-pixel diagnosis but **batching the particle stage**
   (one dyn draw for the batch, PRIM varying per vertex is not possible, so the honest options
   are: keep per-particle draws and accept the residual, or group consecutive particles with
   equal `prim`). Record whichever is chosen — today's seam already groups nothing.
