---
title: "3DS-6 — the residual is a coherent per-region lift (not geometry, not shift); and the C3D arm now consumes the near-plane leg it stored but never called"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 138
confidence: medium
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, near-clip, metric]
---

# 3DS-6 — what the residual *is*, and one fidelity gap closed

**Box NOT ticked.** Device parity is still `mae 6.05`. This iteration contributes (a) a decomposition of the
residual that retires three more hypotheses and changes the shape of the next question, and (b) one real
fidelity fix that is measurable but *does not* move this residual — recorded together so the next reader does
not mistake the second for progress on the first.

## 1. The residual is not geometry, not shift, not blur — it is a coherent per-region photometric lift

Measured with `tools/ppm_ab.py`-style metrics on `/tmp/iter130_A.ppm` (Fast3D reference) vs a native arm
(`native s1,s2,s3,s4,s5,s7`, `nativemip 0`), both warp 2000 frame 300, 240×400 top-panel capture
(capture x = landscape y, capture y = landscape x).

| region | ref mean RGB | nat mean RGB | luma sd ref/nat | exact-equal px |
|---|---|---|---|---|
| near band (cap x 0–48, y 0–120) | 50.3 / 55.7 / 32.7 | 56.4 / 60.2 / 38.9 | **14.5 / 14.4** | 20 % |
| near band (cap x 0–48, y 340–400) | 49.0 / 57.3 / 31.3 | 54.9 / 61.1 / 37.7 | 8.3 / 7.2 | 20 % |
| interior (cap x 96–224) | — | — | — | 23–46 % |
| interior (cap x 100–180, y 100–300) | — | — | — | **68–71 %** |

Two facts that matter:

* **The near band's contrast is unchanged** (sd 14.5 → 14.4) while its mean is lifted by **+6.1 / +4.5 / +6.2**
  (R/G/B). A shift or a blur cannot do that (both preserve or destroy structure, not lift the mean of an
  unchanged distribution), and it is not a content difference either: the per-pixel diff distribution is
  `0` for ~20 % of pixels and spread `+1..+14` for the rest — i.e. the *same* image with an additive term.
* **The interior is 68–71 % bit-identical**, so the interior's residual is a small systematic term
  (contrast compression plus a few units of lift), not noise and not a material mismatch.

### The trap this closes: do not fit slope/intercept over a narrow-range region

A whole-region least-squares fit on the band gives `nat = 0.743*ref + 15.88` (residual sd 16.8) and on the
interior `nat = 0.976*ref + 1.76`. Both are **ill-conditioned**: the band's rows are bimodal and the
interior's per-channel range is ~±7 levels, so a +2 lift is fitted as a 10 % slope plus a +8 intercept
(per-channel fits over the same interior pixels gave `0.89*ref + 8`). Quoting either decomposition as "the
native is 11 % fogged" would be inventing a measurement. The robust statements are the ones in the table
(means, sds, exact-equality fraction); treat slope/intercept as reliable only when the region's value range
is wide compared with the residual.

## 2. Hypotheses retired this iteration (with the reason, so they are not re-derived)

* **Half-texel bias in padded space** — algebraically a no-op, both arms agree exactly. GL:
  `tex_scale_s = ((multU/65536)/32)/texW`, bias `0.5/texW` (`geometry.c:842-843`). Native:
  `uvx[0][0] = tex_scale_s*us`, `uvx[0][2] = 0.5f/pw`. Since `us = w/pw`, the physical sample position is
  `tc*ts*w + 0.5` in both. Do not "fix" it.
* **`TGFX_MF_TEX1` on world materials** — the flag has exactly **one** publisher in the tree,
  `onscrn.c:3686` (HUD). No world/HUD-3D material ever sets it, so the two-tile sampling path cannot explain
  a world residual. Retired for the band.
* **Blur, integer shift, sub-pixel shift, dither** — all measured earlier and negative; restated here because
  the "unchanged sd + lifted mean" result above is *why* they had to be: a lift is invariant under none of
  those operations.

The live family is now: **an additive per-region photometric term that the reference does not apply**, with
the interior at ~0–2 % and the near band at ~10–12 % of the local mean. That is the signature of a term whose
*magnitude scales with the draw's screen-space coverage or its depth*, i.e. a per-draw constant folded into a
combiner stage (ENV/PRIM family, as in the iter-89 finding) rather than anything that varies per fragment.

## 3. What landed: the C3D native arm now consumes the near-plane leg

`tgfx_mesh_near_state()` (PD-revision 3 — [`findings/pd-revision-3-native-near-clip.md`](pd-revision-3-native-near-clip.md))
classifies each mesh's object-space AABB against the interpreter's eye plane. The GL native arm consumes it at `tgfx_gl.c:2479-2483` — `TGFX_NEAR_BEHIND` meshes are **dropped**,
straddlers clipped. The C3D arm stored the same AABB (the `C3dMesh.mn/mx` comment literally says "for the
near-plane straddle test") and **never called it**, so sections wholly behind the eye were expanded (per-vertex
float expansion + plan staging) and submitted every frame.

Now `tgfx_draw_mesh_mvp` (`tgfx_c3d.c`) classifies before the expansion:

* `TGFX_NEAR_BEHIND` → **return** (counted). This is exact, not conservative: the predicate is linear over the
  convex hull, so all 8 corners failing `z + w(1+GB) >= 0` means every triangle inside is outside the near
  plane and cannot produce a fragment. It is the same predicate the GL arm takes — one implementation
  (`tgfx_common.c`), two consumers.
* `TGFX_NEAR_STRADDLE` → **counted only**. CPU-clipping those triangles needs clip-space vertices with
  interpolated uv/colour (the GL arm's `ClipVtx` path), a different attribute layout from this program's
  object-space `s16` + per-draw `mvp`; that leg stays handed over (as
  [`findings/pd-revision-3-native-near-clip.md`](pd-revision-3-native-near-clip.md) §Applies-to already said)
  rather than half-implemented. The count makes "does this scene straddle?" a logged
  fact instead of a re-measurement.

New census line, `[tgfx3ds] natnear f=%d skipped=%d straddle=%d of %d native draws`.

### Measured: neutral where it should be, effective where it must be

| scene | `skipped` per census window | capture |
|---|---|---|
| warp 2000 | **0** on every line (167 lines) | `/tmp/iter137_near.ppm` vs `/tmp/iter136_mip0.ppm` → **`identical: true`, mae 0.0** |
| warp 6000 | 0…**40** of 60–96 requested per window (14–40 % of draws) | BOOT_OK, 13,283 distinct colours (no holes) |

The warp-2000 result is the behavioural-neutrality proof *and* the prediction the census in
`pd-revision-3-native-near-clip.md` made (warp 2000: 0 behind, 1 straddle). Warp 6000 is the scene the same
census named (35/126 draws fully behind), and the skip count lands in that range. Honest limit: there is no
pre-change warp-6000 capture in the tree, so "no holes" rests on (a) the analytic exactness above and (b) the
self-test that already ships with the clipper (`tgfx_nearclip_selftest`: 5 cases, 0 failures).

**This does not move 3DS-6.** It cannot: warp 2000 has zero wholly-behind draws, so the parity arm is
bit-identical before and after. It closes a *fidelity and cost* gap between the two native arms (a ~14–40 %
draw cut on dense scenes) and retires the "unconsumed near leg" from the list of things to re-check.

## 4. Next lever, in order

1. **Find the additive term empirically, not analytically.** The interior is 68 % bit-identical, so a
   *pair of draws* can be isolated: pick capture pixels that are (a) exactly equal and (b) lifted, dump the
   `bandd`-style plan line for the draws covering them, and diff the two plans. A per-draw constant that
   differs between arms will show as a differing `plan` field (`fog`, `nst`, a stage constant) rather than as
   a pixel statistic — one boot answers it.
2. A `--region` option on `tools/ppm_ab.py` so §1's band/interior split is reproducible from the tree rather
   than from ad-hoc probes (the §1 numbers were produced by hand-written PIL one-liners this iteration).
3. Do **not** touch fog again on this evidence. `c3d_native_upload` (`tgfx_c3d.c:2098`) already folds the PICA
   depth remap into `fogv = (2*fm, fm+fo, 0, 0)` and the two arms' factors agree algebraically; the residual's
   *shape* (unchanged contrast) is not a fog shape.

## Applies to

* **Any port comparing two renderers per-pixel**: report mean / sd / exact-equality-fraction per region before
  any least-squares decomposition. A narrow-range region fits a slope of anything; "unchanged sd + lifted mean"
  is a strong, cheap discriminator between an additive term and a resampling/geometry difference.
* **A backend that stores state "for" a test it never runs**: the AABB in `C3dMesh` was documented as being for
  the near test and was dead for three iterations. When a sibling backend consumes a shared helper, grep the
  consumer side — the helper existing is not evidence it is called.

---

## 5. iter 138 — the region table is now a TOOL, and re-deriving it retracts §1's exact-equality column

§1's numbers were produced by hand-written PIL one-liners that did not survive into the tree, so the next
reader could not check them. They now can: `tools/ppm_ab.py --region X0,Y0,X1,Y1` (repeatable, half-open
`[x0,x1) x [y0,y1)`) prints, per region and per arm, mean RGB, luma sd, exact-equal fraction and in-region
`mae` (`tools/ppm_ab.py:85` `region_stats`, wired at `tools/ppm_ab.py:139`; the whole-region/`--cells` output
is unchanged). The docstring carries the exact reproduction command so the rule, not just the numbers, is in
the tree.

Re-running §1's own rows on §1's own artifacts (`/tmp/iter130_A.ppm` = Fast3D reference, `/tmp/iter130_B.ppm`
= the native arm; note `iter136_mip0`/`iter137_near` are pixel-identical to `iter130_B`, so the residual has
been stable across five iterations):

| rect (capture px) | A mean RGB | B mean RGB | sd A/B | eq % | mae |
|---|---|---|---|---|---|
| `0,0,48,120` (§1's band) | 50.3 / 55.7 / 32.7 | 56.4 / 60.2 / 38.9 | 13.1 / 12.9 | **18.0** | 8.45 |
| `0,340,48,400` (§1's band) | 49.0 / 57.3 / 31.3 | 54.9 / 61.1 / 37.7 | 7.7 / 6.7 | **0.1** | 9.26 |
| `100,100,180,300` (§1's interior) | 78.8 / 78.6 / 62.4 | 78.8 / 78.6 / 62.4 | 4.1 / 4.0 | **63.6** | 0.74 |
| `0,0,240,400` (whole frame) | 68.8 / 70.2 / 50.5 | 70.0 / 71.2 / 51.9 | 14.6 / 12.9 | 22.5 | 6.05 |

**What reproduces and what does not.** Every *mean RGB* in §1 reproduces to the printed digit (the band rows
exactly, the interior exactly), and the whole frame reproduces the standing `mae 6.05` — so the artifacts and
the rects are the ones §1 used, and the **DC-lift** conclusion stands unchanged. **The exact-equality column
does not**: §1 reported 20 % / 20 % / 68–71 %, this table measures 18.0 % / **0.1 %** / 63.6 % under the
strict rule (all three channels equal). A 20 % → 0.1 % gap is not a boundary off-by-one; it means §1's eq%
came from an undisclosed looser rule (a tolerance or a luma-only comparison). **Retract the eq% inference,
keep the means and the sd observation.** Do not quote "68–71 % bit-identical" again without naming the rule.

Second correction, same cause: §1 called the band's contrast "unchanged" (14.5 → 14.4) — true for the
`0,0,48,120` band (13.1 → 12.9, −1.5 %) but **not** for `0,340,48,400` (7.7 → 6.7, −13 %). "Unchanged sd" is a
property of *one* band, not of the near region as a whole; state the band.

**New fact the tool makes visible, and it sharpens §2's live hypothesis.** The whole-frame DC bias is only
**+1.2 / +1.0 / +1.4** while the `x<48` band carries **+6.3 / +4.5 / +6.1**: the lift is localised, not
global. And the interior's *means are identical to 0.1* while its `mae` is 4.28 over the wider `96,0,224,400`
strip — i.e. the interior residual is **zero-mean** (symmetric, localized edges/rounding) whereas the band's
residual is **one-signed DC**. Two different mechanisms, separable by the same table: chase the band's DC
term (the per-draw constant family in §4 item 1) and the interior's zero-mean term separately, or a single
global fit will mix them — which is exactly the ill-conditioned fit §1 warned about.

## 6. Method notes (for the next reader)

* `ppm_ab.py`'s region rows are the *reproducible* form of a residual decomposition. If a residual claim needs
  a region, express it as `--region` and paste the command, not a prose rect.
* Recompute `mae` on the same pair of files as the region table before believing a region table: the whole-frame
  number is the one every verdict rests on, and it is the cheapest check that the artifacts are the ones you
  think they are (`mae 6.0475` here).
