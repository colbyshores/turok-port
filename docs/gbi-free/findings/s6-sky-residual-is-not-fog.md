---
title: "The pitch-1.0 sky residual is NOT fog — both arms leave the sky unfogged; the fog factor ramp is a trap that matches the residual's shape exactly"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# The pitch-1.0 sky residual is not fog (measured), and our UV quantization is not Fast3D's

## Finding
The iter-53 note ended with "next instrument: a per-vertex attribute dump of the fan, both arms; then
suspect #1 is the `cc=33` shading". Before building that dump I followed the *shape* the iter-53 note
described ("radial about the shared centre vertex, scaled by `1/w`, zero at the centre") to its most
literal candidate — **the per-vertex distance-fog factor**, which is *by construction* a `1/w`-shaped
field that is smallest at the nearest vertex. It is measurable with two instruments that already exist,
so this turn is measurement, not theory. Result:

1. **The sky is unfogged on BOTH arms, and the native gate is correct.** The sky's native material
   carries `flags = 0` (built at `src/PR/tengine/scene.c:4386`, whose comment says "G_FOG cleared
   above" — `gSPClearGeometryMode(G_FOG)` at `src/PR/tengine/scene.c:4004`), and the live
   `TUROK_NATIVE_DYNLOG=1` line confirms it: `fl=00000000`. `set_frame_uniforms`
   (`port/src/tgfx_gl.c:1224`) therefore sets `u_useFog = 0` for the sky. The reference arm agrees:
   with `TUROK_GBI_FOGVIS=1` the reference sky shows its *colour* (`x=320,y=2 → (89,79,75)`, channels
   unequal ⇒ not a painted fog factor), whereas the native arm with `TUROK_TGFX_FOGVIS=1` shows a
   clean grey factor there (`(87,87,87)`). So `cc_features.opt_fog` is false for this draw on the GBI
   side too. **Neither arm fogs the sky.**
2. **The native shader still computes a fog-factor ramp over the fan that matches the residual's shape
   exactly** — which is why this hypothesis is so seductive. `[dyn] … zw=(0.991987..0.996879)`: the
   fan's whole depth range sits inside Turok's fog transition (mul≈25600, off≈−25344 ⇒
   `fog = 25600·zw − 25344`), i.e. the per-vertex factor ramps 51 → 176 across the fan, smallest at
   the centre vertex (100% of the fan's `1/w` behaviour). It is a coincidence of *when* Turok's fog
   saturates, not a cause: the factor is never applied to this draw (`u_useFog=0`).
3. **Enabling/disabling fog on the sky path only makes parity worse**, which falsifies the "just apply
   the fog the reference applies" fix:
   - `TUROK_TGFX_NOFOG=1` (fog off for *all* native draws) → mae **4.00 → 14.65** (max 121). The sky is
     unchanged; the *ground band* is correctly fogged and disabling it destroys it.
   - `TUROK_TGFX_FOGSCALE` sweep (scales only the native `fog_mul`): `0.80/0.90/0.95 → 14.65` (exactly
     the NOFOG number — because `off` is large and negative, any mul below ~0.96 zeroes the factor
     entirely), `1.00 → 4.00`, `1.05 → 24.38`, `1.10 → 24.56`, `1.20 → 26.60` (over-saturation). The
     response is a step, not a gradient: Turok's fog is effectively binary on this level, so there is no
     "slightly wrong fog" regime to tune into.
4. **New: our UV quantization path is not equivalent to Fast3D's.** `quant_mask()`
   (`port/src/tgfx_gl.c:1160`) defaults to **0** — UV/lit/fog quantization all OFF — while the shader
   comment above it (`port/src/tgfx_gl.c:199`) claims "Default 7 = the faithful path". Measurement
   says OFF is closer: `TUROK_NATIVE_QUANT=7` → mae **7.65**, default (`0`) → **4.00**. Since Fast3D
   *does* quantize per vertex (`short U = v->tc[0]*rsp.texture_scaling_factor.s >> 16`,
   `port/fast3d/gfx_pc.cpp:1524-1525`), "quant ON is worse" means our realization of that quantization
   is not the same function Fast3D applies — the tile `shifts`/`uls` post-processing
   (`port/fast3d/gfx_pc.cpp:2044-2066`: `u = U/32; u /= 1<<shifts; u -= uls/4; u += 0.5; u /= tex_width`)
   is *not* mirrored by our `tex_scale`/`tex_q`/`uvBias` triple, which carries only `/32/texW` plus the
   half-texel bias. For the sky (`MultU = width*384 = 24576`, `tex_q_s = 0.375`, 64x64) `a_uv*qs` is exact,
   so any divergence is in the omitted `shifts`/`uls` terms.

## Evidence
Same binary (`TUROK_OUT=/tmp/turok_ralph`, `GFX=egl`), 640x480, `TUROK_WARP=0 TUROK_QA_PITCH=1.0
TUROK_FPS=0 TUROK_TICK_FPS=0`, capture frame 60, `TUROK_MAX_FRAMES=120`; reference arm
`TUROK_NATIVE=0`, test arm `TUROK_NATIVE=s1,s2,s3,s5,s6,s7`:

```
baseline                        mae 4.00  max_delta 93    (reproduces iter-53 exactly)
TUROK_TGFX_NOFOG=1              mae 14.65 max_delta 121
TUROK_TGFX_FOGSCALE=0.80/0.90/0.95  mae 14.65 max 121   (fog fully zeroed — same as NOFOG)
TUROK_TGFX_FOGSCALE=1.05/1.10/1.20  mae 24.38/24.56/26.60 (fog fully saturated)
TUROK_NATIVE_QUANT=7            mae 7.65                (quant ON = worse than default 0)
```

The native fog-visibility run (`TUROK_TGFX_FOGVIS=1`) at `x=320`, per-row factor: 87, 88, 93, 100,
108, 117, 126, 136, 153 (y=2…300) — a smooth ramp; the reference arm at the same pixels
(`TUROK_GBI_FOGVIS=1`) reports `(89,79,75)`, `(49,47,50)`, `(80,76,73)`, … i.e. *content*, channels
unequal, proving the reference does not paint (is not computing) a fog factor for the sky. At
`y≥340` both arms report identical content `(74,90,123)` — that band is the fogged ground and is at
parity.

The live dynlog line for the sky draw:
```
[dyn] nv=24 tex=17 64x64 texA=255..255 shadeA=0..200 cc=33 rm=13 fl=00000000 env=255,255,255,255
      depth=1,0,1,0,2 blend=1 opaque=0 ndc=(-1.00..0.99, -0.38..1.85) wmin=755.339
      zw=(0.991987..0.996879)
```
`fl=00000000` (no `TGFX_MF_FOG`, no `TGFX_MF_LIGHTING`) + `cc=33` =
`G_CC_MODULATERGB__G_CC_MODULATERGB` (`src/PR/tengine/geometry.h:193`) → whole-macro
`TEXEL0,0,SHADE,0, 0,0,0,TEXEL0` ⇒ output alpha = `TEXEL0.a` = 255 (`texA=255..255`), so under
`G_RM_ZB_CLD_SURF__G_RM_ZB_CLD_SURF2` (`src/PR/tengine/scene.c:4013`) the SRC_ALPHA/1-SRC_ALPHA blend
is an exact *replace* on both arms — the authored `TOP_OPAC 200`/`BOTTOM_OPAC 127` `cn[3]` ramp is
still ignored (as iter 52 found), so blend/alpha is not the residual either.

**Retraction of an inference, not an observation** (vault:
`30-architecture/patterns/retract-the-inference-not-the-observation.md`): nothing here contradicts
iter 53's measured shape (zero at the shared centre vertex, decaying to the horizon); what is
retracted is the *attribution* of that shape to the fog ramp we now know is never applied.

## Applies to
S6 (sky), the P1 acceptance gate. Generalizes to any Fast3D→native port whose fog is an
`(mul·(z/w) + off)` **saturating** term: on a distant backdrop the per-vertex factor can look
*exactly* like a `1/w` shading residual, and the shape alone cannot tell them apart — you must check
whether the draw is gated to receive fog at all (`u_useFog`, `opt_fog`, `MF_FOG`) and whether removing
the term improves or degrades parity, before touching the fog math.

## Implications
1. **Do not enable fog on the sky** (it has none in the reference) and **do not retune
   `TUROK_TGFX_FOGSCALE`/`fog_mul`** to chase this residual — both were measured this turn and both
   move parity away from the reference.
2. The remaining candidates for the S6 tail are now down to (a) the per-vertex **UV quantization**
   realization (see 4 above — `shifts`/`uls` are not mirrored, and ON is measurably worse than OFF,
   which is only possible if we differ from Fast3D there) and (b) the shade path. Next instrument:
   extend the `[dyn]` line with the 24-vertex `tc` and `cn[0..2]` ranges (the *values*, not just the
   alpha range) so the fan's UV/shade inputs are on the record, then diff them against the same `Vtx`
   records the GBI arm consumes (`src/PR/tengine/scene.c:4360` is the emit site for both).
3. Correct the stale comment in `port/src/tgfx_gl.c:199` ("Default 7 = the faithful path") — the code
   default is 0 and the measurement says 0 is closer. Left as a comment fix only (behaviour-neutral);
   the real question is why our quantized path is worse, which is implication 2a.
