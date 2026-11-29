---
title: "The w0 native-vs-GBI residual is ONE staged draw (record #8 / mesh 7), and the CPU near-clip is not its cause — but it is load-bearing on GL"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# The w0 residual is one staged draw; the near-clip is load-bearing on GL, not removable

## Finding

Two results, both measured, one of them a refutation of my own working hypothesis.

1. **The w0 combiner/depth residual is attributable to a single staged draw.** Bisecting the
   native staging list with `TUROK_NATIVE_RANGE` (record index space) and then attributing pixels
   with `TUROK_NATIVE_IDBUF`, the residual band (screen y≈316-356, x≈160-320, `mae` 21.0 vs a
   whole-frame 5.2) is produced by **staged record #8 = mesh 7** — 18 tris, `cc=12 rm=9 fl=0x0005`,
   `tex=8` (32×32), `wmin = -153.8`, i.e. the near-plane-straddling ground plane that iter 24 also
   landed on. `RANGE=0,8` alone (eight draws, everything else absent) already puts the band at the
   full-frame value (band mean 68.8 vs the reference 46.9), and `RANGE=0,7` does not. Meanwhile
   `ONLYMESH=7` (that mesh native, everything else on the GBI path) is *pixel-perfect* — because
   Fast3D's later geometry covers it. So the defect is not "mesh 7 shades wrong"; it is that **the
   native composition of mesh 7 leaves its own fogged far-surface pixels uncovered where the GBI
   composition lets later geometry through.**

   Mechanism evidence: `TUROK_TGFX_FOGVIS` gives a fog factor of **0.35 over the band on the native
   path and 0.00 on the GBI path** — the native frame shows a *distant* surface where the reference
   shows near ground. Disabling native fog (`TUROK_TGFX_NOFOG=1`) drops the band `mae` 21.04 → 15.42,
   so over-fog accounts for roughly a third of it; the rest is the coverage/depth difference itself.

2. **The CPU near-clip is NOT that cause, and on desktop GL it must stay.** Hypothesis tested: because
   `gfx_opengl.cpp:1130` enables `GL_DEPTH_CLAMP` and the native path shares that context, deleting
   the PC cut (submitting the straddling triangles untouched, exactly the bytes Fast3D submits) should
   make the two arms identical. **It does not.** A/B on the same tree (EGL 640×480, frame 120, `mae`
   vs `TUROK_NATIVE=0`):

   | scene | clip ON (today) | clip OFF |
   |---|---|---|
   | w0 | 4.516 | 4.529 |
   | w2000 | 3.662 | 3.990 |
   | w6000 | **4.043** | **12.289** |

   So the cut is neutral at w0, slightly worse at w2000, and **3× worse at w6000** — the scene with
   12/126 straddling + 35/126 fully-behind draws (PD-revision 3's census). The benefit there comes
   from the `BEHIND ⇒ skip` leg: with `GL_DEPTH_CLAMP` a behind-the-eye triangle is *not* clipped by
   GL, it is rasterised with a garbage projection and a depth clamped to the near plane, so it paints
   over everything. Dropping those draws matches the reference far better than drawing them does.

   Net: the near-clip stays ON by default on PC. `TUROK_NATIVE_NEARCLIP=0` is added as a one-word
   A/B lever (`port/src/tgfx_gl.c`, `near_clip_enabled()`) so a future turn can re-run this without
   a source edit. `PD-revision 3`'s row in PROGRESS is unaffected — the C3D consumer still owns its
   own copy of the decision.

## Evidence

- Attribution (`RANGE=k,k+1`, k=0..7): only `k=7` moves the band (95.7 → 68.8 band mean).
- `RANGE=0,8` band mean 68.8 / whole 60.6; `ONLYMESH="0,1,2,3,4,5,6,7"` whole `mae` 1.208, band 0.00;
  `ONLYMESH=7` whole `mae` 0.466, band 0.00; `ONLYMESH=999999` (nothing native) `mae` 0.000.
- `TUROK_TGFX_FOGVIS` band mean 89.8/255 native vs 0.0/255 GBI; `TUROK_TGFX_NOFOG=1` band `mae` 21.04 → 15.42.
- `[alpha] mesh=7 tris=18 cc=12 rm=9 fl=00000005 tex=8 32x32 opaque=1 fogMul=25600 fogOff=-25344 fogCol=72,88,120`.
- Signed 32×32 block map of `nat − ref`: the tint population is the y=320 row, `+15.3 … +35.8` over
  x=160..288; every other block is within ±5 and the whole-frame signed mean is +0.85.
- Per-mesh attribution over the whole frame (`IDBUF` + signed delta): the large meshes are already
  near-parity (mesh 7 signed +0.66 / `absmae` 4.66; mesh 10 +0.06; mesh 12 +0.58), and the biggest
  `absmae` contributors (mesh 15 12.71, mesh 0 13.93, mesh 6 6.10) have **signed ≈ 0** — i.e. they are
  edge/coverage differences, not tint. The frame is no longer "a uniform bad fill".

## Applies to

- Turok `S2` (combiner/depth fidelity) and `PD-revision 3` (native near-clip) — this is the current
  gate for `P1 acceptance`.
- Any Fast3D→native port that copies PD's "PICA has no depth clamp, so clip on the CPU" reasoning to a
  **desktop GL** arm: on GL the clamp is present, but the reasoning still holds for the *behind* case,
  and cutting there is what buys w6000.
- Method (reusable): `RANGE` is **destructive** (the marker replaces the section's `gSPDisplayList`, so
  a record outside the range is not drawn at all) while `ONLYMESH` is **non-destructive**. Use `RANGE`
  to bisect *by position in the staging list* and `ONLYMESH` to bisect *by mesh*; interpreting one as
  the other silently inverts the conclusion (my first read of `RANGE=0,8` looked like "+26 mae" until
  the missing-355-sections effect was accounted for).

## Implications

- Stop treating the w0 residual as a combiner bug. The remaining work is (a) the fog factor on the
  straddling ground (per-vertex `z/w` on the *clipped* vertices — the cut changes the depth ramp), and
  (b) the coverage difference induced by the cut, which is inherent to "no depth clamp" emulation and
  therefore belongs in the S6/P1 parity budget, not in the combiner.
- Next cheapest lever, now evidence-backed: make the *clipped* fan carry the **interpolated depth slope
  of the uncut triangle** (or simply re-submit a straddling triangle with `GL_DEPTH_CLAMP` semantics
  disabled only for depth) so the ground's depth ramp matches Fast3D's, which is what decides whether
  later geometry covers it.

## Referenced artifacts (paths)

* PD-revision 3 — `findings/pd-revision-3-native-near-clip.md`
* `../perfect_dark/port/src/pdgfx_c3d.cpp:4493` (PD's near-clip helpers, §44.100)
