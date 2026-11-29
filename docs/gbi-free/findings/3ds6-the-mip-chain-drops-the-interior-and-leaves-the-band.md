---
title: "3DS-6 — the mip chain is built, and it drops the interior while leaving the band alone (prediction held)"
type: finding
status: accepted
created: 2026-11-29
updated: 2026-11-29
source: session
iteration: 135
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, sampling, mipmap]
---

# 3DS-6 — the chain is real, the interior moved, the band did not

**Box NOT ticked** — the residual is still nowhere near parity (`mae 5.9146` on the arm). What this iteration
does is convert iter 135's handed-over hypothesis into a **measured lever with a cost**, and confirm the
decomposition it was predicted to satisfy.

> Prediction, written in `3ds6-the-mip-population-is-a-quarter-of-the-frame.md` §5 *before* the change:
> **"the interior mae drops, the band mae does not move."** Verdict below: interior −2.4 %, band −0.8 %.

---

## 1. What was built (`nativemip`, default OFF)

`c3d_tex_upload` grows the arm the Fast3D backend already had (`gfx_citro3d.cpp`'s `wantMips` path, deliberately
reused rather than reinvented): `C3D_TexInitMipmap` → linear POT level 0 with the source **wrapped** into the pad
→ box-filter of level 0 into each level (area average, alpha included) → each level tiled through the *same*
`c3d_tile_rgba8` bijection the single-level path uses → `C3D_TexLoadImage` per level → `C3D_TexFlush`.

The flag is then consumed **per draw**, which is the part iter 135 could not do: `C3dMatPlan.mip` becomes the
texture's LOD **ceiling** at the bind site —

```
ct->tex.maxLevel = (u8) (nm->plan.mip ? ct->maxlevel : 0);      /* full chain vs level 0 */
if (nm->plan.mip) C3D_TexSetFilterMipmap(&ct->tex, GPU_LINEAR);
```

— asserted **before** `C3D_TexBind` (the bind copies the param word into the command list) and per draw rather
than at create, because the `C3D_Tex` object is shared by content hash across materials; that is the wrap pair's
rule from iter 130, applied to the LOD range. `maxLevel = 0` clamps the LOD to level 0 for a draw that must not
see the chain, which is exactly the reference's `min_filters[mipmaps ? MIPMAP_LINEAR : 0]` (`gfx_pc.cpp:3200`).

Bounds and failure modes, all reported instead of taken on trust: capped at **256²** (3 CPU scratch buffers,
768 KB total, main heap, allocated on first use); over-cap or < 8 px logs `natmipchain: … over the 256x256 cap -
single level` once; `C3D_TexInitMipmap` failing on the linear heap logs once and falls back to the single-level
upload (never leaves `t->tex` half-built).

## 2. Behaviour-neutrality where nothing is asked, and the population

`nativemip 0` is the shipped default and reproduces iter 134's device capture **bit-identically**:

```
$ cmp /tmp/iter136_mip0.ppm /tmp/iter134_band.ppm          -> identical
```

With `nativemip 1`, from the same binary and config (`warp 2000`, frame 300):

```
[tgfx] native mask = 0x0000005f draw_supported=1 path_supported=0x00000057 nativemip=1
[tgfx3ds] natmipchain: 8x8 -> 8x8 levels 0..0 build OK                        (the 3DS-4 probe texture)
[tgfx3ds] natmipc f=10380 mip=1 of 60 native draws chains=36 uploads 34 tex slots linFreeKB=39212
```

**36 uploads carry a chain** in this scene, and the FCRAM cost is the number that had to be measured before this
could be more than a knob: `linFreeKB` is **39723 → 39212**, i.e. **511 KB** of linear heap for 36 chains —
0.5 MB, not the 33 %-of-everything the worst case suggested (the scene's world textures are small and the map
population is a quarter of the draws). The `chains` count is *cumulative uploads*, not live objects: texture
slots are reused after `C3D_TexDelete`, so it can exceed the live slot count, which is why the line now prints
both.

## 3. The measurement

Same binary, one cfg line apart (`mae` is the verdict metric; `tools/ppm_ab.py` prints its own definition):

| pair | mae | bad_pct (max,>10) | max_delta |
|---|---|---|---|
| `nativemip 0` vs `nativemip 1` (arm A/B) | **0.3149** | 0.0427 % | 15 |
| reference vs `nativemip 0` | 6.0475 | 27.39 % | 98 |
| reference vs `nativemip 1` | **5.9146** | 26.52 % | 98 |

And the decomposition the prediction named (`/tmp/iter130_A.ppm` = the Fast3D reference):

| region | `nativemip 0` | `nativemip 1` | Δ |
|---|---|---|---|
| whole frame (240×400) | 6.0475 | 5.9146 | **−2.2 %** |
| bottom 32 rows (the band) | 10.4885 | 10.4092 | −0.8 % |
| rows 0..207 (interior) | 5.6613 | **5.5237** | **−2.4 %** |

**The prediction held in shape**: the interior moves about three times as much as the band, and the band keeps
its own signature (high per-pixel correlation, half the reference's gradient energy, ~11 % brighter — a
magnification-regime difference, which a mip selector cannot be: the band is the nearest, *maximally magnified*
ground where neither arm engages a level above 0).

Two honest limits:

* The interior improvement is real but small (**−0.14 mae**), i.e. the mip level explains *part* of the
  interior's per-pixel decorrelation and not all of it. The rest is the other precision/sampling levers
  (half-texel bias in padded UV space, per-texel filtering of the alpha channel), still unmeasured.
* The band is **unchanged in class** and still ownerless (iter 134).

## 4. Instrument neutrality, asserted twice

The chain population number landed in a *second* build (the `natmipc` line gained `chains=`/`linFreeKB=`), and
that build's capture is `cmp`-identical to the previous arm's:

```
$ cmp /tmp/iter136_mip1.ppm /tmp/iter136_mip1b.ppm          -> identical
```

So recording the population did not move a pixel, which is what lets the numbers in §2 and §3 be quoted as the
same measurement. (The tree's final form differs from the measured binary by one `snprintf` format string, after
the last capture — a log-text edit, not a rendering one.)

## 5. What this hands over

1. **The band is now the largest single line item and it is exonerated from sampling-class causes**: not a
   material plan (134), not a cull (133), not the viewport/scissor (132), not wrap (130), not the mip selector
   (this). The remaining hypothesis family is the **magnification path itself** — a sub-texel UV/derivation
   difference that a bilinear fetch turns into blur-plus-lift. The discriminating measurement is the
   band-restricted mae above (`10.4092`), now cheap to compute, and the lever to try next is the half-texel bias
   in padded space (`tgfx_c3d.c`'s `uvx[0]` block: it currently centres with `0.5/pw`).
2. **The interior's remaining error is a different, smaller lever.** Since the mip level is now modelled, the
   next thing to try there is the sampler's *filter* per draw (`TGFX_MF_TEX_POINT` is still create-time on this
   backend — iter 82 measured it inert at HUD magnification, but the interior is minification).
3. **Default stays 0.** `nativemip 1` is a measured arm, not the shipped configuration: it is 0.5 MB of linear
   heap and −2.2 % mae on one scene, and Mandarine is not a hardware oracle (CLAUDE.md §11.1). Flipping the
   default wants an on-device A/B of the band and the interior, which is a real-3DS task.

## 6. Files

* `port/src/tgfx_c3d.c` — `C3dTex.hasmips/maxlevel`; `c3d_mip_scratch`/`c3d_mip_build` (the box-filtered chain,
  256² cap, all three failure paths logged); `c3d_tex_upload` arm + `C3D_TexSetFilterMipmap` at create; the
  per-draw LOD ceiling + mip filter before `C3D_TexBind`; `natmipc` gains `chains=`/`linFreeKB=`; upload census
  gains the chain count.
* `port/src/config.c` — `g_cfg_nativemip` (`turok.cfg nativemip <0|1>`, default 0) + parse + save.
* `port/src/tgfx_common.c` — the boot announcement gains `nativemip=%d`, so "the lever armed on the device" is
  a logged fact rather than an assumption.
* `turok.cfg` (device, not tracked): `warp 2000`, `native s1,s2,s3,s4,s5,s7`, `capture_frame 300`, `debug 1`,
  `nativemip 0` then `1`.
* Artifacts: `/tmp/iter136_mip0.ppm` (== iter 134), `/tmp/iter136_mip1.ppm`, `/tmp/iter136_mip1b.ppm`
  (== mip1), `/tmp/iter130_A.ppm` (reference).

## 7. Patterns applied (vault citations)

* `30-architecture/patterns/gbi-interpreter-native-gpu-migration-seams.md` — the reusable shape reused verbatim:
  the chain build is Fast3D's own code, the flag is resolved into the *plan* (immutable, replay-safe) and
  asserted at apply time, never read live during replay.
* `30-architecture/patterns/before-planning-a-measurement-check-the-run-reaches-it.md` — the arm self-reports
  (`nativemip=1` at boot, `chains=… linFreeKB=…` per window, all three failure paths logged once), so "the
  lever moved nothing" and "the lever never armed" stay distinguishable.
* `30-architecture/patterns/the-draw-that-owns-the-differing-pixels-is-not-the-draw-that-makes-the-difference.md`
  — §3's decomposition is the same discipline one level up: a *population* lever (`mip`), once obeyed, must be
  scored per region, because it is predicted to move one and not the other.
* `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md` —
  used in both directions here: the default arm is `cmp`-identical to the previous iteration (neutrality), and
  the instrument-only build is `cmp`-identical to its own arm (neutrality again), which is why the one pair that
  *did* differ (`mae 0.3149`) is attributable to the chain and nothing else.
