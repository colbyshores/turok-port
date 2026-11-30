---
title: "3DS-6 — the band's owners sample ≤1 texel per capture pixel, so no filter/mip mechanism can be operating there"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 147
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, uv, sampling, instrument]
---

# 3DS-6 iter 147 — the UV-placement column, and the filter/mip family closed for the band

Instrument: **the UV-placement column**, `port/src/tgfx_c3d.c`. Two halves, both `debug 1` only:

* per material, the resolved texcoord transform (`C3dUvDbg`, `tgfx_c3d.c:2327-2345`, filled in
  `tgfx_c3d_apply_native_draw` at `tgfx_c3d.c:2602-2618`) printed on the `ownmat` line
  (`tgfx_c3d.c:3191-3204`) beside the owner map;
* per patch entry, the texcoord the shader actually hands the sampler at the probe pixel and the level-0
  texel it lands on, plus the triangle's texel-per-capture-pixel footprint
  (`c3d_census_patch`, `tgfx_c3d.c:3017-3072`; printed `stp=…/tpp=…`, `tgfx_c3d.c:3301-3326`).

Arms: **A** = Fast3D reference on the device (`/tmp/iter130_A.ppm`, the frame-locked reference every
3DS-6 iteration has used since iter 130), **B** = native `s1,s2,s3,s4,s5,s7` (`/tmp/iter147_B.ppm`,
written by `tools/ralph_emu_check.sh --capture-out`). The instrument changes no state: `mae` is
**6.0475** and the patch rect is **21.66**, both reproducing iter 146 to the digit — so the numbers
below are the same frame the previous findings were measured on, with a new input read out of it.

## 1. The measurement

The patch (`capture px 0,280,44,320`, iter 144 §4's worst corner) is owned by the coplanar unlit pair
iter 145 named, and its line now reads:

```
patchc f=10140 cov=2 rect=0,280,44,320
  0:mat=10/cc=12/lit=0/sh=0.000/z=-0.00324/zw=0.993502/fa=163.6/fc=163.6/fg=1/stp=-0.0439,-0.8148->0,0/tpp=0.85,0.21
  1:mat=11/cc=12/lit=0/sh=0.000/z=-0.00324/zw=0.993502/fa=163.6/fc=163.6/fg=1/stp=-0.0439,-0.8148->0,0/tpp=0.85,0.21
```

and the owner table gives both materials' transform (`boot.log:1542-1543`):

```
ownmat 10 cc=12 fl=00000005 nst=3 fog=1 tex1=18623448 \
  uv=0.000061,0.000122,0.015625,0.015625 q=0.0625,0.1250 us=1.0000,1.0000 dim=32x32/32x32 mip=1 pt=0
```

Three things fall out of those numbers, and only the third is new.

**The five lanes are self-consistent.** `sc_s/q_s = 0.000061/0.0625 = 1/1024 = 1/(32·32)` — the
documented `1/(32·width)` in image space (`tgfx_c3d.c:2597`); `bias = 0.015625 = 0.5/32` exactly the
half-texel centre offset (`tgfx_c3d.c:2589`); `dim == pw×ph` so the pad lane is identity. Nothing in
the transform is off by a factor.

**`us`/`vs` are 1.0000 on every material this frame.** 34 textures uploaded, `natmipc … chains=0`, and
every `dim=` equals its padded twin (`32x32/32x32`, `64x64/64x64`, `64x16/64x16`). The padded-dimension
correction — the one term that *could* rescale a whole draw's texcoord density without touching geometry
— is never exercised in this scene, so it cannot be the band's mechanism either. (It stays live as a
risk for non-multiple-of-8 texture sizes; the census is now the thing that would show one.)

**The footprint is ≤1 texel per capture pixel.** `tpp=0.85,0.21`: at the probe pixel this surface moves
0.85 texels per capture pixel in u and 0.21 in v. That is *magnification*, not minification.

## 2. What that closes

iter 146 left "a per-draw fine-detail ENERGY deficit on textured draws" with two named suspects
(sampling quality and the mip chain) and one exoneration-by-lever (`nativemip 1` moved the frame
`6.0475 → 5.9146` and left every per-material ratio unchanged). The footprint closes the family
outright, without a lever:

* at ≤1 texel/px the hardware samples the **level-0 texel in all four taps**; a mip chain cannot be
  selected, so `nativemip`, `plan.mip`, `maxLevel` (`tgfx_c3d.c:2513`) are all irrelevant on these draws
  — which is *why* the lever was inert, and the inertness is now explained rather than repeated.
* bilinear vs point cannot lose energy at magnification either: both interpolate the same four texels,
  and a 0.85-texel step per pixel is nearly an identity resample.
* therefore the 21.66 residual on this rect is **not** a texel-fetch-quality difference. It is a
  *which texel* or a *what is composited on top of it* difference.

That last split is the one the next probe has to make, and it is now cheap: dump the native arm's
level-0 texel at `(txi,tiy)` (inverse of `c3d_tile_rgba8`, `tgfx_c3d.c:706`) and compare it with the
reference's pixel. If native-texel ≈ reference-pixel the sampling is faithful and the residual lives in
the composite; if it does not, the **upload** is what differs — and the column already prints the two
handles (`tex1=18623448` on mats 1-27 vs `0` on 28-32) that would explain a systematically wrong image.

## 3. Two facts to carry, not conclusions

**Negative texcoords are normal here and are not a bug.** `stp=-0.0439,-0.8148` is a wrapped coordinate
(Turok's tile tc are signed; `wrapc … nonrepeat=0 of 60` says every native plan asked REPEAT), so
`t=-0.8148` samples texel row `0.185·32 = 5`. It is recorded because a *wrap-mode divergence* between
the two arms would be invisible in every other column and would show up exactly here — as the same
coordinate reading a different texel. Every future `stp=` line should be read modulo 1 before it is read
as an error.

**The owners are the same geometry staged twice.** mats 10 and 11 print identical lanes, identical
`q`, identical `stp`, identical z to five decimals — iter 145's finding, re-measured. Two draws with the
same material state at an exact z tie produce the same pixels whichever wins, so the tie-break is *still*
not the residual. That is now true for a measured reason (identical transform) and not only for a
reasoned one (identical compare).

## Next step (named, falsifiable)

Read back the sampled texel: `txi,tiy` → unswizzle `s_textures[ti].tex.data` → print RGBA at the probe,
and compare against arm A's pixel at the same capture coordinate. Prediction if the sampling is faithful:
the native texel's RGB is within a few luma of A's *pre-fog* pixel; prediction if the upload is the
difference: it is not, and the two arms' images at this rect differ in the texture itself.
