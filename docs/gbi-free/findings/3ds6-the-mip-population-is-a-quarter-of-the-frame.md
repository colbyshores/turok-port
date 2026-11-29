---
title: "3DS-6 — 1–24 of 60 world draws per frame ask for the mip chain the native sampler does not own, and the wrap population is ~0"
type: finding
status: accepted
created: 2026-11-29
updated: 2026-11-29
source: session
iteration: 135
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, sampling, instrumentation]
---

# 3DS-6 — the mip population is real and the wrap population is empty

**Box NOT ticked.** This iteration does not change a pixel: the device capture is `cmp`-identical to iter
134's (`/tmp/iter135_frame.ppm` == `/tmp/iter134_band.ppm`) and the pair is still `mae 6.0475`, reproducing
the reference comparison to four decimals. What it does is turn iter 134's handed-over hypothesis
("*a min-filter difference is the one sampling lever still unmodelled*") from a suspicion into a
**population**, and it retires the wrap lever by the same measurement.

---

## 1. The instrumentation is record-only on purpose

`TGFX_MF_NO_MIP` is the material's mirror of the reference's per-draw `rdp.tex_lod`
(`port/include/turok_gfx.h:229-236`, published by `src/PR/tengine/geometry.c:903-906`: the reference samples
the **mip chain** for an `TEXTURE_FORMAT_MM16RGBA` section and **level 0** for everything else, via
`gfx_pc.cpp:3200`'s `min_filters[mipmaps ? MIPMAP_LINEAR : 0]`). This backend has never modelled it, and
the reason is not an omission in the planner: `c3d_tex_upload` allocates with **`C3D_TexInit`** — a single
level (`port/src/tgfx_c3d.c`, `c3d_tex_upload`). There is no chain to sample, so for the native arm *both*
classes of draw already sample level 0, and "consuming" the bit would be a `C3D_TexSetFilterMipmap` write
against an object that has no level 1.

So the flag is now resolved into the plan (`C3dMatPlan.mip`, alongside the wrap pair, for the same reason:
replay must not read live material state) and **counted**, not obeyed. Behaviour-neutrality is asserted by
measurement, the same way iter 130's wrap rule was: the captured frame is bit-identical to the previous
iteration's.

## 2. The number

```
[tgfx3ds] natmipc f=9960  mip=24 of 60 native draws
[tgfx3ds] natmipc f=10020 mip=21 of 60 native draws
[tgfx3ds] natmipc f=10080 mip=17 of 60 native draws
[tgfx3ds] natmipc f=10140 mip=13 of 60 native draws
[tgfx3ds] natmipc f=10200 mip=9  of 60 native draws
[tgfx3ds] natmipc f=10260 mip=7  of 60 native draws
[tgfx3ds] natmipc f=10320 mip=3  of 60 native draws
[tgfx3ds] natmipc f=10380 mip=1  of 60 native draws
[tgfx3ds] natmipc f=10440 mip=24 of 60 native draws      <- the captured frame's window
```

**1 to 24 of 60 draws per frame, mean ≈ 13 (≈ 22 %)**, cycling with a period of ~8 report windows (~480
stager calls) as the view rotates. The named population is homogeneous — every `natmip` announce is the
same material class:

```
[tgfx3ds] natmip cc=12 flags=00000005 tex=1 (reference samples mips here)
[tgfx3ds] natmip cc=12 flags=00000005 tex=4 (reference samples mips here)
```

`cc=12`, `flags=0x5` = `TGFX_MF_FOG | TGFX_MF_CULL_BACK`, `NO_MIP` clear. One combiner, several textures —
i.e. one *surface class* (the world's alpha-textured `MM16RGBA` sections), not a scattering of odd drawers.

## 3. The same line retires the wrap lever

```
[tgfx3ds] wrapc f=10440 nonrepeat=1 of 60 native draws
[tgfx3ds] wrapc f=10500 nonrepeat=0 of 60 native draws
[tgfx3ds] wrapc f=10560 nonrepeat=0 of 60 native draws
```

iter 130 built the wrap rule (plan-time resolve + per-draw re-assert) and measured that it moved nothing.
This is the *population* explanation for that result: on this scene **0–1 draws per frame ask for a
non-repeat wrap**. The rule is correct and load-bearing in principle, and it had essentially no pixels to
act on. That closes the wrap line of enquiry rather than leaving "the rule ran but did not help" ambiguous.

## 4. Where this leaves the residual (unchanged numbers, decomposed)

Re-measured on the iter-135 capture against `/tmp/iter130_A.ppm` (the Fast3D reference):

| region | mae |
|---|---|
| whole frame (400×240) | **6.0475** |
| bottom 32 rows (the band) | **10.4885** |
| rows 0..207 (the interior) | **5.6613** |

That reproduces iter 134's decomposition (10.86 / 5.31 under its slightly different band definition) and
therefore keeps iter 134's two-signature reading intact:

* **interior** — matched means, matched sd, *un*correlated per pixel: a per-pixel sampling/precision
  difference. A quarter of the frame's draws are sampling a different *level* of the same texture in the two
  arms (level 0 here, mip chain there), so this is a **named, quantified candidate** for that half — not a
  proof. It does not explain the band: the band is maximally *magnified* ground, where the mip selector does
  not engage in either arm, so mip parity cannot blur or lift it.
* **band** — correlated structure, half the reference's gradient energy, ~11 % brighter: a
  magnification-regime signature (a sub-texel UV/derivation difference, which a bilinear fetch turns into
  blur), separate from the level question.

## 5. What this hands over

1. **Build the chain** (next iteration, falsifiable): allocate world textures with `C3D_TexInitMipmap` +
   box-downsample the levels, gate it on a cfg knob, and have the plan assert the mip filter per draw
   (exactly the wrap pattern: resolve in the plan, re-assert before the bind, because the `C3D_Tex` object is
   shared by content hash across materials). Prediction to test: **the interior mae drops, the band mae does
   not move.** Cost to watch: +33 % linear heap on every world texture (report `linFreeKB`, already printed
   every 128 uploads) — if it does not fit, the fallback is to build chains only for the textures the
   `natmip` population names, salted at first mip-asking draw.
2. **The band is still ownerless and now also mip-exonerated** — the next lever there is the magnification
   path itself (UV scale / half-texel bias in padded space, `tgfx_c3d.c`'s `uvx[0]` block), and the
   discriminating measurement is the band-restricted mae above, which is now cheap to compute.

## 6. Files

* `port/src/tgfx_c3d.c` — `C3dMatPlan.mip` (+ the field comment that states why it is record-only on this
  backend: `C3D_TexInit` allocates one level); resolved in `c3d_plan_build` beside the wrap pair; staged
  tally `s_mip_nr` + the one-shot `[tgfx3ds] natmip` announce; the per-frame `[tgfx3ds] natmipc` line beside
  `wrapc`; reset in `tgfx_c3d_native_frame_reset`. No draw decision changed.
* `turok.cfg` (device, not tracked): `warp 2000`, `native s1,s2,s3,s4,s5,s7`, `capture_frame 300`,
  `natcull 0`, `debug 1`.
* Artifacts: `/tmp/iter135_frame.ppm` (== `/tmp/iter134_band.ppm`), `/tmp/iter130_A.ppm` (reference).

## 7. Patterns applied (vault citations)

* `30-architecture/patterns/before-planning-a-measurement-check-the-run-reaches-it.md` — the new lines
  self-report their population (`natmipc … of 60`, `wrapc … of 60`), so "the lever is inert" and "the lever
  was never armed" stay distinguishable; the *interval* (1..24) is printed rather than one window quoted as
  the number.
* `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md` —
  used the other way round, as a behaviour-neutrality assertion (`cmp`-identical capture ⇒ the recording did
  not change rendering).
* `10-projects/turok/findings/p1-map-residual-sampler-levers-were-create-time-and-the-minified-alpha-is-the-difference.md`
  — the create-time-lever class, and the reason this iteration stops at "record": the assert has to live at
  **plan/apply** time (as the wrap rule does), not where the texture is created, or the shared `C3D_Tex`
  object keeps whichever sampler the last create wrote.
* `30-architecture/patterns/the-draw-that-owns-the-differing-pixels-is-not-the-draw-that-makes-the-difference.md`
  — §3 is the same discipline applied to a *state* lever: a rule with no population cannot be a cause.
