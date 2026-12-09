---
title: S9 — the FX swoosh ribbon, native, and the one seam whose GBI form carries N matrices per draw
type: finding
status: verified
created: 2026-11-29
updated: 2026-11-29
source: docs/gbi-free/PROGRESS.md (S9), src/PR/tengine/fx.c, port/fast3d/gfx_pc.cpp
confidence: high
project: turok
tags: [gbi-free, native-renderer, swoosh, per-edge-matrices, seam-ownership, golden-ab]
---

# S9 — the FX swoosh ribbon, native

## Finding

`CFxSystem__DrawSwoosh` (`src/PR/tengine/fx.c:1028`) is the entire content of the FX draw call
(`CFxSystem__Draw` → `CFxSystem__DrawSwooshes` → here); the "water" half of the S9 row has no renderer of its
own (CLAUDE.md: water is translucent level geometry / transparent instances, i.e. S2/S8 work), so migrating
this function is migrating S9.

It went native on the **existing S2 dynamic-marker transport** — no new transport, exactly like S8's
particles. The native arm (`fx.c:1049`) calls a new `FxSwooshNative` (`fx.c:905`), which stages one
`TGFX_PRIM_TRIS` list with `tgfx_native_stage_dyn` and emits the `gDPNoOpTag` marker; when it declines, the
untouched GBI loop below runs.

**The one structural novelty, and the reason this note exists:** a swoosh is the first seam whose GBI form
carries **N matrices inside a single draw**. Each rung of the ribbon is loaded under its OWN edge matrix
(`gSPMatrix(&pEdge2->m_mMatrix, G_MTX_MODELVIEW|LOAD|NOPUSH)` inside the per-edge loop, `fx.c:1081`), and
`gfx_sp_vertex` (`port/fast3d/gfx_pc.cpp:1487-1502`) bakes whichever matrix was current **into the vertex
cache at load time** — `gfx_sp_tri1` then indexes already-transformed vertices. So "one draw, one MVP" is
false here in a way it was not for S2's sections or S6's sky fan.

The resolution is to change *where* the matrix is applied, not the transport: the per-edge matrix is applied
**on the CPU, in world space** (`CMtxF__FromMtx` + `CMtxF__VectorMult`, the same `Mtx` the display list would
have loaded), and the ribbon is then submitted under `mtx_identity` as the modelview. That makes the marker's
live `MP` equal to the projection alone (`gfx_pc`: `MP = MV * P`), i.e. world-in / clip-out — the same device
the S6 sky fan already uses, so the marker replay and the S3/S5 ordering free ride are unchanged.

Material is copied, never re-decided: `CFxSystem__Draw` sets `G_CC_SHADE` / `G_RM_AA_ZB_XLU_SURF` 30 lines
earlier, so the material takes `current_combine_mode` / `current_render_mode` (the same idiom S2 uses for
sections, and the reason no combiner had to be reasoned about here). Texture off, `flags = 0` (unlit,
unfogged, two-sided — the GBI form clears `G_LIGHTING|G_CULL_BACK|G_TEXTURE_GEN|G_FOG`).

## Evidence

- **Ownership, measured.** A byte-identical A/B is *not* evidence a seam drew anything — an arm that draws
  nothing is also byte-identical (vault
  `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`).
  So a new probe, `TUROK_NATIVE_FXTINT=1` (the dynamic-draw analogue of `TUROK_NATIVE_IDBUF`, `tgfx_gl.c:1288`),
  flattens the staged ribbon to magenta. Results at `TUROK_WARP=6000` (the Campaigner's hand ribbons):
  magenta owns **0.22%** of the frame at frame 190, and **0** at frames 210/230/300/340 — the swing ends. The
  census `TUROK_NATIVE_FXLOG=1` agrees: `native=1 gbi=0 verts=66` (= 22 triangles) per frame from ~170.
- **Parity, at a frame where the ribbon owns pixels.** `warp 6000`, frame 190, same binary, `TUROK_NATIVE=0`
  vs `=s9`: **`AE = 1` pixel, `max_delta 0.95`/255, `mae ≈ 0.00`** — one antialiased edge pixel. Harness gates
  are `mae ≤ 2.0` and `max_delta ≤ 32`, so this passes with three orders of magnitude to spare.
- **Inert where nothing stages a swoosh.** `w0` and `w2000` A/B are `AE 0`, and `w0`'s default-path capture is
  still the exact golden signature `e187e8a2…` (`TUROK_NATIVE=0`, i.e. the GBI path is untouched by this
  change) — the census prints no `[fx]` line at all on those scenes.
- **New regression scene.** `tools/golden_capture.sh` gained `fx6000|190|210|TUROK_WARP=6000`, the first
  golden/AB scene whose geometry a dynamic seam definitively owns. `golden_ab.sh` reads the scene table from
  `golden_capture.sh`, so the next full A/B run covers this seam automatically.
- **Both build targets green.** `GFX=egl TUROK_OUT=… tools/build_port.sh` links; nothing 3DS-specific changed
  (`tgfx_c3d.c` still reports `supported() == 0`, so the 3DS keeps the GBI loop and `make -f Makefile.3ds` is
  unaffected).

## Applies to

- Any Fast3D→native port migrating an effect that is **a ribbon/strip built from independently transformed
  rungs**: N matrices per draw in the GBI, one MVP natively. Apply the per-rung matrix on the CPU in world
  space and submit under an identity modelview (or equivalently, bake world-space verts and let the marker's
  `MP` be the projection alone). Same shape in Perfect Dark's trails/`fx` and in Banjo's `fx` ribbons.
- The **seam-ownership probe** generalizes: for any dynamic/non-mesh draw there is no `TUROK_NATIVE_IDBUF`
  coverage (that path paints a fixed colour per *mesh* id, and staged dynamic draws have no mesh id —
  `tgfx_dyn_draw` in `port/src/tgfx_gl.c:1825` bypasses `draw_mesh_mvp` entirely). A flat-colour tint on the
  staged vertices is the cheapest way to answer "did this seam draw pixels, and which ones".
- Evidence for §2/§3 of `docs/GBI_FREE_SPEC.md`: "S8/S9 ride the S2 marker" now has a second, structurally harder
  instance. The marker transport's cost is not the vertex count; it is that the marker is only valid while
  exactly one CPU-side matrix governs the draw.

## Implications

- **Do not treat "A/B byte-identical" as a pass without a census.** S8 shipped with that ambiguity; S9 closes
  it by adding both the tint probe and a golden scene that owns pixels. Any *further* dynamic seam (S12 sun,
  S13 screen effects) should get the same treatment before its box is ticked.
- Applying the matrix on the CPU means the native path pays N matrix-vector transforms per draw where Fast3D
  paid the same work inside `gfx_sp_vertex` — no new cost, but it is per-vertex CPU work that the 3DS will
  eventually want to avoid; the C3D consumer, when it exists, can instead pass the per-rung matrices and reuse
  a world-space vertex buffer across the ribbon (the verts themselves are static per rung — only the matrix
  changes), which is the batching item still open on the S9 row.
- `g_turok_native & TGFX_SEAM_S9` gates the arm and `tgfx_native_draw_supported()` gates the whole native path,
  so PC (`sdl2` and `egl`) exercises it and the 3DS cannot regress through it until its consumer lands.
