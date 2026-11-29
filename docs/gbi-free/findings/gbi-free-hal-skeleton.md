---
title: "GBI-free HAL skeleton: dual-backend HAL + TUROK_NATIVE lever that coexists with Fast3D"
type: finding
status: active
created: 2025-11-28
updated: 2025-11-28
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# GBI-free HAL skeleton: dual-backend HAL + TUROK_NATIVE lever that coexists with Fast3D

## Finding
Phase 1 step 1 of `GBI_FREE_SPEC.md` is landed: `port/include/turok_gfx.h` (the frozen HAL
API + a bitmask migration lever), `port/src/tgfx_common.c` (the one definition of
`g_turok_native` and its `TUROK_NATIVE` parser), `port/src/tgfx_gl.c` (PC OpenGL backend)
and `port/src/tgfx_c3d.c` (3DS Citro3D skeleton). Nothing consumes the HAL yet, so all four
files ship with Fast3D still handling 100% of rendering — the migration lever reads 0.

Two non-obvious engineering decisions make the "two backends coexist with Fast3D in one
frame" requirement cheap:

1. **Platform-guard the whole file, not the build.** `port/src/*.c` is a wildcard in BOTH
   build systems (`tools/build_port.sh` loops it; `Makefile.3ds`'s `PORT_C` globs it), so
   `tgfx_gl.c` and `tgfx_c3d.c` are each compiled on both targets. Each file's entire body
   is wrapped in `#if defined(PLATFORM_PORT) && !defined(PLATFORM_3DS)` / `#if defined(PLATFORM_3DS)`,
   so the wrong-target file compiles to an empty object. No Makefile edits, no exclusion
   list, and the two implementations can define the same `tgfx_*` symbols without colliding.

2. **The mask lives in its own platform-agnostic TU.** Both backends must see the SAME
   `g_turok_native`; neither is compiled on the other platform, so the global + parser go in
   `port/src/tgfx_common.c` (compiled everywhere). `turokGfxInit` (`port/src/turok_gfx.c`)
   calls `tgfx_native_init()` before any seam can read the mask.

The GL backend is functional (not a stub): a single über-shader does
`vec4 c = color * (tex ? texture : prim); if (alphaRef>0 && c.a<alphaRef) discard; fog-mix`,
which covers the world path's shade×texture and masked-alpha cases; per-material blend/depth
is applied with a `TGfxMaterialKey` shadow (dedup = perf item Q1). The C3D backend is an
honest skeleton: mesh/texture creation store `linearAlloc` copies keyed by content hash and
the transform stack is live, but `tgfx_draw_mesh`/`tgfx_bind_material` are no-ops (the
native PICA vertex shader + `C3D_TexEnv` preset table are S1/S2's job) — so there is zero
cross-backend C3D-state fight with Fast3D today.

## Evidence
- `port/include/turok_gfx.h` — API verbatim from spec §3, plus `TGFX_SEAM_S1..S14`,
  `g_turok_native`, `tgfx_native_init/set/seam`. The spec's §3 header had a corrupted line
  (`void tgfx_draw_mesh(TGfxMesh m);ase is judged...`, a paste artifact) — written correctly here.
- `port/src/tgfx_common.c` — `g_turok_native`; `TUROK_NATIVE` accepts `all|none|<num>|s1,s2,s10`.
- `port/src/tgfx_gl.c:31` — `#if defined(PLATFORM_PORT) && !defined(PLATFORM_3DS)`.
  Mesh VAO trap: a VAO captures the ARRAY_BUFFER binding at `glVertexAttribPointer` time, so
  the attribute pointers must be re-issued **after** binding the per-mesh VBO each draw
  (`attribs_static()`/`attribs_dyn()` in `tgfx_gl.c`) — a pre-declared init-time VAO is NOT
  enough (mirrors how Fast3D keeps one shared VBO and rebinds per flush).
- `port/src/tgfx_gl.c` — **`glad/glad.h` in this tree does not declare `GL_ALPHA_TEST` /
  `glAlphaFunc`** (only `GL_GREATER`); fixed-function alpha test is unavailable, so the
  `TGFX_RM_TEX_EDGE` masked-alpha render mode is realized as a shader `discard` against a
  `u_alphaRef` uniform (0.5), not `glEnable(GL_ALPHA_TEST)`.
- `port/src/tgfx_c3d.c:19` — `#if defined(PLATFORM_3DS)`; includes `<3ds.h>`+`<citro3d.h>`
  only (never PR/ultratypes — see the `pdgfx.h` type-discipline note in `../perfect_dark`).
- `port/src/turok_gfx.c` — `tgfx_native_init()` call added at the top of `turokGfxInit`.
- **Verified:** PC `tools/build_port.sh` green for `GFX=sdl2` and `GFX=egl`; EGL binary boots
  warp 0 and exits rc=0 (Fast3D shaders still compile, render unchanged). 3DS
  `tools/ralph_emu_check.sh --shot` → **BOOT_OK**, and the captured frame shows the foggy-temple
  level (pillars, grass, "100" HUD, weapon) — geometry/HUD intact with the HAL files present.

## Applies to
- **All seams S1..S14** consume this API; S1 (mesh build) and S2 (material+draw) are next and
  will first exercise it on PC (correctness oracle), then 3DS.
- **Any GBI-removal port keeping interpreter + native live together.** The pattern — (a) one
  runtime bitmask lever in a platform-agnostic TU, (b) whole-file platform guards so a shared
  `port/src/*.c` wildcard compiles exactly one backend, (c) both backends no-op'ing frame
  begin/end and owning only their own GL/C3D objects — is directly reusable. `../gdx-3ds`
  reaches the same shape via `gdx3ds_native_cfg.h` (per-feature levers) + `gdx3ds_interp_seam.h`
  (one seam, per-interpreter adapters); this port's single `g_turok_native` is the coarser
  equivalent for original-source (non-decomp) engines where the seam is a call site, not a
  marker stream.

## Implications
- **S1 can start immediately** and only needs `tgfx_mesh_create/lookup` (+ `TGfxVtxN64` +
  content hash) — already implemented on both backends. S2 then needs the `TGfxCombine`/
  `TGfxRender` enums filled 1:1 from `CGeometry__SetCombineMode`/`SetRenderMode` and the
  per-preset tables (currently a spec-drafted subset) in BOTH backends.
- **The C3D native draw is the real remaining work on 3DS** (retained VBO + `C3D_BufInfo` +
  a native PICA vertex shader for GPU T&L, then the `C3D_TexEnv` preset table). It is
  deliberately deferred so it is written against a proven PC path, not speculatively.
- **`glad` here is a reduced loader** — before using any GL entry point, check it's declared;
  the Fast3D backend works around the missing alpha-test with shader `discard`, and the HAL
  does the same.

## Referenced artifacts (paths)

* `../perfect_dark/port/include/pdgfx.h:100` (PD's `PdMaterial` owns the precompiled TEV chain)
* the live-interpreter + native pattern: `30-architecture/patterns/gbi-interpreter-native-gpu-migration-seams.md`
