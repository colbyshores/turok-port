---
title: "3DS-7a: the dynamic transport is the mesh transport with a float vertex source"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, citro3d, sky, dynamic, 3ds-7a]
---
# 3DS-7a: the dynamic transport is the mesh transport with a float vertex source

## Finding

On the record/replay Citro3D backend, a **dynamic** (per-frame float) draw needs NO second renderer. It
needs a second **vertex source** and nothing else. `tgfx_draw_dyn_mvp` (previously a `(void)` stub in
`port/src/tgfx_c3d.c`) is ~60 lines: expand `TGfxVtxDyn` into the same 10-float VBO layout the retained
mesh path writes (`pos4 + uv2 + rgba4`, colour as 0..255 floats because the native program divides by 255
itself), call the same `c3d_native_stage_mat(mat, verts, n, mp)` (which freezes the plan + material + light
set + reflect axes at record time), and call the same
`gfx_citro3d_native_queue(..., TGFX3DS_NATF_WORLD, ..., matIdx)` with the same recorded viewport/scissor.
Replay therefore has exactly one native path (`tgfx_c3d_apply_native_draw` + shared clip rect +
`DrawArrays(GPU_TRIANGLES)`), and a dynamic draw interleaves with Fast3D cmds and the second stereo eye by
construction.

What is *inherited* rather than re-derived is the interesting part: the uv convention. Turok's staged sky
vertices carry the RAW 10.5 texcoord from the GBI fan (`scene.c`: `pd->u = (float) pv->v.tc[0]`, with the
material's `tex_scale` carrying `mult/65536/32/texW/…`), which is byte-for-byte the unit a world section's
`TGfxVtxN64.s` carries — so the one `uvx[0].xy = tex_scale * (w/pw)` + half-texel bias + integer-quantiser
path in `tgfx_c3d_apply_native_draw` serves both, including the 3DS-4 padded-dimension correction.

## Evidence

- `port/src/tgfx_c3d.c` — `tgfx_draw_dyn_mvp` implementation; `tgfx_native_seam_supported()` now returns 1
  for `TGFX_SEAM_S6` (with S8/S9/S10/S11/S13 still named as unsupported and why).
- `port/fast3d/gfx_citro3d.cpp:3041` `gfx_citro3d_native_queue` copies the caller's floats verbatim into
  `sVbo` and records a `DrawCmd` replayed in stream order; the native replay always issues
  `GPU_TRIANGLES`, so `TGFX_PRIM_TRIS` is the only primitive this path can honestly accept. A non-TRIS
  prim is refused (logged under `debug 1`) — the seam gate is why a caller never stages one.
- A/B on the emulator, one variable moved (`tools/ralph_3ds_ab.sh`, warp 2000, `capture_frame 300`):
  control `s1,s2,s3,s4,s5,s7` → B `9a9100fa` (the standing md5, reproduced exactly), `mae 6.0923`;
  with `s6` → B `c5e9c13e`, `mae 6.9948`. Same A `a1541468`. The captures differ, so the transport ran.
- Sky liveness from the same pair: top-120 mean luma 61.4 (native) vs 60.2 (reference), 0 % near-black on
  both arms — the native sky paints a sky, not a black fan (the iter-36 failure mode).
- Per-band `mae` table in `docs/gbi-free/ab/AB-3DS.md` §"3DS-7a": the native sky's residual is larger than
  the GBI sky's on this frame (+0.9 whole-frame, concentrated in rows 40-320).

## Applies to

Phase 3DS-7 (every remaining C3D transport: S8/S9 particles+FX, S10 HUD 2D, S11 automap lines, S13 tint).
Any Fast3D→Citro3D record/replay migration that has a retained-mesh native path and now needs the
per-frame-float sibling: reuse the queue entry + per-draw plan, change only the vertex source. The
non-turkey corollary: the *primitive* is a property of the transport, not of the material — a strip/quad/line
list must be expanded (or a second queue shape added) before its seam can be reported supported, because the
replay draw is fixed at `GPU_TRIANGLES`.

Patterns applied: `30-architecture/patterns/gbi-interpreter-native-gpu-migration-seams.md` (Seam 1: the
record/replay queue with the marker; a dynamic draw is the same seam with a different vertex source) and
`30-architecture/patterns/build-the-native-record-from-the-typed-record-by-reusing-the-intercepts-emitter.md`
(re-implement nothing downstream of the vertex fetch: plan, uniforms, viewport and draw are the mesh path's).

## Implications

- The remaining five transports are additive, not architectural: S8/S9 need the TRIS path that now exists
  (their acceptance is the PC-leg oracle scenes), S13 needs a QUADS_NDC expansion (screen-space verts,
  identity MVP, no cull — mirrors the GL backend's branch), S11 needs LINES expanded to screen-space quads
  (the GL `expand_lines_ndc` is the reference), S10 needs the immediate `tgfx_2d_*` pair plus QUADS_NDC.
- Because one A/B row is "the mask moved the frame", each future transport row must be read against a
  control row that reproduces its predecessor's md5 (done here: `9a9100fa`), otherwise "inert lever" and
  "neutral effect" are indistinguishable.
