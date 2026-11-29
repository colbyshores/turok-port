---
title: "S11 map residual: the native arm is missing whole coloured SEGMENTS, not shading them wrong"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: medium
project: turok
tags: [finding, gbi-free, s11, map, lines, p1]
---
# S11 map residual: the native arm is missing whole coloured SEGMENTS, not shading them wrong

## Finding

A fresh full-mask A/B on the current tree puts **9 of 10 golden scenes inside the gate** and leaves
`map` as the only FAIL. Per-seam attribution (`--mask s11 --only map`) shows the residual is S11's,
and the pixels decode to a specific class: the reference paints a map-colour SEGMENT where the native
arm paints the underlying content — i.e. **segments are missing from the native batch**, not tinted
or mis-shaded. Alpha/colour/width are excluded by the pixel values themselves.

## Evidence

Full mask (`TUROK_NATIVE=all`, one binary, 640x480 EGL, `tools/golden_ab.sh --mask all`,
`docs/gbi-free/ab/AB-REPORT.md`, regenerated 2026-11-29T06:12:30Z; gate `mae<=2.0`, visible-coverage
`<=0.5%` at >10/255):

| scene | mae | bad_pct | max_delta | verdict |
|---|---|---|---|---|
| w0 | 1.23 | 0.1898% | 87 | PASS |
| w0-nohud | 1.27 | 0.1898% | 87 | PASS |
| w2000 | 0.97 | 0.0052% | 59 | PASS |
| w6000 | 0.67 | 0.4232% | 138 | PASS |
| w8000 | 1.15 | 0.0010% | 28 | PASS |
| pause | 0.84 | 0.0081% | 83 | PASS |
| **map** | **1.74** | **2.4043%** | 184 | **FAIL** |
| sun | 0.52 | 0.0430% | 93 | PASS |
| tint | 0.45 | 0.0036% | 32.21 | PASS |
| fx6000 | 0.51 | 0.2826% | 137 | PASS |

`--mask s11 --only map` (PNGs kept at `/tmp/ab_map/png`, regenerate with
`tools/golden_ab.sh --mask s11 --only map --keep --out /tmp/ab_map`): `mae 0.82`, `bad_pct 1.4268%`,
`max_delta 184`. So S11 owns `mae`-independent 1.43 points of the 2.40, and the rest of the scene's
`bad_pct` (S1/S2 world behind the map) is small but non-zero.

Pixel decode of the 4386 `>10/255` pixels (bbox `x[144,444] y[127,479]`; the same 6 rows/cols own most
of them — it is line-shaped, not a blob):

```
 (250,127) ref=[  0 178   0] nat=[ 74  90 123]      <- REG_MAPCOLOR_GREEN, col=178
 (197,200) ref=[  0   0 150] nat=[ 44  46  49]      <- BLUE, col=150
 (248,380) ref=[119  59   0] nat=[ 20  25  25]      <- ORANGE (col=119, cn[1]=col/2=59)
 (244,409) ref=[119  59   0] nat=[ 46  55  43]
row 409 x240..254: ref = (119,59,0) for all 15 px, nat = a dim gradient, both arms agree from x255
row 380 x240..261: ref = (119,59,0) for all 22 px, nat = background
row 333 x240..261: both arms identical
```

Three properties of the reference pixels, each excluding a theory:

1. **The value is EXACTLY the vertex shade** (ORANGE is `cn = (col, col/2, 0)` with `col=119`,
   `src/PR/tengine/map.c:444-448`; GREEN is `(0, col, 0)`, `:404-408`; BLUE is `(0,0,col)`,
   `:409-413`). A blended segment would land between the colour and the background; these are the
   pure shade, constant over 15-22 px along a row ⇒ the segment is drawn at full coverage, so
   nothing about `cn[3]`/`m_MapAlpha`/`G_CC_SHADE` is wrong on the reference side.
2. **The native arm shows the underlying content, not a tint** (`nat` at (250,127) is the map's
   blue-grey backdrop, at (244,409) the world's green-grey). A low-alpha or half-width native
   segment would still leave a tint; an absent one leaves exactly this.
3. **It is segment-shaped** (whole rows, contiguous x spans, agreement resuming at the segment end),
   and only for SOME segments — row 333 is identical across the whole span.

Entry points read this turn (all map content is segments; there is no fill path to blame —
`grep -n 'gSP1Triangle\|gSP2Triangles' src/PR/tengine/map.c` returns nothing, and the only
`gDPFillRectangle` is the full-screen clear at `map.c:337`):

- `MAP_VTX`/`MAP_LINE` macros (`src/PR/tengine/map.c:72-80`) are the only emitters; under
  `s_mapNativeOn` they append to `s_mapNativeV` via `MapNativeVert` (`:468-482`) instead of emitting
  `gSPVertex`/`gSPLine3D`.
- `MapNativeFlush` (`:487-513`) stages the batch with `TGFX_PRIM_LINES` and emits one
  `gDPNoOpTag(TGFX_NATIVE_TAG_MASK | idx)`; two scopes per frame (region/player/enemy lines at
  `:996`, compass/arrow at `:1043`).
- The append is silently DROPPED past the cap: `if (s_mapNativeN >= MAP_NATIVE_MAX_VTX) return;`
  (`:470`) with `MAP_NATIVE_MAX_VTX = 2*MAX_MAP_VTXS + 4*MAX_VISIBLE_ENEMIES + 32` (`:63`), while the
  batch consumes **2 vertices per segment** and the source buffer holds `MAX_MAP_VTXS` CORNERS — so
  the sizing is only sufficient while `nSegments <= MAX_MAP_VTXS`. Region outlines are drawn
  corner-to-corner, i.e. roughly one segment per corner per adjacent corner pair, so a dense map can
  exceed it, and the drop is *late* in the batch (the highest-index geometry).
- `expand_lines_ndc` (`port/src/tgfx_gl.c:1923-1985`) is the other drop site: it `continue`s on
  `aw <= 0 || bw <= 0` or `len < 1e-6f`. The map's own DL leaves `G_ZBUFFER` cleared and the
  projection is the map's ortho, so neither is expected — but it is the only other silent skip.

## Applies to

P1 acceptance (the last open PC scene) and S11. Generalises as: when an A/B residual decodes to
*exactly* the authored vertex colour in one arm and to the background in the other, the defect is
**segment/primitive presence**, not shading — so the first probe is the batch cap and every `continue`
in the expansion, not the combiner. The same silent-cap hazard exists in any staged-batch seam
(S8/S9 fill their ring buffers the same way, `port/src/tgfx_gl.c:2062`).

## Implications

- Next probe (cheap, no new instrument): raise `MAP_NATIVE_MAX_VTX` and/or log `s_mapNativeN` at
  `MapNativeFlush`; if the batch is hitting the cap, the missing segments are exactly the tail of the
  dense regions, which matches the row/column concentration measured here.
- If the batch is NOT capped, instrument `expand_lines_ndc`'s two `continue`s with a counter and
  compare it to the batch vertex count — a non-zero count localises the second candidate immediately.
- Do not touch `cn[3]`/blend/`G_CC_SHADE` for this scene: the measurements above exclude them.
