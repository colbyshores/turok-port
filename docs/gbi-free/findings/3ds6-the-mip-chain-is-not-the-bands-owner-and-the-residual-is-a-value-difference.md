---
title: "3DS-6 — the mip chain is NOT the band's owner (one boot, 0.13 mae) and the residual is a per-pixel VALUE difference, not a displacement or a filter: two new ppm_ab.py switches"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 144
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, mipmap, metric, instrument]
---

# 3DS-6 — the named mip probe is refuted, and the residual is localised to one warm surface

**Box still NOT ticked** (device parity is `mae 5.9146` with the chain, `6.0475` without — the acceptance
threshold has not been met). This iteration spends the one boot iter 143 named (`nativemip 1`, band `sd`
column) and, when it came back flat, spends **no further boots** on two families it could rule out from the
already-captured artifacts — with two new switches in `tools/ppm_ab.py` so the next reader can re-derive every
number below from the tree (this repo's own rule: *a metric whose definition is not in the repo is a memory*).

Files read/changed: `port/src/tgfx_c3d.c:634-700` (upload, the chain build), `:2452-2484` (the per-draw bind),
`:2837` (`natmipc` census), `:3020` (`vmd` census), `:2874` (`vmrect` census), `port/src/config.c:130,457`
(`nativemip`), `tools/ppm_ab.py` (new `--by-grad`, `--shift`).

## 1. The named probe: `nativemip 1` — measured, and it is not the owner

One device boot, same frame lock as every 3DS-6 measurement (`warp 2000`, `capture_frame 300`), only the cfg
key changed. Both runs `VERDICT: BOOT_OK`; the chain arm is `/tmp/iter144_mip1.ppm`, judged against
`/tmp/iter130_A.ppm` (the Fast3D reference arm on the same device). Control arm = `/tmp/iter143_sp0.ppm`,
which is `cmp`-identical to iter 142's capture, so the frame lock still holds.

| arm | `mae` | `bad_pct` | band `0,280,240,344` mae | band mean RGB | band **sd** |
|---|---|---|---|---|---|
| reference (Fast3D) | — | — | — | 75.4/73.0/52.4 | **17.1** |
| `nativemip 0` (shipped) | 6.0475 | 27.39 % | 8.17 | 75.5/72.9/52.6 | **15.4** |
| `nativemip 1` | **5.9146** | 26.52 % | 8.02 | 75.4/72.8/52.5 | **15.4** |

The chain is real and it is not inert: the boot log shows `chains=36` built
(`[tgfx3ds] natmipc … chains=36 uploads 34 tex slots linFreeKB=39208`, `tgfx_c3d.c:2837`) versus `chains=0` on
the control arm, and linear-heap cost is 3 KB (39 719 → 39 208 KB free at the same census). But the *sampling*
population at this frame is one draw: `mip=1 of 60 native draws` at `f=300` (`mip=24` at `f=60`, so the
mip-asking sections are camera-dependent and this frame is nearly empty of them). A 0.13 `mae` gain on one
draw of sixty is the whole effect, and the band's `sd` does not move at all.

⇒ **The band's contrast deficit is not a mip-level disagreement.** Kept as a shipped-off lever
(`turok.cfg nativemip`, default 0 = byte-identical to the previous arm), because it is a real 2 % `mae`
improvement free of any other change — but it is *not* the 3DS-6 residual.

## 2. `--by-grad`: the residual does not follow the reference's high-frequency content

`--by-grad` (new, `tools/ppm_ab.py`) conditions the residual on the REFERENCE's own local gradient
(max |Δluma| over the four neighbours) and prints, per bucket, each arm's luma `sd` and their ratio
`sdB/sdA`. The question it answers: a FILTER/SAMPLING difference can only lose energy where the reference
*has* high-frequency content (ratio falls as the gradient rises); a uniform compression of the AC component
leaves the ratio flat.

```
  by-grad over (0, 280, 240, 344)   (shipped arm vs reference)
    |grad A|      n  g mean   A sd   B sd  sdB/sdA  resid B-A
          0-0     15   0.56  25.69  20.66    0.804      +3.42
          1-1    218   1.42  18.46  16.61    0.900      +1.33
          2-3   1563   3.02  17.35  15.45    0.890      -0.57
          4-7   5421   5.86  16.07  14.15    0.881      +0.33
         8-15   6095  10.96  16.32  15.10    0.926      +0.13
         16-+   1808  22.70  21.26  18.31    0.861      -0.97
```

The ratio has no trend across a 40× gradient span (0.80 → 0.93 → 0.86) and the mean residual is zero in every
bucket but the two smallest. ⇒ **the filter family (mip, mag/min filter, texel-centre quantisation) cannot own
this either** — a filter difference is definitionally gradient-shaped, and this residual is not. It also
independently confirms iter 143's reading that the defect is a *contrast* deficit and not a shift.

## 3. `--shift`: the geometric family is dead for this residual

`--shift R` (new) scores A against B sampled at `(x+dx, y+dy)` for every offset in `[-R, R]`. The identity is
the global minimum, in all three regions, by a margin that no neighbour comes close to:

```
  band      (0,280,240,344)  identity mae 8.168   best (+0,+0)  gain 0.000
  patch     (0,280,44,320)   identity mae 21.660  best (+0,+0)  gain 0.000
  interior  (60,120,180,340) identity mae 3.178   best (+0,+0)  gain 0.000
```

⇒ no integer displacement (viewport, rotation remap, stitch, subpixel) explains any of it: the two arms agree
on *where* every edge is and differ on *what value* lands on the pixel.

## 4. Where the residual actually lives — and a retraction of my own first reading

The band is not uniform. Two regions of the same capture, same arms:

| region | n | A mean RGB | B mean RGB | sd A/B | eq % | mae |
|---|---|---|---|---|---|---|
| `0,280,240,344` (the band) | 15360 | 75.4/73.0/52.4 | 75.5/72.9/52.6 | 17.1/**15.4** | 1.4 | 8.17 |
| `0,280,44,320` (its worst corner) | 1760 | 101.1/70.8/36.1 | 101.2/70.4/35.6 | 33.6/**28.5** | 2.3 | **21.66** |
| `60,120,180,340` (frame interior) | 26400 | 72.8/74.5/56.2 | 72.8/74.4/56.2 | 10.7/**10.7** | 37.3 | 3.18 |

Three facts that change what the next iteration should chase:

1. **The contrast deficit is confined to the near band.** In the interior `sd` is *equal* to 0.1 luma and 37 %
   of pixels are bit-identical — so "the TEV chain compresses contrast" is not a frame-wide statement, it is a
   statement about the near-field draws only.
2. **Inside the band it is confined to one warm, high-variance surface.** The 391 pixels with reference
   luma ≥ 100 (2.55 % of the band) sit in a single connected patch, bbox `x 0..43, y 280..318`, and that patch
   is the only place the band's `sd` differs. (Contributions: the patch is 11 % of the band's pixels but
   carries `21.66` of its `8.17` mae; the rest of the band is ~6.4.)
3. **Retraction — the patch is NOT "an object 35 luma darker".** Reading the luma distribution alone suggested
   exactly that (reference 114.8 vs native 81.3 over the bright population). The region statistic refuses it:
   inside the patch the two arms' **means agree to 0.1-0.5 per channel** (101.1/70.8/36.1 vs 101.2/70.4/35.6)
   while the `sd` is 33.6 vs 28.5. A darker object would move the mean; this moves only the amplitude. The
   patch is a warm (R ≫ G ≫ B) magnified surface whose fine detail is 15 % shallower in the native arm, with
   the light/dark redistribution symmetric — which is why every mean-fitted mechanism of iters 139-143 fit the
   cells and moved no band.

The censuses from the same boot put the patch inside **owner `#3` (`mat 34`, `cc=13`, `nst=3`, fog, `lit=1`,
`shade=0.477`, bbox `px 7..59, 229..466`)** — the only one of the five viewmodel-rect owners that is *lit* and
whose box covers `x …43, y 280..318`; `#0/#1` (`mat 10/11`, `cc=12`, `lit=0`) span `x -20..47, y 153..676` and
also cover it, so the patch is the intersection of one lit and two unlit surfaces and this capture's censuses
alone cannot say which one won the depth test there.

## 5. What is now ruled out, collectively

Across iters 136-144 the band's residual has survived, in order: the mip chain (136 magnitude-only, **144 with
`sd`**), fog placement and per-draw factoring (139/140), the mix's second unit (142/143, unreachable by flags),
per-stage algebra (143, ablation raises `mae` at every stage), the edge band and cull (133/134), and now
**filter/sampling** (§2) and **image-space displacement** (§3). What remains consistent with every measurement
is a per-draw *value* difference on a small number of near-field draws, dominated by one warm lit surface.

**Next probe (named, cheap, one boot):** make the depth-test winner at the patch readable instead of inferred —
stage a per-draw "who covered this rect" counter restricted to the patch rect (the `vmrect` census at
`tgfx_c3d.c:2874` already prints capture-px bboxes; add the patch as a second rect and print the owning
material of every draw whose box covers it *and* whose triangle covers the rect's centre). If the owner is
`mat 34` (`lit=1`, `shade=0.477`) the suspect is the lit path's amplitude — measure it against the reference's
own shade for the same vertices by publishing the interpreter's decoded `cn`-derived shade beside the native
`shade=` value, which is a second column on a line that already exists (`natshade`, `tgfx_c3d.c:2781-2800`).
If the owner is `mat 10/11` (`lit=0`, rgb = TEXEL0 by the TRILERP collapse) the suspect is the sampled texel
and the probe is the same one iter 85 ran for the `map`: the texture's byte sum in both arms at that draw.

**Instrument note:** `--by-grad` and `--shift` are read-only analyses of two PPMs, so every number above is
re-derivable without hardware:

```
tools/ppm_ab.py /tmp/iter130_A.ppm /tmp/iter143_sp0.ppm --region 0,280,240,344 --by-grad --shift 4
tools/ppm_ab.py /tmp/iter130_A.ppm /tmp/iter144_mip1.ppm --region 0,280,240,344
```
