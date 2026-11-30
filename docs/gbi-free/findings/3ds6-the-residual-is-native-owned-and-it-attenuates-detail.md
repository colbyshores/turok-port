---
title: "3DS-6 — the residual is confined to native-owned pixels by an in-frame control, and it ATTENUATES detail (hp ratio 0.611) — which points at the one sampler property the native arm is known not to mirror"
type: finding
status: active
created: 2026-12-03
updated: 2026-12-03
source: ralph
iteration: 180
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, sampling, instrument]
---

# 3DS-6 — an in-frame control splits the frame, and the native half loses detail

**Box NOT ticked** — no device boot this iteration, no renderer change, no new default. `mae 6.0475` /
`bad_pct 27.3875 %` stands ([`docs/gbi-free/ab/AB-3DS.md:12`](../ab/AB-3DS.md)). What this iteration adds is a
population instrument that every earlier attribution was missing, and the first *sharp* characterisation of the
residual it produces.

## 1. The gap in every previous measurement

Every 3DS-6 statistic so far (`mae`, `bad_pct`, `--by-luma`, `--by-grad`, `--partition`, `--cells`, `--cond-max`)
averages over the WHOLE frame. But the A/B arm is `native s1,s2,s3,s4,s5,s7`
([`docs/gbi-free/ab/AB-3DS.md:12`](../ab/AB-3DS.md)), i.e. S8-S12 (HUD 2D, automap, title, sun/flare, screen
effects) are still drawn by the **reference** in BOTH arms. Those pixels have to be **bit-identical**, so they
are a control that comes free with every capture: same frame, same scene, same camera, same cartridge bytes,
same upload — only the arm's *draw owner* differs.

No finding has ever split the frame that way. That is why a "contrast loss" could be measured frame-wide
([`findings/3ds6-the-residual-is-a-contrast-loss-not-an-additive-lift.md`](3ds6-the-residual-is-a-contrast-loss-not-an-additive-lift.md))
without anyone being able to say whether it *belongs* to the native draw or to the scene.

## 2. The instrument

`tools/ppm_hfprobe.py` — new, this iteration. Per cell it computes the LOCAL HIGH-PASS ENERGY
`hp = luma − gaussian(luma, σ=1.5)` for each arm and the ratio `std(hp_B)/std(hp_A)`, and classifies the cell by
its own `max |d luma|`: `0` ⇒ **reference-owned** (the control), `> 2` ⇒ **native-owned**, else ambiguous. A cell
is the unit because the boundary is a *draw* boundary — a triangle edge can straddle it, so a cell is counted
only when all its pixels agree.

The discriminating power is the shape of the statistic, not its size:

* a **value** difference (combiner rule, chain, constant, prim/env — the family iters 156-179 refuted one member
  at a time) scales/offsets the SAME detail pattern ⇒ ratio **1** while `mae` moves;
* a **sampling** difference (filter, LOD, texcoord scale/collapse) attenuates the detail itself ⇒ ratio **< 1**
  while the cell's mean barely moves.

## 3. Result (verbatim, standing pair)

`/tmp/iter161_A.ppm` (arm A `native 0`) vs `/tmp/iter161_B.ppm` (arm B), 240×400, both the md5s the standing row
records (`d1faf4ce…` / `9a9100fa…`):

```
  whole frame: mae 6.0475  luma-hp ratio 0.667     hp std: A 5.259  B 3.506
  reference-owned   cells   37  mae  0.0000  hp A 0.513 B 0.513  ratio 1.000  (29 detail cells)
  native-owned      cells  202  mae 26.9125  hp A 5.150 B 3.147  ratio 0.611  (202 detail cells)
  ambiguous         cells    1  mae  2.0000  ratio 0.983
```

Three things follow, and none of them were available before:

1. **The control is exact.** All 37 reference-owned cells are `mae 0.0000` and ratio `1.000`, i.e. the Fast3D
   seams reproduce bit-for-bit. So nothing scene-side (texture bytes, mesh, camera, upload) can be the residual —
   the same conclusion iter 176 reached on the PC leg, now established **inside one device frame**.
2. **The residual is 100 % native-owned.** 202 of 203 non-identity cells carry it, `mae` per cell = 26.9 (mean
   channel, cell max-difference). There is no diffuse frame-wide component to chase.
3. **The native draw LOSES detail, it does not mis-scale it.** hp ratio `0.611` — the native arm keeps 61 % of the
   reference's high-frequency energy at the same mean. A rule/constant/chain difference cannot do that; sampling
   can. This also explains, in one stroke, why every value lever since iter 156 was inert and why
   `nativeshadeprev` ([`docs/gbi-free/ab/AB-3DS.md`](../ab/AB-3DS.md) iter 169) produced a *global darkening*
   instead of a residual-shaped move.

## 4. The prime suspect, named from the code: per-draw `TEXTFILT`

The sampler filter is the one *sampling* property the native arm is **known** not to mirror, and the source says
so in place: at texture create the native path sets `C3D_TexSetFilter(&t->tex, GPU_LINEAR, GPU_LINEAR)` for every
texture, with the comment *"…is a MATERIAL flag and the sampler is a TEXTURE property, so a point-sampled draw
still gets bilinear here. Measured inert at the HUD's 2x magnification (iter 82)"*
([`port/src/tgfx_c3d.c:803-809`](../../../port/src/tgfx_c3d.c)). The reference **does** honour it per draw:
`GPU_TEXTURE_FILTER_PARAM f = linear ? GPU_LINEAR : GPU_NEAREST; C3D_TexSetFilter(...)`
([`port/fast3d/gfx_citro3d.cpp:1809-1814`](../../../port/fast3d/gfx_citro3d.cpp)), where `linear` comes from
`other_mode_h & (3<<G_MDSFT_TEXTFILT) != G_TF_POINT`.

Direction of the effect matches the measurement: native bilinear vs reference nearest ⇒ **native is the smoother
arm**, which is exactly what §3 measures (hp `0.611`, `sdB/sdA` 0.91 in every `--by-grad` bucket). Magnitude
matches too: a bilinear-vs-nearest difference is *inert at magnification* (iter 82's HUD, 2× up) and **large at
minification** (the world at 240×400), which is the regime every band region is in.

Also relevant, and it is the reason this stayed invisible: the native path already *computes* the flag —
`ud->point = (nm->mat.key.flags & TGFX_MF_TEX_POINT) ? 1 : 0` at
[`port/src/tgfx_c3d.c:3113`](../../../port/src/tgfx_c3d.c) — and then never applies it, so the value is recorded
in the uv debug block and consumed by nothing.

**Honest limit.** §4 is a *candidate with the right sign and the right magnitude*, not a verified cause: no boot
this iteration. The decisive test is one arm, not an argument.

## 5. NEXT (named, one boot, two directions in one run)

Apply the recorded flag at the native BIND site — `C3D_TexSetFilter(&ct->tex, point?GPU_NEAREST:GPU_LINEAR, …)`
beside the existing mip-filter line ([`port/src/tgfx_c3d.c:2970`](../../../port/src/tgfx_c3d.c)) — behind a
`turok.cfg` lever so the default stays byte-identical, and score the standing pair. Three outcomes and what each
means:

* the hp ratio for POINT materials returns to ~1 and `mae` falls ⇒ the residual is the filter, ship it;
* the ratio moves **above** 1 (native sharper than reference) ⇒ the native arm's POINT population is larger than
  the reference's, i.e. the `TGFX_MF_TEX_POINT` key is set on draws the reference samples linearly — a material-key
  capture question, not a sampler one;
* no movement ⇒ the flag is not set on the band owners at all, and the attenuation is a *LOD* effect; then the
  native mip lever (`nativemip 1`, already implemented) is the same experiment on the other axis.

## 6. Playbook

**"A frame with an un-migrated seam contains its own control: split the frame by draw owner before attributing
anything to the new path."** Two arm-wide statistics can never say whether a difference belongs to the native
draw — one cell-split did, for free, on a capture that had been scored twenty times. And: **check the SHAPE of a
residual before its size.** A value error preserves detail and moves the level; a sampling error preserves the
level and eats the detail. `mae` cannot tell them apart; a high-pass ratio can.
