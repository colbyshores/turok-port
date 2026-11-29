---
title: "TEX_EDGE must test the raw TEXEL alpha, not the combiner output (sky blackout)"
project: turok
branch: experimental/gbi-free
date: 2026-08-05
tags: [gbi-free, combiner, tex-edge, alpha-test, native-path, parity]
type: finding
---

# TEX_EDGE must test the raw TEXEL alpha, not the combiner output

## Symptom (measured, not guessed)

`docs/gbi-free/ab/png/w0-native.png` vs `w0-ref.png` (level 1, frame 120, 640x480):
`mae = 11.82`, `max_delta = 123`, `diff_pct = 92.77 %`. Rendered as a 32x24 ASCII heat map the
error is dominated by one structured block at **x ≈ 264..400, y ≈ 0..190** where the reference is
the bright fog/sky colour (`74,90,123`) and the native arm is `0,0,0`.

The block's edges are ragged, not rectangular, so it is **geometry**, not a clear/scissor rect.
Ranking every draw by overlap with that NDC region (`TUROK_BOXLOG`, 370 records/frame) puts exactly
one family on top: **mesh 2, 6 tris, `cc=13 rm=6 fl=0x1 tex=3`, NDC extents up to
`(-7.59..3.35, -1.40..23.57)`** — the sky dome, drawn 3x/frame, i.e. an unlit (`fl=0x1` = fog only)
`FOG_SHADE_A_TEX_EDGE` cutout.

## Evidence that this is a *discard* bug, not a colour bug

* `TUROK_NATIVE_SKIPMESH="2,3"` (sky not drawn by either path) makes the region **darker still**
  (7.1/8.6/11.5), i.e. the reference brightness there comes *only* from the sky; without it we see
  the dark far geometry. So in the native arm the sky is being **discarded**, not tinted.
* A discarded cutout writes no depth, so far geometry survives in that region → black. That is
  exactly the observed shape.
* A temporary GL-state dump (`gfx_opengl_dump_state`, `TUROK_GLDBG=1`, hooked from
  `gfx_dp_fill_rectangle`) proved the state Fast3D inherits at the frame clear is **identical**
  with and without native draws — `vp=0,0,640,480 sc=0,0,640,480 scEn=1 blend=1 depth=0 prog=8`,
  i.e. **no GL state is leaked** by `tgfx_draw_mesh_mvp`. That ruled out the scissor/viewport
  hypothesis outright (`port/fast3d/gfx_opengl.cpp` and `port/src/tgfx_gl.c:1078-1110` already save
  and restore VAO/array-buffer/scissor).

## Root cause

`port/src/tgfx_gl.c` applied the TEX_EDGE rule to the **combiner output**:

```
if (u_edge == 1) { if (c.a > 0.19) c.a = 1.0; else discard; }
```

Fast3D applies it to the **raw texel**, before the combiner
(`port/fast3d/gfx_opengl.cpp:524-526`):

```
if (cc_features.opt_texture_edge && cc_features.opt_alpha) {
    append_line(fs_buf, &fs_len, "    if (texel.a > 0.19) texel.a = 1.0; else discard;");
}
```

and `gfx_pc.cpp:1844` decodes `texture_edge = (rdp.other_mode_l & CVG_X_ALPHA) == CVG_X_ALPHA`.

The ordering matters because the alpha combiner can legitimately be `TEXEL0 * SHADE`
(`G_CC_ROB_*SHADEALPHA*`, `src/PR/tengine/geometry.h`): an unlit cutout whose per-vertex shade alpha
is 0 makes `c.a == 0` for *every* fragment, so the whole sky was discarded while the reference keeps
it (`texel.a` is 1.0 across the sky texture). N64 `CVG_X_ALPHA` is a **coverage** modifier on the
texture read — it cannot be modelled downstream of the combiner.

## Fix (one line, `port/src/tgfx_gl.c`)

```
if (u_edge == 1) { if (t0.a > 0.19) c.a = 1.0; else discard; }
```

`t0` is the sampled `TEXEL0`, so this reproduces Fast3D exactly: keep the cutout when the *texture*
is opaque, and force the fragment opaque (Fast3D's `texel.a = 1.0` also reaches the combiner).

## Result (measured)

`mae 11.82 -> 11.72`, `max_delta 123`, `diff_pct 92.76 %`; the sky rectangle moved from
`R = 0.0` to `R = 11.1` (reference ≈ 74). **Positive but partial** — the sky now survives the test
yet is still ~7x too dark, so a second, independent defect remains in that region. The next thing
to check is the *colour* side of the same draw (`cc=13` unlit + `rm=6`): whether `v_color`/shade is
being fed at all for a section whose flags carry no `TGFX_MF_LIGHTING` (the shader's fallback shade
for unlit geometry), and the fog mix at that depth.

The instrument added this iteration (`gfx_opengl_dump_state` + `TUROK_GLDBG=1`, declared weak from
`gfx_pc.cpp` so non-GL backends link unchanged) is kept: it is how the state-leak family was
eliminated in one run instead of a build-per-hypothesis.
