---
title: "A per-frame dynamic draw needs the SAME marker/replay transport as a section mesh (stage copies, replay at the marker)"
type: finding
status: active
created: 2026-08-05
updated: 2026-08-05
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# A per-frame dynamic draw needs the SAME marker/replay transport as a section mesh

## Finding
Turok's sky (`CScene__DrawSky`, `src/PR/tengine/scene.c:3895`) is built fresh every frame: the
frustum far-corners are smashed into a per-level fan (`fv[even_odd][l][side][3]`,
`scene.c:4145-4245`), scroll offsets move the texcoords, and each surviving side is emitted as
`gSPVertex(3)` + `gSP1Triangle` (`scene.c:4246-4251`) — i.e. the vertex data is *scratch owned by
the build pass*, not a content-hashable asset. It therefore cannot ride S1's static
`tgfx_mesh_create` (content hash → one VBO per section), and it cannot be drawn from the build
pass either: the interpreter has not run yet, so (a) the frame's clear fill-rect has not happened
and (b) no MVP exists (**the iter-4 ordering fact** — the whole DL is built first and interpreted
after).

So the correct shape is a *dynamic* arm of the S2 marker/replay protocol: copy the vertices into a
per-frame pool at build time, stage `{material, prim, pool slice}`, emit the same
`gDPNoOpTag(TGFX_NATIVE_TAG_MASK|idx)` marker where the `gSPVertex`/`gSP1Triangle` pair would
have gone, and let the interpreter replay it with its live `rsp.MP_matrix`.

## Evidence
- The pool rewinds in `tgfx_native_end_frame()` (`port/src/tgfx_common.c`) **with** the static
  staging list, i.e. after both stereo eyes replay — the same PD failure-catalogue #7 rule that
  PD-revision 2 already applied to the mesh list (`../perfect_dark/port/include/pdgfx.h:630-638`, PD-revision 2 / `docs/gbi-free/findings/pd-revision-2-end-of-frame-rewind.md`).
- The marker/replay contract is unchanged: `tgfx_native_replay(idx, mp)` branches on
  `record->dyn != NULL` and calls `tgfx_draw_dyn_mvp(v, nv, mat, mp, prim)`; the static path is
  byte-identical to before (`tgfx_native_stage` now just zeroes the three new fields).
- The sky's modelview is the identity (`gSPMatrix(...&mtx_identity...)`, `scene.c:3972`), so its
  world-space positions through the projection are exactly what the GBI path produces — no
  modelview mirror is needed for this draw, only the (already mirrored, S4) projection.
- The per-vertex opacity rides `v.cn[3]` (`scene.c:4280-4300` `TOP_OPAC`/`BOTTOM_OPAC`), which is
  exactly the `shade.a` channel the GL backend's combiner evaluation already consumes, so the
  dynamic vertex format (`TGfxVtxDyn.rgba`) carries it without a new attribute.


## Iter 36 — the S6 consumer LANDED (the transport is no longer inert), and the residual is now measured

`CScene__DrawSky` (`src/PR/tengine/scene.c`, the per-side emit at the end of the fan loop + the
staging block after it) now accumulates the same three vertices per side into a `TGfxVtxDyn[24]`
and, when `(g_turok_native & TGFX_SEAM_S6) && tgfx_native_draw_supported()`, stages ONE
`tgfx_native_stage_dyn` call and emits `gDPNoOpTag(TGFX_NATIVE_TAG_MASK|idx)` where the fan was.
Everything the fan needs is derived from the game's own state, not re-decided: `key.combine`/
`key.render` are `current_combine_mode`/`current_render_mode` (**no** parallel decision tree), `tex`
is the handle `CTextureLoader__LoadTexture` already published into `g_turok_native_tex`,
`key.flags == 0` (unlit, unfogged — `CScene__DrawSky` clears `G_FOG` above — wrapping, two sided),
and `tex_scale = (multU/65536)/32/width` with `multU = (1<<widthShift)*384`, i.e. the very
multiplier the sky's `gSPTexture` uses (`src/PR/tengine/textload.c:556`). Census lever:
`TUROK_NATIVE_SKYLOG=1` → `[sky] native fan tris=4 cc=32 rm=13 env=0,0,0` (warp 2000).

**Measured (`tools/golden_ab.sh --no-build --bin … --mask s6`, 640x480, EGL, frame 120):**

| scene | diff_pct | max_delta | mae | verdict |
|---|---|---|---|---|
| w0    | 0.0000 % | 0.00  | 0.00 | PASS (no sky in this level → the seam is inert, as designed) |
| w6000 | 0.0000 % | 0.00  | 0.00 | PASS (same) |
| w2000 | 24.65 %  | 47.59 | 3.71 | FAIL — **all of it inside the sky band** |

The scoping is exact: for w2000 the pixels BELOW the band (`y >= 240`) are byte-identical
(`mae 0.00`, `max 0`), so the seam changes nothing but the sky; the band itself is `mae 4.86`,
`max 33`, signed R difference **-17.7 at the top row grading to 0.0 by y≈120** — i.e. a gradient
that tracks the fan's own per-vertex opacity (`TOP_OPAC = 200` at the near/top vertex →
`cn[3] = 0` at the far vertices, `scene.c:4280-4300`).

**The native sky is OVER-painting, and that is the next lead, not the transform.** Skipping the
draw entirely (`TUROK_NATIVE_RANGE=1,1` — the sky is record #1 when only S6 is armed) reproduces
the reference band almost exactly (`band mae 0.49`, top-left ref `(60,56,43)` vs `(61,58,44)`),
while drawing it darkens by 13. So in the reference this sky contributes ~nothing at warp 2000,
and the native one does not. Compiled, that means the fan's per-fragment contribution — the
combine `cc=32` `G_CC_ROB_PSEUDOCOLOR_SHADEALPHA` (`rgb = (ENV-SHADE)*TEXEL0 + SHADE`,
`a = SHADE.a * TEXEL0.a`, `src/PR/tengine/geometry.h:106-108`) with `rm=13`, or the depth test —
differs, NOT the vertex data (the same `fv[]` shorts are copied) and NOT the UVs (the texture
multiplier is the game's own). Candidate causes, in the order worth testing: (a) the CI4_IA
palette alpha the two paths see for the sky bitmap, (b) the `TEX_EDGE`/`CVG` coverage rule for
`rm=13`, (c) depth: the reference may be rejecting these triangles against the already-drawn world
while our `apply_depth_state` (published at the marker) lets them through.

## Applies to
S6 (sky), S8 (particles), S9 (fx/swooshes) and S11 (map lines) — every GBI family whose vertices
are generated by the build pass rather than decoded from a cache entry. Also any GBI-removal port
that keeps an interpreter live for the long tail: gdx-3ds solves the same problem by drawing
dynamically inside a recorded "scene" (`../gdx-3ds/port/3ds/gfx/gdx3ds_mesh.cpp`), which works
because its record/replay owns the frame; a port like ours that replays *through* the interpreter
needs the marker instead.

## Implications
- Landed (iter 35): `tgfx_native_stage_dyn` / `tgfx_draw_dyn_mvp` (header
  `port/include/turok_gfx.h`, transport `port/src/tgfx_common.c`, GL consumer
  `port/src/tgfx_gl.c`, C3D stub `port/src/tgfx_c3d.c`). Landed (iter 36): the `CScene__DrawSky`
  consumer, so the path is live — see the iter-36 section above for the measured A/B numbers and
  for the open over-painting lead.
- ★ Do NOT "just call `tgfx_dyn_draw()` from the build pass" for a mid-DL draw: it submits
  immediately, i.e. before the interpreter's clear and before any MVP, which is the same ordering
  inversion the adversarial draw-order finding proved costs 5x `mae`.
- The C3D backend keeps `tgfx_native_draw_supported() == 0`, so a caller must gate on it and the
  3DS keeps Turok's sky on Fast3D until the C3D consumer exists.
