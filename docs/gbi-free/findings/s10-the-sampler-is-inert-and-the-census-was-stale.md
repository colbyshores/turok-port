---
title: "S10 — the sampler filter is measurably inert (so it is not the residual), and the earlier block census was taken against a stale capture set"
project: turok
branch: experimental/gbi-free
seam: S10
date: 2026-12-01
status: finding
tags: [gbi-free, s10, hud, ab-parity, instrument-defect]
---

# S10 — the sampler filter is inert; the residual is not the sampler

Iteration 82. Three results, all measurement, no behaviour change landed. The value here is that two
*queued* hypotheses are now closed with evidence, and one previously reported number set is retracted.

## 1. The staged path really is running (so the residual is real)

`TUROK_NATIVE_HUDLOG=1` on the `pause` scene (`TUROK_WARP=0 TUROK_FAKEINPUT=9`, capture frame 90 —
the exact scene row from `tools/golden_capture.sh`) prints **9 staged blocks per frame**, e.g.

```
[hud] tex=43 px=(18,226 32x22) ndc=(-0.887..-0.688, -0.883..-1.067)
[hud] tex=48 px=(0,16   32x32) ...
```

with the y descending frame-to-frame (248 → 226 → 215 …) = the pause box's slide-in. So
`COnScreen__Draw16BitGraphic` → `on16_stage` is live on this scene and the A/B residual is a genuine
native-vs-reference difference in these draws. (A first attempt at this probe printed nothing because
I dropped `TUROK_FAKEINPUT=9` from the scene's env — the pause menu never opened, so nothing staged.
The scene table lives in `tools/golden_capture.sh`, not `tools/golden_ab.sh`.)

## 2. Closed: the UV centre bias. It was already zero.

Hypothesis: the reference skips Fast3D's `+0.5`-texel corner→centre correction for a texrect
(`if (!is_rect)` at `port/fast3d/gfx_pc.cpp:2131-2145`), so the native quad — whose UVs span the same
`0..1` corner range — could be sampling half a texel away.

**Already handled**, in the prim-kind branch I had not read: `tgfx_draw_dyn_mvp`'s
`TGFX_PRIM_QUADS_NDC` case forces `glUniform2f(s_u_uvBias, 0.0f, 0.0f)`
(`port/src/tgfx_gl.c:2417`), with the same citation. I added a `TGFX_MF_UV_NOBIAS` material flag and a
`TUROK_NATIVE_HUDNOBIAS` A/B lever to test it, and the two arms produced **byte-identical PNGs**
(`md5 6c11db1e…` both) — the flag was reaching a uniform that was already zero. Both additions are
reverted; the tree carries no trace of them.

## 3. Closed harder: the sampler filter is INERT at this magnification

Iteration 81 reported that forcing `G_TF_POINT` made the HUD blocks **worse** (block mean Δ 43.5 → 57.5,
frame gate 4.92 % → 5.54 %), and queued "the reference samples closer to bilinear than to nearest".

Measured again, now with the bias confirmed zero: `s_on16_tex_point = 1` (nearest on both filters) and
`s_on16_tex_point = 0` (bilinear + mip) give the **same gate to four decimals**
(`mae=2.50 bad_pct=5.1338 max_delta=144.00 diff_pct=51.1647`). At the HUD's 2× magnification with
corner-exact UVs every sample lands on a texel centre, so nearest and bilinear are mathematically the
same filter here — the earlier "point is worse" number cannot have come from this comparison.

**Retraction (the inference, not the observation).** The 43.5 / 57.5 block census and the
`2.590 mae / 4.131 %` gate pair quoted in
`s10-hud-opaque-alpha-and-the-point-filter-refutation.md` §2–§3 do not reproduce from the current
binary: the same scene now measures **`mae=2.50 / bad_pct=5.13 %`**, and `bad_pct` moved the *wrong way*
relative to that pair. `s10-hud-opaque-alpha-and-the-point-filter-refutation.md` §2 itself warns that
"the earlier numbers in this session were taken against a stale `/tmp` PNG set". The mechanism it fixed
(`TGFX_CC_MODULATERGB` = `MODULATEI` ⇒ alpha from SHADE ⇒ opaque blocks, `lib/ultralib/include/PR/gbi.h:480-485`)
is a real code defect and stays fixed; only the *magnitudes* attributed to it are withdrawn.

## 4. What the block pixels actually look like now (the next probe)

`pause` capture at 640×480 (the game's 320×240 HUD quad is magnified 2×), row y=420, x=40..45:

| x | reference | native |
|---|---|---|
| 40,41 | `(57,57,65)` `(57,57,65)` | `(57,57,113)` `(59,59,136)` |
| 42,43 | `(57,57,41)` `(57,57,41)` | `(58,58,144)` `(67,66,121)` |
| 44,45 | `(106,98,16)` `(106,98,16)` | `(88,84,66)` `(100,92,55)` |

Two facts, both diagnostic:

* The reference is **flat in pairs** — exactly what a 2× magnification of a flat 2-texel run must be.
* The native is **flat in no pairs at all** (four different values across four output pixels), and its
  green channel agrees with the reference while blue is 50–100 too high.

A correct sampler cannot produce per-pixel variation where it magnifies a flat source 2:1, so the
native is not magnifying the texel run the reference magnifies. That points at the **precombined
texture content or the quad's UV span**, not at the sampler — i.e. `on16_tex`'s RGBA16/I4 decode
(`src/PR/tengine/onscrn.c:3079-3117`, `hi=img[k*2]`, `lo=img[k*2+1]`, nibble `op[k>>1]` hi/lo by `k&1`)
or a `u_texScale`/`u_uvStep` reuse from the previous 3D material (the `QUADS_NDC` branch re-uploads
scale and `upload_uv_uniforms`, so this is the less likely of the two).

**Next probe (cheap, no A/B run needed):** dump the first 8 texels of `s_on16_pix` for the `(18,226
32x22)` block next to a hand decode of the same 32 source bytes, and compare against the reference's
own RGBA16 sample at the corresponding screen pixel. If the bytes agree, the defect is on the UV/scale
side; if they do not, it is the decoder.

## 5. Files touched this iteration

None (net). `port/include/turok_gfx.h` and `port/src/tgfx_gl.c` were edited and then restored to the
iteration-81 state; `src/PR/tengine/onscrn.c` keeps the iteration-81 landing plus a corrected comment
recording that the bias is zeroed downstream and that the sampler lever is inert.
