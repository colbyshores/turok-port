---
title: "Native world seam — the frame was one colour: fog-colour unit bug, texcoord unit bug, and a dedup key that forgot the texture"
project: turok
iteration: 12
branch: experimental/gbi-free
tags: [gbi-free, native-renderer, turok, debugging, fast3d, hal, texture-units, state-dedup]
created: 2026-11-29
---

# What the seam looked like before this iteration

`TUROK_NATIVE=s1,s2` (S1 mesh upload + S2 draw seam) at w0 rendered an almost-black frame: mean
`(0.7, 3.3, 4.0)`, 510 distinct colours, `diff_pct=99.99 / mae=50.56` versus the GBI golden. The
prior ledger note said "515/3489 colours" and read that as *some* progress. It was not: the number
was reporting a frame whose every pixel was the same broken colour, and `distinct > 1` was satisfied
by the fog term's ±1 LSB variation. **A colour-count smoke test cannot distinguish "shading is
working" from "everything is one wrong colour".**

Three independent bugs, each cheap to fix once named, each invisible to the others:

## 1. `memcpy` of 4 bytes into a `float[4]` (fog colour)

```c
static float s_fog_rgba[4];
void tgfx_set_fog(const unsigned char rgba[4], ...) { memcpy(s_fog_rgba, rgba, 4); ... }
```

Only `s_fog_rgba[0]` was ever written, and it received the *bytes* `{r,g,b,a}` reinterpreted as one
IEEE-754 float; `[1..3]` stayed `0.0`. The uniform was therefore something like
`vec4(-940635383.0, 0, 0, 0)`. Every fogged vertex mixes `mix(c.rgb, u_fogColor.rgb, v_fog)`, so a
single garbage red component plus zeroed g/b dragged the whole world toward black/red — which is
exactly the "black frame" the census showed. The interpreter's contract is
`unsigned char fog[4] = {r,g,b,255}` (`port/fast3d/gfx_pc.cpp:3053`), i.e. 0..255 **bytes**, while the
HAL uniform is a `vec4` in 0..1 floats: the seam must *convert*, never `memcpy`. Fixed with a
component-wise `/255.0f` copy in `port/src/tgfx_gl.c`.

Lesson: a HAL boundary that takes `unsigned char[4]` and feeds a `vec4` is a silent conversion site.
`memcpy` compiles, warns nothing, and produces a *uniform* wrong colour — degrade-to-one-colour is the
fingerprint, not a crash.

## 2. Texcoord units: the HAL carried the raw RSP scale into a raw 10.5-fixed texcoord

`turokMaterialFromSection` set `tex_scale_s = (float) pGameSect->m_MultU`, and the backends do
`v_uv = a_uv * tex_scale`. But `m_MultU` is what `DrawSection` passes to `gSPTexture`
(`src/PR/tengine/textload.c:556`), i.e. the RSP's **16.16 texture scaling factor**, while `a_uv` is
the vertex's **10.5 fixed** `tc` (multiples of 32 per texel). Fast3D applies the whole chain and the
normalization:

```c
short U = v->tc[0] * rsp.texture_scaling_factor.s >> 16;   // gfx_pc.cpp:1493
...
float u = v_arr[i]->u / 32.0f;                             // gfx_pc.cpp:1997
buf_vbo[...] = u / tex_width[t];                           // gfx_pc.cpp:2033
```

so the multiplier the shader needs is `MultU / 65536 / 32 / tex_width`. Carrying `MultU` alone made
every sample UV ≈ 1e6 — with wrap addressing that is "sample one texel, everywhere", which again
reads as a flat surface even with correct shading. Fixed in `geometry.c` (now also mirroring
`DrawSection`'s reflection-map override `multU = 1 << (6 + WidthShift)`, `geometry.c:825-833`), with
`tex_width = 1 << pFormat->m_WidthShift`.

Lesson: when the HAL replaces one interpreter step, port the **whole unit chain** (fixed-point base,
16.16 scale, divide-by-width), not the single field that "looks like the scale". A units bug and a
state bug are indistinguishable in a screenshot.

## 3. The state-dedup shadow compared a key that does not include the texture

`tgfx_bind_material` deduped on `TGfxMaterialKey {combine, render, flags}` and returned early on a
hit. Combine/render/flags are **per-material-preset**, not per-section: every lit, fogged, culled
world section shares them. So the first section bound its texture and every later section skipped
the rebind *and* the `u_texScale`/prim/env upload — the entire world sampled section #1's texture.
Proved by forcing the fragment stage to output `t0` directly (`TUROK_TGFX_TEXEL=1` probe): the frame
became a single flat colour, while the normal combiner showed shade-only structure. Perfect Dark never
hits this because the texture reference is part of the material identity — `PdMaterial` "owns a
precompiled TEV chain + texture refs + state" (`../perfect_dark/port/include/pdgfx.h:100`); the key
here was a *subset* of what the bind mutates. Fix: extend the shadow with `tex`, `tex_scale_s`,
`tex_scale_t`, and apply the tile wrap (`G_TX_CLAMP`/`G_TX_MIRROR`/repeat → GL) at bind time.

Lesson: a dedup shadow must cover **everything the call mutates**. Comparing the game-preset key
while also doing texture/uniform work is a latent "first one wins" bug that only shows up when many
sections share a preset — which in a real level is *always*.

# Measurement discipline (carry these forward)

* **Magenta probe.** `TUROK_TGFX_MAGENTA=1` (temporarily: `fragColor = vec4(1,0,1,1)`) turned 100 %
  of the frame magenta, proving native geometry *rasterizes and covers the screen* — i.e. the problem
  was per-fragment state, not culling/transform/clip. One build, one answer; keep the trick.
* **`diff_pct` and `mae` disagree, and that is information.** A bogus *flat* frame (an instrumentation
  artifact) scored `diff_pct=91.36, mae=44.43`, better than the correct-ish structured frame's
  `diff_pct=99.68, mae=24.89`. `diff_pct` counts pixels over a threshold (a uniform mid-grey is
  "close" to many pixels), so use **mae / per-channel mean** to answer "am I getting closer?" and
  `diff_pct` only to answer "is it right yet?".
* **The A/B number is only valid for the binary that produced it.** Re-measure after stripping
  instrumentation if the instrumentation changed the image; a stale number in the ledger is worse than
  none.

# Where the seam stands after iter 12 (w0, `--mask s1,s2`, EGL, deterministic over 3 runs)

| metric | before | after |
|---|---|---|
| `diff_pct` | 99.99 | 99.68 |
| `max_delta` | 230.00 | 201.09 |
| `mae` | 50.56 | 24.89 |
| frame mean RGB | (0.7, 3.3, 4.0) | (59.2, 70.9, 93.8) — golden (50.0, 56.0, 52.8) |
| distinct colours | 510 | 6792 (golden 31709) |

Still FAIL, and the shape of the residual is now diagnosable: the native frame's mean is the **fog
colour** (blue-grey) while the golden is green/brown terrain, and the fit is "everything ~70 % fogged".
With fog forced off (`TUROK_TGFX_NOFOG=1`) the frame drops to mean `(22.5, 21.6, 25.9)` — i.e. still
too dark. So the next two suspects, in order:

1. **Fog factor saturation.** Our `v_fog = clamp(z/w * 25600 - 25344, 0, 255)/255` is fed
   `s_fog_mul=25600 / s_fog_off=25344`; world geometry sits at `ndc z ≈ 0.994` (measured), which lands
   *inside* the fog ramp. Fast3D uses the same formula on the same `z/w`, so the first check is
   whether the values the HAL receives (`tgfx_set_fog(fog, rsp.fog_mul, rsp.fog_offset)`,
   `gfx_pc.cpp:3055`) are the ones the shader sees — a 1/255 vs 1.0 scale mismatch or a signed
   `int16_t` truncation would saturate the whole world and look exactly like this.
2. **Shade darkness** (`u_lit`): lit sections still use the normal path, but the prelit sections are
   already ~2× too dark with fog off, which points at the prim/env/shade scaling rather than the
   lights.

# Files touched (iter 12)

* `src/PR/tengine/geometry.c` — `turokMaterialFromSection`: texcoord multiplier now carries
  `/65536 / 32 / tex_width(/height)` + the reflect-map override.
* `port/src/tgfx_gl.c` — `tgfx_set_fog` component-wise conversion (the fog-colour fix);
  `tgfx_bind_material` dedup shadow extended with texture + scales; `apply_wrap` for tile wrap;
  `TUROK_TGFX_NOFOG=1` diagnostic retained (documented), temporary magenta/white/texel probes and the
  per-draw clip dump removed.
