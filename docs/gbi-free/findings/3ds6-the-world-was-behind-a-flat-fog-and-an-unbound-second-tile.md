---
title: "3DS-6 — the world was behind a flat fog and an unbound second tile"
type: finding
status: accepted
created: 2026-11-29
updated: 2026-11-29
source: session
iteration: 129
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, fog, combiner, texel1, parity, attribution, 3ds-6]
---

# 3DS-6 — the world was behind a flat fog and an unbound second tile (iter 129)

**Box NOT ticked** — 3DS-6's acceptance is the same parity gate the PC leg uses (`mae` + visible-coverage
`bad_pct`), and the device now reads `mae 6.05 / bad_pct 3.66 %` on `warp 2000` (gate is `mae <= 2.0`,
`bad_pct <= 0.5 %`). But the two defects fixed here moved the residual by **more than an order of magnitude**
in visible coverage (51.09 % → 3.66 %) and turned a frame that was a flat dark fill into a frame that matches
the interpreter's *mean colour to within 1.2/255 per channel*. §5 says exactly what is left and how it is
shaped; §6 lists the two metric bookkeeping errors this iteration had to correct first.

---

## 1. Two defects, both one rule each, both invisible from the PC arm

| # | defect | where | why PC never saw it |
|---|---|---|---|
| 1 | the **fog factor channel** was chosen from "does the alpha pipe read SHADE" instead of "is the alpha *consumed*" | `c3d_plan_build` | GL applies fog per-fragment in its shader; the choice only exists on the TEV arm |
| 2 | **`TEXEL1` was sampled from an unbound unit 1** | `c3d_plan_stage` | the GL shader collapses `t1 → t0` when the material has no second tile (`tgfx_gl.c:492`), so GL was already right |

Neither is a "3DS is different" defect. Both are the TEV plan *disagreeing with the reference implementation
that sits next to it in the same repository*, and both are one predicate.

## 2. Defect 1 — per-draw fog was applied to a draw that never consumes alpha

The interpreter computes fog **per vertex** (`gfx_pc.cpp:1645-1653`: `fog = clamp(z/w*mul+off,0,255)`, then
interpolated). The TEV arm has two realizations: ride the factor in `PRIMARY.a` (per-vertex, faithful) or
carry one constant per draw in the fog stage's own `GPU_CONSTANT.alpha` (a 32-sample average).

Which one is *safe* is set by whether the draw's output alpha depends on the shade alpha — that part of the
old rule was right. What it ignored is whether the draw's alpha is **used at all**. The largest native world
draw at `warp 2000` is `blend=0 at=0/0 zc=0` — nothing ever reads its output alpha — yet the old predicate
sent it to **per-draw**, so one flat tint covered the whole terrain span where the interpreter draws a
distance gradient. That is where arm B's "0.25 × everything" came from.

```c
/* now: c3d_sel_rgb_uses_shade_alpha() || (c3d_plan_alpha_consumed() && c3d_sel_alpha_uses_shade()) */
static int c3d_plan_alpha_consumed(const C3dMatPlan *p) { return (p->blend || p->at_ref) ? 1 : 0; }
```

The device selftest (`tgfx_c3d_fog_selftest`) was widened from "the shipped render modes" to **every**
`TGFX_RM_COUNT` row so the rule is exercised across all (combine × render × cycle) combinations, and it now
prints the split plus an assertion that *cannot* pass silently:

```
[tgfx3ds] fog plan: fogged=1944 maxstages=3 over_budget=0 perdraw=320 pervertex=1624 reclaimed=112 risky=0 PASS
```

`reclaimed=112` are plans the old rule had sent to per-draw and the new rule keeps per-vertex; `risky=0`
asserts no per-vertex plan has an RGB pipe that reads the shade alpha it is now overwriting.

## 3. Defect 2 — `TEXEL1` on a material with no second tile

The dominant world combiner is `cc=12`, `G_CC_TRILERP`:
`(TEXEL1 − TEXEL0) * LOD_FRACTION + TEXEL0`. With one tile that expression is **TEXEL0**, and the GL arm says
so out loud —

```c
/* tgfx_gl.c:492 */ vec4 t1 = (u_useTex1 == 1) ? texture(u_tex1, v_uv) : t0;
```

— where `u_useTex1` is `TGFX_MF_TEX1`. `c3d_plan_stage` did not read the flag at all: it mapped the selector
straight to `GPU_TEXTURE1`. This backend binds unit 0 only (`C3D_TexBind(0, …)`), so unit 1 sampled *whatever
PICA's sampler returns for a unit that was never programmed* — a constant per draw, which is exactly what the
capiture showed before the fix:

| probe column | Fast3D (A) | native, before (B) |
|---|---|---|
| x=36 | mean (53,57,31), **283 distinct rows** (a textured wall) | mean **(211,196,147)**, **46 distinct rows** (one flat surface) |
| x=60 | mean (51,60,34), 188 rows | mean **(5,7,9)**, **14 rows** (near-black, flat) |

Full-height flat bands of (223,209,158) and (5,7,9) where the reference has a uniform dark wall. After the
collapse both columns read (57,60,35)/239 rows and (50,58,33)/245 rows.

The fix mirrors the GL predicate exactly and keeps the honest mapping for a material that *does* carry
`TGFX_MF_TEX1` (no native seam sets it today — `onscrn.c:3686` is the HUD, and S10 is not native on this
backend — so this cannot silently substitute one texture for another):

```c
case C3D_S_TEX1: srcc = have_tex1 ? GPU_TEXTURE1 : GPU_TEXTURE0; … break;
```

`have_tex1` is resolved once per plan from `m->key.flags & TGFX_MF_TEX1`, i.e. at plan time, like every other
field: replay stays pure playback.

## 4. Measured on the device, frame-locked (`capture_frame 300`, top panel 240×400)

`warp 2000`, one binary, `native 0` vs `native s1,s2,s3,s5,s7`. `A` is bit-identical across boots
(`iter129_A.ppm` vs `iter128_A_fast3d.ppm` → `mae 0.00 / bad_pct 0.0000 %`), so these are comparable arms.

| arm | mae | bad_pct (>10/255) | max_delta | unique colours | mean RGB |
|---|---|---|---|---|---|
| iter 128 (write mask + compare fixed) | 19.89 | **31.58 %** | 156 | 4390 | 81.9 / 80.3 / 64.5 |
| iter 129 — fog channel only | 29.36 | 50.44 % | 205 | 5393 | 80.5 / 78.5 / 62.9 |
| iter 129 — fog channel + `TEXEL1` | **6.05** | **3.66 %** | **98** | **7118** | **70.0 / 71.2 / 51.9** |
| A — Fast3D reference | — | — | — | 7396 | 68.8 / 70.2 / 50.5 |

And a second scene (`warp 0`, the fire pit), same arm pair: `mae 8.80 / bad_pct 10.61 % / max_delta 172`,
unique colours 19518 vs 20109, mean (53.4,62.5,64.9) vs (53.3,61.7,64.2).

**The intermediate row is the interesting one and it must not be edited out.** Fixing the fog alone made both
metrics *worse* (mae 19.89 → 29.36). That is not a regression: the old flat 0.25× tint happened to sit near a
dark reference wall, and it hid everything the native world was doing wrong behind it. Correcting the fog
*revealed* the draw-level corruption from defect 2. Had the loop stopped at "the metrics moved the wrong way,
revert", the actual defect would have stayed invisible. **A fidelity fix that exposes a deeper defect is
progress, and a metric that improves for the wrong reason is a liability** — the two must be reported
together, which is why §6 exists.

## 5. What is left, described by shape rather than guessed

The `warp 2000` residual is **spatially structured, not diffuse** (10 px cells, mean per-channel |A−B|):

* interior, y≈110–270, x≈100–240: **0–3** — effectively exact,
* a full-height **left strip** (x≲90): 10–20,
* a **top band** (y≲50): 10–19,
* a **bottom band** (y≳280): 10–20.

Two candidate explanations were killed by measurement rather than argument:

* **Not a global sub-pixel shift.** Re-measuring mae with one arm displaced ±1…±2 px in x and y finds the
  minimum at (0,0) for both scenes (w2000: 5.97 at (0,0) vs 6.21–6.52 for every neighbour; w0: 8.75 vs
  8.86–9.48). So it is not a whole-frame UV/viewport offset.
* **Not mostly an edge-sampling artefact.** Bad pixels are only mildly enriched on high-gradient reference
  pixels (w2000: 44.4 % of bad pixels sit on a local gradient >10, against a 24.2 % base rate; w0: 52.0 % vs
  31.8 %), and the diffuse-area deltas are ~10–14. A pure filtering/texel-snap difference would concentrate
  almost entirely on edges.

What that shape *is* consistent with: **a subset of draws is realized differently while the rest is exact** —
the interior being 0–3 rules out a global shading scale, and the zero-mean per-pixel spread (mid-frame means
match to 0.2/255, top-band means to 0.7/255) rules out a systematic colour error. The named next candidates,
in order:

1. **the scissored/rotated viewport** (`port/src/tgfx_c3d.c:1931`, already an open PROGRESS item): the native
   cmd and the Fast3D-recorded cmds are replayed through the same pass, so a *per-cmd* viewport field would
   explain "border bands wrong, interior exact" better than anything else named so far;
2. the **multi-stage TEV precision / stage placement** difference between the plan's chain and
   `gfx_citro3d`'s combiner decode for the same key (both are TEV, so this is the one place where the two arms
   can legitimately differ by ±10 in diffuse areas);
3. **texture sampling policy** — the native upload is `GPU_LINEAR`+`GPU_REPEAT` for every texture, while the
   Fast3D backend also honours per-material clamp/mirror; the native path consumes *none* of
   `TGFX_MF_CLAMP_S/T`, `MIRROR_S/T` (stated in this file's own header comment at line 20). One level has 1035
   texture sets, so a clamp-vs-repeat difference on the world's tiled walls is a real, unmeasured divergence.

## 6. Two bookkeeping corrections this iteration had to make first

* **iter 128's headline `bad_pct 78.50 %` was `diff_pct`.** Recomputing `iter128_A_fast3d.ppm` vs
  `iter128_FINAL.ppm` with the project's own metric gives `mae 19.89 / bad_pct 31.58 % / diff_pct 78.50 %` —
  `diff_pct` counts a pixel on *any* 1-bit change and was retired in iters 58/60 for being structurally
  unreachable. The corrected baseline is the one used in §4.
* **`tgfx_c3d.c` is compiled to an empty TU on PC** (`#if defined(PLATFORM_3DS)`), so "PC build green" says
  only that the file still parses nowhere. The PC-side check that matters for this file is that the *shared*
  seams it mirrors (`tgfx_gl.c`'s `useTex1`, `gfx_pc.cpp`'s fog byte) are unchanged, which they are: this
  iteration touched one file and no shared header.

## 7. Method notes worth carrying

* **The reference implementation for a backend is usually already in the repo, one file over.** Both defects
  were found by asking "what does `tgfx_gl.c` do for the same key?" instead of "what would be reasonable
  here". `t1 = t0` and "fog rides the shade only when shade alpha is used" were already written down.
* **A screenshot cannot distinguish "flat because wrong" from "flat because hidden".** The 483-colour frame
  satisfied three different hypotheses (erased / painted backdrop / flat-fogged) for three iterations. The
  thing that broke the tie was locating a *column* — 46 distinct rows where the reference has 283 — because
  "one value per draw" is a signature, not a shade.
* **When a fix makes the metrics worse, look at what became visible.** The 19.89 → 29.36 step was the
  signal that the earlier number had been an accident (§4). Reporting only the final 6.05 would have hidden
  the most reusable lesson of the iteration.

## 8. Files

* `port/src/tgfx_c3d.c` — `c3d_plan_alpha_consumed`, `c3d_sel_rgb_uses_shade_alpha`, the re-appended fog-mode
  rule, `have_tex1` in `c3d_plan_stage`, the widened `tgfx_c3d_fog_selftest` (PASS/FAIL + `reclaimed` +
  `risky`). One file, no shared header, no game source.
