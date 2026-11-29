---
title: "TEXGEN (reflection map) landed natively from the interpreter's own lookat coefficients — and measured pixel-neutral at w0/w2000/w6000"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# TEXGEN (reflection map) is now a native vertex-stage path fed by the interpreter's live lookat axes

## Finding
`MATERIAL_REFLECT_MAP` sections (`geometry.c:688` sets `TGFX_MF_TEXGEN | TGFX_MF_LIGHTING`) never had a
native texcoord generator: `tgfx_gl.c`'s vertex stage sampled `a_uv * u_texScale`, i.e. the section's **stored**
texcoords, while the GBI path **replaces** s,t with a function of the vertex normal and the live lookat axes
(`gfx_pc.cpp:1558-1602`). Those draws therefore sampled the wrong part of the texture (or one texel).

Rather than re-derive the N64 normal-matrix transform, the seam hands the native backend the numbers the
interpreter itself computed. Fast3D already publishes its live light coefficients at the S2 NOOP marker
(`gfx_pc.cpp:3111 tgfx_native_set_lights`); the same marker now publishes `rsp.current_lookat_coeffs`
(`tgfx_native_set_lookat`). The vertex stage then reproduces the interpreter verbatim:

    uv = clamp(dot(n_int8, L_axis) / 127, -1, 1);  uv = (uv + 1) * 0.25 * tex_scale

(`tex_scale` already carries the reflect-map override `1<<(6+widthShift)` from `geometry.c:646-651`, so no
second scale factor is needed. Turok never sets `G_TEXTURE_GEN_LINEAR` — see the commented-out
`geometry.c:1256` — so the `acosf` branch is not modelled.)

**Measured pixel-neutral at w0 / w2000 / w6000** (`--mask s1,s2`, EGL 640×480, frame 120):
w0 `mae 4.81`, w2000 `3.63`, w6000 `4.01` — identical to the pre-change baselines to 0.01. The texgen family is
real and populated (per-draw census: flags `0x0000000f`, e.g. 150 of 4001 staged draws at w0, 372 at w6000,
`cc=13 rm=8/10/11`, PRIM grey or black) but it owns no visible pixels in these three scenes. So the seam is
*unverified*, not *proven*: it needs a scene where the reflection map is on screen (the game rotates the lookat
for the Acclaim-logo stage specifically to animate it — `camera.c:983-988`).

## Evidence
- Precondition: `pGameSect->m_dwMatFlags & MATERIAL_REFLECT_MAP` → `TGFX_MF_TEXGEN` (`geometry.c:688`);
  `MATERIAL_REFLECT_MAP = 1<<4` (`matdefs.h:7`).
- Interpreter semantics: `gfx_pc.cpp:1528-1533` (coeffs computed lazily under `lights_changed`, from
  `rsp.lookat[0..1]` via `calculate_normal_dir`, which is `M^T·dir` **normalized** against the live modelview
  top), `:1558-1602` (dot with the raw int8 normal `/127`, clamp, `(d+1)/4`, `U = dotx * texture_scaling_factor`),
  `:1493` (`U = tc * scaling >> 16`) — hence `uv = dotx * tex_scale` exactly.
- The lookat data: the game derives `pFData->m_LookAt` from the **view matrix** (`camera.c:977-995`,
  `pl->l[j].l.dir[i] = FTOFRAC8(mfDirection[i][j])`) and emits `gSPLookAt` once per frame
  (`camera.c:1165`), so `rsp.lookat_enabled` is effectively always true in the world pass.
- Census (per-draw `TUROK_NATIVE_ALPHALOG`): flags `0x0000000f` (FOG|LIGHTING|CULL_BACK|TEXGEN) at w0 150 /
  w2000 126 / w6000 372 / w8000 151 of the first 4001 staged draws.
- A/B (`tools/golden_ab.sh --mask s1,s2 --only w0,w2000,w6000 --keep`): `mae 4.81 / 3.63 / 4.01`,
  `max_delta 87 / 55 / 202`, `diff_pct 86.93 / 94.30 / 67.44`.
- Interpreter-side flush of the same trap: because a native marker *replaces* the section's vertex load, the
  lazily-computed lookat coefficients must be forced at the marker exactly like the light coefficients — the
  first frame would otherwise use never-computed axes.

## Applies to
S2 (section material/draw) / the vertex pipe of any Fast3D→native GBI removal. Generalises: **when a per-vertex
quantity is derived from live interpreter state (lights, lookat, fog, geometry mode), publish the interpreter's
already-transformed coefficients at the marker instead of re-deriving the transform in the native backend** —
the transform convention (N64 row-vector matrix, `M^T` on the light, `/127` on a signed int8 normal) is exactly
the kind of detail that is easy to get subtly wrong and hard to see. Also: a faithful seam can be **measured
inert**; that is a result about the *scene*, not proof of the seam — record which scene would falsify it.

## Implications
- Any future texgen consumer (C3D backend) must call `tgfx_mesh_near_state`/draw with the same coefficients; the
  state is published per marker, so a backend only needs to keep the last pair.
- Remaining combiner-fidelity gaps in the same box: sky (S6) and morph-section staleness (S1's VBO is static).
- To validate this seam, capture a frame with the reflection map on screen (the Acclaim-logo attract stage, or a
  water/metal surface up close) and require `mae` to *drop* there; w0/w2000/w6000 cannot decide it.
