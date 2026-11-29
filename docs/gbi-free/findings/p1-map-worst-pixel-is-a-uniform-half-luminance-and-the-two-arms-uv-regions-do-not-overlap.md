# P1 `map`: the worst pixel is a uniform ~0.54 luminance scale, lighting is refuted, and the two arms' UV regions for that draw do not overlap

Iteration 86. Instrument + measurement only (one source instrument added, no seam behaviour changed).
This is the probe iter 85 named: *"lift the `[gbiuv]` print cap and diff per-vertex `(u,v)` for the
draw that owns the pixel."* The cap is lifted and the reference now reports its batch UV span, but
the per-vertex diff needs a **draw-*scoped* gate** on the UV log, which does not exist yet (see §6).

Scene/frame, per `tools/golden_capture.sh` (`map|200|240|TUROK_WARP=0 TUROK_FAKEINPUT=10`), 640x480,
`TUROK_FPS=0 TUROK_TICK_FPS=0`, Path B (retail ROM `@0x1F00`).

## 1. What was built

The reference arm could name a batch's combiner, render mode, prim, env, texture identity, fog and
depth, but **not the texcoords it hands the GPU** — so "the residual is the sampled texel" (iter 85)
had no reference-side number to compare against. The native watch has had one since iter 49.

* `port/fast3d/gfx_pc.cpp:354` — `g_gbiflush_uvmn_s/uvmx_s/uvmn_t/uvmx_t`, the per-batch normalised
  texcoord span, reset per batch at `:2082-2084` (next to the fog span it mirrors) and accumulated at
  `:2184-2192` in exactly the units written to the VBO at `:2193-2194` (`u/tex_width[t]`), **unit 0
  only** so it is comparable to the native span, which is per-material/unit-0.
* `port/fast3d/gfx_opengl.cpp:1046-1059` — printed as `uv=…` on the `[gbiwatch]   mat …` line
  (`uv=none` when the batch carried no texcoords, i.e. a flat draw).
* Lifted the `[gbiuv]` cap from a hard 4000 (`port/fast3d/gfx_pc.cpp`, the `TUROK_GBI_UVLOG` probe) to
  `TUROK_GBI_UVCOUNT` (default still 4000).

## 2. The same pixel, both arms, same frame — the two draws are the same draw

Watch `px=(320,178) frame=200` (the worst `map` pixel from iter 85). Native: `TUROK_NATIVE=all
TUROK_NATIVE_WATCH=320,178 TUROK_NATIVE_WATCH_FRAME=200`. Reference: `TUROK_NATIVE=0
TUROK_GBI_WATCH=320,178 TUROK_GBI_WATCH_FRAME=200`.

| field | reference (`[gbiwatch] #2`) | native (`[watch] #3`) |
|---|---|---|
| draw | 9 tris | `M101` |
| combiner | `cm=001ff1fffef93fff` (`G_CC_ROB_SELFILLUM_TEXTURE`) | `cc=6` (**same preset**) |
| render mode | `rm=c8112478` | `rm=8` |
| prim | `e3f517ff` | `e3f517ff` |
| env | `ffffff64` | `ffffffff` ← **only staged field that differs (alpha)** |
| texture | 32x32, `fmt=0200` (CI8), `bytes=512` | 32x32 (same dims/format family) |
| depth | `0.995587766` | `z=0.995588` |
| fog | `fogcol=485878 fogMul=25600 fogOff=-25344 fogByte=28..35` | identical numbers |
| texcoord span | `uv=0.802..0.960,0.618..0.720` | `uv=-0.50..0.31,-0.50..0.24` |
| pixel | **(116,100,74,255)** | **(63,54,39,255)** |

`63/116 = 0.543`, `54/100 = 0.540`, `39/74 = 0.527` — **a uniform ~0.54 luminance scale at the same
hue**, not a hue shift. A combiner/fog/depth disagreement cannot produce a same-hue constant ratio
(fog would push toward `(72,88,120)`, i.e. bluer; a different render mode would change the alpha or
the neighbourhood, not scale RGB). A *different region of the same radially-falling-off texture* does
exactly that.

## 3. The lighting term is refuted for this combiner

`TUROK_NATIVE_LITOVERRIDE=0` and `=1` produce a **byte-identical** `M101` line and the identical
`(63,54,39,255)` pixel. `cc=6` does not consume shade, so iter 79's "native is darker by a constant
ratio ⇒ SHADE" reading holds for `cc=13` (`G_CC_ROB_LIGHTED_TEXTURE`, `TEXEL0*SHADE`) and **must not
be extended** to `cc=6`. The lever's own doc block
(`port/src/tgfx_gl.c:77-108`) scopes it correctly; this closes the "if it's one cause it should move
both" hope for this pixel.

## 4. The UV span comparison IS apples-to-apples — and the regions do not overlap

This retracts the natural objection to §2's last row. The native span is **not** the mesh's texcoord
envelope: `port/src/tgfx_gl.c:1733-1743` walks `g->index_count` / `g->indices[k]`, i.e. only the
triangles the draw actually submits, and scales each by `mat->tex_scale_s/t`. Both numbers are spans
over the same 9 triangles of the same 32x32 texture in the same `s/32/width` unit
(`geometry.c:826`: `tex_scale_s = multU/65536/32/texW`; the reference's
`(int16)(tc*scale>>16)/32/texW` reduces to the same expression for `multU/65536 = 1/32`, i.e.
`ts = 1/32768`).

Reference `s ∈ [0.802, 0.960]`; native `s ∈ [-0.50, 0.31]`. **The intervals are disjoint** (0.802 >
0.31), so for this draw the two arms cannot be sampling the same texel region — with `G_TX_WRAP` (the
section is not `MATERIAL_DECAL_TEXTURE`, `geometry.c:1080-1088`) a negative `s` also lands in a
different repeat of the texture. That is a *magnitude* and a *direction* for iter 85's "sampled
texel" residual, which had neither.

It also means the two arms' raw texcoords for those 9 vertices differ, which in turn means either the
draws are not the same 9 triangles (a staging-partition question, §6b) or one arm transforms `s`
before use. The two are distinguishable — see §6.

## 5. `env.a` is a real difference and is (probably) not the cause

The reference's `env=ffffff64` vs native `env=ffffffff` is the only staged field that differs. The
combiner is self-illuminated, so RGB is `TEXEL0` alone and `ENV.a` cannot enter the colour; the
printed pixel alpha is 255 on both arms. Recorded because it is the *only* field that differs and a
future combiner in this family could consume it — but 0x64/0xff = 0.392, not 0.54, so it also fails to
explain the ratio arithmetically. **Do not chase it without a combiner that reads `ENV.a`.**

## 6. Next probes (named, cheap, in order)

1. **Draw-scoped UV log.** `TUROK_GBI_UVLOG` now has a count but no selector, so a frame-200 batch is
   unreachable in practice (the log counts from the run start; `TUROK_GBI_UVCOUNT=400000` only ever
   reached the *end* of the run, which is HUD texrects with `sc=(4096,8192) shifts=14` — not this
   draw). Add `TUROK_GBI_UVTEX=<w>x<h>` and/or `…_UVFIRST=<n>` (1-based batch ordinal) so the M101
   batch's `sc`, per-vertex `tc` and `shifts` can be read. **The single most informative datum is
   `sc.s` for this batch**: `ts = 1/32768` implies `sc.s = multU = 2048`; if the reference reports
   something else, the S2 `tex_scale` staging is wrong and one fix moves the whole family.
2. **Staging partition.** Confirm the native mesh for a section carries exactly the section's facets
   (`geometry.c:1789-1844`, one mesh per poly-stream section) and that the reference's 9-tri batch is
   a *subset* of it — if the reference splits a section into several batches by state and the native
   path draws the whole section with one material, the native draw over-covers, which would also read
   as "a different texel at this pixel".
3. Only then touch a seam. Nothing in this measurement licenses a code change yet.

## 7. Reproduce

```
# reference arm, worst map pixel
env -u DISPLAY TUROK_ROM=$PWD/baserom.us.v12.z64 TUROK_CARTDATA=$PWD/src/PR/cartdata.dat \
  TUROK_WIN_W=640 TUROK_WIN_H=480 TUROK_FPS=0 TUROK_TICK_FPS=0 TUROK_NATIVE=0 \
  TUROK_MAX_FRAMES=240 TUROK_CAPTURE_FRAME=200 TUROK_CAPTURE_PATH=/tmp/mapRef.png \
  TUROK_WARP=0 TUROK_FAKEINPUT=10 TUROK_GBI_WATCH=320,178 TUROK_GBI_WATCH_FRAME=200 \
  /tmp/turok_build/turok
# native arm: identical, with TUROK_NATIVE=all TUROK_NATIVE_WATCH=320,178 TUROK_NATIVE_WATCH_FRAME=200
```
