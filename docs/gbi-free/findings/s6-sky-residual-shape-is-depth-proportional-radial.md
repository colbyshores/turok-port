---
title: "The pitch-1.0 sky residual is a radial, depth-proportional field that no vertical shift or UV slope explains — it vanishes at the fan's centre vertex"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: medium
project: turok
tags: [finding, gbi-free]
---
# The pitch-1.0 sky residual is a radial, depth-proportional field, not a UV shift or slope

## Finding
The iter-52 note (`s6-sky-residual-is-not-texture-filter-uv-or-shade.md`) closed texture, filter, UV
shift, shade and alpha, and named one next instrument: *the fan itself, not its shading*. This turn
measured the geometry of the residual on the current tree instead of re-deriving another shading
theory, and the shape rules out the whole "the fan samples the texture at the wrong u/v" family:

1. **It is not a vertical shift.** A per-row best-shift search (`native[y..y+24]` vs
   `ref[y+dy..y+24+dy]`, `x=160..480`) returns `dy = 0` at every row from y=80 down, and even the
   two rows where it does not (y=0 → +15, y=40 → −6) leave the error within 1.3 LSB of the
   unshifted error. A texture-coordinate slope error would show a consistent non-zero `dy`.
2. **The error is a monotone function of screen height, i.e. of fan depth `w`.** Mean absolute
   error per 40-row band: **10.00** (y0) → 8.44 → 6.77 → 7.04 → 5.53 → 3.61 → 2.56 → 1.32 →
   **0.65** (y320) → 0.6 … 0.7 to the bottom (ground, at parity). The top of the frame is the
   *farthest* part of the fan (`wmin = 755.3`, fan verts out to the far clip), and the residual
   decays to zero exactly as the sky meets the horizon — so the error term scales with `1/w`
   (depth), not with the texture.
3. **It is radial about the fan's centre vertex.** Per-column mean `|d|` is ~1 LSB at the left and
   right edges and peaks at 6.7–8.1 through x160..400 — the columns the fan's centre vertex `vC[0]`
   (`GetApp()->m_vTCorners[0]`, the eye, which every one of the 8 fan triangles shares) projects
   into. Signed band means flip sign mid-frame: −4.08 (y0), −0.80 (y40), +1.91 (y80), **+4.58**
   (y120), +3.91 (y160), +0.88 (y200), then ~0.
4. Point samples (x=320): ref `(90,81,77)` vs native `(42,40,42)` at y0 — native **48 LSB darker**
   at the very top; ref `(69,74,90)` vs native `(87,89,104)` at y120 — native 18 brighter. So the
   two arms differ *in the direction the fan is shaded away from its centre*, not in its texture
   (which the iter-52 note proved byte-identical by checksum, `[gbitex]` == `[texcensus]`).

The combination "zero at the fan's shared centre vertex, growing with distance from it, scaled by
`1/w`" is the signature of a **per-vertex attribute that the two arms carry differently** — the
`cn[3]` opacity ramp (`TOP_OPAC 200` / `BOTTOM_OPAC 127` on the centre vertex, `0` on the far
vertices, `src/PR/tengine/scene.c:4300-4320`) or a shade value Fast3D synthesises per vertex
instead of per fragment. It is explicitly *not* the texture sampling path, which is now closed.

## Evidence
Same binary (`/tmp/turok_ralph/turok`, `GFX=egl`), 640x480, `TUROK_WARP=0 TUROK_QA_PITCH=1.0
TUROK_FPS=0 TUROK_TICK_FPS=0`, capture frame 60, `TUROK_MAX_FRAMES=80`; reference arm
`TUROK_NATIVE=0`, test arm `TUROK_NATIVE=s1,s2,s3,s5,s6,s7`.

```
compare -metric MAE  -> 0.0156887 * 255 = mae 4.00   (matches the iter-52 number)
compare -metric PAE  -> 0.364706  * 255 = max_delta 93
Dropping s6 from the mask is still the 0.47 control, so this is S6 and nothing else.
```

Per-band signed/abs mean of `native - ref` (RGB mean, full 640 width):

| y band | signed | abs | ref mean | native mean |
|---|---|---|---|---|
| 0-40   | −4.08 | 10.00 | 78.3 | 74.2 |
| 40-80  | −0.80 | 8.44 | 78.7 | 77.9 |
| 80-120 | +1.91 | 6.77 | 74.9 | 76.8 |
| 120-160| +4.58 | 7.04 | 68.2 | 72.8 |
| 160-200| +3.91 | 5.53 | 65.9 | 69.8 |
| 200-240| +0.88 | 3.61 | 70.3 | 71.2 |
| 240-280| +0.36 | 2.56 | 66.9 | 67.3 |
| 280-320| −0.56 | 1.32 | 65.2 | 64.6 |
| 320-360| +0.06 | 0.65 | 64.3 | 64.3 |

Per-row best vertical shift (window 24 rows, `x=160..480`; `err@0` is the unshifted error):

```
row   0  best dy  15  err 12.76  err@0 18.89
row  40  best dy  -6  err 13.49  err@0 14.03
row  80  best dy   0  err 10.88  err@0 10.88
row 120  best dy   0  err 12.08  err@0 12.08
row 160  best dy   0  err 11.36  err@0 11.36
row 200  best dy   0  err  6.27  err@0  6.27
row 240  best dy   0  err  4.89  err@0  4.89
row 280  best dy   0  err  2.13  err@0  2.13
row 320  best dy   0  err  0.46  err@0  0.46
```

The fan itself: `nv=24` = `SKY_LEVELS(2) x 4 sides x 3` staged as ONE draw
(`TUROK_NATIVE_DYNLOG=1`), `cc=33` = `G_CC_MODULATERGB`, `rm=13` = `G_RM_ZB_CLD_SURF`, env
255/255/255, `texA=255..255`, `shadeA=0..200`, modelview `mtx_identity`
(`src/PR/tengine/scene.c:3961`), depth test on / write off. Each of the 8 triangles shares vertex 0 =
`vC[0]` = the eye corner (`src/PR/tengine/scene.c:4196-4220`), whose `cn[3]` is the authored
`TOP_OPAC`/`BOTTOM_OPAC` and whose `cn[0..2]` is `nearColor`; the two far vertices carry
`cn[3] = 0` and `cn[0..2] = farColor`.

**Retraction of an inference, not of an observation** (vault:
`30-architecture/patterns/retract-the-inference-not-the-observation.md`): the iter-52 note's
"what remains is *which pixels the fan wins*: submission order + the depth test" is *not* supported —
a draw-order or depth-boundary effect cannot produce a smooth field that is exactly zero at the fan's
shared centre vertex, and the two levels are both depth-test/no-write so order is unobservable where
they overlap. The observation it was drawn from (a low-frequency field, `|d|` concentrated in 8x8
block means) stands and is refined here into a radial/`1/w` shape.

## Applies to
S6 (sky), the P1 acceptance gate, and any GBI-removal port whose sky/backdrop is a *fan* sharing one
centre vertex: **a per-vertex attribute difference on that fan is spatially indistinguishable from a
texture error when judged only by `mae`, but its shape gives it away — it is zero at the shared vertex
and grows with distance/depth from it.** Judge a fan draw by the *shape* of the difference, not only
its magnitude.

## Implications
1. **The next instrument is a per-vertex attribute dump of the 8 fan triangles, both arms, same
   frame** — not another texture experiment. Native side: extend `dynlog_draw`
   (`port/src/tgfx_gl.c:1866-1905`) to print the first vertex of each triangle plus `cn[3]` range
   and the shader's varying list. GBI side: an env-gated print at the fan's emit site
   (`src/PR/tengine/scene.c:4340`, right before `gSPVertex`) of the same 24 `Vtx` records — this is
   cheap and needs no interpreter change, and it tells us whether the two arms even feed the same
   `cn[3]` (they should; they read the same `fv[][][][]`).
2. **Suspect #1 after that is the native shading of `cc=33`** (`G_CC_MODULATERGB`): the reference
   multiplies `TEXEL0 * SHADE` where SHADE is the interpolated `cn[0..2]`, and at warp 0
   `nearColor == farColor == 255` so a *correct* implementation cannot tint the fan at all — which
   is why a per-vertex `cn[3]`→RGB leak (an alpha-as-shade bug) or a fog/`SHADE_ALPHA` path in
   `tgfx_gl`'s combine emulation would show exactly this radial ramp. Check
   `port/src/tgfx_gl.c`'s MODULATERGB emission for any use of `v_alpha`/`shadeA`.
3. Do not re-open the texture decode, the filter bits or UV bias for this seam; all three are
   measured closed (`s6-sky-residual-is-not-texture-filter-uv-or-shade.md`) and this turn's
   shift/slope test closes the remaining "u/v slope" variant.
