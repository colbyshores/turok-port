---
title: "3DS-6 — the unbound second tile is UNUSED (flags, not the algebra, settle it) and NO single TEV stage owns the band: stage ablation raises the residual at every stage"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 143
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, tev, ablation, metric]
---

# 3DS-6 — unit 1 is unbound *and* unused; no single stage owns the band

**Box NOT ticked** (device parity is still `mae 6.0475`). This iteration closes the previous note's §5
hypothesis *by reading the material flags instead of arguing about the mix's arithmetic*, and then retires the
whole "one stage is adding the wrong term" family by **ablating each stage and re-measuring** — which is the
thing the previous three iterations could only reason about.

Files: `port/src/tgfx_c3d.c:1735-1770` (the lever), `port/src/config.c:161,460,538` (the key).

## 1. §5 is refuted: no native world material carries a second tile, and the mix is a no-op regardless

The census line the previous iteration added (`[tgfx3ds] vmd #N … flags=%08x t1=%d`,
`port/src/tgfx_c3d.c:2998-3009`) was read out of the device boot log for the five materials that own the
residual cells (`warp 2000`, `capture_frame 300`):

| `vmd` | mat | cc | nst | fog | flags | `TGFX_MF_TEX1` (1<<13) |
|---|---|---|---|---|---|---|
| #0 | 10 | 12 | 3 | 1 | `00000005` | **clear** |
| #1 | 11 | 12 | 3 | 1 | `00000005` | **clear** |
| #2 | 22 | 12 | 3 | 1 | `00000005` | **clear** |
| #3 | 34 | 13 | 3 | 1 | `00001007` | **clear** |
| #4 | 35 | 13 | 3 | 1 | `00001007` | **clear** |

`flags = 0x5` is `FOG|CULL_BACK`, `0x1007` adds `LIGHTING|NO_MIP` — in both cases bit 13 is **off**, so
`c3d_plan_build`'s `have_tex1` is 0 (`tgfx_c3d.c:1407`) and `c3d_plan_stage` maps `G_CCMUX_TEXEL1` to
`GPU_TEXTURE0` (the iter-129 rule, `tgfx_c3d.c:1220`). The `t1=` handles printed beside the flags
(`18591768`, `15130376`, `15133016`) are **stale register contents in the material struct, not a live tile**:
they are uninitialised whenever the flag is clear (`TGfxMaterial.tex1` is only filled by the HUD path,
`port/include/turok_gfx.h:257-262`), and the plan never reads them.

**And the arithmetic cannot matter even if a tile were bound.** `cc = 12` is
`G_CC_TRILERP__G_CC_MODULATERGB2` (`src/PR/tengine/geometry.c:655`), whose cycle 0 is
`TEXEL1, TEXEL0, LOD_FRACTION, TEXEL0`. With a single unit the plan classifies `TEXEL1` and `TEXEL0` both as
`C3D_S_TEX0` → both sources become `GPU_TEXTURE0`, `b == d` makes it `GPU_INTERPOLATE(a, b, c)`
(`tgfx_c3d.c:1195-1199`), so the stage evaluates `mix(t0, t0, c) = t0` for **any** coefficient `c`. The fact
that `G_CCMUX_LOD_FRACTION` currently falls into `c3d_plan_stage`'s `default:` branch and is drawn as the shade
(`tgfx_c3d.c:1233-1237`) is therefore *inert on the shipped path* — it would only matter on a material that
sets `TGFX_MF_TEX1`, and none does. Recorded so the next iteration does not chase it.

## 2. A stage-ablation lever, and what it measured

`turok.cfg nativestagepass <0..6>` neutralises the (n−1)-th TEV stage of every native plan to a pass-through
(`REPLACE(PREVIOUS)` on both pipes — the same neutralisation the chain's tail already uses, so the lever cannot
introduce a state the backend has not already ran). The override is applied to a **copy** (`C3dTevStage sv`) —
the plan, the censuses and every other arm are untouched; only what is written to the TEV changes.

Three device boots, same frame (`warp 2000`, `capture_frame 300`), each `VERDICT: BOOT_OK`, judged with
`tools/ppm_ab.py` against `/tmp/iter130_A.ppm` (the Fast3D reference arm on the same device):

| arm | stage neutralised | `mae` | `bad_pct` | band `0,280,400,344` mae | band mean RGB | band **sd** |
|---|---|---|---|---|---|---|
| `sp0` (shipped) | — | **6.0475** | 27.39 % | 8.17 | 75.5/72.9/52.6 | **15.4** |
| `sp1` | 0 = cycle 0 (TRILERP) | 19.7585 | 65.52 % | 26.57 | 43.4/43.2/34.6 | 25.1 |
| `sp2` | 1 = cycle 1 (TEXEL0×SHADE) | 7.3345 | 36.07 % | 8.51 | 75.6/73.5/54.4 | 14.8 |
| `sp3` | 2 = the appended FOG stage | 14.1942 | 55.74 % | 18.58 | 75.7/72.9/50.8 | 26.9 |

(`sp0` reproduces `6.0475` exactly and its PPM is `cmp`-identical to `/tmp/iter142_B.ppm`, so the lever's
default is byte-neutral and the capture is still frame-locked deterministic — the control arm for the table.)

Reference band mean for scale: `75.4/73.0/52.4`, **sd 17.1** (`tools/ppm_ab.py /tmp/iter130_A.ppm …
--region 0,280,400,344`).

Three facts:

1. **No stage's neutralisation lowers the residual — every arm is worse than the shipped one.** The residual is
   therefore not "one stage adding a wrong term" (a bad term, removed, would *reduce* `mae`); it is a
   *deficit* spread across the chain, which is consistent with everything iterations 136-142 retired
   (mip, fog placement, edge band, cull) and is the reason chasing stage algebra has stopped paying.
2. **The band's mean already agrees to ±0.2 luma** (`75.5/72.9/52.6` vs `75.4/73.0/52.4`) **while its
   standard deviation does not** (`15.4` vs `17.1`, i.e. **90 % of the reference's contrast**). That is the
   residual's measured form on this band: not a colour shift but **10 % of the contrast**, which is exactly why
   every mean-based hypothesis so far (iter 139's intercept, iter 140's fog factor, iter 141's mix constant)
   fitted the *cells* but no lever moved the *band*.
3. **The per-stage sensitivity is lopsided and worth knowing**: cycle 0 owns most of the image
   (`mae` 6.05 → 19.76), the fog stage next (→14.19), cycle 1 barely at all (→7.33). So a future fidelity
   change in this chain should be measured with the band's `sd` in the table, not only `mae` — a change that
   lifts `sd` toward 17.1 while holding the mean is the shape that closes this.

## 3. What this does *not* say

It does not say the native combiner is correct — `sp2` shows cycle 1 contributes almost nothing *in this band*,
which is only possible if the band's draws have `shade ≈ 1`, and that is itself a claim about the shade worth
one direct check (`c3d_census_shade` reports `lit=359 of 2580` at `f=2580`; the five owners are `lit=0` for
mats 10/11/22 and `lit=1` with `shade=0.477/0.474` for mats 34/35). It does not say the 3DS can express the
reference's fog gradient either — that is iter 140's per-draw-factor limit, unchanged.

**Next probe (named, cheap):** the band's `sd` deficit with the mean already right is the signature of a
*filter* difference over high-frequency texture content, and the one filter lever never measured on this band is
`nativemip 1` **with** the `sd` column (`iter 136` measured `mae` only, and iter 129's `TGFX_MF_NO_MIP` fix
was about the `map`, not the world). One boot: `nativemip 1`, same frame, band `sd` + `mae`.

**Instrument note:** the lever is cfg-only and defaults to 0, so a shipped build is unaffected; it is the
counterpart for TEV of what `nativefog`/`natcull`/`nativemip` are for their questions — one boot per hypothesis
instead of a paragraph of algebra.
