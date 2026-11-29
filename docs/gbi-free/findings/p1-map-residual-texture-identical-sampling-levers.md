---
title: "P1 map residual: identical material signature and identical texture bytes, so the sampled texel is the residual"
project: turok
branch: experimental/gbi-free
date: 2026-12-08
status: measurement
confidence: high
tags: [gbi-free, native-renderer, p1, map, combiner-word, render-mode-word, texture-census, gate, 3ds]
related:
  - s11-map-residual-is-s1s2-world-shading.md
  - p2-particles-torch-additive-pass-missing.md
sources:
  - docs/gbi-free/ab/AB-REPORT.md
  - port/fast3d/gfx_pc.cpp
  - port/src/tgfx_gl.c
  - src/PR/tengine/geometry.h
---

# The `map` residual survives an identical decoded texture, an optimal bias and an optimal UV quantiser
 — so it is a *sampling-coordinate / combiner-word* fork, not shading, fog, depth, mip or texture bytes

- status: measurement (two degrees of freedom closed, one fork opened)
- date: 2026-12-08 (iter 85)
- seams: S2 (DrawSection/materials/textures), S1 (staged meshes), P1 acceptance
- builds on: `s11-map-residual-is-s1s2-world-shading.md` (iter 61), `p2-particles-torch-additive-pass-missing.md` (iter 79)

## Where P1 stands

A fresh full-mask run this iteration (`docs/gbi-free/ab/AB-REPORT.md`, `tools/golden_ab.sh --mask all`)
leaves **four** scenes over the gate — `sun` 2.09 / 2.5277 %, `map` 0.90 / 0.9756 %, `particles` 1.49 /
0.5804 %, `w6000` 0.66 / 0.5413 % — while `w0`, `w0-nohud`, `w2000`, `w8000`, `pause`, `tint` and `fx6000`
pass. `map` is the largest *bad_pct* after `sun`, so it is the representative case: **mae 0.90 / bad_pct
0.9756 % / max_delta 102.00 / diff_pct 47.5326** (gate: `bad_pct ≤ 0.5 %` at >10/255, mae reported). The
failing population in `map` is world geometry in the automap frame, not HUD or 2D (`pause` 0.88 / 0.0127 %,
`w0` 1.21 / 0.1895 %). `particles` and `w6000` are marginal (0.58 %/0.54 %) and are the same self-illuminated
world-surface family this note isolates, which is why one cause is expected to move all three.

## What was measured this turn (same binary, scene `map`, frame 200, 640x480 EGL)

**(a) The diff is broad and mixed, not one uniform tint.** 6525 pixels over the 10/255 threshold:
5015 are darker in native, 1505 brighter; per-channel linear fit over those pixels gives
`slope 0.467, intercept 23.2, corr 0.626`. A connected-component pass on the mask gives blobs of
27x51+284+423, 40x32+154+415, 22x25+470+350, an 11x26+114+141, and a **column of 12x20 blobs at
x≈314-320, y=174/214/254/295/336/378** (≈40 px pitch, screen centre) — i.e. thin vertical structure,
which is why a sub-texel sample shift there reads as a large colour delta.

**(b) The pixel's covering draw has the same material signature in both arms.** Two-sided watch at
(320,178):

| | native (`TUROK_NATIVE_WATCH`) | reference (`TUROK_GBI_WATCH`) |
|---|---|---|
| covering write | `#3 M101 cc=6 rm=8 prim=e3f517ff tex=59 (32x32) z=0.995588` | `flush #2, 9 tris, cc=d000d00001088000, prim=e3f517ff, tex=3fdf5279 32x32 fmt=0200 bytes=512, depth 0.995587766` |
| result | `(63,54,39,255)` | `(116,100,74)` |

`cc=6` is `TGFX_CC_SELFILLUM_TEXTURE_PASS2`; the engine combiner it encodes,
`G_CC_ROB_SELFILLUM_TEXTURE` (`src/PR/tengine/geometry.h:124-126`), is
`0,0,0,TEXEL0, TEXEL0,0,PRIMITIVE,0` — **rgb is TEXEL0 alone, no shade term**. Fog fields are identical
in both logs (`fogCol 72,88,120`, `mul 25600`, `off -25344`), and the depth agrees to 5 decimals, so the
same surface is being written in the same order.

**(b1) The reference's covering flush carries the SAME combiner and the SAME render mode, decoded
bit-for-bit.** `gfx_pc.cpp:371-396` shows what the reference log's fields actually are: `cc` is Fast3D's
`shader_id0` (opaque, not comparable across arms), `cm` is `rdp.combine_mode`, `rm` is `rdp.other_mode_l`.
So decode those two, not `cc`:

* `cm = 001ff1fffef93fff` under the packing at `gfx_pc.cpp:2719` + `2722-2728`
  (`rgb | alpha<<16 | rgb2<<28 | alpha2<<44`, selectors `(a&0xf)|(b&0xf)<<4|(c&0x1f)<<8|(d&7)<<13` and
  `(a&7)|(b&7)<<3|(c&7)<<6|(d&7)<<9`) splits into
  `rgb1 = 0x3fff` = `(0,0,0,TEXEL0)`, `alpha1 = 0xef9` = `(TEXEL0,0,PRIMITIVE,0)`,
  `rgb2 = 0x1fff` = `(0,0,0,COMBINED)`, `alpha2 = 0x1ff` = `(0,0,0,COMBINED)` —
  i.e. **exactly `G_CC_ROB_SELFILLUM_TEXTURE` + `G_CC_PASS2`**, the same pair the native arm names as
  its `cc=6` material.
* `rm = c8112478` is **exactly `G_RM_FOG_SHADE_A | G_RM_AA_ZB_OPA_INTER2`** (`G_RM_FOG_SHADE_A` =
  0xc8000000 and `G_RM_AA_ZB_OPA_INTER2` = 0x00112478, both compiled from
  `lib/ultralib/include/PR/gbi.h`) — the same two-cycle mode the native arm applies as `rm=8`,
  `TGFX_RM_FOG_SHADE_A_OPA_INTER_AA` (`port/src/tgfx_gl.c:1134-1190`). Both arms report `cyc=1`, so cycle 1
  is what paints. **Note for iter 79's claim:** `..._OPA_INTER2` is an opaque, depth-writing mode (no
  `FORCE_BL`, no `CLR_MEM`), so the reference's *last writer* at this pixel is **not** an additive
  self-illumination pass — that gap is a `particles`-scene finding, and it does not explain this pixel.

**(c) The decoded texture bytes are IDENTICAL.** Native `TUROK_TEX_CENSUS=1` prints
`[texcensus] create w=32 h=32 fmt=1 hash=f071b3a8f0682d74 sum=12c097f2` for the mesh's bound texture;
the reference's `TUROK_GBI_TEXCEN=1` census over the same run contains
`[gbitex] w=32 h=32 sum=12c097f2` (9 uploads). Both censuses use the same `sum = sum*31+b` over
`w*h*4` RGBA8 bytes, so equal sums mean equal bytes: the CI4 → RGBA32 decode matches Fast3D's
(`gfx_pc.cpp:1192-1200`) for this texture, so **texture *decode* is not the residual** (the census proves
the bytes, not the binding — that is the `pal_idx` caveat below; both arms taking the same texture-set block
through `DrawSection` is what makes the binding a reasonable assumption).
Caveat worth one line of logging: the census proves the *bytes* are right, not that the reference's covering
tile used the same 16-entry palette base — `pal_idx = rdp.texture_tile[tile].palette` (`gfx_pc.cpp:1199-1200`)
is not printed by `[gbiwatch]`, and the native decoder indexes the block palette directly. A mismatch there
would recolour whole indexed quads; it is unrefuted, and it is cheap to print.

**(d) Both arms are stable across frames — no stale-frame / animation-phase effect.** Frames 199-202 at
the same pixel: native texture hash constant `f071b3a8f0682d74`, native colour only drifting with depth
(62,53,38)→(63,54,39)→(63,54,39)→(62,53,38); reference texture constant `3fdf5279`, i.e. the texture is
not animated here and neither arm is one frame behind.

**(e) Four levers measured in the A/B (native arm only, reference ignores the knob) — three hypotheses die:**

| lever | map mae / bad_pct | reading |
|---|---|---|
| `TUROK_NATIVE_MINFILTER_OFF=1` | **0.90 / 0.9756** (identical to baseline) | mip/LOD selection contributes **nothing** here: the surfaces are magnified, so the rasteriser never reads a mip level. Kills the "mip chain differs / darkening mips" family. |
| `TUROK_NATIVE_UVBIAS=0` | 3.62 / 1.2142 (4x worse) | the half-texel centre bias is present, correct, and load-bearing (`tgfx_gl.c` bias vs `gfx_pc.cpp:2072-2079`). |
| `TUROK_NATIVE_QUANT=0` | 0.93 / 0.9775 (slightly worse) | the per-vertex UV quantiser (iter 72, bit 4) is net-positive and already at its best setting. |
| `TUROK_TGFX_NOFOG=1` | 17.21 / 42.5778 (catastrophic) | the native fog stage is live and exercised; the "native silently skips fog" family stays dead (iter 69/70). |

So of the degrees of freedom at that pixel — shade, fog, prim, alpha test, depth/order, texture bytes,
mip/LOD, half-texel bias, UV quantisation — **all are now either identical or provably optimal**, and the
colour still differs by 1.84x.

## The fork, and the one branch that survives

Two candidates were on the table:

1. **The reference's covering flush is not the same pass.** `flush #2` is a 9-triangle batch (Fast3D batches
   across draws with equal state, so a batch is not one mesh), and iter 79 established that the native arm
   omits an *additive self-illumination second pass* for the mesh `M101` (12 verts / 20 tris). If the
   reference's last writer here were that second pass, the delta would be the **missing pass**, not a texel.
2. **It is the same pass and the sampled coordinate differs** — the raw `tc[]` the staged mesh carries vs the
   ones the DL carries, or the reference's `U/V` truncation (`gfx_pc.cpp:1585-1586`,
   `(tc * texture_scaling_factor) >> 16`) vs the native `floor(uv*q)*step` form.

**Candidate 1 is refuted for this pixel, by measurement, not argument** (measured above: same combiner words, same render-mode
word, opaque depth-writing pass, same prim, same texture format/size, same depth) and hypothesis 2 — the
sampled coordinate — is what remains. The next instrument is therefore a **per-vertex UV comparison for
this one mesh**, in the order that needs no new capture harness:
1. `TUROK_NATIVE_MESHLOG` already prints the native span (`uv=-0.50..0.31,-0.50..0.24` for `M101` at this
   frame); the reference's per-vertex dump is `[gbiuv]` (`gfx_pc.cpp:2148-2165`), which prints
   `tc=(s,t) sc=(s,t) shifts uls/ult -> u v`. Its print count is capped at 4000 vertices for the whole run,
   so raise or scope that cap first — the cap is why it cannot be read at frame 200 today.
2. If the per-vertex `(u,v)` sets agree, the residual is in the fetch (filtering of a magnified 4bpp
   palette texture) and the probe becomes a painted texel (`fragColor = vec4(sampled_texel.rgb,1)`) in
   both arms. If they disagree, the seam is the staged mesh's `tc[]` (S1) or the reference's
   `(tc * texture_scaling_factor) >> 16` truncation (`gfx_pc.cpp:1585-1586`) vs the native
   `floor(uv*q)*step` form.

## Contradictions / corrections

- Iter 79's claim (the native arm omits an additive self-illumination pass for `M101`) is **narrowed, not
  contradicted**: the covering draw at this pixel is opaque in the reference too, so the missing-pass theory
  cannot be stretched to cover the `map` residual. It remains a valid explanation for the `particles` scene.
- **Correction to my own first reading of the logs this turn:** `cc=` in the reference's `[gbiwatch]` line is
  `shader_id0`, NOT a `G_SETCOMBINE` word (see `gfx_pc.cpp:371-396`), so decoding `cc=d000d00001088000`
  against `gbi.h` tokens is meaningless. The comparable field is `cm` (`rdp.combine_mode`), which is what was
  decoded above.
- Nothing in this note weakens the iter-84 result: `pause` (0.88 / 0.0127 %) and the HUD block band are
  independent of this residual, and the 0.90 baseline is unchanged by any of the four levers except where
  recorded above.

## Implications

1. **Do not touch shading, fog, mip/filter or texture decode for P1** — each is measured here as identical
   or optimal on the failing population. The next change must be in the *UV/fetch plumbing*, and the
   `[gbiuv]` print cap (`gfx_pc.cpp:2155`) has to be lifted or scoped to a frame before the comparison can
   even be made.
2. **A lever that produces byte-identical gate numbers is a measurement, not a failure**: `MINFILTER_OFF`
   leaving mae/bad_pct unchanged proves the minified path is unexercised in this scene, which is why every
   mip hypothesis was untestable through the A/B until now.
3. **Batch logs cannot attribute a pixel to a mesh.** `flush #N, k tris` + material is the strongest
   attribution the reference side offers; before claiming "both arms draw the same thing", check that the
   covering flush's combiner word can be produced by the material the native arm names.
