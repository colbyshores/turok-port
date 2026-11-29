---
title: "The native path sampled every texture half a texel off-centre — Fast3D's +0.5 texel offset; fixing it cut the world A/B mae 3.6x"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# The native path sampled every texture half a texel off-centre

## Finding
Fast3D adds a **half-texel centring offset** to the texcoord of every non-rectangle draw whose
`TEXTFILT` is not `G_TF_POINT`:

```c
// port/fast3d/gfx_pc.cpp:2063-2079 (gfx_sp_tri1's vertex emit)
u -= rdp.texture_tile[...].uls / 4.0f;
v -= rdp.texture_tile[...].ult / 4.0f;
if (!is_rect) {
    if (!(rdp.other_mode_h & G_TP_PERSP)) { u *= 0.5f; v *= 0.5f; }
    if ((rdp.other_mode_h & (3U << G_MDSFT_TEXTFILT)) != G_TF_POINT) {
        u += 0.5f; v += 0.5f;                       // <-- texel CENTRE, not corner
    }
}
buf_vbo[...] = u / tex_width[t];
```

The reason is a coordinate-convention difference, not a fudge: the N64 fixed-point texcoord
addresses a texel **corner**, while GL/PICA bilinear sampling is defined at texel **centres**
(`k + 0.5`). Omitting the `+0.5` shifts every sample by half a texel in both axes.

The GBI-free native path (`port/src/tgfx_gl.c`) computed `v_uv = a_uv * u_texScale` with no bias, so
**every native world/sky draw sampled half a texel away from the reference**. Turok's world always
selects `G_TF_BILERP` (`src/PR/tengine/tengine.c:1408`); only the 2-D path (`onscrn.c:3003`,
QUACKMODE) uses `G_TF_POINT`, so the bias applies to essentially the whole 3-D frame.

This is the dominant residual that iters 22–38 attributed to a "coverage-AA/dither floor" and to
"texture-detail/LOD". It is neither: it is a systematic half-texel sampling shift. **Retracting the
inference, keeping the observations** (vault:
`30-architecture/patterns/retract-the-inference-not-the-observation.md`): the measurements in those
findings (zero-mean speckle, `sd` parity, blur/shift probes) all stand — what changes is the
attribution. A **1-px whole-frame shift** only shaved 15 % in iter 32 because a texel here is much
larger than a pixel on minified surfaces; the *uv-space* half-texel is what matters.

## Evidence
Landed as `u_uvBias` (`port/src/tgfx_gl.c`: the shader's `u_uvBias` term on both the plain and the
quantized UV arm, `uv_bias_for()`/`upload_uv_bias()` set from the **bound texture's** size as
`(0.5/w, 0.5/h)`, re-asserted per draw like the tex scale because a de-duped bind can leave the
previous draw's bias bound, and baked into the CPU near-clip path's `ClipVtx` uv with the uniform
zeroed). Lever `TUROK_NATIVE_UVBIAS=0` restores the pre-bias behaviour.

`tools/golden_ab.sh --mask s1,s2` (EGL 640×480, frame 120, one binary, both arms), before → after:

| scene | mae | diff_pct | max_delta |
|---|---|---|---|
| w0 | 4.46 → **1.23** | 84.59 → 57.79 % | 87 → 87 |
| w0-nohud | — → **1.27** | — → 59.13 % | — → 87 |
| w2000 | 3.63 → **1.29** | 94.35 → 80.94 % | 55 → 59 |
| w6000 | 3.65 → **0.67** | — → 30.38 % | — → 138 |
| w8000 | — → **1.14** | — → 77.93 % | — → 28 |
| pause | — → **0.84** | — → 47.22 % | — → 83 |
| tint | — → **0.45** | — → 47.47 % | — → 36 |
| map | — → 22.08 | — → 94.17 % | — → 117 |
| sun | — → 35.39 | — → 95.55 % | — → 136 |

The two remaining large errors are **not** combiner defects and belong to seams that have not been
migrated: `map` is the automap (**S11**: `gspL3DEX` line geometry, still on Fast3D) and `sun` is the
lens flare (**S12**: `CSun__ReadZDepth` reads the depth/framebuffer the native path does not fill the
way the reference does).

The bias is **inert on the sky** (w2000 band `mae 1.550 → 1.556`, w8000 `0.787 → 0.865`): the sky is a
256-ish texel texture stretched over the whole band, so half a texel is a large world-space offset but
the band's error is dominated by something else (see the S6 note — it is per-fragment detail at
`max_delta ≈ 15`). Confirmed with `MASK=s6` before/after.

## Applies to
S2 (the world draw) primarily; every future native consumer that samples a texture (S6 sky, S8
particles, S9 fx, S10 HUD) inherits the rule automatically through the shared GL shader. **The
Citro3D consumer must apply the same offset in the PICA vertex program** (`port/fast3d/shaders/
gfx_citro3d.v.pica` / `port/src/tgfx_c3d.c`) — it is a *coordinate-convention* correction, so an
unbiased PICA path will show the identical half-texel error the GL path just lost. Any GBI-removal
port that computes its own texcoords from `Vtx.tc[]` (rather than reading the interpreter's
already-biased uv) has this bug.

## Implications
- `diff_pct` is still not a usable gate (57.79 % of pixels differ at `mae 1.23` — the surviving
  differences are 1-LSB AA/RA dither), but **`mae ≈ 0.5-1.3` is now a plausible target for the world
  seams**, not the ~4.5 that was being read as a hard floor.
- Before declaring any "irreducible coverage floor", check the coordinate conventions the reference
  applies in *uv space* (centre offset, `uls/ult` tile origin, mip-tile selection) — a half-texel
  shift looks exactly like an AA floor in every aggregate metric.
- Open here: `max_delta` on w6000 is still 138 (a localized high-contrast disagreement, iter 27's
  staged-record band); `w2000`'s `max_delta` 59; the S11/S12 scenes above.
