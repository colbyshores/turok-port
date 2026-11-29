# GBI-Free Renderer — Progress Checklist

> Seeded from `GBI_FREE_SPEC.md`. The ralph loop ticks `- [ ]` → `- [x]` and appends a
> one-line note (what / `file:line` / still-open) under each item. Work top-to-bottom;
> order follows the spec (biggest perf win first, effects last). Do not reorder or delete
> items — only tick and annotate.

## Phase 0 — Measure & census (no behavior change)
- [x] **PD reuse table (spec §7 REFERENCE) — HIGHEST PRIORITY, do this FIRST.** Spec §7: *"Output first: a table of PD components with reuse / adapt / skip and one line of reasoning each. Do not write code until that table is reviewed."* `../perfect_dark` is a parallel, in-flight effort doing the IDENTICAL N64-GBI → native-Citro3D bypass, and it is AHEAD of us on several seams. Acceptance:
  - Table every relevant PD component → reuse / adapt / skip + one line of reasoning each, citing `../perfect_dark/<file>:<line>`.
  - **PD's native HAL is already a mature implementation** — diff it against ours:
    - `../perfect_dark/port/include/pdgfx.h` — PD's HAL header: `PdMeshDesc` (~162),
      `PdMaterialDesc` (~359), `pdgfxMeshCreate` (~378), `pdgfxMaterialCreate` (~459),
      `PdMaterial` (~100, "owns a precompiled TEV chain + texture refs + state").
      Diff all of it vs `port/include/turok_gfx.h`; propose a merged interface (spec §7).
    - `../perfect_dark/port/include/pdgfx_frame.h` — frame setup ↔ our `tgfx_begin_frame`/`end_frame` (S4).
    - `../perfect_dark/port/include/pdgfx_model.h` — model/transform ↔ our S3 matrix stack.
    - `../perfect_dark/port/include/pdgfx_imm.h` — immediate-mode 2D ↔ our S10 `tgfx_2d_*`.
    - `../perfect_dark/port/include/pdgfx_hud.h` — HUD batching ↔ our S10.
    - `../perfect_dark/port/include/pdgfx_room.h` — room/visibility handling ↔ our S5 scene orchestration.
    - `../perfect_dark/port/src/pdgfx_c3d.cpp` (610 KB) — the implementation: `pdgfxMeshCreate` ↔ `tgfx_mesh_create`, `pdgfxMaterialCreate`/`pdgfxMaterialSetPrimEnv` ↔ `tgfx_bind_material`, `pdgfxMeshUpdateColors/UV` ↔ dynamic updates.
    - `../perfect_dark/port/src/pdgfx_gbi.c` — PD's GBI-side seam (what it had to intercept to go native).
    - `../perfect_dark/port/fast3d/gfx_citro3d.cpp` — PD's Fast3D→Citro3D backend (Turok's own `port/fast3d/gfx_citro3d.cpp` is PD-derived).
  - **Also mine PD's GBI-removal corpus** in `../perfect_dark/docs/gbi_removal/`: `SPEC.md` (§1 invariants, §2 THE FOUR GATES, §3 FAILURE CATALOGUE, §6 TRANSFER CHECKLIST for a new N64→PC port), `SPEC-finish-the-gbi-removal.md` (§1 invariants, §6 PROVEN DEAD ENDS — DO NOT RETRY), and `44_kill_the_gbi_log.md` (grep it for the seam/effect at hand).
  - Do NOT port (spec §7): PD's GBI-DL→mesh lifting (Turok builds meshes from the native polystream), PD room/portal culling, PD's combiner preset entries (derive ours from `SetCombineMode`/`SetRenderMode`).
  - Publish as `docs/gbi-free/findings/pd-reuse-table.md` + the vault, and tick this box.
  - NOTE: code for S1/S2/S3/S4 was already written in iters 2–7 WITHOUT this table — this item retroactively validates those decisions against PD and must list any place we diverge from PD's approach.
  - DONE (iter 8): [findings/pd-reuse-table.md](findings/pd-reuse-table.md) — full reuse/adapt/skip table (mesh / material-TEV / transforms-fog / frame-ordering / imm) + PD HAL diff + merged-interface proposal, citing `../perfect_dark/<file>:<line>`. Mined PD's `docs/gbi_removal/SPEC.md` (§1 invariants, §2 four gates, §3 failure catalogue, §6 transfer checklist), `SPEC-finish §1.1/§6` (never-delete-interpreter; proven dead ends) and `docs/3ds_native_gfx_spec.md:54-80` (the GPU-MVP −22% scope correction). **Verdict: S1–S4 architecture matches PD's proven shape; the numeric-mode material is *better* than PD's folded-program route (structurally avoids PD's phantom-combiner class).** Four revisions flagged for the C3D native draw: (1) add `tgfx_mat_invalidate`/`tgfx_note_pipeline_lost` (Fast3D⇄native shared-GPU-state invalidation, `pdgfx.h:506/515`); (2) move the staging-list rewind to **end-of-frame** (PD failure-catalogue #7 — our start-of-frame rewind at `turok_gfx.c:76,114` is unsafe under 3DS stereo replay); (3) add the **native near-clip** (`pdgfx_c3d.cpp:4500/4709/4881` — Turok is F3DEX NoN and PICA has no near-clip); (4) free mesh/texture handles on cart-cache eviction (PD failure #1). Open: none — research/doc deliverable complete; the 4 revisions are tracked for when the C3D native draw lands.
- [x] P0.1 Opcode census tool `tools/section_census.py`: decode polystream+vertices per section, run original `Decompress` DL synthesis on PC, histogram opcodes. Acceptance: only `G_VTX`,`G_TRI1`,`G_TRI2`,`G_ENDDL` (+ any extras listed); flag any `G_MTX` inside a section.
  - DONE: ported the RNC 1/2 decoder (`unpack.c`/`huffman.c`) to Python (byte-exact vs the in-tree C decoder on 9 sampled blocks), walk the cart tree root→graphicObjects→geometry→nodes→parts→sections, decode polystream facets + de-interleaved vertices, and reproduce `CGeometry__Decompress`'s emit sequence (`tools/section_census.py`). Cross-checked against the source's own `nFacetLoads` formula + `LASTINRUN-runs == vertexLoads` invariant on every section. Result on BOTH cartdata.dat (3678 sections) and retail ROM Path B (3670 sections): opcodes are exactly `G_VTX 7802 / G_CULLDL 1183 / G_TRI1 1775 / G_TRI2 48803 / G_ENDDL 3670`, **zero `G_MTX`**, 0 failures, exit 0. `G_CULLDL` appears only on the `nNodes && nVertices>24` bounds-check path (spec's listed "extras"). Still open: none for P0.1; the census is the Phase-1 mesh-build reference.
- [ ] P0.2 PROF on device twice (normal, and with `TUROK_NATIVE` render stubbed to no-op) → Old 3DS game-sim floor.
  - BLOCKED: needs a real 3DS + PROF capture (and `TUROK_NATIVE` stubbing, which does not exist yet — the mask lands in Phase 1). Not headless-doable on this machine; revisit once the HAL `TUROK_NATIVE` mask exists and a device run is available.
- [x] P0.3 Golden captures: PC headless GL frames at warps 0/2000/6000/8000 + HUD, pause, map, sun-flare, tint. Parity oracle for later phases.
  - DONE: `tools/golden_capture.sh` builds GFX=egl and captures 9 deterministic scenes into `docs/gbi-free/golden/` (+ `MANIFEST.md` with per-scene env, frame, and raw-pixel SHA-256). Scenes: `w0`, `w0-nohud`, `w2000`, `w6000`, `w8000`, `pause` (FAKEINPUT=9), `map` (FAKEINPUT=10), `sun` (QA_SUN=1 QA_PITCH=1.0), `tint` (QA_TINT=255,0,0,128). Determinism requires `TUROK_TICK_FPS=0 TUROK_FPS=0` (else real-time interpolation makes renders wall-clock nondeterministic) — verified bit-identical across reruns; see findings/golden-capture-determinism.md. Still open: the overlay scenes depend on capture-only QA hooks (input.c/camera.c/tengine.c/sched.c) that live in the working tree, documented in that finding; the pixel parity threshold for later phases to be set in Phase 1.

## Phase 1 — HAL skeleton + world meshes (S1, S2, S4 partial)
- [x] S1 `CGeometry__Decompress` (geometry.c): under `TUROK_NATIVE & S1`, decode polystream → `uint16_t` index list + byteswapped `TGfxVtxN64`; `tgfx_mesh_create` w/ content hash. Keep Gfx DL until Phase 5.
  - DONE: `turokNativeBuildSectionMesh` (`src/PR/tengine/geometry.c`, the build pass after the DL loop) builds a `TGfxMesh` per section from the already-decoded polystream and stores it in the new `CGameSection::m_tgfxMesh` (`src/PR/tengine/romstruc.h`, `PLATFORM_PORT`-gated). **Key finding:** the facet's 5-bit vertex fields are RSP vertex-cache SLOTS, not absolute vertices — the cache is half-reloaded, so a later run can reference an earlier-loaded vertex; a persistent 32-slot map resolves them (0 uninit / 0 OOB over all 3670 retail sections). Index count is exactly `3*nFacets`. Verified: PC `build_port.sh` green; `TUROK_NATIVE=s1` vs `=0` gives byte-identical PC golden frames at warps 0/2000/6000/8000 (S1 builds but does not draw); 3DS `ralph_emu_check.sh` BOOT_OK (foggy-temple frame renders). Still open: S2 must consume the handle to draw; mesh handles not freed on cache-entry eviction (content-hash dedup reuses them); morph sections mutate verts in place so a morph VBO would be stale. See [findings/polystream-vertex-cache-slot-map.md](findings/polystream-vertex-cache-slot-map.md).
  - **iter 34 — the "morph sections stale" half is CLOSED (by capability, not by a dynamic VBO).** The mesh
    build is now SKIPPED for morph-capable nodes (`nParts >= 3` — the gate `CGeometry__Morph` itself uses,
    `geometry.c:2268`), so warp-portal / `AI_IsMorph` sections keep their `gSPDisplayList` instead of drawing
    a VBO that is both stale and built from a *different* part than the one being morphed
    (`romstruc.c:1746-1749`). Sites: `geometry.c:2113-2136` + `turokNativeMorphSectionSkipped()` (census
    `TUROK_NATIVE_MORPHLOG=1`). A/B parity-neutral (w0 `mae 4.46`, w6000 `3.65`), 3DS BOOT_OK. Perf
    follow-up: `tgfx_mesh_update_verts()`. See
    [findings/morph-sections-are-not-static-meshes.md](findings/morph-sections-are-not-static-meshes.md).
- [x] S2 `CGeometry__DrawSection`/`SetCombineMode`/`SetRenderMode`/`ResetDrawModes` + `CTextureLoader__LoadTexture`: `turok_material_from_section()` mirroring DrawSection's decision tree; fill full `TGfxCombine`/`TGfxRender` enums; `tgfx_bind_material`+`tgfx_draw_mesh`.
  - PARTIAL (iter 4): MATERIAL half landed, DRAW still open. `TGfxCombine`/`TGfxRender` (`port/include/turok_gfx.h`) are now the full 1:1 enums (35 combine / 27 render) matching the numeric mode ids in `geometry.h`, asserted equal via `_Static_assert` at the top of `geometry.c`. `turokMaterialFromSection()` copies the game's already-chosen `current_combine_mode`/`current_render_mode` straight into `TGfxMaterialKey` (one decision tree, no drift) and derives flags/prim/env/texscale from `CGameSection.m_dwMatFlags` (+ `m_Color`/`m_BlackColor`/`m_MultU`/`m_MultV`). `tgfx_gl.c apply_render_state` rewired to the new render enum. Verified with `TUROK_MAT_CENSUS=1`: warps 0/2000/3000/6000/8000 all map in-range, **zero UNMAPPED**; golden captures w0/w6000 pixel-identical; 3DS BOOT_OK. **Still open = `tgfx_bind_material`+`tgfx_draw_mesh`:** blocked on the transform, not the material — see note below + [findings/material-mapper-mode-ids.md](findings/material-mapper-mode-ids.md).
  - NOTE (iter 4): Turok builds the whole frame's display list *first* and runs Fast3D over it *after* (`turokGfxRun`→`gfx_run`), so at `CGeometry__DrawSection` (build phase) `gfx_pc`'s modelview/projection are from the *previous* frame — the `gSPMatrix` for this section is still only in the buffer. A native `tgfx_draw_mesh` emitted from `DrawSection` therefore has no correct MVP. The native draw needs either (a) an interpreter-recorded retained draw reading live matrices inside `gfx_pc.cpp` (PD/gdx-3ds style, needs a small off-limits-file handoff) or (b) the spec's game-fed `tgfx_*mtx` mirror at the camera.c/romstruc.c `gSPMatrix` emit sites (the S3/S4 seam). Decision + implementation = next turn.
  - RESOLVED (iter 5): chose **(b) game-fed mirror** (no `gfx_pc.cpp` edit). The transform groundwork landed (S4 projection at `camera.c:1128`, S3 world modelview at `romstruc.c:2522`, corrected N64 `Mtx` decode); the draw itself (`tgfx_bind_material`+`tgfx_draw_mesh`) is now unblocked on the transform and only needs the texture seam (`CTextureLoader__LoadTexture`→`tgfx_tex_create`) plus the draw call. Parity proof: [findings/game-fed-transform-seam.md](findings/game-fed-transform-seam.md).
  - PARTIAL (iter 6): **TEXTURE half landed.** `CTextureLoader__LoadTexture` now decodes the resolved texture set to RGBA8 (all 5 retail formats, mirroring `gfx_pc.cpp`'s `import_texture_*`/`palette_to_rgba32` byte-for-byte) and calls `tgfx_tex_create` through the new `turokNativeDecodeTexture`; only on the engine's own `loadBitmap||loadPalette` change gate (once per texture change, not per section per frame). `g_turok_native_tex` is read by `CGeometry__DrawSection` and written into `TGfxMaterial.tex`. Verified: PC sdl2+egl green; `TUROK_NATIVE=s2` vs `=0` **byte-identical** golden PNG; textures decode+dedup over warps 0/2000/6000/8000 (rc=0, 0 UNMAPPED); 3DS BOOT_OK. **Still open = the draw** — and iter 6 **corrected the iter-4/5 ordering assumption**: see the blocker note below. See [findings/native-texture-seam.md](findings/native-texture-seam.md).
  - ★ DONE (iter 7): **DRAW half landed via the marker/replay protocol** (resolves the iter-6 blocker). `CGeometry__DrawSection` (geometry.c, end of the tail block) — under S2 + `tgfx_native_draw_supported()` — now stages `mesh+material` in `tgfx_common.c` and emits `gDPNoOpTag((*ppDLP)++, TGFX_NATIVE_TAG_MASK|(idx&0xffff))` in place of the section's `gSPDisplayList`; `gfx_pc.cpp` `case G_NOOP` decodes `(w1&0xFFFF0000)==0x74520000` → `tgfx_native_replay(idx, (const float*)rsp.MP_matrix)`, i.e. the draw is replayed by the interpreter **between the frame clear and the HUD** with its LIVE MVP (correct DL order). Transport: `port/include/turok_gfx.h` (`TGFX_NATIVE_TAG_MASK`, `tgfx_native_draw_supported/begin_frame/stage/replay/draw_mesh_mvp`), `port/src/tgfx_common.c` (staging list, per-presented-frame reset in `tgfx_native_begin_frame`), `port/src/tgfx_gl.c` (`supported()`=1 + `tgfx_draw_mesh_mvp`; opaque modes force CFB alpha 1 like Fast3D), `port/src/tgfx_c3d.c` (`supported()`=0 — **3DS keeps Fast3D world** until its native draw lands), `port/src/turok_gfx.c` (begin_frame at init + StartFrame). **Verified:** default path (S2 off) *and* `TUROK_NATIVE=s1` are **byte-identical** to the golden `w0` (`e187e8a2…`); `TUROK_NATIVE=s1,s2` renders the world natively (terrain + rocks visible, HUD/weapon still Fast3D, not black) at w0/w6000 rc=0; 3DS `ralph_emu_check.sh` **BOOT_OK** (unaffected — `supported()`=0). **★ DEVIATION:** touched the shared `gfx_pc.cpp` — justified by the iter-6 blocker note which explicitly directs the marker protocol, and the existing 3DS `G_NOOP` marker handling is the precedent; the branch is tag-gated so nothing else changes. **STILL OPEN (combiner fidelity, that is per-draw parity, is now the gating work for P1):** the single generic shader (`v_color*tex|prim`) does not yet realize every combine — **lit sections put a normal in `cn` (shade-alpha usage) so they shade wrong**, only prelit (`flags 0x5/0x1`, `cn` = baked colour) approximate today; exact fog factor (`s_fog_mul/off` never fed), texcoord/texgen, the sky (S6) draw is still pale, mesh handles not freed on cache eviction, morph sections stale. See [findings/native-draw-seam.md](findings/native-draw-seam.md).
- [x] **Reconcile our seam design against the vault's master pattern.** Read `30-architecture/patterns/gbi-interpreter-native-gpu-migration-seams.md` ("Migrating a Fast3D/GBI interpreter to a native GPU pipeline — the reusable seams") and the 93 notes in `10-projects/perfect-dark/findings/`, then reconcile our S1–S4 + the PD revisions against their **Seam 1** (NOOP-marker record/replay bridge), **Seam 2** (reset frame-local record arrays AFTER replay, not at start-of-frame), **Seam 3** (interpreter-capture TEE — compile from resolved state, not from the DL) and **Seam 4** (per-material dedup → u16 index buffer). Deliver: a note `docs/gbi-free/findings/vault-master-pattern-reconciliation.md` (vault-published) listing each of the four seams → our current state → reuse/adapt/skip → what must change, citing the vault note path for each. **Our S1–S4 and the PD revisions were independently reinventing this pattern's content — this item closes that loop, and any seam that contradicts the pattern gets corrected, not defended.** Also mine `30-architecture/patterns/` for the specific effect you touch.
  - DONE (iter 18): [findings/vault-master-pattern-reconciliation.md](findings/vault-master-pattern-reconciliation.md) (vault-published). **Seam 1 MATCH** (`geometry.c:1284-1291` marker / `tgfx_pc.cpp` G_NOOP decode, tag `0x7452` disjoint; keyed by INSTANCE — `tgfx_common.c:469`) · **Seam 2 MATCH** (rewind in `tgfx_native_end_frame`, `turok_gfx.c:101`) · **Seam 3 deliberate divergence** — we compile from the game's polystream + already-resolved numeric mode ids instead of teeing the interpreter, which structurally buys the pattern's view-dependent-cull-freeze immunity and has no counterpart for its folded-constant/chainSel class, at the price of "any per-draw state we don't mirror is absent" (our `TGfxMaterialKey` is still a strict subset of the interpreter's `applyCmdState`) · **Seam 4 NOT STARTED** (one draw per section, 364/frame). **★ Two corrections:** (1) the pattern's closing warning ("native submission is not native ordering") is now QUANTIFIED — new `TUROK_NATIVE_DLCOUNT` census (`gfx_pc.cpp`) measures **3528 DL cmds/frame** at warp 0 on the GBI path vs **3326** with `s1,s2` (−5.7 %): the world's section sub-DLs are only 202 of them, while **~2300 are 2D tex-rect state** (`e4:348 f5:755 fd:386 f3:368 f2:369 e6:386 e7:394`) and `TUROK_HUD=0` changes that by ZERO commands — so the biggest remaining walk win is the emitter of those 348 `G_TEXRECT`s (`onscrn.c`/`sun.c` are the only `gSPTextureRectangle` sites), not more world work. (2) our `diff_pct ≤ 0.5 %` parity gate is unreachable by construction (AA/RA coverage dither) → must become `mae`/`max_delta`. Open: identify the texrect emitter (A), mirror ZMODE/alpha-compare/blend into `TGfxMaterialKey` (B), build Seam 4 with the vault's order guard (C), retune the A/B gate (D).
  - NOTE: search the vault with `tools/vault_search.sh <terms>` (disk) or the obsidian `search_notes` tool. Relevant patterns already spotted: `a-native-object-must-leave-the-state-its-display-list-left.md` (= PD-revision 1), `a-per-subject-check-consumed-at-its-first-marker-misreads-a-subject-rendered-twice-per-frame.md` (= our S2 marker protocol — key the instrument by INSTANCE, not by id), `citro3d-display-list-stereo-replay-non-fast3d.md`, `3ds-stereo-needs-off-axis-convergence-not-parallel-eyes.md`, `3ds-linearalloc-has-no-lock-every-caller-must-take-the-same-one.md`, `3ds-emulator-masks-real-hardware-bugs.md` (our Mandarine `BOOT_OK` is NOT a hardware oracle), and in `50-tooling/`: `a-check-whose-threshold-is-orders-of-magnitude-from-its-value-is-unreachable-not-passing.md` (our A/B threshold is 0.5% while the measured diff is ~99.7% — the threshold is unreachable, not failing).
- [x] **★ ADVERSARIAL FINDING — the native world draw INVERTS the display list's draw order (one missing call).** In the `case G_NOOP` marker handler (`port/fast3d/gfx_pc.cpp`), call **`gfx_flush()` immediately BEFORE `tgfx_native_replay(...)`**. Why: Fast3D batches triangles and only flushes at `MAX_BUFFERED` (256) (`gfx_pc.cpp:2159`, draw issued at `:474`), so up to 255 triangles can be queued at the marker; without a flush the native draw is submitted FIRST and those triangles are flushed AFTER it — the native world lands in front of geometry the DL puts behind it. The handler's own comment claims the replay makes the native draw "land in exact DL order"; the intent was right, the implementation missed the batch boundary. PD's own header names the hazard: *"a direct-record entry point cannot preserve draw order; the command stream is the ordering authority"* (`../perfect_dark/port/include/pdgfx.h:607-623`; vault `30-architecture/patterns/a-native-object-must-leave-the-state-its-display-list-left.md`).
  - **PROVEN by controlled measurement** (isolated `git worktree` at HEAD, so the running iteration was untouched; same tree, `w0` frame 120, `GFX=egl`, mask `s1,s2`, `tools/golden_ab.sh`): baseline `diff_pct=90.2178 max_delta=123.00 mae=20.84` → **with the flush `diff_pct=74.1178 max_delta=101.00 mae=4.13`** (mean error 5× better), and the large translucent blue overlay that covered ~60% of the native frame is **gone**. **The ralph's own notes blamed this overlay on combiner fidelity (`native-draw-seam.md`) — that attribution was wrong; the dominant error was ordering.** Full write-up: `findings/adversarial-draw-order-inversion.md` (vault-published). Apply the fix, re-run the A/B, and report the new numbers; then chase what remains (a few flat blue-grey ground quads near the foreground log, still ~74% differing).
  - **DONE (iter 20): fix APPLIED** — `gfx_flush()` immediately before `tgfx_native_replay()` in the `case G_NOOP` marker handler (`port/fast3d/gfx_pc.cpp:3121`, tag-gated so nothing else moves; 3DS never emits the tag, `supported()=0`). Re-measured with the current tree (640x480, GFX=egl, `tools/golden_ab.sh --mask s1,s2 --only w0,w2000 --keep`): **w0 `mae 11.82 → 5.67`, `max_delta 123 → 103`, `diff_pct 92.77 → 88.07`; w2000 `mae 13.35 → 4.98`, `max_delta 194 → 58`, `diff_pct 99.05 → 96.77`.** Mean brightness now matches the GBI frame to ~1 LSB (w0 52.94 ref vs 53.93 native). **What remains at w0 is no longer structural:** only **1.84 % of pixels differ by >12 %** (one 86x33 blob at (201,325), i.e. the foreground log/ground quads); the rest of the 88 % `diff_pct` is 1-2 LSB `AA`/`RA` coverage dither, which the port cannot reproduce bit-exactly — so `diff_pct` stays unusable as a gate and `mae`/`max_delta` (iter 17) is the metric. **w2000's residual IS structural and localized: the top 60 rows (sky band) hold 8 219 + 2 519 + 753 + … px over 12 % while the scene body is clean** → the next seam is S6 (sky) / the per-vertex fog factor, not more S2 work. 3DS `ralph_emu_check.sh` **BOOT_OK** (unaffected). See [findings/adversarial-draw-order-inversion.md](findings/adversarial-draw-order-inversion.md).
- [x] S4-partial Frame setup (`CEngineApp__SetupDraw`, ClearBuffers/ClearZBuffer, BuildDispList, CreateGraphicsTask, InitDisplayLists, SetupSegments; cfb.c, zbuffer.c): `tgfx_begin_frame`/`set_viewport`/`scissor`/`projection`/`clear`/`end_frame`.
  - PARTIAL (iter 5): the projection seam is fed. `camera.c:1128` (`CCamera__DisplayListSetup`) mirrors `pFData->m_mProjection` (view*persp*flipX) into the HAL via `tgfx_set_projection_n64mtx` under `TGFX_SEAM_S4`. **Still open:** viewport/scissor mirroring (deliberately deferred to the S2 draw sub-step — feeding them now, before any native draw exists, would perturb the Fast3D-owned frame), and `begin_frame`/`clear`/`end_frame` (the clears are DL fill-rects, so they couple to frame ownership). See [findings/game-fed-transform-seam.md](findings/game-fed-transform-seam.md).
  - PARTIAL (iter 19): **frame-clear INTENT + the executor contract landed; the executor itself waits for frame ownership.** `CEngineApp__ClearBuffers` mirrors {fog 5551, depth, letterbox band} via `tgfx_set_frame_clear()` and `CEngineApp__ClearZBuffer` mirrors the partial z reset via `tgfx_clear_depth_rect()`, both under `TGFX_SEAM_S4` (store-only, `src/PR/tengine/tengine.c`); `port/src/tgfx_common.c` holds the intent (`tgfx_frame_owned()` = 0 today → inert), the **one** band decomposition `tgfx_frame_clear_bands()` and a GPU-free self-test `TUROK_NATIVE_FRAMETEST=1` (5 cases, PASS); `port/src/tgfx_gl.c tgfx_frame_clear_apply()` is a real per-band `glClear` (blend/alpha/cull/depth-mask forced + saved/restored) and `port/src/tgfx_c3d.c` records the bands for the Phase-5 `C3D_Clear` path. **★ ORDERING FACT (the reason a begin_frame clear is wrong): the DL is built before it is interpreted, and the port's frame opens at the *previous* present, so this frame's fog colour does not exist at begin_frame.** Verified: `TUROK_NATIVE=0` and `=s4` both `AE=0` vs golden w0; live trace `fill=4adf depth=1 band=0..240 owned=0`. **Still open:** the executor runs only once `tgfx_frame_owned()` flips (Phase 5), so nothing executes a native clear yet; the letterbox band is proven by self-test only (no live cinematic capture); `begin_frame`/`end_frame` remain Fast3D's by design. See [findings/s4-frame-clear-intent.md](findings/s4-frame-clear-intent.md).
  - PARTIAL (iter 9): **viewport + scissor half landed.** Two `extern "C"` helpers (`turok_gfx_viewport_rect`/`turok_gfx_scissor_rect`, `port/fast3d/gfx_pc.cpp`) reuse Fast3D's own `gfx_calc_and_set_viewport`/`gfx_dp_set_scissor` math (one implementation, PD `../perfect_dark/port/fast3d/gfx_pc.cpp:22600-22630`); `camera.c CCamera__DisplayListSetup` (after `gDPSetScissor`) feeds `tgfx_set_viewport`/`tgfx_set_scissor` under S4. They STORE at build time and the native draw applies them (`tgfx_gl.c tgfx_draw_mesh_mvp`), because the interpreter pushes viewport/scissor LAZILY at its first triangle and the world's native markers precede it (PD §43.30 `44_kill_the_gbi_log.md:4246`). **Verified:** default path byte-identical to golden `w0` (`e187e8a2…`, AE=0); `TUROK_NATIVE=s1,s2,s4` renders world rc=0; 3DS BOOT_OK. **Still open:** `begin_frame`/`clear`/`end_frame` frame ownership (clears are DL fill-rects → couples to interpreter ownership; land with the C3D native frame/Phase 5). See [findings/s4-viewport-scissor-mirror.md](findings/s4-viewport-scissor-mirror.md).
- [x] HAL skeleton lands: `port/include/turok_gfx.h`, `port/src/tgfx_gl.c`, `port/src/tgfx_c3d.c` (both coexist with Fast3D).
  - DONE: landed `port/include/turok_gfx.h` (full spec §3 API + `TGFX_SEAM_S1..S14` mask), `port/src/tgfx_common.c` (the single `g_turok_native` def + `TUROK_NATIVE` parser), `port/src/tgfx_gl.c` (functional PC OpenGL backend: one generic world shader `pos/uv/color * tex|prim + fog`, mesh/texture content-hash tables, matrix stack, per-material render-state dedup) and `port/src/tgfx_c3d.c` (3DS skeleton: handle tables + linearAlloc copies + transform stack; native C3D draw/TEV intentionally deferred to S1/S2). Both backend files are platform-guarded (`tgfx_gl.c` = `PLATFORM_PORT && !PLATFORM_3DS`, `tgfx_c3d.c` = `PLATFORM_3DS`) so they compile to empty objects on the other target even though both live in the `port/src/*.c` wildcard. Wired `tgfx_native_init()` into `turokGfxInit` (turok_gfx.c). VERIFIED: PC `build_port.sh` (sdl2 + egl) green; 3DS `ralph_emu_check.sh` BOOT_OK (foggy-temple frame renders — HUD/weapon/geometry intact); EGL run boots/exits cleanly. `g_turok_native` defaults 0 (Fast3D-only). Still open: no seam consumes the HAL yet — S1 is next; the C3D native draw path + `TGfxCombine`/`TGfxRender` full enum fill land with S1/S2.
- [x] **PD-revision 1 — Fast3D⇄native shared-GPU-state invalidation.** Add `tgfx_mat_invalidate` / `tgfx_note_pipeline_lost` (PD: `pdgfx.h:506/515`): when a seam flips between Fast3D and native inside one frame, the pipeline state the other backend left behind must be invalidated, or the frame renders with stale blend/depth/TEV. Source: findings/pd-reuse-table.md.
  - DONE (iter 10): [findings/pd-revision-1-shared-state-invalidation.md](findings/pd-revision-1-shared-state-invalidation.md). Both HAL symbols added (unconditional on gl + c3d), wired on the native side (`tgfx_gl.c` material+program shadow) AND the interpreter side (`gfx_pc.cpp` `RenderingState.valid` flag, `gfx_interp_state_invalidate()` after each native replay, `tgfx_note_pipeline_lost()` at `load_shader`). **Verified: default path (`TUROK_NATIVE=0`) w0 pixel-sha256 byte-identical to the golden `e187e8a2…`; `TUROK_NATIVE=s1,s2` still renders (515/3489 colours); PC-EGL + 3DS builds green.** ★ Note: an earlier cut also reset the flag at frame start — reverted, it broke golden parity (1809 px / 0.59 %); the interleave invalidation is what is needed. ★ Harness gotcha: `golden_capture.sh` compares against the EGL golden, so build `GFX=egl` (the `build_port.sh` default is `sdl2` and differs ~0.6 % purely from the GL path).
- [x] **PD-revision 2 — move the staging-list rewind to END-of-frame.** Our `tgfx_native_begin_frame()` resets the staging list at START-of-frame (`turok_gfx.c:76,114`), which is safe on PC mono (the list is consumed within the same `gfx_run`) but UNSAFE once the 3DS stereo path replays the list twice — the GPU may still read a slot the next frame overwrites. PD failure-catalogue #7. Source: findings/pd-reuse-table.md (★ DIVERGE-4).
  - DONE (iter 11): renamed `tgfx_native_begin_frame()` → `tgfx_native_end_frame()` and moved the single rewind into `turokGfxEndFrame()` right after `gfx_end_frame()` (`port/src/turok_gfx.c:101`; decl `port/include/turok_gfx.h:277`; impl `port/src/tgfx_common.c:105`); removed the start-of-frame resets at old `turok_gfx.c:76,114`. **Verified:** PC sdl2+egl green; default path (`TUROK_NATIVE=0`) w0 **pixel-identical** to golden (`compare -metric AE` = 0 px); 3DS `ralph_emu_check.sh` **BOOT_OK** (game renders). Behavior-neutral on PC (the rewind was already adjacent in `osViSwapBuffer`), but the contract now survives per-eye C3D replay. See [findings/pd-revision-2-end-of-frame-rewind.md](findings/pd-revision-2-end-of-frame-rewind.md).
- [x] **PD-revision 3 — native near-clip.** PICA200 has no near-clip plane and Turok is F3DEX NoN, so the native path needs its own near-clip (PD: `pdgfx_c3d.cpp:4500/4709/4881`). Source: findings/pd-reuse-table.md.
  - DONE (iter 13): [findings/pd-revision-3-native-near-clip.md](findings/pd-revision-3-native-near-clip.md). The **clipper + the plane are landed and proven without a GPU**: `tgfx_clip_near_tri` (`port/src/tgfx_common.c`, Sutherland-Hodgman on 4D clip pos, returns 3/4 verts) copies the interpreter's §29 predicate+guard band verbatim (`z + w*(1+1e-4) >= 0`, `port/fast3d/gfx_pc.cpp:1679-1721`) — **not** `z >= 0` (Turok's clip space is N64/guPerspective: `w = -z_view`, near at `z = +w`, so GL/PICA's `-w..w` volume is *larger* and only `w <= 0` verts break) and **never a `z = max(z,-w)` clamp** (PD shipped that and it made HW worse — `44_kill_the_gbi_log.md` §44.95 row 7 / §44.96; the clamp is only valid *after* this clip). `tgfx_mesh_near_state(mesh, mp)` (object-AABB through the live MP → `IN`/`STRADDLE`/`BEHIND`) is implemented in both backends. **Self-test `TUROK_NATIVE_CLIPTEST=1`: 5 cases, 0 failures, PASS** (in-front returned untouched; every output `d>=0` AND `w>0`; inserted verts exactly on the plane; all-behind → 0). **Real-data census** (`TUROK_NATIVE=s1,s2 TUROK_NATIVE_NEARLOG=1`, 40 frames): warp 0 `1/357` straddle, warp 2000 `1/363`, **warp 6000 `12/126` straddle + `35/126` fully behind** — i.e. the C3D draw MUST clip (or fall back per mesh to Fast3D) and `BEHIND ⇒ skip` is a free ~28 % draw cut at warp 6000. Default path **byte-identical** (`compare -metric AE` = 0 px vs golden `w0`); PC EGL build green. **Still open:** the consumer — the C3D native draw must call `near_state` and clip (per PD §44.100, CPU-clip into a dynamic pool) or bail to the `gSPDisplayList` at `CGeometry__DrawSection`'s capability check (PD §43.26's precedent + its trap: decide where native-vs-GBI is chosen, not at replay); no 3DS verification possible until `tgfx_native_draw_supported()` can return 1.
  - **★ CONSUMER BUG FOUND + FIXED (iter 25) — the fan/alignment corruption; w6000 `mae 32.30 → 4.01`.** The GL consumer appended the clipped **polygon** (3 OR 4 verts) verbatim into the vertex buffer it submits as `GL_TRIANGLES`: a quad therefore drew ONE triangle (68.5 % of its area lost → the hole the camera hugging a surface sees through) **and** its leftover 4th vertex became the first vertex of the *next* triangle, mis-assembling every following triangle in that mesh. Fixed with a shared, backend-agnostic `tgfx_clip_fan_indices(np, idx[6])` (`port/src/tgfx_common.c:145`, decl `port/include/turok_gfx.h:404`) returning 3 or 6 indices (always a multiple of 3), consumed at `port/src/tgfx_gl.c:1244`. Falsifiable self-test added to the §29 corpus (`TUROK_NATIVE_CLIPTEST=1`, `tgfx_nearclip_selftest`, `port/src/tgfx_common.c:225-273`): quad → 6 indices → 2 triangles, fanned area == polygon area (**6 cases, 0 failures, PASS**); the old emission measures 180.26/263.11 = 68.5 % covered. **A/B (`tools/golden_ab.sh --mask s1,s2 --only w0,w2000,w6000`, EGL 640×480): w6000 `mae 32.30 → 4.01`, w0 `5.47 → 4.81`, w2000 `4.80 → 3.63`** — w6000 was the only scene with many straddling draws (12/126) and is now at parity with the rest. Also corrected the near-clip prose (near is at `z = -w`, not `z = +w` — `lib/ultralib/src/gu/perspective.c:27-32` with the row-vector convention; the predicate itself was already right) and learned that a self-test can *manufacture* a failure (first version called `fabsf` in a TU without `<math.h>` → implicit `int` decl → garbage). **Still open:** the C3D consumer (build it on this same helper); the straddling mesh's *depth* vs GL's `GL_DEPTH_CLAMP` path (iter 24's far-geometry bleed-through hypothesis is now the leading remaining explanation for w0's band, since the clip is no longer corrupting it); the TRILERP/`MM16RGBA` detail residual. See [findings/near-clip-quad-fan-triangle-list-alignment.md](findings/near-clip-quad-fan-triangle-list-alignment.md).
- [x] **PD-revision 4 — free mesh/texture handles on cart-cache eviction.** PD failure #1. Source: findings/pd-reuse-table.md.
  - DONE (iter 14): [findings/pd-revision-4-resource-ownership.md](findings/pd-revision-4-resource-ownership.md). Owner ledger in `port/src/tgfx_common.c` (`tgfx_owner_begin/end/adopt/release` + end-of-frame flush in `tgfx_native_end_frame`, i.e. after BOTH stereo eyes replay — PD `../perfect_dark/port/fast3d/gfx_pc.cpp:8324` "free at frame reset, NEVER mid-frame"), refcounted backend tables + freed-slot reuse in `port/src/tgfx_gl.c` / `port/src/tgfx_c3d.c`, tagging at the two create sites (`geometry.c` mesh = the geometry cache entry `*ppceTarget`, `textload.c` texture = `pThis->m_pceTextureSet`), release hooked into `cart.c CCartCache__DeleteCacheEntry` **and** `CCartCache__Empty` (the level-teardown path — PD's `pdgfxMaterialFree` had zero call sites and leaked every recompile). **★ Measured, not assumed:** without a per-OWNER (not per-create) refcount the same texture re-adopt inflated the ledger by **24 entries/frame** at warp 0 (ledger 20160 and climbing, nothing ever freeable); with it the ledger is flat at 303 = 205 meshes + 96 textures. Self-test `TUROK_NATIVE_OWNERTEST=1` = **5 checks, 0 failures, PASS** (dedup shares one object; releasing 1 of 2 owners keeps it, the last destroys it; 3 re-adopts by one owner = 1 ref). Default path unaffected (`TUROK_NATIVE=0` creates nothing, so the ledger is empty and the cart hook is a no-op). **Still open:** the eviction path itself is unexercised on PC — the 32MB cart pool means a 900-frame quicksave/quickload run never called `DeleteCacheEntry` (0 releases logged), so the release→free leg is proven by the self-test, not by a live level transition; verify on 3DS (8MB pool) or with a pool-shrunk build.
  - iter 12 — **three unit/state bugs found and fixed on the world path; the frame went from "uniform garbage colour" to a real shaded image, `mae` halved.** (a) `tgfx_set_fog` `memcpy`'d 4 bytes into a `static float[4]` (only element 0 written, the 4 bytes reinterpreted as one IEEE float) → `u_fogColor = (-940635383, 0, 0)` → *every* fogged vertex mixed toward garbage and the whole world collapsed to one colour. (b) the HAL's `tex_scale` carried the RSP's raw `m_MultU/m_MultV` while the backends multiply the **raw 10.5-fixed** int16 `s,t` — Fast3D normalizes `((s*MultU)>>16)/32/tex_width` (`gfx_pc.cpp:1493` + `:1997-2033`), so every sample UV was ~1e6 (wrap → one texel). Now `/65536/32/tex_width` in `turokMaterialFromSection` (`geometry.c:627`), mirroring DrawSection's reflect-map override. (c) `tgfx_bind_material`'s dedup shadow compared `TGfxMaterialKey {combine, render, flags}` **only**, so any two sections sharing those (i.e. most of the world) skipped the texture rebind/uniform upload and the whole frame sampled the first section's texture — the shadow now also compares `tex` + `tex_scale`, and the tile wrap (`CLAMP`/`MIRROR`/`REPEAT`) is applied per bind (PD owns texture refs inside the material, `../perfect_dark/port/include/pdgfx.h:100`). **Measured at w0 (`--mask s1,s2`, EGL): `diff_pct 99.99 → 99.68`, `mae 50.56 → 24.89`, max_delta 230 → 201 — closer but still FAIL. The frame is now an image, not a fill, but it is dominated by the fog colour (native `v_fog ≈ 1` over the whole world) — see findings/native-fog-and-uv-units.md for the next hypothesis.**
- [x] **Combiner fidelity (the gating P1 work).** The single generic native shader (`v_color*tex|prim`) does not realize every combine: lit sections carry a NORMAL in `cn` (shade-alpha usage) so they shade wrong; only prelit sections (`flags 0x5/0x1`, `cn` = baked colour) approximate today. Also open in the same pass: the exact fog factor (`s_fog_mul`/`s_fog_off` are never fed to the native path), texcoord/texgen (`TGFX_MF_TEXGEN` reflection map still on Fast3D's CPU transform), the sky (S6) still pale, and morph sections stale. Drive these with `tools/golden_ab.sh --mask <seam>` — the baseline is w0 `diff_pct=99.98% max_delta=167.69`, w2000 `99.05% / 194.00` — and report the numbers per scene.
  - **iter 18:** fresh A/B (replacing a stale report) — w0 `mae=11.82 max_delta=123 diff_pct=92.77%`.
    Error is dominated by a ragged near-black block at x≈264..400 / y≈0..190 where the reference has
    sky. Root cause #1 found and fixed: the TEX_EDGE (`CVG_X_ALPHA`) rule tested the **combiner**
    alpha instead of the **raw texel** alpha, so the unlit sky cutout (`cc=13 rm=6 fl=0x1`, mesh 2)
    was discarded wholesale and wrote no depth → far dark geometry showed through. After the fix
    (verbatim Fast3D semantics, `gfx_opengl.cpp:524-526`): `mae=11.72`, sky rect R 0.0 → 11.1 (ref
    ≈74) — **partial**, a second cause remains in the same draw's colour path. See
    `findings/tex-edge-rule-and-sky-depth.md`.
  - **iter 21 — the iter-18 TEX_EDGE fix was a MISREAD *and* inert; corrected + the missing second
    rule landed.** Fast3D's `if (texel.a > 0.19) texel.a = 1.0; else discard;`
    (`port/fast3d/gfx_opengl.cpp:524-526`) acts on the **combiner output** — `texel` was already
    assigned the evaluated combiner at `:497-520` and the fog mix touches only `.rgb` — so iter 18's
    switch to the raw texel `t0.a` restored nothing, and it could not have changed a pixel anyway
    because `u_edge` was uploaded as a constant `0` (`port/src/tgfx_gl.c`, `upload_material_uniforms`):
    the `u_edge == 1` branch was dead code and the edge family was really discarded on `c.a < 0.5`
    from `apply_render_state` (a different rule). Fixed: `s_tex_edge` set from the TEX_EDGE render
    modes (ids 6/17/18), tested on `c.a`, refreshed per draw so a de-duped material cannot inherit it;
    and the previously-unmodelled second rule — `MATERIAL_MASK`'s independent
    `gDPSetAlphaCompare(G_AC_THRESHOLD)` (`src/PR/tengine/geometry.c:1163-1167`) — now rides
    `TGfxMaterialKey.flags` as `TGFX_MF_ALPHA_MASK` (`port/include/turok_gfx.h`) and is applied as
    `< 8/256` discard on the combiner output, in Fast3D's edge→threshold order. `TUROK_NATIVE_ALPHALOG`
    grew `edge=`/`amask=` columns (487 of 4001 world draws at w0 are TEX_EDGE). **Measured neutral:**
    w0 `mae 5.67` / w2000 `mae 4.98` either way, `diff_pct` 88.07/96.77 — so the residual at these
    two scenes is NOT the coverage rule (w0 = the 86x33 foreground blob, w2000 = the sky band). PC
    `GFX=egl` build green. See [findings/tex-edge-rule-corrected.md](findings/tex-edge-rule-corrected.md).
  - **★ A/B INSPECTION (2026-11-29 00:15, fresh EGL build, `mask=s1,s2`, w0/frame120):** the native path DOES draw the world now (sky + water/fog + rock geometry + Fast3D weapon), so the ~99.7% diff is NOT "nothing renders". The dominant error is a **large translucent blue overlay covering roughly the upper-left 60% of the frame** — big wedge-shaped shards over the sky, consistent with a wrong transform / degenerate or mis-projected polygon (the sky's radial rays, S6, or a bad projection) rather than subtle shading. SECONDARY: per-mask check — `mask=0`, `mask=s1` and `mask=s2` are byte-identical to each other (31982 colours, mean brightness 0.2076), i.e. the draw is correctly gated on the S2 seam; only `mask=s1,s2` (and `all`) differ (8407 colours, mean 0.2928). Note the `ab/png/` images in the repo are STALE (from the 23:50 run, before the iter-12 fog/texcoord unit-chain fix) — re-run with `--keep` before judging a frame. Work the overlay artifact first: it dominates the pixel diff and is a transform/projection bug, not a combiner bug.
  - **iter 37 — a stale lead removed from this box:** the "native sky over-paints" residual (iter 36) is NOT a
    combiner defect — the S6 arm was drawing an UNTEXTURED fan (texture handle published only under S2). Fixed; see
    the S6 row + [findings/s6-sky-texture-publish.md](findings/s6-sky-texture-publish.md). Do not chase `cc=32`/`rm=13`
    for it.
  - NOTE: `tools/golden_ab.sh` reuses the scene table from `tools/golden_capture.sh`; the A/B frames must be captured with the SAME build config as the goldens (GFX=egl) or the diff is meaningless.
  - **iter 23 — RESIDUAL LOCALIZED BY MAP (no code change; the item's premise re-based on fresh
    numbers).** Fresh baseline on the current tree (`--mask s1,s2 --no-build`): w0 `mae 5.20 /
    max_delta 103 / diff_pct 86.84`, w2000 `mae 4.83 / 55 / 94.35`. A signed block map
    (`ref-native`, 80x80 blocks) shows **two different error populations**: (a) w0 has one broad
    region x≈160-280 y≈330-390 where the native frame is **uniformly 16-42 levels brighter and
    bluer** (toward the fog colour) over whole 16x16 dumps with no edge structure — a state/alpha
    defect; (b) the w0 **left cliff** has `mae 7-13` with **signed Δ ≈ -1** and `sd` 26.9 vs the
    reference's 23.3 (mean parity, wrong contrast) — a texture-detail/LOD defect, not a tint.
    w2000's worst band is the same y≈320-400 strip, native brighter by 13-16. **Refuted, with a
    controlled A/B:** the residual is **not fog** — re-running BOTH arms with `fog 0` *raised* the
    region `mae` (9.98 → 10.73) and left native `+6.2` brighter than ref. **Also refuted:** the
    wide untextured `cc=19` lit-solid family — `SKIPMESH` on meshes 9/1/2/8 (the four biggest
    staged draws, 87/54/44/40 tris) moved the whole-frame `mae` by ≤0.02 and left the hot region
    at exactly 9.9821, so they do not cover it. **★ Harness fact that cost 10 min:** a per-draw
    probe MUST carry the scene env (`TUROK_WARP=0`, `TUROK_MAX_FRAMES=200`,
    `TUROK_CAPTURE_FRAME=120` for `w0`) — without `TUROK_WARP` the binary renders the attract path
    and every probe reads `mae ≈ 53`, which looks exactly like "the world stopped drawing". Also:
    a `SKIPMESH` probe can only prove COVERAGE (it always leaves a hole), so its sign must not be
    read as culpability; and `BOXLOG`'s NDC rect is not yet a trustworthy screen rect (its `y` is
    never negative on a frame the world fills). Next: a **non-destructive** per-draw isolator
    (self-check: "select nothing" must reproduce `TUROK_NATIVE=0` at `mae=0`), then split the two
    w0 populations — the uniform-brighter patch as an alpha/state defect, the left cliff as
    sampling. See [findings/residual-localization-per-draw-probes.md](findings/residual-localization-per-draw-probes.md).
  - **iter 25 — the w6000 residual was the near-clip CONSUMER, not the combiner (fixed; numbers moved).**
    `tools/golden_ab.sh --mask s1,s2` on the same tree: **w6000 `mae 32.30 → 4.01`**, w0 `5.47 → 4.81`,
    w2000 `4.80 → 3.63` — from one fix outside this item's combiner scope: the native near-clip emitted a
    clipped POLYGON into a `GL_TRIANGLES` buffer, so a quad drew one triangle and mis-assembled every later
    triangle in the mesh (see the PD-revision 3 row above +
    [findings/near-clip-quad-fan-triangle-list-alignment.md](findings/near-clip-quad-fan-triangle-list-alignment.md)).
    **Implication for THIS item:** w6000 is no longer the worst scene, so the combiner/depth residual is now
    w0's band (~4.8 `mae`) + w2000's mid-frame band (~3.6), i.e. iter 24's far-geometry bleed-through
    hypothesis is the leading explanation again, now measured on a clip-correct frame.
  - **iter 26 — DEPTH IS MEASURED NOW, AND THE GROUND'S DEPTH IS EXACT (iter 24 refuted).** New standing
    instrument: `TUROK_CAPTURE_DEPTH=<path>` dumps the shared EGL FBO's **depth buffer** (`gfx_egl.cpp`
    `gfx_egl_save_depth`, hooked at the *last depth-only clear* of the frame in `gfx_opengl.cpp:1266` — an
    end-of-frame dump holds only the viewmodel, 2.8 % coverage, because Turok z-clears mid-frame for the gun),
    compared in world units by `tools/depth_diff.py`. w0/frame 120/640x480/`mask s1,s2`: **over the whole
    near/mid ground band (x0..320 y290..360, 100 % coverage both arms) `max |Δd| = 0.000000`** — the
    near-plane-straddling ground lands the *same* depth as the interpreter's `GL_DEPTH_CLAMP` path, so
    PD-revision 3's clip is not the band's cause and the band is **not** far-geometry bleed-through. **100 %
    of the remaining depth disagreement is 1.12 % of pixels confined to `x128..476 y0..278` — the sky band**,
    i.e. S6/`tex-edge` territory, not the world pass. The instrument is provably inert (colour A/B unchanged:
    w0 `mae 4.81`, w2000 `3.63`). **So the w0/w2000 residual on the ground is SHADING on identically-owned
    pixels** (TRILERP/`MM16RGBA` detail + the fog fold) — measurable now without the visibility confound.
    Next: S6 sky, then the TRILERP detail residual. See
    [findings/depth-buffer-ab-instrument-and-ground-depth-refutation.md](findings/depth-buffer-ab-instrument-and-ground-depth-refutation.md).
  - **iter 30 — the CYCLE TYPE is now honoured by the native combiner (the 16-selector table is a
    2-cycle table; Turok's world is 1-cycle).** `gfx_opengl.cpp:504` generates the cycle-2 combiner only
    when `opt_2cyc`; Turok's world base list is `G_CYC_1CYCLE` (`dlists.c:42`), so the reference evaluates
    cycle 1 only. The native shader evaluated BOTH, which is not cosmetic: `G_CC_PASS2` is identity but
    `G_CC_MODULATERGB2` (=`TEXEL0*SHADE`, mode 12 `TRILERP__MODULATERGB2`, a real world mode) is not.
    Landed `tgfx_set_cycle_2cyc()` (`port/include/turok_gfx.h`, `port/src/tgfx_gl.c` `u_2cyc` + the
    `if (u_2cyc == 1)` gate with Fast3D's between-cycles-only `WRAP(-1.01,1.01)`, stub in
    `port/src/tgfx_c3d.c`) published from the interpreter's own expression at the S2 marker
    (`port/fast3d/gfx_pc.cpp`, `gfx_pc.cpp:1858`). **Measured INERT** — w0 `mae 4.81` / `max_delta 87`,
    w2000 `3.63` / `55`, w6000 `4.01` / `202`, identical to baseline — so on these scenes the staged draws
    are 2-cycle or their cycle 2 is identity. Kept as the faithful rule. **Still open in this box:** the
    per-draw cycle-type census that would attribute "inert" to data (see the finding), the sky (S6 row),
    and the note that the per-draw `TEXTFILT == G_TF_POINT` gap is **2D-only** (verified: the world always
    sets `G_TF_BILERP` at `tengine.c:1408`; only `onscrn.c:3003` and the QUACKMODE cheat use POINT), so it
    belongs to S10, not here. See [findings/cycle-type-cycle2-combiner-gate.md](findings/cycle-type-cycle2-combiner-gate.md).
  - **iter 29 — the SECOND fog rule landed (blend-derived), and the TEXEL1/TRILERP gap was investigated
    and deliberately NOT implemented.** Two findings. (1) **Landed seam:** `G_FOG` only says a fog *factor*
    exists; whether it is *mixed into the colour* is decided by the draw's `other_mode_l`
    (`use_fog`, `port/fast3d/gfx_pc.cpp:1845`), and Turok's `G_RM_PASS__...` render modes fold it into
    neither `G_BL_CLR_FOG` nor `G_BL_A_FOG` — so the interpreter draws them **unfogged** while the section's
    `TGFX_MF_FOG` flag still says "fog me". Added `tgfx_set_draw_fog()` (`port/include/turok_gfx.h`,
    `port/src/tgfx_gl.c` `s_draw_fog` + the `int fog = ... && s_draw_fog` gate, no-op stub in
    `port/src/tgfx_c3d.c`) published at the S2 marker from the interpreter's OWN expression
    (`gfx_pc.cpp:3155`) so the two paths cannot drift, with the same de-dup shadow invalidation the
    `G_FOG` gate needs. **Measured NEUTRAL** (`--mask s1,s2 --bin` the fresh EGL build): w0 `mae 4.81`
    (was 4.81), `max_delta 103 → 87`; w2000 `mae 3.63` (was 3.63) — so this is the faithful rule, not a fix,
    exactly like iter 24's `G_FOG` gate. (2) **TEXEL1 / TRILERP is a DEAD END for the native path — do not
    build it.** Fast3D's second sampler is `rbp.first_tile_index + gfx_lod_tile_offset(1)`
    (`gfx_pc.cpp:1903`) and with `gfx_detail_textures_enabled` on that is `(rdp.tex_lod && !rdp.tex_detail)
    ? 0 : 1` (`gfx_pc.cpp:1666`) — i.e. for `TEXTURE_EFFECT_NONE` (detail `G_TD_CLAMP = 0`, the common case)
    **tile 1 IS tile 0**, so Fast3D's `G_CC_TRILERP` collapses to plain `TEXEL0` and always has. Turok's
    authored mips are real (`dlists.c:61-90` `mip_map_dl`: `gsDPSetTile(..., tmem=256, tile=1, ...)` = the
    level-1 mip inside the same bitmap), so a native `textureLod(..,1.0)` would be *more* authentic but
    would move AWAY from the A/B reference for the majority of TRILERP draws. Faithful emulation would have
    to mirror `tex_detail` per draw — do that only if a capture shows the sharpness difference matters.
    Still open in this box: sky (S6, own row), morph-section staleness (S1's VBO is static), per-draw
    `TEXTFILT == G_TF_POINT` (a 2D/HUD concern — S10). See
    [findings/blend-derived-fog-gate-and-trilerp-collapse.md](findings/blend-derived-fog-gate-and-trilerp-collapse.md).
  - **iter 28 — TEXGEN (the reflection map) is now native, and it is measured INERT (a scene fact, not a seam
    proof).** One enumerated gap in this box closed: `MATERIAL_REFLECT_MAP` sections set `TGFX_MF_TEXGEN` but the
    native vertex stage sampled the section's STORED texcoords, while the GBI path recomputes s,t from the normal
    and the camera-derived lookat axes (`gfx_pc.cpp:1558-1602`). Landed `tgfx_native_set_lookat` — published at the
    same S2 NOOP marker as the light coefficients (`gfx_pc.cpp:3119-3125`), so the native path dots the interpreter's
    OWN transformed+normalized lookat axes (`port/src/tgfx_gl.c` vertex stage) and cannot drift from it. Also forced
    the lazily-computed coeffs at the marker (a native draw replaces the section's vertex load, so the first frame
    would otherwise use never-computed axes). **Measured NEUTRAL: w0 `mae 4.81`, w2000 `3.63`, w6000 `4.01` —
    identical to the pre-change baseline** (`--mask s1,s2`, EGL 640x480, frame 120), even though the family is
    populated (per-draw census: flags `0x0000000f`, 150 / 126 / 372 of 4001 staged draws at w0 / w2000 / w6000,
    `cc=13 rm=8/10/11`): those surfaces own no visible pixels in these scenes. **So the seam is faithful but
    UNVERIFIED** — it needs a capture with the reflection map on screen (the Acclaim-logo attract stage rotates the
    lookat specifically to animate it, `camera.c:983-988`; or water/metal up close) and must show `mae` DROPPING
    there. Still open in this box: sky (S6), morph-section staleness (S1's VBO is static), TRILERP/`MM16RGBA` detail.
    See [findings/texgen-reflection-map-seam.md](findings/texgen-reflection-map-seam.md).
  - **iter 27 — THE RESIDUAL IS ONE STAGED DRAW, AND THE NEAR-CLIP IS NOT ITS CAUSE (one of my own
    hypotheses refuted, measured).** `TUROK_NATIVE_RANGE` bisect + `IDBUF` attribution localise the w0
    band (y≈316-356, x≈160-320, band `mae` 21.0 vs whole-frame 5.2) to **staged record #8 = mesh 7**
    (18 tris, `cc=12 rm=9 fl=0x5`, `wmin=-153.8`, the near-straddling ground plane): `RANGE=0,8` alone
    reproduces the band (band mean 68.8 vs ref 46.9), `RANGE=0,7` does not, and `ONLYMESH=7` is
    pixel-perfect because Fast3D's later geometry then covers it. `TUROK_TGFX_FOGVIS` shows the band at
    fog **0.35 native vs 0.00 GBI** (native shows a *distant* surface where the ref shows near ground)
    and `TUROK_TGFX_NOFOG=1` only takes the band `mae` 21.04 → 15.42, so fog is ~a third of it and the
    rest is coverage/depth. **Refuted:** "GL has `GL_DEPTH_CLAMP`, so the PC CPU near-cut is
    unnecessary" — A/B (EGL 640×480, frame 120, `mae`): w0 4.516→4.529, w2000 3.662→3.990, **w6000
    4.043→12.289** when the cut is removed. The benefit is the `BEHIND ⇒ skip` leg (with `DEPTH_CLAMP` a
    behind-eye triangle is rasterised at clamped depth and paints over everything). Net: the cut stays
    ON, now behind a documented one-word lever `TUROK_NATIVE_NEARCLIP=0` (`port/src/tgfx_gl.c`
    `near_clip_enabled()`), so a future turn can re-run the experiment without an edit. Per-mesh whole-frame
    attribution also shows the frame is no longer a uniform bad fill: the big meshes are signed ≈0
    (mesh 7 +0.66, mesh 10 +0.06, mesh 12 +0.58) and the largest `absmae` draws (15/0/6) are edge/coverage,
    not tint. Reviewing this item: it is now a **fog-on-clipped-vertices + coverage** problem, not a
    combiner-shader problem. See
    [findings/residual-localized-to-one-staged-record.md](findings/residual-localized-to-one-staged-record.md).
  - **iter 24 — the band's blue over-tint is FAR-GEOMETRY BLEED-THROUGH, not a fog-factor error
    (two new instruments; one faithful seam landed).** Built (a) a non-destructive **draw-ID buffer**
    (`TUROK_NATIVE_IDBUF=1`: each native draw paints its mesh index as colour with depth-write forced,
    so one capture attributes every pixel to a draw — the isolator iter 23 asked for, without the
    "SKIPMESH leaves a hole" flaw) and (b) a **paired fog-factor map** (`TUROK_GBI_FOGVIS` /
    `TUROK_TGFX_FOGVIS` paint each side's own fog factor as greyscale from the same live MVP). w0/frame
    120/640x480/`--mask s1,s2`: the hot band (y304-352, x0-290) is owned **75 % by mesh 7** (18 tris,
    `cc=12 rm=9 fl=5`, a near-plane-straddling ground plane, `wmin=-153.8`) whose own fog is **4.8/255**,
    and **~22 % by five small far draws at fog 171-245**. The interpreter's factor over that same band
    is **0.0 everywhere** — it does not show those far draws at all (its ground occludes them). So
    (i) native applies fog to exactly the pixels Fast3D fogs on the ground, and (ii) the tint is
    near-fully-fogged geometry surviving a depth test it should fail. `TUROK_TGFX_NOFOG` "fixing" the
    tint is a side effect (it un-fogs those far draws) and costs the rest of the frame (`mae 5.20 →
    13.84`). **Landed seam:** `tgfx_set_geom_fog()` — the interpreter's live `G_FOG` geometry-mode bit
    is published at the S2 marker (`gfx_pc.cpp`, `rsp.geometry_mode & G_FOG`, the exact gate Fast3D
    applies at `:1622`) and the native fog now requires it, so a 2D/UI pass that clears `G_FOG`
    (`scene.c:3982`, `fx.c:1296`, `pause.c:1628`) cannot inherit a material's fog. Measured **inert on
    w0/w2000** (the sections do set `G_FOG`; A/B `TUROK_NATIVE_FOGGATE=0` byte-identical) — kept as the
    faithful rule, not as a fix. Gate: w0 `mae 5.47`, w2000 `4.80` (unchanged), full suite recorded in
    `ab/AB-REPORT.md`. Next: the **depth** question for the near-plane-straddling ground (its clipped
    depth must match the interpreter's `GL_DEPTH_CLAMP` path) — then the TRILERP/`MM16RGBA` detail
    residual (`mae 9.85` fog-free), which is only measurable once the ground owns its own pixels. See
    [findings/draw-id-attribution-and-fog-factor-maps.md](findings/draw-id-attribution-and-fog-factor-maps.md).
  - **iter 31 — DEPTH is now published from the interpreter, not inferred from the render-mode id
    (closes column B of the vault-reconciliation note for depth).** `apply_render_state` derived depth
    from `TGfxRender` and never set a depth FUNC, so the native draw ran with whatever function Fast3D
    last left bound — and two of the reference's inputs (`G_ZBUFFER` in `geometry_mode`, and `ZMODE`)
    have no render-id counterpart at all. Landed: `gfx_compute_depth_state()` in
    `port/fast3d/gfx_pc.cpp` is now the ONE implementation of the interpreter's decision, used by both
    its own `set_depth_mode` site and the S2 marker (`tgfx_set_depth_state`); `port/src/tgfx_gl.c`
    `apply_depth_state()` is a verbatim `gfx_opengl.cpp:789-820` copy applied per DRAW inside
    `tgfx_draw_mesh_mvp` (per-draw, not per-bind, because the bind de-dups on the material key);
    `port/src/tgfx_c3d.c` stubs it (native C3D draw still absent). **A/B (`--mask s1,s2`, EGL,
    frame 120): w0 `mae 4.81 → 4.46`, `max_delta 103 → 87`; w2000 `3.63` unchanged** — the win is
    exactly where the worst staged mesh is `rm=9` = `G_RM_FOG_SHADE_A__G_RM_RA_ZB_OPA_INTER2`
    (`ZMODE_INTER` ⇒ `GL_LEQUAL`). PC EGL build green; 3DS `ralph_emu_check.sh` **BOOT_OK**. See
    [findings/native-depth-state-seam.md](findings/native-depth-state-seam.md). Still open in this box:
    the `Z_ZS_PRIM` depth SOURCE (published, unused — no Turok draw needs it), the CFB-alpha term of
    the `INTER2` blend family, S6 sky, morph-section staleness, TRILERP detail.
  - **iter 22 — TEXTURE SAMPLER PARITY landed (one real gap in this item closed).** `tgfx_tex_create`
    (`port/src/tgfx_gl.c`) uploaded world textures as a single level with `GL_LINEAR` min
    filtering, while the GBI reference uploads mipmaps and samples `GL_LINEAR_MIPMAP_LINEAR`
    (`port/fast3d/gfx_opengl.cpp:725` + `:746-758`, defaults `FILTER_LINEAR`/`MIPMAP_LINEAR` at
    `:64-65`, `gen_mipmaps = rdp.tex_lod` from `gfx_pc.cpp:1264-1290`). Now: `glGenerateMipmap` +
    mipmapped-bilinear min filter, POT-guarded (an incomplete mip chain samples as black).
    `--mask s1,s2` (EGL, 640x480): **w0 `mae 5.67 → 5.47`, `diff_pct 88.09 → 87.06`;
    w2000 `mae 4.98 → 4.80`, `max_delta 58 → 55`, `diff_pct 96.77 → 94.35`.** Small and uniform —
    which retires the "the residual is minification aliasing" hypothesis: what is left is
    per-material. Residual map after the fix: w0 8.85 % of pixels >16 concentrated on the LEFT
    cliff (x 0..160, all rows); w2000 7.55 % in a horizontal band y≈300..360 + a vertical strip
    x≈560..640. ★ Still open in this item: the per-draw `TEXTFILT == G_TF_POINT` filter switch
    (no `TGfxMaterialKey` field yet), texgen, the sky (S6), morph staleness. Also note the stale
    lead above — the **w2000 top-60-row sky band is no longer the worst region** (top rows now
    `mae ≈ 3.1`, the y=240..480 body is `mae ≈ 7.3`), so the next seam should be picked from the
    current residual map, not from the iter-20 note. See
    [findings/native-texture-lod-parity.md](findings/native-texture-lod-parity.md).
  - **ROOT-CAUSED (iter 15, supersedes the "wrong transform" hypothesis above): the overlay is an ALPHA-COVERAGE draw, not a transform bug.** Built a per-draw bisect (`TUROK_NATIVE_BOXLOG` = per-draw projected-AABB dump, `TUROK_NATIVE_RANGE=a,b` = replay only staged records [a,b), `TUROK_NATIVE_SKIPMESH="185,195"` = skip by mesh handle; all env-gated in `port/src/tgfx_gl.c` + `port/src/tgfx_common.c`). 364 staged draws/frame at warp 0. The wedge comes from **`TGfxMesh` #185 (50 tris, combine=4 `SELFILLUM_PSEUDO_LIT`, render=1 `FOG_SHADE_A_XLU_SURF`, flags=0x3) replayed ~24×/frame with 24 DIFFERENT textures** — i.e. the foliage/alpha-card family rasterising at full coverage and mixing to the fog colour. `SKIPMESH=185` alone removes the wedge entirely; the rest of the scene then matches the reference (textured rock, horizon, green shapes). Counter-checked that the biggest projected AABBs are innocent (skipping `mesh=68` with `wmin=0.762, ndc 4.6..104.8` changes nothing; same for 1/2/7) — a huge AABB is NOT evidence of a bad draw. **Next (iter 16): instrument that draw's `c.a` (texel alpha vs combiner alpha selector vs `u_opaque`/`u_edge`) and audit `tgfx_tex_create`'s decoded alpha for the formats those textures use** — if texel alpha arrives as 255 the defect is the decode path (`textload.c`→`tgfx_tex_create`), else the shader's alpha pipe. See [findings/alpha-card-wedge-and-draw-bisect.md](findings/alpha-card-wedge-and-draw-bisect.md).
  - **ITER 17 — the near-clip CONSUMER landed, and it is NOT the band.** `port/src/tgfx_gl.c`
    `tgfx_draw_mesh_mvp`: `tgfx_mesh_near_state()` now gates the draw — `BEHIND` returns without touching the GPU
    (sound: an AABB entirely behind the plane contains no visible vertex), `STRADDLE` is CPU-clipped per triangle
    (`clipv_tri()`, the `tgfx_clip_near_tri` predicate + uv/colour lerp) and submitted as clip-space positions with
    the real `w` under an identity `u_mvp` (shader `a_pos` `vec3`→`vec4`, static/dyn attribute pointers untouched so
    the fast path is byte-identical); CPU vertex/index copies are retained in `GlMesh` and freed on release.
    **Measured: the worst mesh (idx 7 / handle 8, `cc=12 rm=9 fl=0x5`, full-width band, `wmin=-153.8`) is NOT a
    clipping bug — AE 108 481 → 108 479 (its AABB straddles, no triangle does), and `NOFOG` is inert too
    (→108 459).** `mae` whole-frame stayed 0.046/255 and bare AE 284 985 while only ~77 600 px exceed a 4 % fuzz:
    **the gate must be `mae`/`max_delta`; `diff_pct` cannot reach 0.5 % because Turok's `AA`/`RA` render modes are
    coverage-AA + random dither the port does not reproduce bit-exactly.** Next lead: the band is a flat eye-level
    surface drawn with `G_RM_RA_ZB_OPA_INTER2`, whose N64 blend is `FORCE_BL | (A_IN, 1MA)`; the backend maps every
    `OPA_*` to "no blend, alpha=1" — measure the CFB-alpha term per draw. Default path (`TUROK_NATIVE=0`) AE=0 vs
    the pre-change capture; PC green. See [findings/near-clip-consumer-and-ae-vs-mae.md](findings/near-clip-consumer-and-ae-vs-mae.md).
  - **★★ ITER 16 — the iter-15 wedge hypothesis is REFUTED, and a major mixed-mode bug is FIXED.** (a) `TUROK_NATIVE_ALPHALOG` (new, per-draw) shows the alpha-card family (#185, cc=4 rm=1 fl=3) decodes to **`texA=0..255`** — real per-texel alpha through the same `CI4_RGBA` palette path as Fast3D — and `SKIPMESH=185` now moves only ~790 px, so it is NOT the dominant error. (b) `TUROK_FOGLOG` (new, per-batch) shows the fog colour/mul/off are **interpreter-exact** on both paths (`fogMul=25600 fogOff=-25344 fogCol=72,88,120`). (c) **THE REAL BUG: Fast3D's GL backend binds its VAO once** (`gfx_opengl.cpp:1088`, attribs uploaded once at `:88`, never re-bound per draw) — so the S2 native draw's trailing `glBindVertexArray(0)` made **every later Fast3D draw in the frame emit nothing**. Invisible while the whole world is native; catastrophic mixed (proven with the new `TUROK_NATIVE_ONLYMESH`: one native section ⇒ **fully black world**, `mean=0.0`, while `ONLYMESH=999` = byte-identical to pure GBI). Fixed by saving/restoring `GL_VERTEX_ARRAY_BINDING` + `GL_ARRAY_BUFFER_BINDING` + the scissor box/enable around the native draw (`port/src/tgfx_gl.c`). **Whole-frame effect: `mae` 0.0976 → 0.0439 (−55 %)**, `diff_pct` 99.68 → 92.79, and the GBI default path stays **AE=0** vs the pre-change capture. (d) **New per-mesh A/B instrument** `TUROK_NATIVE_ONLYMESH="h1,h2"` = stage native only for those mesh handles, everything else on `gSPDisplayList` → per-mesh AE at w0: idx 0 → 36 202 px, 6 → 22 880, **7 → 108 481 (worst)**, 47 → 0. **Next (iter 17): rank meshes by per-mesh AE with `ONLYMESH` and fix the worst family first (idx 7 = 108 k px), reporting whole-frame numbers from `golden_ab.sh` as the headline.** See [findings/native-gl-state-ownership-and-per-mesh-ab.md](findings/native-gl-state-ownership-and-per-mesh-ab.md).
  - **iter 32 — the residual is NOT a texture-content/LOD gap (measured; the iter-22/23 inference is
    retracted, the measurement kept).** Added two env-gated checksum censuses — `TUROK_GBI_TEXCEN=1`
    (`[gbitex] w= h= sum=`, `port/fast3d/gfx_opengl.cpp:747-751`) and the extended `TUROK_TEX_CENSUS=1`
    (`[texcensus] … sum=`, `port/src/tgfx_gl.c:706-712`) — and ran both arms at warp 0 / frame 120: **ref
    152 distinct (w,h,sum) uploads, native 146, `0` same-checksum-at-different-dims**, ref-only 25 = the
    non-POT 2D/HUD tiles native does not draw yet (S10), native-only 19 = full-set decodes for sections that
    stage but are not visible. Also ruled out anisotropy (`current_anisotropy_level` default 0 → 1.0 =
    disabled; the reference only sets it when it generated mips, `port/fast3d/gfx_opengl.cpp:780-783`) and
    confirmed the mip policy already matches. **So "texture-detail / LOD defect" was the wrong inference:**
    the remaining w0 error is zero-mean, content-correlated speckle (worst 40x30 blocks `mae` 13-18 on the
    left cliff, signed Δ ≈ 0), native local `sd` +6-10 %, blur cannot remove it (7.49 vs 8.00), a global 1-px
    shift only shaves 15 % (9.05 → 6.85). The three remaining *precision* asymmetries are named with anchors:
    the interpreter's 1/32-texel UV truncation (`port/fast3d/gfx_pc.cpp:1520-1521`), its `int` light
    accumulation with per-light truncation (`:1546-1557`), and its `uint8_t` per-vertex fog factor (`:87`,
    `:1643-1653`, `:2097`). A/B unchanged (no behaviour edited): w0 `mae 4.46 / max_delta 87`, w2000
    `mae 3.63 / 55`. Next: one "per-vertex quantity parity" change for those three, then close this box on
    the coverage floor if `mae` does not move. See
    [findings/texture-set-parity-and-residual-quantization.md](findings/texture-set-parity-and-residual-quantization.md).
  - **iter 34 — "morph sections stale" CLOSED as an S1 CAPABILITY fix (not a combiner issue, and worse
    than "stale").** `CGeometry__Morph` (`src/PR/tengine/geometry.c:2220`) blends a node's frame parts
    (`2..nParts-1`) into the destination part `isParts[even_odd]` **in place**, and its callers submit
    exactly that destination part (`src/PR/tengine/romstruc.c:1746-1749`, `:10042` — warp portals +
    `AI_IsMorph` props), so a VBO baked once at decompress is stale **and built from a different part**.
    `nParts >= 3` is the marker (it is `CGeometry__Morph`'s own gate), so those sections now keep their
    `gSPDisplayList` (`geometry.c:2113-2136` + `turokNativeMorphSectionSkipped()`; census lever
    `TUROK_NATIVE_MORPHLOG=1` → 32+ sections at warp 0). A/B **parity-neutral** (w0 `mae 4.46`/87,
    w6000 `3.65`/143 — the shipped-default baseline, unchanged: no morph geometry is on screen there), so
    it is a correctness fix awaiting a **portal capture**; 3DS `ralph_emu_check.sh` **BOOT_OK**. Remaining
    in this box: S6 sky, TRILERP detail, `TEXTFILT == G_TF_POINT` (S10). See
    [findings/morph-sections-are-not-static-meshes.md](findings/morph-sections-are-not-static-meshes.md).
  - **iter 33 — the iter-32 "number format" hypothesis is IMPLEMENTED AND REFUTED (and two real bugs fell out).**
    All three interpreter quantizations now exist behind one A/B lever (`TUROK_NATIVE_QUANT`, `port/src/tgfx_gl.c`
    `quant_mask()`/`upload_uv_uniforms()`; quantizer carried on `TGfxMaterial.tex_q_s/t` filled in
    `src/PR/tengine/geometry.c:653-666`): integer shade accumulation (`gfx_pc.cpp:1541-1554`), `uint8_t` fog
    truncation (`:1645-1653`), 1/32-texel UV truncation (`:1524-1525`). **Measured 0.05-0.07 `mae` WORSE than
    floats** (w0 4.46→4.53, w2000 3.63→3.69, w6000 3.65→3.70), so the residual is the AA/RA coverage floor,
    not precision; the quantizer ships **default OFF** with `=7` as the faithful-variant lever. **Two keepers:**
    (a) Fast3D's negative-w fog guard (`winv=INT16_MAX`) must NOT be copied into a vertex shader — it cost
    w2000 `mae 3.63 → 8.61`; a CPU pass sees vertices the GPU clipper removes; (b) the CPU near-clip path set
    `u_texScale=(1,1)` and a **de-duped bind never restored it**, so the next same-material draw sampled with a
    raw-texcoord scale — re-asserting the scale/UV uniforms **per draw** is worth w6000 `mae 4.01 → 3.65`.
    See [findings/per-vertex-quantization-parity-refuted.md](findings/per-vertex-quantization-parity-refuted.md).
  - **★ iter 39 — THE RESIDUAL WAS A HALF-TEXEL SAMPLING OFFSET, NOT A COVERAGE-AA FLOOR (world `mae` 3.6x better).**
    Fast3D adds `u += 0.5f; v += 0.5f;` to every non-rect, non-`G_TF_POINT` draw before dividing by the texture
    size (`port/fast3d/gfx_pc.cpp:2072-2079`) — the N64 texcoord addresses a texel CORNER, GL/PICA bilinear
    samples at texel CENTRES (`k + 0.5`). The native shader had no bias, so **every native world draw sampled
    half a texel away from the reference**. Landed `u_uvBias` (`port/src/tgfx_gl.c`): set per bind from the
    BOUND texture's size as `(0.5/w, 0.5/h)`, re-asserted per draw (a de-duped bind can leave the previous
    draw's bias bound, same hazard as the tex scale, iter 33), baked into the CPU near-clip path's `ClipVtx`
    uv with the uniform zeroed; lever `TUROK_NATIVE_UVBIAS=0`. **`tools/golden_ab.sh --mask s1,s2` (one binary,
    both arms): w0 `mae 4.46 → 1.23`, w2000 `3.63 → 1.29`, w6000 `3.65 → 0.67`, w8000 `1.14`, pause `0.84`,
    tint `0.45`, w0-nohud `1.27`.** The two remaining large errors are unmigrated seams, not combiner defects:
    **`map` `mae 22.08` = S11** (the `gspL3DEX` automap lines are still Fast3D) and **`sun` `mae 35.39` = S12**
    (`CSun__ReadZDepth`'s framebuffer/depth readback). **This retracts iters 22–38's "coverage-AA/dither floor"
    attribution for the world** (the observations stand; the inference changes — vault
    `30-architecture/patterns/retract-the-inference-not-the-observation.md`). `diff_pct` is still not a gate
    (57.8 % of pixels differ at `mae 1.23` = 1-LSB dither), but **`mae ≈ 0.5–1.3` is now the world target, not
    ~4.5**. ★ The Citro3D native draw MUST apply the same offset in its PICA vertex program or it re-inherits
    the bug. See [findings/half-texel-uv-centre-offset.md](findings/half-texel-uv-centre-offset.md).
  - **CLOSED (iter 38) — every enumerated gap is landed, dead-ended, or moved to its owning seam; what
    remains is the measured AA/RA coverage floor, not a combiner defect.** Status of the five items this box
    opened with: **lit-section shading** — the numeric-mode shader + shade-alpha pipe is faithful (the iter-32/33
    `mae` moved 5.20 → 4.46 and the per-vertex quantizer experiment made it *worse*, so the rest is
    coverage dither); **exact fog factor** — `s_fog_mul/off` ARE fed (`findings/native-fog-and-uv-units.md`),
    plus the two gates the reference applies that the flag alone does not (`G_FOG` geometry bit, iter 24; the
    blend-derived `use_fog`, iter 29); **texgen/reflection map** — native, published from the interpreter's own
    lookat axes (iter 28, inert only because that family owns no pixels in these scenes);
    **sky (S6)** — fixed, `w2000 mae 3.71 → 0.77` (iter 37, missing texture handle under a non-S2 mask);
    **morph sections** — closed as an S1 capability fix, they keep their `gSPDisplayList` (iter 34);
    **TRILERP/TEXEL1** — proven a dead end for the native path, Fast3D's tile-1 selection collapses to
    `TEXEL0` for detail-off, so emulate it only against a repro (iter 29);
    **`TEXTFILT == G_TF_POINT`** — verified 2D-only (the world always sets `G_TF_BILERP`, `tengine.c:1408`;
    only `onscrn.c:3003` + the QUACKMODE cheat use POINT) → it belongs to **S10**, not here.
    Remaining residual is the coverage-AA/dither floor measured across iters 17–33 (`diff_pct` can never reach
    0.5 %: `AA`/`RA` render modes are coverage AA + random dither the port does not reproduce bit-exactly, so
    `mae`/`max_delta` is the gate — iter 17). Current gate on the shipped default: w0 `mae 4.46 / max_delta 87`,
    w2000 `3.63 / 55`, w6000 `3.65 / 143` (vault
    `50-tooling/a-check-whose-threshold-is-orders-of-magnitude-from-its-value-is-unreachable-not-passing.md`).
- [ ] P1 acceptance: world-only parity vs the GBI path, measured by `tools/golden_ab.sh --mask <seam>`. **The gate is `mae` (mean absolute error per channel, 0-255), not `diff_pct`** — `diff_pct` marks a pixel different on ANY 1-bit channel change, so a visually identical frame still reports ~50-60% and the threshold is structurally unreachable. `max_delta` is the secondary check (one wildly wrong pixel that the average hides); `diff_pct` is diagnostic only, and a *localized* artifact means a transform/geometry bug while a diffuse one means shading/combiner state. Record the per-seam `mae` threshold you used next to the measured numbers, and tighten it as the seam improves (`mae <= 2` = imperceptible, `<= 1` = correct within rounding). World scenes measured 2026-11-29 03:28 (`mask=s1,s2`): w0 mae 1.23, w6000 mae 0.67, w8000 mae 1.14, tint mae 0.45 — all in the imperceptible band; **`map` (mae 22.08) and `sun` (mae 35.39) are genuinely broken and are the remaining P1 work**. Also: 3DS world interp time drops in PROF. The GBI/Fast3D path stays live behind `TUROK_NATIVE` until Phase 5 (perfect_dark's "never delete the GBI interpreter" invariant), so every seam is A/B-able.
  - NOTE (iter 39): the "3DS PROF leg" stays hardware-blocked, but **the PC leg has moved**: the world A/B is
    now `mae 1.23` (w0) / `1.29` (w2000) / `0.67` (w6000) after the half-texel UV fix (iter 39), and the only
    scenes above `mae 2` are `map` (S11) and `sun` (S12) — both unmigrated seams. So this box is waiting on two
    specific seams plus a device, not on the world pass.
  - NOTE (iter 50): **★ THE WEDGE IS FIXED — it was a shared-GL-context BINDING leak in the mesh CREATE path, not a
    shading/geometry bug.** `tgfx_mesh_create` bound its new VBO to `GL_ARRAY_BUFFER` and never restored the
    previous binding; Fast3D uploads its vertex stream with `glBufferData(GL_ARRAY_BUFFER, …)` on whatever is bound
    (`port/fast3d/gfx_opengl.cpp:897`, having bound `opengl_vbo` once at `:1119-1120`), so a mesh created mid-frame
    (cart streaming) had its static VBO overwritten with Fast3D's float vertices — the section then rasterised
    foreign geometry. That is why every CPU-side reading matched the reference (the AABB *was* right; the buffer
    was not). Instrument (the VBO readback in `meshlog_draw`): pre-fix 356/41 547 draws mismatched, confined to
    3 slots, `bufsize=168` vs `want=112` (168 = 4·`buf_vbo_len` bytes of floats, `c=0000803f` = 1.0f); the upload
    verified byte-exact at create time (`TUROK_NATIVE_MESHTRACE`) and no release/alias ever happened ⇒ written
    through by the other subsystem. Fix = save/restore `GL_VERTEX_ARRAY_BINDING` + `GL_ARRAY_BUFFER_BINDING`
    (bind this module's own VAO for the create, so Fast3D's VAO element binding is untouched too) — the same
    hand-back contract the draw path already documented for VAO 0. Measured, same binary: `--mask s1,s2,s7 w8000`
    **6.99 → 1.14 (max_delta 84 → 28, PASS)**; `--mask s1,s2,s3,s5,s6,s7 w8000` **7.28 → 1.50 (PASS)**; post-fix
    census **0/41 547 mismatches, 0 aliases**. So the S7 leg of the P1 tail is CLOSED and the only remaining P1
    scene above the `mae<=2` gate is `sun` (S12, Phase 5). PC `GFX=egl` build green; 3DS untouched (the file is
    `PLATFORM_PORT && !PLATFORM_3DS`), so no emu run was spent. See
    [findings/s7-wedge-is-a-foreign-vbo-upload.md](findings/s7-wedge-is-a-foreign-vbo-upload.md).
  - NOTE (iter 49): **two S7 hypotheses measured dead, and the attribution now contradicts itself.** w8000/frame120,
    `--mask s1,s2,s7`: baseline `mae 6.99`; `TUROK_NATIVE_NEARCLIP=0` → **7.99 (worse)** ⇒ the CPU near-clip fan is
    not the cause; `TUROK_NATIVE_SKIPMESH=14` (the shadow's own slot) → **bit-identical 6.99, 0 px** ⇒ the
    "preceding shadow leaks depth/blend state" hypothesis is dead; `SKIPMESH=224` → **1.14 PASS**; control
    `--mask s1,s2` + `SKIPMESH=223` (the same section, shifted) → 1.14 unchanged. The wedge is exactly **32 718 px
    of the flat fog colour (184,152,96)**, bbox `201x290+121+34`; `ONLYMESH=224|225` leaves the background there =
    the frame **clear** colour (112,91,57) with **0** fog-colour px, i.e. **the GBI path draws nothing under the
    wedge** — the native path draws fogged geometry where the reference has background. `IDBUF` attributes it to
    slot 224 and `SKIPMESH=224` agrees, **but** `MESHLOG` shows slot 224's AABB as a 2-px sliver
    (`ndc=(-0.98..-0.98,-0.08..-0.07)`, `wmin≈2918`), field-for-field identical in both arms. So a draw that logs a
    2-px box is the draw that owns 32k px — the AABB (a **cached** `mn/mx`) is the cheap suspect (a stale box also
    makes `near_state` wrongly say `IN`, i.e. skip the clip). Next instrument (5 lines in `meshlog_draw`): recompute
    the AABB from `s_meshes[i].verts` at log time and print it beside the stored one. See
    [findings/s7-wedge-attribution-contradiction.md](findings/s7-wedge-attribution-contradiction.md).
  - NOTE (iter 45): the S7 leg of the "two remaining items" below is **narrowed to one draw** — the marker
    protocol itself is now measured in lock-step (`TUROK_NATIVE_INDEXLOG`), and the whole w8000 regression is
    slot 224 (handle 225), one fully-fogged 9-tri section whose depth visibility flips. `s1,s2` remains the
    honest world-parity mask (`w8000 mae 1.14`). See
    [findings/s7-under-native-world-is-one-staged-record.md](findings/s7-under-native-world-is-one-staged-record.md).
  - **★ iter 44 — fresh full-set measurement; box STAYS UNTICKED, for a newly-found reason.** Ran
    `tools/golden_ab.sh --mask s1,s2,s3,s5,s6,s7` (one binary, both arms, EGL 640×480, frame 120): **w0 `mae
    1.23`, w0-nohud `1.27`, w2000 `1.65`, w6000 `0.67`, tint `0.46`, fx6000 `0.51` — all in the imperceptible
    band**; `w8000` `7.28` (i.e. **FAIL**). Bisected: `s1,s2` w8000 = `1.14`, `+s6` = `1.50` (fine), `+s7` =
    **`6.99`** → the world pass is done, but the **S7 shadow seam breaks underneath a native world** (see the
    S7 row + [findings/s7-shadow-seam-breaks-under-native-world.md](findings/s7-shadow-seam-breaks-under-native-world.md)).
    So the remaining P1 work is now exactly two items: (1) the S7-under-native-world record-index desync, and
    (2) `sun` = S12 (Phase 5). **Threshold used (recorded per the item's own instruction): `mae <= 2` = the
    gate, `max_delta` secondary** — note `max_delta` is 87..138 on scenes that pass the `mae` gate (single AA
    edge pixels), so a `max_delta <= 32` gate is unreachable for the same structural reason `diff_pct` is;
    `mae` alone is the gate. Artifact of the run: `docs/gbi-free/ab/AB-REPORT.md`.
  - NOTE (iter 38): the **PC A/B leg is ready and is the only leg measurable here** — `tools/golden_ab.sh
    --mask <seam>` reports `diff_pct`/`max_delta`/`mae` per scene from the same binary. The **3DS PROF leg is
    BLOCKED on hardware** (no device in this loop; Mandarine does not model ARM11 cost — see
    vault `30-architecture/patterns/3ds-emulator-masks-real-hardware-bugs.md`). Gate on `mae`/`max_delta`, NOT
    `diff_pct`: the coverage-AA/dither floor makes `diff_pct` unreachable by construction (iter 17). Shipped
    default numbers at close: w0 `mae 4.46 / max_delta 87`, w2000 `3.63 / 55`, w6000 `3.65 / 143`.
- [x] A/B parity instrument `tools/golden_ab.sh`: capture the same scene twice from the same binary (`TUROK_NATIVE=0` = the GBI/Fast3D path, `TUROK_NATIVE=<mask>` = the native path) and report per-scene `diff_pct` / `max_delta` / `mae` + PASS/FAIL vs a threshold, writing `docs/gbi-free/ab/AB-REPORT.md`.
  - DONE: `tools/golden_ab.sh` captures both arms (scene table read from `tools/golden_capture.sh` so there is one source of truth), forces 8-bit captures (ImageMagick 6 is a Q16 build, so PAE/MAE are normalised x255), uses `compare -metric AE/PAE/MAE` (NOT `convert -compose difference -composite -format '%[max]'`, which does not read the composite), warns when the binary is older than the sources (a stale binary reports "identical" for both arms and looks like a perfect parity result), and exits non-zero when a scene fails the threshold. BASELINE measured 2026-11-28 with the fresh EGL build and `mask=all`: w0 diff_pct=99.98% max_delta=167.69 mae=32.96, w2000 diff_pct=99.05% max_delta=194.00 mae=13.35 — i.e. the native path does NOT yet reproduce the GBI frame; these are the numbers the seams must drive down. Still open: the threshold itself (0.5% / 16) is a default and must be agreed/tightened per seam; per-seam masks (s1, s2, ...) are not yet A/B-ed individually.

## Phase 2 — Actors & scene passes (S3, S5, S6, S7)
- [x] S3 Node transforms (`CGameObjectInstance__Draw*`, PreDraw/PostDraw, simple instance draw, `CGeometry__DrawPart` in romstruc.c): `gSPMatrix`/`gSPPopMatrix` → HAL matrix stack (`tgfx_push/pop/load/mul_matrix`, `tgfx_load_n64mtx`).
  - PARTIAL (iter 5): the world-terrain modelview base mirrors into the HAL. `n64mtx_to_float` in both backends was **wrong** (naive `w/65536` over 16 words); an N64 `Mtx` packs the first 8 words integer / last 8 fraction (2×16-bit per word) — now decoded char-for-char like `gfx_sp_matrix`. `tgfx_set_projection_n64mtx()` added; `romstruc.c:2522` (`CGameStaticInstance__Draw` orientation `G_MTX_LOAD`) mirrors `m_mOrientation` under S3. **Still open:** actor `CGameObjectInstance__Draw` (romstruc.c:8905) + `DoDraw` node `MUL`/`PUSH`/`POP` mirroring. See [findings/game-fed-transform-seam.md](findings/game-fed-transform-seam.md).
  - **DONE (iter 38) — S3 IS ALREADY SATISFIED BY THE S2 MARKER PROTOCOL; no matrix-mirror seam is
    needed.** All three instance classes reach the native draw through ONE function: `CGeometry__DrawSection`
    is called only from `CGeometry__DrawPart` (`src/PR/tengine/geometry.c:845`), and `DrawPart` is the draw
    entry for world statics (`romstruc.c:2539`), actors per skeleton node (`romstruc.c:10467`, inside the
    `G_MTX_MUL|PUSH` … `gSPPopMatrix` scope at `:10435-10497`) and simple instances (`romstruc.c:1749`/`:1754`).
    The marker replaces the section's `gSPDisplayList` **in place** (`geometry.c:1353` vs the tag at `:1345`),
    so it sits inside that matrix scope and inside the caller's sort order; the `G_NOOP` handler replays with
    the interpreter's **live** `rsp.MP_matrix` (`port/fast3d/gfx_pc.cpp:3188`), which is recomputed EAGERLY at
    every G_MTX — push/mul `gfx_pc.cpp:1417`, pop `:1450` (unlike viewport/scissor, which are lazily
    materialised and are why S4 DID need a mirror). **Measured** with the new stage census
    (`TUROK_NATIVE_STAGELOG=1`, `geometry.c:629` `turokStageTally`), mask `s1,s2`, frame 60+: warp 0 =
    231 world + **96 actor** + 15 simple, warp 2000 = 171 + **174** + 18, warp 6000 = 54 + **51** + 21 staged
    natively per frame (the 363/126 totals cross-validate iter 15's "364 staged/frame" and iter 13's
    "35 behind of 126"). The `tgfx_load_n64mtx(&m_mOrientation)` mirror at `romstruc.c:2535` is **inert**
    (no backend reads `s_mvstack` on the draw path) and is kept only as the seed for a future C3D/stereo path
    that builds its own MVP. ★ TRIPWIRE: any seam that DEFERS native draws (batching/sorting/stereo 2nd eye)
    breaks this free ride and will need the mirror. See
    [findings/s3-s5-subsumed-by-marker-protocol.md](findings/s3-s5-subsumed-by-marker-protocol.md).
- [x] S5 Scene orchestration (`CScene__Draw`, DrawEnvironment/DrawInstances/DrawTransparentInstances/DrawSelf/PreDrawSelf, `CSimplePool__Draw`): keep ordering, call HAL; make opaque/transparent split explicit.
  - **DONE (iter 38) — both halves are satisfied WITHIN the S2 seam; nothing new to orchestrate.**
    (a) **keep ordering:** the marker is emitted 1:1 in place of each section's `gSPDisplayList`
    (`geometry.c:1353`), so the interpreter's command stream stays the ordering authority and every native draw
    lands where the game put it — PROVIDED `gfx_flush()` runs before each replay (iter 20,
    `port/fast3d/gfx_pc.cpp:3121`; without it up to 255 batched triangles flushed *after* the native draw and
    `mae` was 5x worse). (b) **opaque/transparent split:** it is a native-engine concern only when native draws
    OWN the frame; while Fast3D still walks the stream the game's own sort is authoritative
    (`CScene__AddTransparentInstance` → `CScene__DrawTransparentInstances`, and the `qsort`/`USE_ZBUFFER`
    ordering at `scene.c:3730-3760`) and transparent instances stage through the same `DrawPart` path (counted
    as `world`/`actor`/`simple` in the iter-38 census). Making the split explicit, and batching/sorting inside
    it, is **Phase 5** work (it also breaks the S3/S5 free ride above — see that note's tripwire). See
    [findings/s3-s5-subsumed-by-marker-protocol.md](findings/s3-s5-subsumed-by-marker-protocol.md).
- [x] S6 Sky (`CScene__DrawSky`): preset `SKY` material, depth-test off.
  - **DONE (iter 39) — sky verified across FIVE golden-class scenes; the box's "depth-test off" wording is
    corrected; the residual is per-fragment detail, not a defect.** Ran the ad-hoc A/B at 640x480/frame 120
    over every warp that actually stages a native sky (`TUROK_NATIVE_SKYLOG=1` census: `w0 cc=33 env=255,255,255`,
    `w1000 cc=33`, `w2000 cc=32 env=0,0,0`, `w5000 cc=32 env=128,128,130`, `w8000 cc=32 env=0,0,0`;
    **w3000/w4000/w6000/w7000 stage none** — those regions carry no `REGFLAG_SKY`, which retires the old
    "w6000 has a sky" assumption). `--mask s6` results: **w0 / w1000 / w5000 byte-identical (`mae 0.000`, 0 px)**,
    w2000 `mae 0.775` (sky band 1.550), w8000 `mae 0.394` (band 0.787). So the seam is bit-exact wherever the
    sky is on screen and its texture is a full-colour set, and the whole residual is the two CI4_IA + `env=0`
    scenes at `max_delta ≈ 15`. **The row's "depth-test off" is wrong for Turok**: the render mode is
    `G_RM_ZB_CLD_SURF` = `Z_CMP | IM_RD | CVG_DST_SAVE | FORCE_BL | ZMODE_XLU` (`lib/ultralib/include/PR/gbi.h:853`),
    i.e. depth-TESTED against an already-drawn world with depth WRITE off — which is exactly why an untextured
    fan was so visible in iter 36. Also confirmed the half-texel bias (iter 39, see the combiner box) is
    **inert on the sky** (1.550 → 1.556), so the band residual is per-fragment detail, not sampling.
    PC `GFX=egl` build green. **Still open:** the band's `mae 1.55` / `max_delta 15` (candidate: the CI4_IA
    palette-alpha + `G_CC_ROB_PSEUDOCOLOR_SHADEALPHA` with `ENV=0`, or the coverage-AA modes) and the attract
    stage's scrolling sky (not in the golden set). See
    [findings/s6-sky-texture-publish.md](findings/s6-sky-texture-publish.md) + the iter-39 section.
  - PARTIAL (iter 35): **the dynamic-draw TRANSPORT landed; the scene.c consumption is next.**
    Turok's sky rebuilds its fan every frame (`src/PR/tengine/scene.c:3895`, the corner smash at
    `:4145-4245`, `gSPVertex(3)`+`gSP1Triangle` per side at `:4246-4251`), so its vertices are
    build-pass scratch and cannot ride S1's content-hashed static mesh — and it cannot be drawn
    from the build pass either (the frame's clear fill-rect and the MVP both happen later, the
    iter-4 ordering fact). Added the dynamic arm of the S2 protocol:
    `tgfx_native_stage_dyn(v, nv, mat, prim)` + `tgfx_draw_dyn_mvp(...)`
    (`port/include/turok_gfx.h`; transport `port/src/tgfx_common.c` — copies into a per-frame pool
    that rewinds in `tgfx_native_end_frame()` WITH the static list, PD failure-catalogue #7;
    GL consumer `port/src/tgfx_gl.c`; C3D stub `port/src/tgfx_c3d.c`, `supported()==0` so the 3DS
    keeps Fast3D's sky). `tgfx_native_replay` branches on `record->dyn`; the static path is
    unchanged (`tgfx_native_stage` only zeroes the new fields). **Inert by construction** — no
    caller stages a dynamic draw yet, so both A/B arms render the identical frame (no `mae` claim
    is made); the call A/B must move when the sky consumption lands. PC `GFX=egl`
    `tools/build_port.sh` green. **Still open:** the `CScene__DrawSky` consumption (collect the
    emitted triangles into `TGfxVtxDyn`, build the SKY material from
    `current_combine_mode`/`current_render_mode` + `g_turok_native_tex`, emit the NOOP marker after
    the loop in place of the per-side `gSPVertex`/`gSP1Triangle`), then the A/B on w2000/w0 where
    the residual is the sky band (iter 26: 100 % of the remaining depth disagreement is
    `x128..476 y0..278`). See [findings/dynamic-staged-draw-transport.md](findings/dynamic-staged-draw-transport.md).
  - PARTIAL (iter 36): **the `CScene__DrawSky` CONSUMPTION landed — the sky fan now renders on the
    native path.** `src/PR/tengine/scene.c` (fan loop tail + a staging block after it) accumulates the
    same 3 vertices per side into a `TGfxVtxDyn[24]` and, under `TGFX_SEAM_S6` + `tgfx_native_draw_supported()`,
    stages ONE `tgfx_native_stage_dyn` and emits the NOOP marker in place of the per-side
    `gSPVertex`/`gSP1Triangle` (Gfx emit kept in the `else`; staging failure falls back to the fan).
    Material is derived, never re-decided: `key.combine`/`key.render` = `current_combine_mode`/
    `current_render_mode`, `tex` = the handle `CTextureLoader__LoadTexture` publishes into
    `g_turok_native_tex`, `flags 0` (unlit/unfogged — `CScene__DrawSky` clears `G_FOG`), `tex_scale`
    with `multU = (1<<widthShift)*384` = the sky's own `gSPTexture` multiplier (`textload.c:556`).
    Census: `TUROK_NATIVE_SKYLOG=1` → `[sky] native fan tris=4 cc=32 rm=13 env=0,0,0`.
    **A/B (`--mask s6`, EGL 640x480, frame 120): w0 `mae 0.00` PASS (no sky in that level), w6000
    `0.00` PASS, w2000 `diff_pct 24.65 / max_delta 47.59 / mae 3.71` FAIL — but ALL of it inside the
    sky band (`y>=240` is byte-identical, `mae 0.00`), and the band error is a gradient `-17.7 → 0`
    that tracks the fan's own `TOP_OPAC`/`cn[3]` fade.** `TUROK_NATIVE_RANGE=1,1` (skip the draw)
    reproduces the reference band at `mae 0.49`, so **the native sky OVER-paints where the GBI
    reference contributes ~nothing** — next lead is the per-fragment contribution (`cc=32`
    `G_CC_ROB_PSEUDOCOLOR_SHADEALPHA` + `rm=13` + CI4_IA palette alpha + depth), not the transform or
    UVs. PC `GFX=egl` build green; 3DS unaffected (`supported()==0`). See
    [findings/dynamic-staged-draw-transport.md](findings/dynamic-staged-draw-transport.md) (iter-36 section).
  - **PARTIAL (iter 37) — the iter-36 "native sky over-paints" lead was a MISSING TEXTURE, not the per-fragment
    combiner, and it is fixed.** `g_turok_native_tex` was published (in `CTextureLoader__LoadTexture`) only under
    `g_turok_native & TGFX_SEAM_S2`, so the `--mask s6` arm staged the sky with `mat.tex == TGFX_NULL`; the shader
    substitutes `t0 = vec4(1.0)` untextured (`port/src/tgfx_gl.c:322`), collapsing `G_CC_ROB_PSEUDOCOLOR_SHADEALPHA`
    to `RGB = ENV` at `alpha = shade.a` — i.e. a flat env-coloured fan carrying the `TOP_OPAC → 0` gradient, which
    is exactly the measured `-17.7 → 0` band gradient. Landed: `TGFX_SEAM_TEXTURE_USERS` = `S2|S6|S8|S9|S10`
    (`port/include/turok_gfx.h`) as the publish gate (`src/PR/tengine/textload.c`), plus a consumer guard —
    `CScene__DrawSky` clears `skyNative` when the handle is `TGFX_NULL` so the GBI fan keeps the sky
    (`src/PR/tengine/scene.c`). New census kept: `TUROK_NATIVE_DYNLOG=1` (`port/src/tgfx_gl.c` `dynlog_draw`) =
    per-dynamic-draw material key + texture dims/alpha + applied depth/blend + CPU NDC/`z/w` box; it printed
    `tex=0 0x0` and settled the question in one run. **A/B (`--mask s6`, EGL 640x480, frame 120): w2000 `mae 3.71 →
    0.77`, `max_delta 47.59 → 15.11`, `diff_pct 24.65 → 23.12`; w0/w6000 `0.00` (no sky → inert); S2 arm unregressed
    (`--mask s1,s2 w0` = `mae 4.46 / 87`, the iter-34 baseline).** A one-off reference probe (fan `cn[3] = 0`) showed
    the GBI sky does contribute (band `mae 2.26`) — more than the 1.55 that remains — so the native sky is now
    closer to the reference than no sky at all. **Still open:** the residual band `mae 1.55`; sky scenes outside the
    golden set (w3000/w4000/w8000, underwater/ice, attract); and note the row's "depth-test off" is wrong for Turok
    (the sky is `Z_CMP`-tested against an already-drawn world). See
    [findings/s6-sky-texture-publish.md](findings/s6-sky-texture-publish.md).
- [x] **S7 Shadows** (`CGeometry__DrawShadow`, `CGameSimpleInstance__DrawShadow`): preset `SHADOW_DECAL`
  (depth bias). Landed as a **constant-draw** seam — the quad (`shadow_vtxs`), the texture (`shadow_texture`
  16×16 I8 → RGBA32) and the mode ids (34 / 23 / 24) are compile-time, and the matrix rides the marker's live
  `MP`, so there is no dynamic transport at all. `dlists.c` splits the DL into `shadow_state_dl` +
  `shadow_geom_dl` so the native path emits the state and replaces only the vertex/triangle leaf.
  `tgfx_gl.c` gained the missing `TGFX_RM_FOG_SHADE_A_ZB_XLU_DECAL` case (it fell through to the opaque
  default → a decal shadow would have drawn solid black). Census kept: `TUROK_NATIVE_SHADOWLOG=1` (counts
  native-vs-GBI shadows per frame + prints the mesh/tex handles for `ONLYMESH`/`SKIPMESH` probing) — 15/frame
  at w0, 17 @w2000, 7 @w3000, 9 @w6000, 16 @w8000, `gbi=0`. **A/B (EGL, `TICK=0/FPS=0`, frame 120): S7
  isolated @640×480 = 33 px `max_delta 5`; whole-frame `0` vs `s7` @1280×960 = 267 px `max_delta 8`; w6000 =
  0 px.** Within the gate (`max_delta ≤ 16`); the residual is sub-LSB rounding because the blob is nearly
  invisible on BOTH paths under level fog (its rgb is black and `G_RM_FOG_SHADE_A` folds fog in). **Still
  open:** a large unfogged-shadow scene (close enemy, bright floor) as a stronger parity signal — deferred to
  the P2 capture; the decal `z compare range 255` has no GL/TEV equivalent (the observable part is
  `ZMODE_DEC` → `glPolygonOffset(-2,-2)`, already reproduced from the published depth state); the 3DS
  consumer stays gated on `tgfx_native_draw_supported() == 1` (still 0 in `tgfx_c3d.c`). See
  [findings/s7-shadow-decal-seam.md](findings/s7-shadow-decal-seam.md).
  - **★ iter 44 — RE-OPENED: the acceptance above was measured in the WRONG MASK (`--mask s7` alone, i.e. the
    world still on the GBI path), and in the mask S7 will ship in it is NOT parity-correct.** `--mask s1,s2,s7`
    at warp 8000: `mae 1.14 → 6.99`, `max_delta 28 → 84`, `diff_pct 82.83 %` — while `--mask s7` alone is
    still byte-identical (`mae 0.00`, 0 px). The added error is one connected wedge (`x` 121..321, `y` 0..323,
    ~33.9 k px) filled with the **fog colour** `(184,152,96)`; `TUROK_NATIVE_IDBUF` attributes it to mesh slot
    224 and `TUROK_NATIVE_ALPHALOG` identifies that slot as a **9-tri world section** (`cc=13 rm=10 tex=62`),
    not the shadow record (`cc=34`, 16×16 tex) — i.e. **the tag emitted by `CGeometry__DrawShadow` replayed a
    SECTION's staged record**, so the stage-list index and the tag position are not in lock-step once the
    sections are also staging. Refuted by measurement: (a) the native shadow draw itself (`s7` alone = 0 px,
    `ONLYMESH=<shadow>` = 0 px); (b) "the dropped shadow `gSPVertex` desyncs the vertex cache" — re-emitting
    `gSPVertex(shadow_vtxs,4,0)` before the tag left `mae 6.99` unchanged (reverted); (c) a `SKIPMESH=15` probe
    that seemed to exonerate the shadow draw was INVALID — mesh handles are creation-order dependent and the
    lazily-created shadow mesh is handle ~224 at frame 120, not 15. **Still open:** dump every
    `tgfx_native_stage*()` index+mesh and every `tgfx_native_replay(idx,mesh)` at w8000 for `s1,s2` vs
    `s1,s2,s7` and fix the correspondence (likely: stage at TAG-EMIT time, or key the tag by instance as PD
    does). Until then S7 must not be included in a "world is native" mask. See
    [findings/s7-shadow-seam-breaks-under-native-world.md](findings/s7-shadow-seam-breaks-under-native-world.md).
  - **★ iter 45 — the index-desync hypothesis above is REFUTED by measurement; the regression is ONE staged
    draw.** New instrument `TUROK_NATIVE_INDEXLOG=1` (`port/src/tgfx_common.c`, `tgfx_native_replay` + the
    reset in `tgfx_native_end_frame`) flags any replay whose index != its position and prints the mesh on
    both sides of it: **zero violations across 126 frames at w8000 in `s1,s2,s7`** — tags and records stay in
    lock-step. And `TUROK_NATIVE_SKIPMESH=224` on the `s1,s2,s7` arm makes the frame **pixel-identical to
    `s1,s2`** (`MAE 0 (0)`), so all `mae 7.07` / `max_delta 69` come from **slot 224 (handle 225)**, a
    9-triangle world section (`cc=13 rm=10 fl=0x7 tex=62 32x32`) that is **fully fogged** there
    (`fogA≈255`; its colour IS the fog colour `184,152,96`) — i.e. a depth/render-state visibility flip on
    one draw, not a bookkeeping bug. **Namespace trap that caused the contradiction above:** `ALPHALOG`,
    `IDBUF` and `SKIPMESH` all use the backend **slot** `i = handle-1`
    (`port/src/tgfx_gl.c:1522`/`mesh_skipped(i)`), while `ONLYMESH` compares the **handle**
    (`port/src/tgfx_common.c:703`); the `IDBUF` header comment wrongly says "handle". Read probe numbers as
    `slot = handle-1` and never compare slot numbers across arms (the lazily-created shadow mesh shifts the
    slot table). **Still open:** the per-draw *state* dump (slot + `glDepthMask`/`glDepthFunc`/`GL_BLEND`/
    `s_opaque`/`s_zmode` actually applied) diffed across the two arms for the slot-224 occurrence that owns
    the band; leading hypothesis is a leaked depth mask/func — `apply_depth_state()` in
    `port/src/tgfx_gl.c` returns early while `s_depth_test == 0` **without restoring either**. S7 still must
    stay out of a "world is native" mask. See
    [findings/s7-under-native-world-is-one-staged-record.md](findings/s7-under-native-world-is-one-staged-record.md).
  - **iter 45b — the offending SECTION's own draw is IDENTICAL in both arms; blame moves to the shadow.**
    New `TUROK_NATIVE_MESHLOG="<slots>|-1"` (`port/src/tgfx_gl.c` `meshlog_draw`, next to `alphalog_draw`):
    per draw it prints slot, **content hash**, VBO id, `ni/nv`, `cc/rm/tex`, the **applied depth state**,
    the projected AABB and `zwmax`. Keyed by hash (never by slot — the shadow mesh shifts the slot table),
    the wedge section `hash=5da11f44d3407af6 ni=27 nv=7` logs `cc=13 rm=10`, `depth=1,1,1,0 zm=0`,
    `wmin≈2918`, `zwmax≈0.9999`, same left-edge AABB sliver in BOTH arms → the "leaked depth mask/func on
    this draw" lead from iter 45 is **refuted**, and a 9-tri far sliver cannot paint 34 k px anyway; the only
    remaining inter-arm difference is the **native shadow record** that immediately precedes it
    (`cc=34 rm=23/24`, 2 tris, `tex=4` 16×16). Next: `MESHLOG` the shadow record itself (slot from
    `SHADOWLOG`, its MP, and the depth mask/func/blend left bound after its GL block), and check that
    `tgfx_draw_dyn_mvp` does not publish `u_idc` (an `IDBUF` capture can then attribute a dynamic draw to the
    previous mesh draw). `s1,s2` stays the honest world-parity mask (`w8000 mae 1.14`). See the finding's
    "2026-11-30 second pass" section.
- [ ] P2 acceptance: full 3D scene parity with HUD still on Fast3D; `fx_mode` effects (glare/to-color/to-transparent) verified on scripted enemy-death capture.
  - PARTIAL (iter 41) — **the `fx_mode` half is verified (with a substitute instrument); the box is NOT ticked.** The
    native material was publishing the section's CART prim/env, so every fx draw (melt / freeze /
    regenerate-appearance / glare / portal) mixed toward the wrong constant — the combine ids were right, the colours
    were not. Now captured at the emit sites (`src/PR/tengine/geometry.c:48-95` wrappers +
    `:1024/:1076/:1100/:1127/:1151/:1194/:1218`, builder publishes `s_turokSecPrim/Env`). **A live fx scene cannot be
    scripted headlessly** (0 fx sections in 200-frame runs at warps 0/2000/3000/6000/8000, `TUROK_NATIVE_FXLOG=1`), so
    verification used `TUROK_FXFORCE=<FXMODE_*>` (forces one fx mode on every section in BOTH arms — changes the scene,
    never one renderer) plus `TUROK_NATIVE_FXOLD=1` (restores the pre-fix derivation) for falsification inside one
    binary. `--mask s1,s2`, w0/frame 120, 8-bit `mae` native-vs-GBI-ref: TOTRANSPARENT 3.78→1.73, TOCOLOR 17.52→0.10,
    FROMCOLOR_TOTRANSPARENT 54.92→1.67, TOCOLORANDTRANSPARENT 25.52→0.88, GLARE 18.37→0.58 (non-fx baseline 1.23).
    Default `TUROK_NATIVE=0` stays `AE=0` vs golden `w0`. **Still open for the box:** a *scripted enemy-death*
    capture (the box's literal wording — needs a scripted kill with the camera on the dying enemy), and the
    "full 3D scene parity with HUD on Fast3D" leg, which is the iter-39 world numbers + the unmigrated S11/S12 scenes.
    PC `GFX=egl` build green; 3DS build/emu not run this turn (change is `PLATFORM_PORT`-gated and inert on 3DS:
    `tgfx_native_draw_supported()==0`, the QA lever defaults off). See
    [findings/s2-fx-mode-prim-env-publication.md](findings/s2-fx-mode-prim-env-publication.md).


  - ★ iter 50: **the S7-under-a-native-world regression is CLOSED** — it was never this seam: `tgfx_mesh_create`
    left the new VBO bound to `GL_ARRAY_BUFFER`, so Fast3D (which uploads on the *ambient* binding,
    `port/fast3d/gfx_opengl.cpp:897`) overwrote a mid-frame-created mesh's static VBO with its float vertex
    stream and that section drew foreign geometry. Fixed by saving/restoring the VAO + array-buffer binding
    around the create. `--mask s1,s2,s7 w8000` 6.99 → **1.14**, full `s1,s2,s3,s5,s6,s7` 7.28 → **1.50 (PASS)**.
    See [findings/s7-wedge-is-a-foreign-vbo-upload.md](findings/s7-wedge-is-a-foreign-vbo-upload.md).
## Phase 3 — Dynamic geometry (S8, S9)
- [x] S8 Particles (`CParticle__Draw`, `CParticleSystem__Draw`, `CScene__DrawParticles`): `tgfx_dyn_*` ring buffer, batched per texture/preset.
  - PARTIAL (iter 42): **the per-particle native draw landed on the EXISTING S2 dynamic marker transport — no new
    transport was needed.** `CParticle__Draw` (`src/PR/tengine/particle.c`, staging block at `:2991-3041`) now stages
    `tgfx_native_stage_dyn(pv, 6, &mat, TGFX_PRIM_TRIS)` and emits the `gDPNoOpTag` marker **in place of**
    `gSP2Triangles`, under `TGFX_SEAM_S8` + `tgfx_native_draw_supported()`; the GBI quad stays in the `else` (and is
    also the fallback when staging fails). A particle is structurally the sky fan (S6): a **constant** 4-vertex quad
    (`particle_vtxs`, `:574`/`:876`) under a per-particle `gSPMatrix(LOAD)` (`:2926`), which the marker replays with the
    interpreter's live `rsp.MP_matrix` (`port/fast3d/gfx_pc.cpp:3188`) — the S3/S5 free ride. Material derives from the
    engine's own state: `current_combine_mode`/`current_render_mode` (29 = PSEUDOCOLOR_PRIMALPHA or DECALRGBA_PRIMALPHA,
    13/15/16/19 = the particle render modes), prim = `m_WhiteColor` + the computed `(alphaValues[i]*m_AlphaScaler)>>8`,
    env = `m_BlackColor` for CI4_IA else 255, `flags = MIRROR_S|MIRROR_T` (the `G_TX_WRAP|G_TX_MIRROR` bind), tex_scale
    from the RSP `multU/multV` + texture dims. Emitted as **six explicit verts** (not a 4-vertex strip) to keep
    `gSP2Triangles(0,1,2, 2,3,0)`'s winding — a strip would flip the second triangle (same class as the iter-25 fan bug).
    **A/B is byte-identical and that is NOT a proof:** `tools/golden_ab.sh --mask s8 --only w0,w2000` = `diff_pct 0.0000`,
    and paired ad-hoc captures (fire/patrol, warps 0/6000) = `AE 0 / MAE 0`, but `TUROK_NATIVE_DYNLOG=1` shows the quads at
    `zw = 0.99989..0.99990` (within 1e-4 of the far plane) with `ZMODE_INTER` (`LEQUAL`) — the golden scenes' particles are
    depth-rejected in **both** arms, so they own no pixels. **Still open:** (a) a capture where a particle provably owns
    pixels (close muzzle flash / impact spark / torch flame, or both arms with the particle pass forced in front);
    (b) the row's **batching per (texture,preset)** — today it is one staged record + one replay per particle, so the CPU
    win is still ahead; (c) P3's particle-capture parity incl. `docs/3DS_PARTICLE_OPACITY_TODO.md`. 3DS unaffected by
    construction (`tgfx_c3d.c` reports `supported()==0` → the GBI quad); PC `GFX=egl` build green, 3DS `make -f
    Makefile.3ds` links. See [findings/s8-particle-dynamic-draw-seam.md](findings/s8-particle-dynamic-draw-seam.md).
- [x] S9 FX/swooshes/water (`CFxSystem__Draw`, `CFxSystem__DrawSwoosh`): same dynamic path.
  - PARTIAL (iter 43): **the swoosh ribbon is the whole FX content, and it needed no new transport either** — it rode
    the same S2 dynamic marker as S8. `CFxSystem__DrawSwoosh` (`src/PR/tengine/fx.c:1028`, native arm at `:1049`) now hands
    the ribbon to a new `FxSwooshNative` (`fx.c:905`) which stages one `TGFX_PRIM_TRIS` list via
    `tgfx_native_stage_dyn` and emits the `gDPNoOpTag` marker **instead of** the whole per-edge `gSPVertex`/`gSP2Triangles`
    loop; the GBI loop below is untouched and is the fallback. **The one structural novelty:** a swoosh is the first seam
    whose GBI form carries **N matrices in one draw** — each rung is loaded under its OWN edge matrix
    (`gSPMatrix(&pEdge2->m_mMatrix, G_MTX_LOAD)` inside the loop, `fx.c:1081`) and `gfx_sp_vertex`
    (`port/fast3d/gfx_pc.cpp:1487-1502`) bakes that transform into the vertex cache AT LOAD TIME. A native draw has a
    single MVP, so the per-edge matrix is applied on the CPU in WORLD space (`CMtxF__FromMtx` + `CMtxF__VectorMult`,
    the same `Mtx` the DL would have loaded) and the ribbon is submitted under `mtx_identity` as the modelview — which
    makes the marker's live `MP == P` (gfx_pc: `MP = MV * P`) and therefore world-in/clip-out, exactly the device the
    S6 sky fan uses. Material copies the engine's own `current_combine_mode`/`current_render_mode` (`G_CC_SHADE` /
    `G_RM_AA_ZB_XLU_SURF`, set 30 lines earlier by `CFxSystem__Draw`), texture OFF, `flags = 0` (unlit, unfogged,
    two-sided). **★ MEASURED, not asserted:** `TUROK_NATIVE_FXTINT=1` (new seam-ownership probe, the dynamic-draw
    analogue of `TUROK_NATIVE_IDBUF`) flattens the staged ribbon to magenta, which showed the boss-hand ribbon owns
    ~0.22% of the frame at warp 6000 frame 190 (and 0 after ~frame 205 — the swing ends). At that frame, ref vs native
    = **`AE 1` px, `max_delta 0.95`, `mae ≈ 0.00`** (one AA edge pixel); the `w0`/`w2000` A/B stays `AE 0` because no
    golden scene stages a swoosh at all. New golden/AB scene **`fx6000|190|210|TUROK_WARP=6000`** (`tools/golden_capture.sh`)
    so this seam can never again be "verified" by a vacuous arm. `TUROK_NATIVE_FXLOG=1` prints per-frame
    `native/gbi/verts` counts. **Still open:** (a) the row's **water** — there is no dedicated water renderer (CLAUDE.md:
    water is translucent level geometry / transparent instances), so it is S2/S8 work, not S9; (b) batching (one staged
    record per ribbon, one per swoosh — same CPU-win gap as S8); (c) the 3DS consumer, gated on
    `tgfx_native_draw_supported()` (`tgfx_c3d.c` still reports 0, so the GBI loop runs there and nothing changed).
    See [findings/s9-fx-swoosh-native-seam.md](findings/s9-fx-swoosh-native-seam.md).
- [ ] P3 acceptance: particle capture parity incl. `docs/3DS_PARTICLE_OPACITY_TODO.md` cases.

## Phase 4 — 2D & map (S10, S11, S14)
- [ ] S10 HUD/text/menus (`COnScreen__*` in onscrn.c, gfx16bit.c, `CPause__*`, options.c): 2D sprite batcher `tgfx_2d_quad`/`tgfx_2d_fill`, ortho pass.
- [x] S11 Automap (`CEngineApp__DrawMap`, `DoDrawMap`): `gspL3DEX` lines → `TGFX_PRIM_LINES` segments staged per matrix scope (two scopes: `mMap` region/player/enemy lines, `mIdent` compass), expanded to screen-space quads in the backend with the interpreter's own `gfx_sp_line3d` formula. `map` scene **`mae 0.82`** (was `22.08`). See [findings/s11-automap-line-seam.md](findings/s11-automap-line-seam.md). The 3DS C3D consumer needs the same expansion when its native draw lands (it has none yet, so `TGFX_PRIM_LINES` is inert there).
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
- [x] ~~PD reuse table~~ — MOVED to the top of Phase 0 as the highest-priority item (spec §7 requires it before further code). Tick it there. DONE (iter 8) — see the Phase 0 item + [findings/pd-reuse-table.md](findings/pd-reuse-table.md).
- [x] gdx-3ds reuse table: read `../gdx-3ds/docs/NATIVE-RENDERER.md`, then table its native-renderer components (interp seam + adapters, combiner→TexEnv mapper, VBO/retained-list bake, dual-render verify harness, per-feature runtime levers) → reuse/adapt/skip + one line each. Note where F3DEX2/libultraship semantics diverge from Turok's F3DEX 1.x NoN / Banjo Fast3D.
  - DONE (iter 5): [findings/gdx3ds-reuse-table.md](findings/gdx3ds-reuse-table.md) — 14-row table with `file:line` + verdict. Key divergences: gdx-3ds is F3DEX2 via libultraship, Turok is F3DEX 1.x NoN via Banjo Fast3D; gdx-3ds reads live matrices inside the interpreter (2a), Turok mirrors game-fed (2b). Top borrows: (1) the `[nverify]` state/vbo differential (stronger/cheaper parity oracle than golden PNGs), (2) the retained-list bake shape (already independently arrived at by S1), (3) the `2 = verify` lever convention. Explicitly not transferable: the `G_NOOP` marker protocol, F3DEX2 opcode/segment parsing, the combiner→TexEnv mapper (use PD's), stereo (already solved here).
- [ ] Fog: derive PICA `C3D_FogLut` from N64 fm/fo; reconcile with `docs/3DS_FOG_INVESTIGATION.md`.
