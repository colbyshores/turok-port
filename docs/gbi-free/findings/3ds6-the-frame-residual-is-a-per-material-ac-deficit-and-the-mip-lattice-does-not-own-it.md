---
title: "3DS-6 — the frame residual is a per-material AC deficit; the mip lattice is deterministic and does not own it"
type: finding
status: accepted
created: 2026-11-30
updated: 2026-11-30
source: session
iteration: 151
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, measurement-instrument, per-material, ac-deficit, mip, 3ds-6]
---

# 3DS-6 — the frame residual is a per-material AC deficit, and the mip lattice is not its owner

**Box state: 3DS-6 still OPEN. No source changed this iteration** — this is the first *use* of the instrument
iter 150 fixed (frame-boundary census + owner dump selected by `turokGfxRenderFrame()`), and it is a
measurement turn in the iter 85 sense. Two boots, one cfg lever between them.

---

## 1. What was run (exact, reproducible)

Both arms are the shipped `build_3ds/turok.3dsx` (`make -f Makefile.3ds` → *Nothing to be done*), `warp 2000`,
`capture_frame 300`, `debug 1`, native mask `s1,s2,s3,s4,s5,s7`, `tools/ralph_emu_check.sh --no-build
--capture-out … --secs 240/200` → `VERDICT: BOOT_OK` both times.

| arm | cfg | capture | frame-300 census |
|---|---|---|---|
| reference (Fast3D) | native mask off | `/tmp/iter130_A.ppm` (existing artifact, same warp/frame) | n/a |
| native, shipped | `nativemip 0` | `/tmp/iter151_B.ppm` | `draws=32 … band=23 of 32 … patchc cov=2` |
| native, mip chain | `nativemip 1` | `/tmp/iter151_mip1.ppm` | same, `owner f=299 probes=595/960` |

The owner lattice is now written **on the captured frame's boundary** (`c3d_owner_dump` at
`port/src/tgfx_c3d.c:2500`, gated on `want = rf == g_cfg_capture_frame`), so
`tools/ppm_ab.py --owner` can finally attribute a residual to a draw with no stationarity assumption.

## 2. The per-material table, and the fact that it reproduces exactly

`tools/ppm_ab.py /tmp/iter130_A.ppm <B> --owner ownermap.pgm --owner-log boot.log`, `nativemip 0`:

```
    mat  probes     mae    sdA    sdB  sdB/sdA  signed  cc  flags
     29      15   25.59   11.8   11.0     0.93   -0.84  13  00001007
     30       1   20.99    9.8    4.8     0.49  -19.80  13  00001007
     31       6   15.48   13.2   15.3     1.16  +12.88  13  00001003
      4      15   11.80    9.2    7.3     0.79   +1.33  13  00001401
     10      98   10.53    8.9    5.8     0.65   +1.17  12  00000005
      2      32    7.01    5.5    5.2     0.94   -1.79  12  00000005
      8     128    6.66    5.4    4.6     0.85   -0.56  12  00000005
      6      97    6.33    5.5    3.4     0.62   +0.79  12  00000005
     22      54    5.48    4.7    3.5     0.75   +0.52  12  00000005
     15      54    1.79    2.0    1.6     0.77   +0.17  12  00000005
     23      26    1.44    1.6    1.4     0.84   -0.27  12  00000005
      9      14    1.21    2.5    2.4     0.96   +0.36  12  00000005
     16      16    1.07    2.4    1.7     0.73   -0.31  12  00000005
      5      15    0.80    2.0    1.9     0.95   +0.03  12  00000005
     17      24    0.11    1.4    1.4     1.00   -0.00  12  00000005
```

Frame totals: `mae 6.0475`, `bad_pct 27.3927 %` (max>10/255), `diff_pct 77.46 %`, `max_delta 98`.

**The table is deterministic.** The `nativemip 1` boot gave *byte-identical rows* for every `mip=0` material
(`25.59 / 20.99 / 15.48 / 11.80` — those four rows repeat to the printed precision) and small moves only on the
rows the lever can reach (§3). Two independent boots, two independent captures, one residual per draw to
0.01 luma. That is what makes the rest of this table quotable at all: the A/B plus the owner lattice is a
*measuring* instrument now, not a scene-drift lottery.

## 3. `nativemip 1` fires, helps ~2 %, and does not own the band

`mae 6.0475 → 5.9146`, `bad_pct 27.39 → 26.52`. Per material, exactly the `cc=12 fl=00000005 mip=1` rows move
(`mat 8` 6.66→5.96, `mat 2` 7.01→6.32, `mat 22` 5.48→5.45, `mat 9` 1.21→0.96, `mat 16` 1.07→0.96, `mat 5`
0.80→0.71, `mat 23` 1.44→1.35) while `mat 10`/`mat 6` and every `cc=13 mip=0` row are unchanged to the
printed precision. So the chain is being uploaded and sampled (it is not a no-op), it is *mildly* more
faithful — which is expected, because the reference does sample a chain for these sections
(`geometry.c:905` publishes `TGFX_MF_NO_MIP`; `gfx_pc.cpp:1372` realizes it as the mip filter) — and it still
leaves the band's residual standing.

That retires the mip/sampling family **at frame scope**, not just at the viewmodel rect where iters 144/147/148
retired it. Those retirements were correct but *rect-scoped*: the band's covering draws are `cc=13 mip=0`
(ownmat table, `mat 29/30`), so a `cc=12` mip question could never have shown up there.

## 4. Where the residual actually lives, measured on the captured frame

Two regions of the *same* pair of frames, half-open capture coordinates:

```
      rect                n    A mean RGB        B mean RGB      sd A/B   eq%    mae
(0, 280, 44, 320)      1760   101.1/70.8/36.1  101.2/70.4/35.6  33.6/28.5   2.3  21.66
(100, 110, 240, 270)  22400    78.4/77.9/61.9   78.5/77.9/61.9   3.6/ 3.6  83.3   0.23
```

* The interior is **83.3 % bit-identical at `mae 0.23`** — 23 % of the frame is *done*. The 3DS portrait capture
  is 240×400; `capture x ≥ 100` is the game's far/horizontal field, `capture x < 100` is the near field
  (iter 149 §2's ground→horizon→sky ramp runs along `capture_x`).
* The near band matches **means to 0.1 luma** while its luma sd falls 33.6 → 28.5 (ratio 0.85) and only 2.3 % of
  pixels are exact. Mean preserved + AC lost = a contrast compression on the near field, which is the same form
  iter 139 measured for the whole frame and iter 144 measured as gradient-flat on the rect.
* Whole-frame `--by-grad` (mip-on arm) keeps that shape across every gradient bucket:
  `0.931 / 0.908 / 0.878 / 0.899 / 0.903 / 0.827` with signed residual `+0.06 … +1.68`. A filter/downsample
  difference concentrates its loss at high gradient; this is flat-to-slightly-worse-at-edges, i.e. **the AC is
  missing uniformly, not where the detail is.** That is a *value* difference multiplied over the surface, not
  a resampling of it.

So the residual's shape is now stated with the owner table beside it: the near band is owned by a handful of
`cc=12` draws (`mat 8/10/6/22`, 128+98+97+54 lattice probes) plus the small `cc=13` weapon draws whose *area* is
small (15+1+6 probes) but whose `mae` is the largest in the frame (25.6/21.0/15.5).

## 5. `pred` is now formally retired for `lit=1` rows

The census's `pred` is `texel × (csum/q)` + fog (`port/src/tgfx_c3d.c:3269-3295`), and `csum` is the
interpolated `p[6..8]` lane, which the expansion fills from `v->cn.rgba[]` with the comment "cn is EITHER a
0..255 colour OR an int8 normal" (`port/src/tgfx_c3d.c:3630-3637`). For `mat 29` the census reads
`cn=199,95,206` ⇒ `(-57, 95, -50)` after the int8 reinterpretation, and `c3d_census_shade`
(`port/src/tgfx_c3d.c:3034-3036`) performs exactly that reinterpretation before lighting. So on any `lit=1`
row `pred` multiplies a texel by a *normal*. Gate it (or print `pred=-`) and never read it as evidence again —
iter 148 did, and iter 149 spent a section retracting it.

What survives from the same row is the texel: `mat 29` samples `b99067` = (185,144,103) at the rect centre, and
its per-draw shade census is `sh=0.605`, so `texel × 0.605 ≈ 112 R` against the rect's reference mean of
`101 R`. **The texture and the mean magnitude are in the right place**; what is missing is contrast.

## 6. One instrument defect worth fixing before it is read again

`ownmat` prints its texture column as `tex=%d` from `mat.tex1` (`port/src/tgfx_c3d.c:3401-3406`):
27 distinct materials report the *same* value `18623592` while the weapon draws report `0`. A column that
prints one repeated number for 27 different `dim=` pairs is either a genuinely shared second tile handle or a
stale field, and the name makes it unreadable either way. Rename to `tex0/tex1` (or print both) before using it
to argue anything about texture identity.

## 7. Disposition and the next named probe

* **Live:** the near band's residual is a **uniform AC compression with matching mean**, owned mostly by the
  `cc=12` world class and, per-pixel worst, by the `cc=13` weapon draws. Texture content, texel scale
  (`tpp 0.61,0.19` magnification), fog (`fa=fc=0`, `fg=1`), depth ordering and filtering are each retired by
  measurement.
* **Retired:** the mip chain as the band's or the frame's owner (measured, per material, §3); `pred` for
  `lit=1`; "the residual is the viewmodel only" (it is the near band, of which the viewmodel is the extreme).
* **NEXT (named, one boot, one lever):** the only remaining multiplicative factor common to both owner classes
  is the **shade lane the shader computes from that normal**. Make it ablatable and measure it: a
  `nativeshade <0|1>` plan flag that forces the vertex colour to `(255,255,255,α)` after lighting (so a
  `TEXEL0*SHADE` combiner becomes `TEXEL0`), then one boot at `capture_frame 300` on each arm.
  If the band's `sdB/sdA` moves toward 1.0 the owner is the lighting/shade computation; if it stays ~0.85 with
  unchanged `mae` profile, the owner is downstream of the shade (combiner constant or the fetch), and the next
  probe is `nativestagepass` on the covering stages — the lever that already exists
  (`port/src/config.c:460`, `g_cfg_nativestagepass`).

## 8. Lesson

A residual that has resisted twenty rect-level attributions was not one mechanism; the frame-level,
per-draw table said so in one boot. And the table is only quotable because the *same rows* came back from a
second boot: **an A/B instrument should be run twice before its ranking is used for attribution** — the
reproducibility check costs one boot and converts "the scene drifted" from an assumption into a number.
