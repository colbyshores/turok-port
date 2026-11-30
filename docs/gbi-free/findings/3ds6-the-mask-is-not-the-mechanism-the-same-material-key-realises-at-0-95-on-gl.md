---
title: "3DS-6 — the 3DS mask costs 0.95 mae on the validated GL leg, so the 6.05 is made by the Citro3D half and nowhere else"
type: finding
status: accepted
created: 2026-11-30
updated: 2026-11-30
source: session
iteration: 176
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, mask, 3ds-6, control]
---

# 3DS-6 — the mask is not the mechanism: the same seam set realises at 0.95 mae on GL

**Box NOT ticked.** The device residual is untouched and unchanged (`warp 2000`, frame 300, arm B
`native s1,s2,s3,s4,s5,s7`: `mae 6.0475 / bad_pct 27.3875 % / max_delta 98 / md5 B 9a9100fa`, the row
[`docs/gbi-free/ab/AB-3DS.md:12`](../ab/AB-3DS.md) has reproduced since iter 160). What this iteration did is run
**the control the standing programme never ran**: the 3DS leg is measured with a *seven-seam* mask while every PC
acceptance number in `ab/AB-REPORT.md` was taken with `--mask all`. If the un-migrated seams were the difference,
then 3DS-6 would be measuring the hole in the mask, not the native arm. They are not.

---

## 1. The question, and why it had to be asked before another lever

`3DS-6` compares two arms of the **same binary on the same device**:

| arm | what renders | who can be wrong |
|---|---|---|
| A (`native 0`) | every seam through Fast3D → `port/fast3d/gfx_citro3d.cpp` (the pre-existing 3DS renderer) | the reference |
| B (`native s1,s2,s3,s4,s5,s7`) | those seven seams through `port/src/tgfx_c3d.c`, **everything else still Fast3D** | the native arm |

Two structural confounds follow from the mask, and neither had ever been excluded:

1. **the seven seams might not be the whole frame** — S6/sky and S8-S14 stay on Fast3D in arm B, so a residual
   could be "the part of the frame the mask leaves alone";
2. **the frame is a MIX of both arms** — the standing frame is 32 native draws plus 8 Fast3D cmds
   (`docs/gbi-free/ab/AB-3DS.md`, the "Two manual boots" paragraph's `natfogref` line: "the world is the 32
   native draws and the Fast3D arm is left with 8 cmds") — so cross-arm state interaction is possible in principle.

Both are properties of the *mask*, not of PICA — so both are measurable on the PC leg, which runs the same mask
plumbing (`tools/golden_ab.sh:143` sets `TUROK_NATIVE="$mask"`), the same engine-side staging
([`src/PR/tengine/geometry.c:1515`](../../../src/PR/tengine/geometry.c) builds the `TGfxMaterial` from the section;
`:1528` decides marker-vs-GBI), and whose native realisation is already accepted at `mae ≤ 1.14` on 11 scenes.

## 2. The measurement (PC, HEAD-built EGL binary, `w0` + `w2000` — the two scenes 3DS-6 has device numbers for)

`GFX=egl TUROK_OUT=/tmp/iter176_egl tools/build_port.sh` → `tools/golden_ab.sh --no-build --bin
/tmp/iter176_egl/turok --mask s1,s2,s3,s4,s5,s7 --only w0,w2000` (report kept verbatim at
[`../ab/iter176-pc-narrow-mask.md`](../ab/iter176-pc-narrow-mask.md)):

| scene | mask `s1,s2,s3,s4,s5,s7` (the 3DS arm) | mask `all` | Δ mae | bad_pct |
|---|---|---|---|---|
| w0 | **mae 0.90**, max_delta 18.00, diff_pct 47.86 % | mae 0.91, max_delta 18.00, diff_pct 48.43 % | **−0.01** | 0.0000 % |
| w2000 | **mae 0.95**, max_delta 12.93, diff_pct 61.17 % | mae 0.95, max_delta 12.93, diff_pct 62.20 % | **0.00** | 0.0000 % |

Three facts in that table, and they need each other:

* **The un-migrated seams are worth ≤0.01 mae** (0.90 vs 0.91, 0.95 vs 0.95). S6 + S8-S14 contribute essentially
  nothing to these two frames, so a seven-seam mask is *not* a source of residual at the 6-mae scale.
* **The seven seams cover the frame.** `diff_pct` (any 1-bit change) is 61.17 % at the narrow mask vs 62.20 % at
  `all`: the seven extra seams move **1.03 pp** of pixels more. Whatever the residual is, it is inside the
  masked seams, not beside them.
* **The shared input is jointly correct.** Mesh build (S1), material key (S2), texture (S2), actors/simples/HUD/
  shadow (S3/S4/S5/S7) reach ≤0.95 mae against Fast3D when realised by `port/src/tgfx_gl.c`
  (`tgfx_bind_material` `:1467`, `tgfx_draw_mesh` `:1550`, `tgfx_draw_mesh_mvp` `:2443`). The engine-side half
  of the bridge — decompression, vertex/index layout, material classification, prim/env folding, texture decode,
  content-hash dedup — cannot be carrying a 6-mae error, because it does not carry one when consumed elsewhere.

## 3. What it settles

* **Retired: "the mask is narrower on 3DS, so part of the residual is missing seams."** Measured at ≤0.01 mae on
  the same two scenes. This was never a stated candidate, but it is the null hypothesis any mask-based A/B has to
  beat, and 3DS-6's numbers have been quoted for 20+ iterations without it.
* **Retired: "the residual is a plan/material error."** The plan is a function of the same key on both backends;
  the GL realisation of that key is exact to <1 luma. So the *description* of each world draw is right, and the
  divergence lives in **how one of the two Citro3D paths executes it**.
* **The search space is now two files, and the split is decidable offline.** With the plan exonerated and the
  engine-side bridge exonerated, `mae 6.0475` is produced by either `port/src/tgfx_c3d.c` (the native TEV plan /
  the vertex shader / the per-draw state) or `port/fast3d/gfx_citro3d.cpp` (the reference's TEV decode / fog
  stage / replay). Nothing in `src/PR/tengine`, `port/src/tgfx_gl.c`, or the asset path can contribute. That is
  what makes the standing programme (iter 163 chain-vs-decode precision, iter 168/169 cycle-1 SHADE operand, iter
  175's "lever it frame-wide") **hermetically attackable**: `tools/cc_const_compare.py` compares exactly those two
  rule sets and needs no boot.
* **One confound it does NOT retire:** the mixed frame. GL has no equivalent of PICA's per-draw TEV/state
  submission, so "cross-arm state interaction" is still logically open *on PICA only*. But it can no longer be
  more than a second-order effect of the two-file split above, and the `natcull`/state-dedup history
  (`3ds6-the-cull-divergence-is-real-and-not-the-residual.md` §3: arm 1 bit-identical) says PICA state
  programming in this port is not wholesale broken.

## 4. Provenance (so the number cannot drift out of its arm)

* Binary: `GFX=egl TUROK_OUT=/tmp/iter176_egl`, `tools/build_port.sh` rc=0 on this tree (the only source change
  since the stored report is 3DS-gated, and the numbers below reproduce the stored report to ≤0.01 mae).
* The stored canonical report was **regenerated from that HEAD build** as a side effect
  (`docs/gbi-free/ab/AB-REPORT.md`, `mask=all`, 16/16 PASS, worst `mae 1.14`): `title 0.27, w0 0.91, w0-nohud
  0.93, w2000 0.95, w6000 0.05, w8000 1.14, pause 0.88, map 1.07, sun 0.32, tint 0.33, fx6000 0.04,
  particles 1.13, fxtotrans 0.92, fxtocolor 0.91, fxglare 0.32, pflame 0.05`. (A first pass used the stale
  `/tmp/turok_golden_build/turok`; it reported `pause 0.73 / map 0.32`, i.e. the *stale binary* was the
  variable, not the tree — worth knowing, because the harness's own "binary is OLDER than the sources" warning
  is the only thing that distinguishes those two readings.)
* Both arms come from one binary in every row above, so no cross-build drift is involved.

## 5. The named NEXT, now cheaper

Extend `tools/cc_const_compare.py` from the constant **word** to the **full per-stage selector decode** — every
`a/b/c/d` token of both cycles of `G_CC_TRILERP`/`G_CC_MODULATERGB2` (cc=12) and
`G_CC_ROB_LIGHTED_TEXTURE` (cc=13), native `c3d_plan_stage` ([`tgfx_c3d.c:1309`](../../../port/src/tgfx_c3d.c))
against the reference's `gfx_cc_get_features`-driven decode ([`gfx_cc.cpp:3`](../../../port/fast3d/gfx_cc.cpp),
consumed at [`gfx_citro3d.cpp:929`](../../../port/fast3d/gfx_citro3d.cpp)). What changed this iteration is the
*prior*: a divergence found there is no longer "one of several plausible explanations" — the plan is proven at
<1 luma and the engine bridge is proven, so a token-level difference between the two Citro3D rule sets is a
**defect**, and its fix direction is whichever side the GL leg agrees with.

## 6. Files

* `docs/gbi-free/ab/iter176-pc-narrow-mask.md` — **new**, the narrow-mask PC report, verbatim.
* `docs/gbi-free/ab/AB-REPORT.md` — regenerated from the HEAD EGL build (`mask=all`, 16 scenes).
* `docs/gbi-free/ab/AB-3DS.md` — the cross-leg row.
* `docs/gbi-free/PROGRESS.md` — Iter 176 entry (box stays unchecked).
* No source changed this iteration.

## 7. Playbook line

**Before levering a masked A/B residual, run the mask on the leg where the same mask is already accepted.** A
narrower mask is a *hypothesis generator*, not evidence: it silently bundles "the native arm is wrong" with "the
frame was never fully native", and those have opposite fixes. The control costs one build and one 60-second run on
the validated leg — and when it passes, it converts a 20-iteration fishing expedition into a two-file comparison.
