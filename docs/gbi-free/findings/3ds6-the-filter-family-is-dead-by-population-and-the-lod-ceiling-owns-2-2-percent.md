---
title: "3DS-6 — the sampler FILTER is dead by population (the world carries no point-sampled material at all), and closing the LOD ceiling is worth 0.13 mae of the 6.05"
type: finding
status: active
created: 2026-12-03
updated: 2026-12-03
source: ralph
iteration: 181
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, sampling, instrument, lever]
---

# 3DS-6 — the filter lever was inert because the population is empty, not because the effect is small

**Box NOT ticked.** No renderer change to the default path, no new default, both levers default-OFF. The
standing row is unchanged (`mae 6.0475`, `bad_pct 27.3875 %`,
[`docs/gbi-free/ab/AB-3DS.md`](../ab/AB-3DS.md) tail). What this iteration adds is the **first member of the
sampling family killed by a population count rather than by an effect size**, and the size of the other member.

## 1. The unit, implemented as iter 180 §5 specified it

`nativepoint <0|1>` — the per-draw sampler filter, declared at
[`port/src/config.c:260`](../../../port/src/config.c), parsed at `:592`, saved at `:678`, and asserted at the
native **bind** site for BOTH states:

```c
if (g_cfg_nativepoint) {
    GPU_TEXTURE_FILTER_PARAM f = (nm->mat.key.flags & TGFX_MF_TEX_POINT)
                                 ? (GPU_TEXTURE_FILTER_PARAM) GPU_NEAREST
                                 : (GPU_TEXTURE_FILTER_PARAM) GPU_LINEAR;
    C3D_TexSetFilter((C3D_Tex *) gtex, f, f);
}
```

([`port/src/tgfx_c3d.c:2982-2998`](../../../port/src/tgfx_c3d.c), immediately before `C3D_TexBind`, beside the
wrap re-assert and the `maxLevel` re-assert — all three are properties of the shared, content-hash-keyed
`C3D_Tex` object, which is why none of them can live at create time). The LINEAR arm of the `if` is deliberate:
skipping it would leave a point draw's `GPU_NEAREST` on the texture for the next linear draw.

## 2. Result 1 — the arm is byte-identical, and the boot log says why

| arm | guest cfg | capture md5 |
|---|---|---|
| A | `native 0` | `d1faf4ce184ad37ca05fdeff03834481` (standing) |
| B | `native s1,s2,s3,s4,s5,s7` + `nativepoint 1` | `9a9100fa63e0bcd313c47465b5ca1a13` |

`mae 6.0475`, `bad_pct 27.3875 %` — **B is byte-identical to the standing native arm.** Not "the effect is
small": the frame did not move a bit.

The same boot's material dump is the reason, and it is a count, not an argument. All **32** world materials
print `pt=0`:

```
[tgfx3ds] ownmat 1 cc=12 fl=00000005 nst=3 fog=1 … mip=1 pt=0
[tgfx3ds] ownmat 3 cc=13 fl=00001401 nst=3 fog=1 … mip=0 pt=0
```

(`[tgfx3ds] ownmat` lines, arm-B `boot.log`, SD `sdmc:/3ds/turok/boot.log`; `fl` is `mat.key.flags`, and bit 11
= `TGFX_MF_TEX_POINT` is clear in both flag values present — `0x00000005` for the `cc=12` world class and
`0x00001401` for the `cc=13` weapon class.) `pt=1` appears **zero** times in the whole boot.

That is not a property of the frame; it is a property of the *publisher*. `TGFX_MF_TEX_POINT` is set in exactly
one place in the tree — the HUD's 2-D quad staging,
[`src/PR/tengine/onscrn.c:3675`](../../../src/PR/tengine/onscrn.c) — so **no world section ever publishes the
bit**, and a lever that keys off it can only ever assert the create-time default for the world. The lever is
therefore not merely inert on this frame; it is *structurally* unable to change a world pixel until a section
path publishes the flag.

## 3. Why this exonerates the filter rather than merely failing to confirm it

The tempting reading of §2 is "the key-capture is lossy, so fix the capture and the filter effect will appear."
The **GL leg closes that door**: `tgfx_gl.c` consumes the SAME bit
([`port/src/tgfx_gl.c:1494`](../../../port/src/tgfx_gl.c), `:1536`), so the PC native arm also samples bilinear
for every world material — and it realises the same frames at `mae 0.90 / 0.95` against the same reference
([`findings/3ds6-the-mask-is-not-the-mechanism-the-same-material-key-realises-at-0-95-on-gl.md`](3ds6-the-mask-is-not-the-mechanism-the-same-material-key-realises-at-0-95-on-gl.md)).
A bilinear-vs-nearest world would cost far more than 0.95 mae on PC; it costs 6.05 on the device. So the
reference's world draws are bilinear on both legs, the native arm's create-time `GPU_LINEAR` *matches* them, and
the sampler filter is exonerated **for the world by construction** — the only place it could still differ is the
HUD/2-D population, which is un-migrated (seam S10) and therefore identical in both arms.

## 4. Result 2 — the other axis, measured: the LOD ceiling is real and worth 2.2 %

| arm | guest cfg | mae | bad_pct | md5 B |
|---|---|---|---|---|
| B (standing) | `native s1,…,s7` | 6.0475 | 27.3875 % | `9a9100fa` |
| B′ | + `nativemip 1` | **5.9146** | **26.5135 %** | `dd1afda8` |

`mae −0.1329` (−2.2 %), `bad_pct −0.874 pp`. A real, non-zero movement — `nativemip` is a runtime lever
already implemented (iter 135), so this cost one boot and no build. It says the shipped arm does sample level 0
where the reference blends a chain, and that closing the gap recovers **0.13 of 6.05**. The remaining 5.91 is
therefore *not* the LOD range either.

**So both members of the sampling family are now measured dead** — the filter by population (§2-3), the LOD
ceiling by effect size (§4) — and iter 180's attenuation (hp ratio `0.611`) is a fact in search of a different
mechanism. That is a retraction of iter 180 §4's *candidate*, not of its observation: the native half really does
carry 61 % of the reference's high-pass energy at the same mean, and neither the filter nor the mip range produces
it.

**Where that leaves the search.** A `std` ratio below 1 with the mean preserved needs an operation *inside* the
draw that removes variance per pixel. What is left, in order of how much of the draw it touches: (a) the s16
fixed-point texcoord path (`uv_quant` / the `uvx[1]` quadratic scale) — the one *interpolant* the C3D arm has and
the GL arm does not; (b) the TEV chain's per-stage rounding on a 6-bit input (`const_collide=14`,
`need_literal=51` are the predicted residuals already recorded); (c) the shade lane, already measured to be a
global darkening rather than an AC owner
([`findings/3ds6-the-shade-lane-is-not-the-ac-owner-and-the-default-arm-stays-byte-identical.md`](3ds6-the-shade-lane-is-not-the-ac-owner-and-the-default-arm-stays-byte-identical.md)).
(a) is the only one of the three that has never been ablated.

## 5. A harness defect this iteration found the hard way

`tools/ralph_3ds_ab.sh` refuses to score when **A == B** ("the mask was inert"). It has no defence against
**B′ == the standing B** — a lever that changes nothing at all — and that is what happened here: the run printed
`VERDICT: AB_OK` with the standing `mae 6.0475`, which reads exactly like "the lever is neutral", when the
stronger and more useful statement is "the lever did not execute". The arm-identity guard needs the third
comparison (B′ against a known baseline-B md5); until then a lever that is inert must be caught by *reading its
own arm's md5 against the standing row*, which is what §2 does. Nothing about the tool's numbers was wrong — the
missing guard is on interpretation, and it is the same class as the miscaptured-pair trap the tool was written to
prevent (iter 158 §1).

## 6. Playbook

**"Before scoring a lever, count its population."** Six 3DS-6 levers have now been built to reproduce a
reference behaviour; two of them were inert because the *input to the lever* had zero instances (this one, and
the `TGFX_MF_CULL_BACK` flag before it). A population count is one debug line in a dump that already exists — the
`ownmat` line already printed `pt=%d`, so the answer was in a boot log three iterations before anyone read it
that way. And: **an inert lever is not the same measurement as a neutral lever.** `mae unchanged` supports "this
axis does not own the residual" only if the axis was actually exercised; otherwise it supports nothing, and the
honest report is "inert (population 0)".
