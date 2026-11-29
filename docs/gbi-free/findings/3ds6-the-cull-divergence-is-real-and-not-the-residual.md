---
title: "3DS-6 — the back-face cull was never measured, and measuring it retires it (plus the durable A/B metric)"
type: finding
status: accepted
created: 2026-11-29
updated: 2026-11-29
source: session
iteration: 133
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, cull, parity, metric-integrity, 3ds-6]
---

# 3DS-6 — the cull divergence is real, measurable, and NOT the residual

**Box NOT ticked.** The residual is unchanged: `warp 2000`, frame 300, native arm vs Fast3D reference is
`mae 6.0475 / bad_pct 27.3927 % / 98 max_delta` — byte-identical to iter 132's pair (verified `cmp`). What this
iteration added is the *retirement of a named candidate with an arm instead of an argument*, and a metric tool
that makes every future 3DS-6 number reproducible from the artifacts.

> Heading numbering: the ledger numbers the commit (`iter 131` = `f04a84b`), and the preceding PROGRESS heading
> carried that commit's number as "Iter 132". This note uses the next ledger number and does not re-use 132.

---

## 1. The divergence was real: the reference draws strictly fewer triangles

`port/src/tgfx_gl.c:2540-2560` (PC leg, finding `p1-cull-back-is-published-and-never-consumed.md`) consumes the
mesh builder's `TGFX_MF_CULL_BACK` bit — published from the section's `MATERIAL_TWO_SIDED`
(`geometry.c:865-868`) — and enables `GL_CULL_FACE / GL_BACK / GL_CCW`. The Citro3D native arm told PICA
`GPU_CULL_NONE` for every draw, so every triangle the GBI drops was a real submitted pixel there.

**And the reason it was set to NONE had never been measured.** `tgfx_c3d.c`'s comment cited iter 127: *"mode 7
(cull relaxed, depth on) paints nothing; mode 8 (cull AND depth relaxed) paints the world ⇒ depth is the eraser,
cull is innocent."* But iter 128 then found the plan's depth compare was **inverted** (`GEQUAL` against a
FAR-cleared buffer) *and* the write mask was depth-only — under which **nothing paints whatever the cull says**.
Mode 7's blank frame is fully explained by the compare alone. Iter 128 recorded the cull as "unmeasured and stated
as such"; this iteration measures it.

## 2. What was added (one knob, three arms, no default change)

`turok.cfg natcull <0|1|2>` (`port/src/config.c`, default **0** = the shipped behaviour, so no earlier 3DS-6
number moves by accident):

| arm | plan's `cull` when the material carries `TGFX_MF_CULL_BACK` | means |
|---|---|---|
| 0 | `GPU_CULL_NONE` | shipped / everything measured so far |
| 1 | `GPU_CULL_BACK_CCW` | keeps CCW-appearing triangles |
| 2 | `GPU_CULL_FRONT_CCW` | keeps CW-appearing triangles (citro3d has no `BACK_CW`; it is the same rule spelled the other way) |

Both orientations are arms because PICA's window space need not share GL's post-y-flip winding convention — the
same reason `gfx_citro3d.cpp:3321` says "Fast3D handles winding" and leaves the GPU at NONE. The plan resolves the
mode; `c3d_mat_apply` already programs `C3D_CullFace` from `p->cull` with a change-dedup shadow, so replay stays
pure playback. Instrumented so an arm that changes nothing cannot be confused with an arm that never ran:

```
[tgfx3ds] natcull cc=12 mode=1 cull=2 (BACK face culled)      (debug 1, first 3)
[tgfx3ds] cullc f=10200 mode=1 culled=11 of 60 native draws    (per frame)
```

**11 of 60 world draws carry `TGFX_MF_CULL_BACK`** — the knob reaches a sixth of the frame, not a corner case.

## 3. The measurement: arm 1 is bit-identical, arm 2 is not

`warp 2000`, `capture_frame 300`, top panel 240×400, all `BOOT_OK`, `tools/ppm_ab.py` (`metric=max thresh=10`):

| pair | mae | bad_pct | identical |
|---|---|---|---|
| `natcull 1` vs `natcull 0` (B0) | **0.0000** | **0.0000 %** | **yes (`cmp`)** |
| `natcull 2` vs `natcull 0` | 12.0190 | 47.21 % | no |
| reference A vs `natcull 1` | 6.0475 | 27.3927 % | — (= B0's numbers exactly) |
| reference A vs `natcull 2` | 13.4556 | 47.97 % | no |

Two facts, and they need each other:

* **Arm 2 falsifies "the state never reached the GPU".** Keeping CW-appearing triangles changes half the frame
  (mae 12.0, `max_delta` 141) — so `C3D_CullFace` is effective and the cull really is being programmed.
* **Arm 1 falsifies "back faces are the residual".** Dropping the CCW-appearing triangles of 11 draws changes
  **not one byte**. Those triangles were already invisible under the depth test: Turok's `MATERIAL_TWO_SIDED==0`
  sections are closed, opaque, and front-first in submission order, so the faces the GBI removes are exactly the
  ones PICA was rejecting anyway.

⇒ **The cull divergence is real in the triangle count and null in the image.** It is a rasterization-cost
question, not a fidelity one. `GPU_CULL_BACK_CCW` is the orientation PICA treats as front (arm 2's damage proves
the other one is wrong), so `natcull 1` is the parity setting the hardware would want.

**Deliberately NOT flipped to default.** Mandarine's HLE is not a hardware oracle (iter 115's rule, the same one
that keeps `zero_cov` an assertion rather than a measurement), and getting the winding wrong on real silicon
removes the world's *front* faces — a failure mode this port has already produced once by accident. The safe
sequence is the one 3DS-6 has used every time: ship the arm default-off, flip it only after a hardware A/B. That
makes `natcull 1` a one-line change plus one `turok.cfg` edit, not a new investigation.

## 4. `tools/ppm_ab.py` — the metric definition now lives in the repo

Iterations 129, 130 and 132 each reported a `bad_pct` that could not be reproduced from their own artifacts,
because each was an ad-hoc script that did not survive into the tree. That is now a checked-in tool with **one
named definition per metric** and the definition printed next to the number:

* `mae` — mean |Δ| over all three channels. **This is the number every 3DS-6 verdict has actually rested on**; it
  reproduces to four decimals across boots (this iteration reproduced iter 132's `6.0475` exactly).
* `bad_pct` — requires `--metric {max,mean,sum,all}` and `--thresh`; `max`/10 is the PC gate's convention. Printed
  as `bad_pct … (metric=max thresh=10)`, so a quoted coverage figure can never again be definition-free.
* `diff_pct` — any 1-bit change, retained for continuity only; it was retired as a verdict metric in iters 58/60
  and is labelled "diagnostic only" in the output.
* `--cells N` — signed `(B − A)` mean-luma cell grid, the instrument that turned "border-shaped residual" into
  "one directional band" in iter 132. Reproduced here at 6×6: column `x∈[0,40]` reads `+3.7 … +8.5` while every
  other column reads ≈0 — the residual is a **narrow full-height strip on one edge**, unchanged by the cull arms.

## 5. What is left in the residual, minus what this retired

Retired with an arm: texture wrap (iter 130), the per-cmd viewport/scissor (iter 132), **back-face culling (this
iteration)**. Live candidates, narrowed by the signed shape being a *single* narrow edge strip:

1. **Per-vertex vs per-draw fog at grazing/far geometry.** The fog factor rides `PRIMARY.a` (per-vertex) whenever
   the material's alpha is unconsumed, else a per-draw averaged byte. A horizon-spanning strip is where a per-draw
   average is worst — and the strip is at the far edge of the view.
2. **Multi-stage TEV precision** for `cc=12/13` (the two >2-stage world combiners) vs `gfx_citro3d`'s decode of the
   same key. Both arms are approximations of the same formula; a difference in one folded constant shows up as a
   uniform tint over exactly the surfaces that use it.
3. **A draw that exists in one arm only** at the frame edge — e.g. the `S7` shadow decal, which is the other
   consumer of `tgfx_draw_mesh_mvp`, and the only native draw whose primitive is a static quad.

Candidate 1 is the cheapest to test next: the plan already records `fog` per draw and the `natdraw` line prints it,
so one boot with `debug 1` says whether the strip's draws are mode 1 or mode 2 draws. If they are mode 2, the
per-draw factor is the strip, and the fix is the same "reduce at record time, but per-SPAN not per-draw" refinement
the `perDrawFog` note in CLAUDE.md already anticipates.

## 6. Files

* `port/src/config.c` — `g_cfg_natcull`, the `natcull` parse and save lines.
* `port/src/tgfx_c3d.c` — the three-arm resolve in `c3d_plan_build` (with the iter-127 confounding recorded), the
  `natcull`/`cullc` instrumentation, the `s_cull_nr` tally.
* `tools/ppm_ab.py` — **new**, the durable metric tool (§4).
* `turok.cfg` (device, not tracked): `natcull 0` added, `native s1,s2,s3,s4,s5,s7`, `capture_frame 300` unchanged.
