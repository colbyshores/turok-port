---
title: "The pitch-1.0 sky residual is not texture, filter, UV shift or shade — it is a smooth field, and cc=33 says the alpha gradient is unused"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# The pitch-1.0 sky residual is not texture, filter, UV shift or shade

## Finding
The iter-51 note `p1-tail-is-sky-at-high-pitch-not-s12.md` named one next instrument for the S6 sky
("compare the decoded alpha range of the sky texture on the two arms") and left two open questions.
This turn ran that instrument and three further falsifying measurements. Result:

1. **The native texture decode is byte-identical to the interpreter's upload.** This closes the
   texture leg of the S6 residual. `CTextureLoader__LoadTexture`'s native decode
   (`src/PR/tengine/textload.c:187-345`) and Fast3D's `import_texture_*`
   (`port/fast3d/gfx_pc.cpp:1106-1125`) produce the same RGBA bytes for the sky.
2. **The residual is NOT the missing per-draw TEXTFILT bit.** A new env probe
   (`TUROK_NATIVE_MAGFILTER`, `port/src/tgfx_gl.c`) that makes the native side sample NEAREST — i.e.
   what a `G_TF_POINT` draw does on the GBI arm — makes the scene **worse** (mae 4.00 → 5.72), so the
   GBI arm is bilinear here and the documented OPEN at `port/src/tgfx_gl.c:786-796` is unrelated to
   this residual.
3. **It is not a sampling shift or scale.** The best 2-D integer shift over the sky band is `(0,0)`
   and buys nothing; a linear "shift/scale of the reference image" model fitted per pixel explains
   ~0 % of the variance; the 8x8 block means carry `|d| 5.7` of the total `|d| 6.45`, i.e. the error
   is a **low-frequency field**, not per-texel speckle.
4. **On this scene the sky's authored opacity gradient is not used at all.** At warp 0 the sky draw
   is `cc=33` (`G_CC_MODULATERGB`, the `TEXTURE_FORMAT_CI4_RGBA` branch, `src/PR/tengine/scene.c:4055`)
   with `env=255,255,255` and `texA=255..255`; under that combine the fragment alpha is `TEXEL0.a`
   = 255 and RGB is `TEXEL0 * SHADE` with `SHADE.rgb = 255`. So `TOP_OPAC 200` / `BOTTOM_OPAC 127`
   (`src/PR/tengine/scene.c:4308-4309`) reach the fan's `cn[3]` and are then **ignored** by the
   combine — the fan is opaque on both arms and alpha/blend cannot be the residual here.

That last point **retracts an assumption of the earlier S6 note** (which analysed the sky as
`cc=32` / `TEXTURE_FORMAT_CI4_IA` with `a = SHADE.a*TEXEL0.a`): that is true for the sky of *some*
levels, not for warp 0, which is the scene the P1 `sun`/pitch golden uses. The observation in that
note (an untextured fan collapsed to ENV) stands; only the "the sky's alpha is `SHADE.a*TEXEL0.a`"
generalisation is level-dependent (vault:
`30-architecture/patterns/retract-the-inference-not-the-observation.md`).

## Evidence
All captures: same binary (`TUROK_OUT=/tmp/turok_ralph`, `GFX=egl`), 640x480, `TUROK_FPS=0
TUROK_TICK_FPS=0`, `TUROK_WARP=0 TUROK_QA_PITCH=1.0`, capture frame 60, reference arm `TUROK_NATIVE=0`.

| arm (mask `s1,s2,s3,s5,s6,s7` unless stated) | mae | max | sky band y<280 mae |
|---|---|---|---|
| native, default (bilinear) | **4.00** | 93 | 6.28 |
| native, `TUROK_NATIVE_MAGFILTER=1` (point) | 5.72 | 129 | 7.76 |
| native, `+TUROK_NATIVE_MINFILTER_OFF=1` | 6.05 | 129 | 7.93 |
| mask without `s6` (`s1,s2,s3,s5`) — control | **0.47** | 93 | 0.32 |

`golden_ab.sh --only sun` on the current tree = `mae 2.86 / max 93` (the `sun` scene adds
`TUROK_QA_SUN=1`, which pays for itself: it is at parity, see the iter-51 note).

**Texture parity (`TUROK_GBI_TEXCEN=1` = GBI upload, `port/fast3d/gfx_opengl.cpp:747-751`;
`TUROK_TEX_CENSUS=1` = native create, `port/src/tgfx_gl.c:752-757`).** The same checksums appear on
both sides at the same dims, so the bitmaps are identical:

```
[gbitex]   w=64 h=64 sum=2b298d94   [texcensus] create w=64 h=64 ... sum=2b298d94
[gbitex]   w=64 h=64 sum=76552613   [texcensus] create w=64 h=64 ... sum=76552613
[gbitex]   w=64 h=64 sum=f7b96e88   [texcensus] create w=64 h=64 ... sum=f7b96e88
[gbitex]   w=64 h=64 sum=fec3ab0e   [texcensus] create w=64 h=64 ... sum=fec3ab0e
[gbitex]   w=64 h=32 sum=f81803c8   [texcensus] create w=64 h=32 ... sum=f81803c8
```
(They are NOT comparable across different dims — the GBI side uploads the RDP's cropped line-size
dims, e.g. `w=16 h=11`, where the native side uploads the POT tile. Compare only equal `w,h`.)

**The staged sky record** (`TUROK_NATIVE_DYNLOG=1`, `port/src/tgfx_gl.c:1880`), one line per frame:

```
[dyn] nv=24 tex=17 64x64 texA=255..255 shadeA=0..200 cc=33 rm=13 fl=00000000
      env=255,255,255,255 depth=1,0,1,0,2 blend=1 opaque=0 ndc=(-1.00..0.99,-0.38..1.85) wmin=755.339
```
`nv=24` = 8 tris = `SKY_LEVELS(2) x 4 sides`, i.e. the whole fan arrives as ONE staged draw in fan
order; `cc=33`; `rm=13` = `G_RM_ZB_CLD_SURF` (blend on, `ZMODE_XLU`, no depth write); `texA` is
opaque and `shadeA` (the authored opacity ramp) is unused by that combine.

**Shape of the residual** (python/numpy on the two PNGs, sky band y<280):
* best integer shift `(dy,dx) = (0,0)`, mae 6.445 → 6.445 (no shift helps);
* gradient-model fit `d ≈ a·∂x(ref) + b·∂y(ref) + c` → coefficients ~0.01/0.02, residual std 11.4022
  vs `d` std 11.4029 (explains nothing) ⇒ not resampling;
* per-row signed mean: `-4.1` (y0..40) → `+4.6` (y120..160) → `0.4` (y240) → `~0` below y320;
  per-column mean |d| peaks at x160..400 (`6.7`, `8.1`) and falls to `~1` at the edges.

## Applies to
S6 (sky) and the P1 acceptance gate. Also any GBI-removal port that judges a sky/fan draw by pixel
diff: **an overhead-view sky is the only scene where a per-vertex colour/alpha difference is
magnified over the whole frame, and its combine id is level-dependent**, so a parity conclusion drawn
from one level's sky does not transfer to another's.

## Implications
1. **The next instrument is the fan itself, not its shading.** Everything a per-fragment model can be
   blamed for (texture bytes, sampling filter, UV shift, shade colour, shade alpha, combine, blend)
   is now measured or structurally excluded on this scene. What remains is *which pixels the fan
   wins*: the two stacked levels are drawn with `ZMODE_XLU` and **no depth write**, so their
   composite depends only on submission order and on the depth test against the world — so the next
   measurement is a per-vertex/per-triangle comparison of the 8 staged triangles (positions, `ndc`
   box, `zw` range) against the reference's `gSPVertex`/`gSP1Triangle` calls in the same frame
   (e.g. `TUROK_NATIVE_MESHLOG`, or a temporary `gsSP`-side print at `src/PR/tengine/scene.c:4340`).
2. Keep `TUROK_NATIVE_MAGFILTER` — it is one env-gated line and it is the only way to A/B a
   point-filtered draw until `TGfxMaterialKey` grows a filter bit (the OPEN at
   `port/src/tgfx_gl.c:786-796`).
3. Do not spend another turn on the texture decode for parity work: `[gbitex]` vs `[texcensus]` is a
   one-run, one-line check and it now agrees for every dim the sky touches.
