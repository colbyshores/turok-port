---
title: "The S2 residual is NOT a texture-content/LOD gap — both paths upload the same bitmaps; what is left is per-vertex 8-bit quantization + AA coverage"
type: finding
status: active
created: 2026-11-28
updated: 2026-11-28
source: ralph
confidence: medium
project: turok
tags: [finding, gbi-free]
---
# Texture-set parity holds; the remaining w0 residual is quantization-scale, not a missing seam

## Finding

Two iterations of notes on the "combiner fidelity" item carried an **inference** that warp 0's remaining
error was a *texture-detail / mip-LOD* defect (iter 23: "the w0 left cliff has `mae 7-13` with signed
Δ ≈ -1 and `sd` 26.9 vs the reference's 23.3 (mean parity, wrong contrast) — a texture-detail/LOD defect";
iter 22 concluded the same class after landing mip parity). **That inference is now measured and wrong.**
Both renderers upload the *same* set of world bitmaps at the *same* sizes: a checksum census of every
upload on each arm found **0 cases of the same checksum at different dimensions**, and every POT (world)
texture the native path creates has a byte-identical upload on the GBI path.

What is left at w0 is a **fine-grained, zero-mean, content-correlated residual** over the textured
geometry — the signature of *per-vertex precision*, not of missing data or a missing seam:

* worst 40x30 blocks sit at the left cliff/ground (x0..120, all rows) with `mae 13-18` and **signed
  Δ ≈ 0..+5 of 255** — parity of the mean, error only in local structure;
* the native frame is **more contrasty** in exactly those blocks (`sd` 30.8 vs 25.4 in the worst block;
  whole 180-px crop 28.2/24.6/26.0 vs 26.6/23.0/24.8 = +6..10 %), i.e. native keeps detail the
  reference's own number formats throw away;
* blurring either image does **not** collapse the difference (best Gaussian 1.4 px still 7.49 vs a 8.00
  baseline on that crop), so it is not "one side is sharper";
* a global 1-px diagonal shift improves the crop by only 15 % (9.05 → 6.85), so it is not a bulk
  projection offset either — the phase error is sub-pixel and spatially varying.

The three known *precision* asymmetries between the two paths, all of which quantize the reference and
leave the native path in float, are the remaining candidates:

1. **UV phase.** The interpreter truncates to 1/32 of a texel per vertex: `short U = v->tc[0] *
   rsp.texture_scaling_factor.s >> 16` (`port/fast3d/gfx_pc.cpp:1520-1521`, then `/32/width`). The native
   path interpolates `a_uv * u_texScale` in float end-to-end (`port/src/tgfx_gl.c:202-206`).
2. **Shading.** The interpreter accumulates lighting in **int** with per-light truncation
   (`port/fast3d/gfx_pc.cpp:1546-1557`: `int r, g, b; … r += intensity * col[0];`, clamped only at 255);
   native accumulates in float and clamps to [0,1] (`port/src/tgfx_gl.c:174-186`).
3. **Fog factor.** The interpreter's per-vertex factor is a `uint8_t` (`d->fog`, `port/fast3d/gfx_pc.cpp:87`
   written at `:1643-1653`) and is re-expanded as `/255.0` at `:2097`; native keeps it as a float varying
   and mixes per fragment (`port/src/tgfx_gl.c:208,313`).

## Evidence

* Instruments added (both env-gated, TEMP diagnostics in the branch's existing style):
  `TUROK_GBI_TEXCEN=1` → `[gbitex] w= h= sum=` per upload (`port/fast3d/gfx_opengl.cpp:747-751`, fn at
  `:726`); `TUROK_TEX_CENSUS=1` → the same fields on `[texcensus]` (`port/src/tgfx_gl.c:706-712`).
* Census, warp 0 / frame 120 / 640x480, `TUROK_NATIVE=s1,s2`: **ref 152 distinct (w,h,sum) uploads, native
  146**; `0` same-checksum-different-dims; ref-only 25 are the non-POT 2D families (`16x11`, `32x22`,
  `32x42`, … = HUD/overlay tiles the native path does not draw yet, S10); native-only 19 are `32x64`/`64x64`
  textures created for sections the native path stages but whose surface is not visible in this frame.
* Anisotropy is *not* a differentiator: the reference only sets `GL_TEXTURE_MAX_ANISOTROPY` when the upload
  generates mips (`port/fast3d/gfx_opengl.cpp:780-783`) and the level comes from the app (`current_anisotropy_level`,
  default 0 → clamped to 1.0 = disabled), matching the native path's untouched default.
* Mip policy already matches (`port/src/tgfx_gl.c:736-745` vs `port/fast3d/gfx_opengl.cpp:64-65,760-775`).
* A/B unchanged by this investigation (no behaviour edited): w0 `mae 4.46 / max_delta 87 / diff_pct 84.59`,
  w2000 `mae 3.63 / 55 / 94.30` (`docs/gbi-free/ab/AB-REPORT.md`), i.e. identical to iter 31's numbers —
  the censuses are inert unless armed.

## Applies to

* Seams **S2** (combiner/material) and **S10** (2D): the w0 residual should stop being attributed to the
  shader's combiner (it is faithful: 16 selectors, cycle gate, TEX_EDGE, alpha-threshold, fog gates) or to
  texture LOD. Any further reduction has to come from *reproducing the interpreter's quantization*, or be
  accepted as the AA/RA coverage floor (`docs/gbi-free/findings/near-clip-consumer-and-ae-vs-mae.md`).
* Same class in other Fast3D→native ports: "the frame looks right but ~5 % of pixels differ by a few
  levels on textured surfaces" is a *number-format* effect. Compare uploaded bitmaps before comparing
  filters — a checksum census is 20 lines and refutes the whole texture/LOD family in one run.
* Vault corroboration for the method (checksum/ATTRIBUTION before hypothesis): 
  `30-architecture/patterns/anchor-greps-that-feed-conclusions.md` and
  `50-tooling/a-check-whose-threshold-is-orders-of-magnitude-from-its-value-is-unreachable-not-passing.md`
  (the `diff_pct` gate remains unusable; `mae`/`max_delta` is the metric, per iter 17).

## Implications

* Do **not** implement TEXEL1/TRILERP or anisostropic tricks to chase this residual (iter 29 already
  showed TRILERP collapses to TEXEL0 in this interpreter).
* The next honest try is a single "per-vertex quantity parity" change: quantize UV (1/32 texel), the lit
  shade (int accumulation) and the fog factor (uint8) exactly as the interpreter does, behind the existing
  `TUROK_NATIVE` mask, and A/B it. If it does not move `mae`, the residual is the coverage/AA floor and the
  combiner box can be closed on that basis.
* The census instruments are cheap and worth keeping until Phase 5: they answer "do both paths see the
  same asset" for any future texture-family bug in one run.
