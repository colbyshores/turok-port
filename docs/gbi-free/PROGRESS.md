# GBI-Free Renderer — Progress Checklist

> Seeded from `GBI_FREE_SPEC.md`. The ralph loop ticks `- [ ]` → `- [x]` and appends a
> one-line note (what / `file:line` / still-open) under each item. Work top-to-bottom;
> order follows the spec (biggest perf win first, effects last). Do not reorder or delete
> items — only tick and annotate.

## Phase 0 — Measure & census (no behavior change)
- [x] P0.1 Opcode census tool `tools/section_census.py`: decode polystream+vertices per section, run original `Decompress` DL synthesis on PC, histogram opcodes. Acceptance: only `G_VTX`,`G_TRI1`,`G_TRI2`,`G_ENDDL` (+ any extras listed); flag any `G_MTX` inside a section.
  - DONE: ported the RNC 1/2 decoder (`unpack.c`/`huffman.c`) to Python (byte-exact vs the in-tree C decoder on 9 sampled blocks), walk the cart tree root→graphicObjects→geometry→nodes→parts→sections, decode polystream facets + de-interleaved vertices, and reproduce `CGeometry__Decompress`'s emit sequence (`tools/section_census.py`). Cross-checked against the source's own `nFacetLoads` formula + `LASTINRUN-runs == vertexLoads` invariant on every section. Result on BOTH cartdata.dat (3678 sections) and retail ROM Path B (3670 sections): opcodes are exactly `G_VTX 7802 / G_CULLDL 1183 / G_TRI1 1775 / G_TRI2 48803 / G_ENDDL 3670`, **zero `G_MTX`**, 0 failures, exit 0. `G_CULLDL` appears only on the `nNodes && nVertices>24` bounds-check path (spec's listed "extras"). Still open: none for P0.1; the census is the Phase-1 mesh-build reference.
- [ ] P0.2 PROF on device twice (normal, and with `TUROK_NATIVE` render stubbed to no-op) → Old 3DS game-sim floor.
  - BLOCKED: needs a real 3DS + PROF capture (and `TUROK_NATIVE` stubbing, which does not exist yet — the mask lands in Phase 1). Not headless-doable on this machine; revisit once the HAL `TUROK_NATIVE` mask exists and a device run is available.
- [x] P0.3 Golden captures: PC headless GL frames at warps 0/2000/6000/8000 + HUD, pause, map, sun-flare, tint. Parity oracle for later phases.
  - DONE: `tools/golden_capture.sh` builds GFX=egl and captures 9 deterministic scenes into `docs/gbi-free/golden/` (+ `MANIFEST.md` with per-scene env, frame, and raw-pixel SHA-256). Scenes: `w0`, `w0-nohud`, `w2000`, `w6000`, `w8000`, `pause` (FAKEINPUT=9), `map` (FAKEINPUT=10), `sun` (QA_SUN=1 QA_PITCH=1.0), `tint` (QA_TINT=255,0,0,128). Determinism requires `TUROK_TICK_FPS=0 TUROK_FPS=0` (else real-time interpolation makes renders wall-clock nondeterministic) — verified bit-identical across reruns; see findings/golden-capture-determinism.md. Still open: the overlay scenes depend on capture-only QA hooks (input.c/camera.c/tengine.c/sched.c) that live in the working tree, documented in that finding; the pixel parity threshold for later phases to be set in Phase 1.

## Phase 1 — HAL skeleton + world meshes (S1, S2, S4 partial)
- [x] S1 `CGeometry__Decompress` (geometry.c): under `TUROK_NATIVE & S1`, decode polystream → `uint16_t` index list + byteswapped `TGfxVtxN64`; `tgfx_mesh_create` w/ content hash. Keep Gfx DL until Phase 5.
  - DONE: `turokNativeBuildSectionMesh` (`src/PR/tengine/geometry.c`, the build pass after the DL loop) builds a `TGfxMesh` per section from the already-decoded polystream and stores it in the new `CGameSection::m_tgfxMesh` (`src/PR/tengine/romstruc.h`, `PLATFORM_PORT`-gated). **Key finding:** the facet's 5-bit vertex fields are RSP vertex-cache SLOTS, not absolute vertices — the cache is half-reloaded, so a later run can reference an earlier-loaded vertex; a persistent 32-slot map resolves them (0 uninit / 0 OOB over all 3670 retail sections). Index count is exactly `3*nFacets`. Verified: PC `build_port.sh` green; `TUROK_NATIVE=s1` vs `=0` gives byte-identical PC golden frames at warps 0/2000/6000/8000 (S1 builds but does not draw); 3DS `ralph_emu_check.sh` BOOT_OK (foggy-temple frame renders). Still open: S2 must consume the handle to draw; mesh handles not freed on cache-entry eviction (content-hash dedup reuses them); morph sections mutate verts in place so a morph VBO would be stale. See [findings/polystream-vertex-cache-slot-map.md](findings/polystream-vertex-cache-slot-map.md).
- [ ] S2 `CGeometry__DrawSection`/`SetCombineMode`/`SetRenderMode`/`ResetDrawModes` + `CTextureLoader__LoadTexture`: `turok_material_from_section()` mirroring DrawSection's decision tree; fill full `TGfxCombine`/`TGfxRender` enums; `tgfx_bind_material`+`tgfx_draw_mesh`.
  - PARTIAL (iter 4): MATERIAL half landed, DRAW still open. `TGfxCombine`/`TGfxRender` (`port/include/turok_gfx.h`) are now the full 1:1 enums (35 combine / 27 render) matching the numeric mode ids in `geometry.h`, asserted equal via `_Static_assert` at the top of `geometry.c`. `turokMaterialFromSection()` copies the game's already-chosen `current_combine_mode`/`current_render_mode` straight into `TGfxMaterialKey` (one decision tree, no drift) and derives flags/prim/env/texscale from `CGameSection.m_dwMatFlags` (+ `m_Color`/`m_BlackColor`/`m_MultU`/`m_MultV`). `tgfx_gl.c apply_render_state` rewired to the new render enum. Verified with `TUROK_MAT_CENSUS=1`: warps 0/2000/3000/6000/8000 all map in-range, **zero UNMAPPED**; golden captures w0/w6000 pixel-identical; 3DS BOOT_OK. **Still open = `tgfx_bind_material`+`tgfx_draw_mesh`:** blocked on the transform, not the material — see note below + [findings/material-mapper-mode-ids.md](findings/material-mapper-mode-ids.md).
  - NOTE (iter 4): Turok builds the whole frame's display list *first* and runs Fast3D over it *after* (`turokGfxRun`→`gfx_run`), so at `CGeometry__DrawSection` (build phase) `gfx_pc`'s modelview/projection are from the *previous* frame — the `gSPMatrix` for this section is still only in the buffer. A native `tgfx_draw_mesh` emitted from `DrawSection` therefore has no correct MVP. The native draw needs either (a) an interpreter-recorded retained draw reading live matrices inside `gfx_pc.cpp` (PD/gdx-3ds style, needs a small off-limits-file handoff) or (b) the spec's game-fed `tgfx_*mtx` mirror at the camera.c/romstruc.c `gSPMatrix` emit sites (the S3/S4 seam). Decision + implementation = next turn.
- [ ] S4-partial Frame setup (`CEngineApp__SetupDraw`, ClearBuffers/ClearZBuffer, BuildDispList, CreateGraphicsTask, InitDisplayLists, SetupSegments; cfb.c, zbuffer.c): `tgfx_begin_frame`/`set_viewport`/`scissor`/`projection`/`clear`/`end_frame`.
- [x] HAL skeleton lands: `port/include/turok_gfx.h`, `port/src/tgfx_gl.c`, `port/src/tgfx_c3d.c` (both coexist with Fast3D).
  - DONE: landed `port/include/turok_gfx.h` (full spec §3 API + `TGFX_SEAM_S1..S14` mask), `port/src/tgfx_common.c` (the single `g_turok_native` def + `TUROK_NATIVE` parser), `port/src/tgfx_gl.c` (functional PC OpenGL backend: one generic world shader `pos/uv/color * tex|prim + fog`, mesh/texture content-hash tables, matrix stack, per-material render-state dedup) and `port/src/tgfx_c3d.c` (3DS skeleton: handle tables + linearAlloc copies + transform stack; native C3D draw/TEV intentionally deferred to S1/S2). Both backend files are platform-guarded (`tgfx_gl.c` = `PLATFORM_PORT && !PLATFORM_3DS`, `tgfx_c3d.c` = `PLATFORM_3DS`) so they compile to empty objects on the other target even though both live in the `port/src/*.c` wildcard. Wired `tgfx_native_init()` into `turokGfxInit` (turok_gfx.c). VERIFIED: PC `build_port.sh` (sdl2 + egl) green; 3DS `ralph_emu_check.sh` BOOT_OK (foggy-temple frame renders — HUD/weapon/geometry intact); EGL run boots/exits cleanly. `g_turok_native` defaults 0 (Fast3D-only). Still open: no seam consumes the HAL yet — S1 is next; the C3D native draw path + `TGfxCombine`/`TGfxRender` full enum fill land with S1/S2.
- [ ] P1 acceptance: world-only parity vs golden captures; 3DS world interp time drops in PROF.

## Phase 2 — Actors & scene passes (S3, S5, S6, S7)
- [ ] S3 Node transforms (`CGameObjectInstance__Draw*`, PreDraw/PostDraw, simple instance draw, `CGeometry__DrawPart` in romstruc.c): `gSPMatrix`/`gSPPopMatrix` → HAL matrix stack (`tgfx_push/pop/load/mul_matrix`, `tgfx_load_n64mtx`).
- [ ] S5 Scene orchestration (`CScene__Draw`, DrawEnvironment/DrawInstances/DrawTransparentInstances/DrawSelf/PreDrawSelf, `CSimplePool__Draw`): keep ordering, call HAL; make opaque/transparent split explicit.
- [ ] S6 Sky (`CScene__DrawSky`): preset `SKY` material, depth-test off.
- [ ] S7 Shadows (`CGeometry__DrawShadow`, `CGameSimpleInstance__DrawShadow`): preset `SHADOW_DECAL` (depth bias).
- [ ] P2 acceptance: full 3D scene parity with HUD still on Fast3D; `fx_mode` effects (glare/to-color/to-transparent) verified on scripted enemy-death capture.

## Phase 3 — Dynamic geometry (S8, S9)
- [ ] S8 Particles (`CParticle__Draw`, `CParticleSystem__Draw`, `CScene__DrawParticles`): `tgfx_dyn_*` ring buffer, batched per texture/preset.
- [ ] S9 FX/swooshes/water (`CFxSystem__Draw`, `CFxSystem__DrawSwoosh`): same dynamic path.
- [ ] P3 acceptance: particle capture parity incl. `docs/3DS_PARTICLE_OPACITY_TODO.md` cases.

## Phase 4 — 2D & map (S10, S11, S14)
- [ ] S10 HUD/text/menus (`COnScreen__*` in onscrn.c, gfx16bit.c, `CPause__*`, options.c): 2D sprite batcher `tgfx_2d_quad`/`tgfx_2d_fill`, ortho pass.
- [ ] S11 Automap (`CEngineApp__DrawMap`, `DoDrawMap`): `gspL3DEX` lines → `tgfx_draw_lines` (thin quads on 3DS).
- [ ] S14 Title/attract (`CEngineApp__DrawTITLE`, `DrawGAME`, attract.c, frontend.c): falls out of S4+S10.
- [ ] P4 acceptance: menu/HUD/map golden parity; text pixel-exact on PC.

## Phase 5 — Effects long tail, then delete Fast3D from game path (S12, S13)
- [ ] S12 Sun/lens flare (`CSun__ReadZDepth` in sun.c, `COnScreen__DrawSun`, `COnScreen__DrawLensFlare`): native Z-read replacement per spec §4.7 (CPU ray preferred).
- [ ] S13 Screen effects (`CEngineApp__RenderTint`, blur/scope RT paths): `tgfx_fullscreen_tint`, `tgfx_rt_*`.
- [ ] P5 cleanup: remove `Gfx **ppDLP` emits + Decompress DL build; Fast3D only behind a debug build flag.
- [ ] P5 acceptance: all golden captures pass with `TUROK_NATIVE=all`; Fast3D not linked into 3DS release build.

## Phase 5b — Offline bake (Old 3DS lever)
- [ ] `tools/bake_3ds.py`: host tool writing per-section vertex/index blobs + pre-swizzled RGBA5551/RGB565 textures to romfs keyed by the runtime content hash; runtime Decompress/texture-load become lookup + linearAlloc copy. Must match PC runtime path byte-for-byte.

## Phase 6 — Perf pass
- [ ] Texture formats (T1), content-keyed caches (T2), render thread on core 2 (B1, New 3DS), draw-distance/LOD for Old 3DS, tighter CPU culling atop existing grid/view-volume test.

## Cross-cutting
- [ ] PD reuse table (spec §7 REFERENCE): table of `../perfect_dark` Citro3D components → reuse/adapt/skip + one line each. Review before porting any PD code.
- [ ] gdx-3ds reuse table: read `../gdx-3ds/docs/NATIVE-RENDERER.md`, then table its native-renderer components (interp seam + adapters, combiner→TexEnv mapper, VBO/retained-list bake, dual-render verify harness, per-feature runtime levers) → reuse/adapt/skip + one line each. Note where F3DEX2/libultraship semantics diverge from Turok's F3DEX 1.x NoN / Banjo Fast3D.
- [ ] Fog: derive PICA `C3D_FogLut` from N64 fm/fo; reconcile with `docs/3DS_FOG_INVESTIGATION.md`.
