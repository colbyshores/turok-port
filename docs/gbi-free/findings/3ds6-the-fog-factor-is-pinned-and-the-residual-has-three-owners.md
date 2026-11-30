---
title: "3DS-6 iter 193 — the near band's fog factor is clamp-pinned (a 4× reduction moves 0 of 16 000 pixels), so `nativefogscale` is not a band instrument; the residual's near band separates into a fog bias over a contrast loss"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 193
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, fog, ablation, contrast-loss, clamp]
---

# 3DS-6 — the fog stage's *amount* is untunable in the near band, and the band's residual is a bias over a contrast loss

**Iteration 193. Branch `experimental/gbi-free`. No code change: one device boot, one new arm
(`nativefogscale 25`), scored against the two standing captures already on disk.**
This executes iter 192 §Next-1's named discriminator ("the fog near-field"), but with a *cheaper*
instrument than the per-vertex factor dump it proposed: the existing `nativefogscale` lever, taken to
a value large enough to leave the clamp (25 % of the shipped factor = a 4× reduction). The answer is
unambiguous and it retires the lever: in the near band a 4× reduction of the native fog factor changes
**not one pixel**, so the band's residual cannot be a fog *amount* — and the residual that survives
`nativefog 0` in the same region is a **contrast** deficit that the fog stage does not own either.

## §1 What was run (one boot, three arms on disk)

`tools/ralph_emu_check.sh --no-build --capture-out /tmp/iter193_fs25.ppm --secs 45`, with the guest
cfg set to the standing arm-B mask plus `nativefogscale 25`:

| arm | cfg | capture md5 | verdict |
|---|---|---|---|
| A | `native 0` | **`a1541468`** (iter-191 row) | BOOT_OK |
| B | `native s1,s2,s3,s4,s5,s7` | **`9a9100fa`** (iter-191 row) | BOOT_OK |
| B′ | same mask + `nativefogscale 25` | **`b41920a2`** | BOOT_OK (this boot) |

The guest cfg was restored from a pre-boot backup immediately after the capture (the AB tool's own
`--set` ordering rule, iter 167). Frame-locked cfg unchanged: `warp 2000`, `tick 0`, `fps 0`,
`capture_frame 300`, `debug 1` — the same frame as `A`/`B`, so all three describe one scene.

## §2 The lever is live, and it is *locally* inert

| region (capture px) | A−B mae | A−B mean | A−B′ mae | A−B′ mean | **B−B′ mae** | B−B′ mean |
|---|---|---|---|---|---|---|
| whole 240×400 | 6.09 | +1.22 | 12.16 | −3.04 | **7.26** | −4.26 |
| band `x<40` (all rows) | 11.01 | +6.24 | 11.01 | +6.24 | **0.00** | +0.00 |
| band `x<40, y100..320` | 12.46 | +6.43 | 12.46 | +6.43 | **0.00** | +0.00 |
| bottom-left corner `x<40, y0..80` | 9.48 | +7.04 | 9.48 | +7.04 | **0.00** | +0.00 |
| rest `x≥40` | 5.11 | +0.22 | 12.39 | −4.90 | **8.71** | −5.11 |
| weapon rect `x<44, y280..320` | 21.69 | −0.14 | 21.69 | −0.14 | **0.00** | +0.00 |

`B−B′` in the band is **0 of 16 000 pixels, `max|Δ| = 0`** (not "small": bit-identical), while the same
single-constant edit moves **56.8 %** of the whole frame and *worsens* the overall number by 2×
(`mae 6.09 → 12.16`). Two facts follow directly:

1. **The band's fog factor is at a clamp limit for every vertex of its draws.** `c3d_fog_factor` is
   `clamp(zw*fm + fo, 0, 255)/255`; a lever that multiplies the pre-clamp value by 0.25 changes the
   result only where the value is inside `(0, 1020)`. Zero change ⇒ the raw value is outside that
   interval everywhere in the band. It cannot be pinned at **0** (the fog stage would then be the
   identity and `nativefog 0` would be a no-op there — it is not, §3), so it is pinned at the **top**
   clamp, i.e. the band is rendered as if fully fogged.
2. **`nativefogscale` is retired as a band instrument.** The 15 % form (`fs 85`, iter 153) read as
   "the band is fog-invariant" and was taken as evidence about the band; this 4× form shows the same
   null for the *opposite* reason a live factor would give it. A lever that is inert by clamping says
   nothing about a magnitude — only about a *pin*. Do not spend another boot on it for this region.

## §3 The band's residual is a fog *bias* on top of a contrast loss that fog does not own

Re-reading the two fog arms already captured (`/tmp/iter160_B.ppm` = B, `/tmp/iter162_fog0.ppm` =
`nativefog 0`) on the same band, plus a local-detail measure (mean |Δ| to the 4-neighbour, i.e. the
`ppm_ab.py` gradient definition, averaged over the region):

| arm | band mean | band mae vs A | band local detail | rest local detail |
|---|---|---|---|---|
| A (`native 0`) | 48.2 | — | **11.87** | 8.21 |
| B (fog on) | 54.5 | 10.79 | **5.92** | 4.18 |
| B′ (`fogscale 25`) | 54.5 | 10.79 | 5.92 | 9.46 |
| `nativefog 0` | **48.7** | 9.75 | **6.71** | 11.25 |

Removing the fog stage recovers the band's **bias** almost exactly (mean 54.5 → 48.7 against A's 48.2;
`A−B` mean `+6.24 → +1.33`) but leaves **two thirds of its detail deficit** (6.71 vs A's 11.87). So the
near band carries, additively:

- **T1 — a fog bias of ≈ +6 luma** (a fully-fogged stage where the reference is lightly fogged). Band only.
- **T2 — a contrast/detail loss of ≈ 0.5× the reference's local gradient**, present in the band *with
  the fog stage removed* and therefore not fog's. In the rest of the frame the same measure is
  *recovered* by fog-off (4.18 → 11.25, overshooting A's 8.21), so T2 is only visible where the
  reference itself is unfogged — which is exactly the near band.
- **T3 — the fog *amount* elsewhere**, which is approximately right (B's `rest` sits at `mae 5.11`,
  bias `+0.22`): cutting it 4× costs `+7.3 mae` there. Nothing to gain by moving it.

T1 and T2 together explain why every prior fog arm read as noise: they were scored on a whole-frame
`mae` in which T3 (a lever that is already near-optimal) dominates the variance, while T1's region is
only 1/6 of the frame and T2 is fog-invariant.

## §4 The mechanism T1 names (and why the obvious fix is not "less fog")

A factor pinned at the top clamp across an entire draw, where the reference's own expression (same
`fm`/`fo`, same uniform pair — verified faithful in §shader, `port/fast3d/shaders/tgfx_native.v.pica`
`:242-275` vs `port/fast3d/gfx_pc.cpp:1845-1851`) evaluates to a small number, means the discrepancy is
in the **interpolated lane**, not in the formula or the constants. The fog factor rides `PRIMARY.a`
(`c3d_plan_fog`, `port/src/tgfx_c3d.c:1569-1592`), which the PICA interpolates perspective-correctly
across the triangle — and the band is the near ground, i.e. the geometry most likely to contain a vertex
at or behind the eye. The reference **clips** such triangles before rasterising (Fast3D's per-triangle
path, `gfx_pc.cpp`'s near-clip emulation); the native arm hands the unclipped triangle to the PICA, whose
clipper then has to interpolate a varying from a vertex with `w ≤ 0`. The census already counts those
vertices: `census … verts=3723 w<=0=1.3%` (arm-B boot log of iter 188, frame 300), and the band's owners
carry the projection signature of them (`natcov d=12 nx=-0.24..10.18` — a 10-NDC-wide bbox cannot come from
three comfortably-in-front vertices).

That predicts a **cheap, discriminating lever, not a tuning**: force the per-draw lane (`fog_mode = 2`,
already implemented at `tgfx_c3d.c:1783-1803` for shade-alpha materials) on the band's draws. A
per-draw factor cannot be poisoned by one vertex's interpolation, so if T1 is the interpolant the band's
bias collapses with no change to any constant; if it does not move, the interpolant is exonerated and the
clamp is being fed a genuinely large `zw` (in which case the prime suspect becomes `c3d_native_mvp`'s
depth remap for that draw class, not the fog).

## §5 What this retires, and the next unit

- **Retired: the fog *amount* as the residual's explanation.** Its population is near-optimal in the
  three quarters of the frame where it acts (T3), and pinned in the quarter where it is wrong (T1).
- **Retired: `nativefogscale` / `nativefogpre` as band instruments** (clamp-inert / placement-inert, and
  `nativefogwinv` already moved away, iter 165).
- **Promoted: T2, the contrast deficit,** which is fog-invariant, present in the band and (as iter 191's
  global fit `B = 0.71/0.62/0.75·A + 21.4/27.8/13.9`) present frame-wide — a *larger* area and a *larger*
  magnitude than T1. `nativeshade 1` (force shade white, `tgfx_c3d.c:2513`) is the standing whole-frame
  discriminator for it and has never been spent: if the deficit is the shade input, the gradient ratio
  returns to 1 with the lever, and the owner is `TGFX_CC_*`'s light term; if it does not, the owner is
  the combiner realization (`c3d_plan_build`'s stage select for the LIGHTED family).

**Next unit (one boot):** arm B + `nativeshade 1`, scored with `--by-grad` and on the band's local-detail
measure. Either outcome names a mechanism; both are cheap. Only after T2 is owned is a `fog_mode = 2`
lever on the band worth its boot (T1 is the smaller term).
