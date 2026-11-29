---
title: "The pitch-1.0 sky residual was the RDP tile SHIFT — the reference doubles the sky's UVs and the native path did not"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# The S6 tail was a missing per-tile UV SHIFT; `mae` is now <= 1.15 in every golden scene

## Finding
The four-turn hunt for the S6 sky residual (iter 51-54) ended on a **one-line semantic gap**, not a
shading/filter/UV-bias problem: **Fast3D applies the RDP tile's 4-bit `shift` field to the texel
coordinate, and Turok's sky is the only draw in the game that uploads with a non-zero shift.**

`port/fast3d/gfx_pc.cpp:2046-2062` (the reference):

```c
float u = v_arr[i]->u / 32.0f;
int shifts = rdp.texture_tile[first_tile_index + tile].shifts;
if (shifts != 0) { if (shifts <= 10) u /= 1 << shifts; else u *= 1 << (16 - shifts); }
```

`shifts > 10` is a **left** shift (the 4-bit field holds a negative shift in two's complement). The
sky loads its bitmap with `Shift = 15` (`src/PR/tengine/scene.c:3973-3976`, the last argument of
`CTextureLoader__LoadTexture`) → the reference **doubles** u and v. Every other Turok caller passes
`G_TX_NOLOD` (= 0): `geometry.c:1094` (world sections), `particle.c:2769` and `:2955`. So the
doubling is sky-only — which is precisely why the residual was confined to the sky band and why it
was independent of everything iter 52-54 falsified (texture checksums, filter mode, UV bias, UV
shift, UV slope, fog, alpha).

The native sky staging built its UV scale from only `multU / 65536 / 32 / texW`
(`src/PR/tengine/scene.c:4394`), i.e. the `gSPTexture` multiplier with **no tile shift**, so the
native fan sampled the sky bitmap at half the reference's texel rate: *same screen position,
different texels*. That is exactly the measured signature — identical pixel at the fan's shared
centre vertex (where `tc` ≈ 0 ⇒ both arms sample texel 0), diverging with distance from it
(iter 53), no screen-space shift at all (iter 53's per-row best-shift search: dy = 0), and a
block-scale sign-flipping pattern rather than a smooth field (this turn's 40x32 signed block map,
which is what finally ruled out a shading term: adjacent blocks alternate +8 / −7 / −14 / −21).

## Evidence
**1. The probe.** A temporary `TUROK_GBI_UVLOG=1` census added at the UV path
(`port/fast3d/gfx_pc.cpp:2066-2095`, kept, env-gated) prints the tile's `shifts/uls` and the final
normalised uv for the first 4000 vertex-texture pairs. The sky draw at warp 0:

```
[gbiuv] v=0 t=0 tile=0 tc=(-2755,-4934) sc=(24576,24576) shifts=15,15 uls=0,0 flt=1 persp=1 rect=0 tex=64x64 -> u=-2.682617
```

(`tc` prints `LoadedVertex.u`, i.e. the already-`(tc*sc)>>16` int16 value — the label is stale; the
arithmetic below uses it as `U`.) Reconstructing: `u = U/32 = -86.09`, `shifts=15 ⇒ *= 2` ⇒
`-172.19`, `+0.5` (bilinear bias), `/64` ⇒ **-2.6826**, matching the printed value exactly. The
native arm at the same vertex computes `U_exact/32/64` = half that. `uls=ult=0`, `persp=1` (so the
`u *= 0.5` `G_TP_NONE` branch does not apply), `flt=1`, `64x64` — i.e. every other UV-path term was
already at parity, which is why only the shift mattered.

**2. The fix** (`src/PR/tengine/scene.c`, `CScene__DrawSky`): the tile shift becomes a named local
(`skyTileShift = 15`, also passed to `CTextureLoader__LoadTexture`, so there is one source of truth)
and the native material multiplies the texel-space quantities by its factor:

```c
shiftScale = (skyTileShift > 10) ? (float)(1 << (16 - skyTileShift)) : 1.0f/(float)(1 << skyTileShift);
mat.tex_scale_s *= shiftScale;  mat.tex_scale_t *= shiftScale;
mat.tex_q_s     *= shiftScale;  mat.tex_q_t     *= shiftScale;
```

Scaling `tex_scale` **and** `tex_q` (never the `0.5/texW` bias, which is added in texel space after
the shift) means the plain and the quantized UV paths — and both backends, `tgfx_gl.c` and
`tgfx_c3d.c`, which only read those fields — get it from one place. No HAL/struct change.

**3. Result** (same binary, EGL 640x480, `TUROK_NATIVE=s1,s2,s3,s5,s6,s7`, max_delta threshold 250
so the mae change is visible):

| scene | before | after |
|---|---|---|
| sun (pitch 1.0) | mae **4.00** max 93 | mae **0.52** max 93 |
| w2000 | 1.65 | **0.97** |
| w8000 | 1.50 | **1.15** |
| map | 1.74 | **0.92** |
| w0 | 1.23 | 1.23 (unchanged — no sky in frame) |
| w6000 / pause / tint | 0.67 / 0.84 / 0.45 | unchanged |

`mae <= 1.15` in all ten golden scenes, i.e. the whole set is inside the "correct within rounding"
band. The **3DS build was not run this turn** (the loop's emu gate covers it); the change is a
uniform per-draw float multiply on fields both backends already consume.

## Applies to
S6 (sky), the P1 acceptance gate, and **any** Fast3D->native port: the tile descriptor carries
`shifts/shiftt` and `uls/ult` as *UV post-processing* that is easy to drop, because a port that
reads `gSPTexture`'s multiplier + the texture size looks complete. It bit us as a 2x UV error
invisible to every geometry/shading probe. Also a methodology point: **the residual's SHAPE
(zero at a shared vertex, growing outward, `1/w`-proportional) was a red herring three turns in a
row** — it matched fog, then a perspective-interpolation error, then a mip/filter difference. What
actually localised it was a *block map of the signed difference* (patchy sign flips ⇒ content
mismatch, not a smooth shading term) plus a census of the reference's own per-draw UV inputs.

Vault context used: `30-architecture/patterns/anchor-greps-that-feed-conclusions.md` (the probe was
placed at the arithmetic, not at a caller), `30-architecture/patterns/retract-the-inference-not-the-
observation.md` (iter 52/53/54's shapes stand; only their attributions are superseded). This note
**refines, not contradicts**, `s6-sky-residual-is-not-texture-filter-uv-or-shade.md`,
`s6-sky-residual-shape-is-depth-proportional-radial.md` and `s6-sky-residual-is-not-fog.md`: each of
those falsified a *hypothesis*, and each negative result remains valid.

## Implications
1. **Close the UV-path gap generally, not just for the sky.** `TGfxMaterial` has no shift field, so a
   future Turok draw (or another port) that passes a non-zero tile shift will silently get wrong UVs
   again. The right HAL fix is a `tex_shift_s/t` (or a single `tex_texel_scale`) on
   `TGfxMaterialKey` applied inside `tgfx_gl.c`/`tgfx_c3d.c` by both planes; until then, do it at the
   emit site as here.
2. **`uls`/`ult` (`u -= uls/4.0f`) are still not mirrored.** They are 0 for every Turok draw probed
   (the sky and the two-texture world draws alike), so this is theoretical today — but it is the same
   class of omission and should be closed with the same field.
3. **The residual `max_delta` values (93 sun/pause, 138 w6000, 102 map) are NOT the sky** — they
   survive a `mae` of 0.5-1.15 and are single-pixel/small-blob classes. The next instrument for them
   is locating them per scene (the same block-map trick), not further S6 work.
4. **Two-texture (2-cycle) world draws show `shifts=14` on tile 0** in the same census. They pass at
   parity today, so either they are not yet staged natively or they are, and the tile-0 texture is a
   detail/mip tile whose UVs happen to be insensitive — worth a line of follow-up when S2 is touched
   again.
