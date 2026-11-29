---
title: "The native world path sampled level-0 only: RDP texture LOD must be mirrored, not approximated"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# The native world path sampled level-0 only: RDP texture LOD must be mirrored, not approximated

## Finding

`tgfx_tex_create` (`port/src/tgfx_gl.c`) uploaded every world texture as a single level and
set `GL_LINEAR` for both min and mag filters — no mip chain at all. The GBI path it is being
A/B-ed against does the opposite: Fast3D uploads mipmaps and samples with
`GL_LINEAR_MIPMAP_LINEAR` under its default configuration. Any minified surface (rock faces,
ground at range, foliage cards) therefore differs from the reference by more than a filtering
nicety: the native path aliases while the reference LODs, which is a *systematic* per-texel
difference across the whole textured area, not the 1-2 LSB `AA`/`RA` dither the port cannot
reproduce.

This was testable as a hypothesis because the residual A/B error at w0/w2000 is spatially
structured: at w0 the left-hand cliff (x 0..160, every row) carries ~1 300-2 300 pixels per
80x60 cell above a 16/255 threshold while the centre columns are at 0, and the highlighted
pixels are a fine per-texel speckle over recognisably *correct* geometry — i.e. "right picture,
wrong texels", not "wrong transform" (that class was already eliminated by the draw-order fix).

Fixed by mirroring the reference policy in `tgfx_tex_create`: `glGenerateMipmap` after the
level-0 upload and `GL_LINEAR_MIPMAP_LINEAR` min filter (POT-guarded — an incomplete mip chain
in GL samples as `(0,0,0,1)`, so a non-POT texture falls back to `GL_LINEAR` rather than
rendering black).

## Evidence

- Reference (GBI) policy: `port/fast3d/gfx_opengl.cpp:725` `if (gen_mipmaps || ...)
  glGenerateMipmap(GL_TEXTURE_2D);`, `:746-758` `min_filters[FILTER_BILINEAR][MIPMAP_LINEAR] =
  GL_LINEAR_MIPMAP_LINEAR` / `max_filter = GL_LINEAR`, with the defaults
  `current_filter_mode = FILTER_LINEAR`, `current_mipmap_filter_mode = MIPMAP_LINEAR`
  (`:64-65`). The `gen_mipmaps` flag reaching `upload_texture` is `rdp.tex_lod`
  (`port/fast3d/gfx_pc.cpp:1264-1290`, `rdp.tex_lod = (other_mode_h & G_TL_LOD) != 0` at
  `:2947`).
- Native path before the change: `port/src/tgfx_gl.c` `tgfx_tex_create` — `glTexImage2D` level 0
  only, `GL_TEXTURE_MIN_FILTER = GL_LINEAR`.
- Measured (`tools/golden_ab.sh --mask s1,s2 --only w0,w2000`, GFX=egl, 640x480):

  | scene | mae before | mae after | max_delta before → after | diff_pct before → after |
  |---|---|---|---|---|
  | w0 | 5.67 | **5.47** | 103 → 103 | 88.09 % → **87.06 %** |
  | w2000 | 4.98 | **4.80** | 58 → **55** | 96.77 % → **94.35 %** |

  Both arms are captured from the same binary, so this is a real per-pixel change and not build
  noise. The improvement is uniform-small rather than dramatic, which is itself informative:
  the residual is NOT dominated by minification aliasing.
- Residual after the fix, measured on the kept A/B PNGs: w0 8.85 % of pixels differ by >16
  (concentrated on the left cliff), w2000 7.55 % (concentrated in one horizontal band at
  y≈300..360 plus a vertical strip at x≈560..640). Those are per-material differences, not
  filtering.

## Applies to

- Turok GBI-free S2 (world material/texture seam) and any Phase-1/P1 parity work.
- Any Fast3D→native port that builds its own texture objects: the interpreter's sampler policy
  is part of the reference image. On PICA200 the equivalent is a mip chain + `GPU_TEXTURE_FILTER`
  (`GPU_LINEAR`) with the TEV/texcoord LOD handled by hardware; PD's fast3d backend already keeps
  mip chains per texture (`../perfect_dark/port/fast3d/gfx_citro3d.cpp` texture upload path), so
  the C3D native texture table must keep the same chain when `tgfx_c3d.c` grows a real upload.
- ★ OPEN, deliberately not closed this turn: the per-draw `TEXTFILT` bit
  (`other_mode_h & (3 << G_MDSFT_TEXTFILT) == G_TF_POINT`, `port/fast3d/gfx_pc.cpp:1952`) makes
  the reference use `GL_NEAREST`; `TGfxMaterialKey` has no filter field, so a point-sampled draw
  still gets bilinear on the native path. Also unmodelled: `G_TL_LOD` off (no mip chain at all)
  and the `rdp.tex_detail` tile choice. A `TGFX_MF_POINT_FILTER` flag in the material key, fed
  from the same `other_mode_h` bits, is the next increment if a scene shows it mattering.

## Implications

1. When A/B error is *speckled inside correct geometry*, suspect sampler state (filter, LOD,
   wrap, palette decode) before combiner math. Combiner errors produce flat wrong colours over
   whole draws; sampling errors produce high-frequency noise bounded by the geometry.
2. Mirror the interpreter's sampler policy explicitly and keep the note next to the defaults —
   `current_filter_mode`/`current_mipmap_filter_mode` in `gfx_opengl.cpp` ARE the reference, and
   they are compile-time statics that a future change to the GBI path would silently move.
3. Guard mip sampling on POT: `GL_LINEAR_MIPMAP_LINEAR` on an incomplete chain renders black,
   which would look like a combiner/transform bug and cost a debugging cycle.
