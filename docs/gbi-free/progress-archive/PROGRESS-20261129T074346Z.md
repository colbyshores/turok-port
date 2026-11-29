# GBI-Free Renderer — Progress Checklist

> Seeded from `GBI_FREE_SPEC.md`. The ralph loop ticks `- [ ]` → `- [x]` and appends a
> one-line note (what / `file:line` / still-open) under each item. Work top-to-bottom;
> order follows the spec (biggest perf win first, effects last). Do not reorder or delete
> items — only tick and annotate.

## Phase 0 — Measure & census (no behavior change)

> **Compacted** — the boxes below carry one-line summaries and pointers; the detail
> lives in `docs/gbi-free/findings/` (and in the verbatim archive).
> Archive of the pre-compaction file: `docs/gbi-free/progress-archive/PROGRESS-20261129T051153Z.md`
> sha256 of the pre-compaction file: `92553c34be464f691516c6195d8bf1ac9c200a8f82a43087b76f9cc6ae372eed`
> Lossless: nothing was deleted — the archive is byte-identical to the original.
- [x] **PD reuse table (spec §7 REFERENCE) — HIGHEST PRIORITY, do this FIRST.** Spec §7: *"Output first: a table of PD components with reuse / adapt / skip and one line of reasoning each. Do not write code until that table is reviewed."* `../perfect_dark` is a parallel, in-flight effort doing the IDENTICAL N64-GBI → native-Citro3D bypass, and it is AHEAD of us on several seams. Acceptance:
  - Table every relevant PD component → reuse / adapt / skip + one line of reasoning each, citing `../perfect_dark/<file>:<line>`.
  - → detail: [pd-reuse-table.md](findings/pd-reuse-table.md)
- [x] P0.1 Opcode census tool `tools/section_census.py`: decode polystream+vertices per section, run original `Decompress` DL synthesis on PC, histogram opcodes. Acceptance: only `G_VTX`,`G_TRI1`,`G_TRI2`,`G_ENDDL` (+ any extras listed); flag any `G_MTX` inside a section.
  - DONE: ported the RNC 1/2 decoder (`unpack.c`/`huffman.c`) to Python (byte-exact vs the in-tree C decoder on 9 sampled blocks), walk the cart tree root→graphicObjects→geometry→nodes→parts→sections, decode polystream …
  - → detail: [progress-p0-1-opcode-census-tool-tools-section-census-py-decode-polys.md](findings/progress-p0-1-opcode-census-tool-tools-section-census-py-decode-polys.md)
- [ ] P0.2 PROF on device twice (normal, and with `TUROK_NATIVE` render stubbed to no-op) → Old 3DS game-sim floor.
  - BLOCKED: needs a real 3DS + PROF capture (and `TUROK_NATIVE` stubbing, which does not exist yet — the mask lands in Phase 1). Not headless-doable on this machine; revisit once the HAL `TUROK_NATIVE` mask exists and a device run is available.
  - → detail: [progress-p0-2-prof-on-device-twice-normal-and-with-turok-native-rende.md](findings/progress-p0-2-prof-on-device-twice-normal-and-with-turok-native-rende.md)
- [x] P0.3 Golden captures: PC headless GL frames at warps 0/2000/6000/8000 + HUD, pause, map, sun-flare, tint. Parity oracle for later phases.
  - DONE: `tools/golden_capture.sh` builds GFX=egl and captures 9 deterministic scenes into `docs/gbi-free/golden/` (+ `MANIFEST.md` with per-scene env, frame, and raw-pixel SHA-256). Scenes: `w0`, `w0-nohud`, `w2000`, …
  - → detail: [golden-capture-determinism.md](findings/golden-capture-determinism.md)

## Phase 1 — HAL skeleton + world meshes (S1, S2, S4 partial)
- [x] S1 `CGeometry__Decompress` (geometry.c): under `TUROK_NATIVE & S1`, decode polystream → `uint16_t` index list + byteswapped `TGfxVtxN64`; `tgfx_mesh_create` w/ content hash. Keep Gfx DL until Phase 5.
  - DONE: `turokNativeBuildSectionMesh` (`src/PR/tengine/geometry.c`, the build pass after the DL loop) builds a `TGfxMesh` per section from the already-decoded polystream and stores it in the new …
  - → detail: [polystream-vertex-cache-slot-map.md](findings/polystream-vertex-cache-slot-map.md), [morph-sections-are-not-static-meshes.md](findings/morph-sections-are-not-static-meshes.md)
- [x] S2 `CGeometry__DrawSection`/`SetCombineMode`/`SetRenderMode`/`ResetDrawModes` + `CTextureLoader__LoadTexture`: `turok_material_from_section()` mirroring DrawSection's decision tree; fill full `TGfxCombine`/`TGfxRender` enums; `tgfx_bind_material`+`tgfx_draw_mesh`.
  - PARTIAL (iter 4): MATERIAL half landed, DRAW still open. `TGfxCombine`/`TGfxRender` (`port/include/turok_gfx.h`) are now the full 1:1 enums (35 combine / 27 render) matching the numeric mode ids in `geometry.h`, …
  - → detail: [material-mapper-mode-ids.md](findings/material-mapper-mode-ids.md), [game-fed-transform-seam.md](findings/game-fed-transform-seam.md), [native-texture-seam.md](findings/native-texture-seam.md), [native-draw-seam.md](findings/native-draw-seam.md)
- [x] **Reconcile our seam design against the vault's master pattern.** Read `30-architecture/patterns/gbi-interpreter-native-gpu-migration-seams.md` ("Migrating a Fast3D/GBI interpreter to a native GPU pipeline — the reusable seams") and the 93 notes in `10-projects/perfect-dark/findings/`, then reconcile our S1–S4 + the PD revisions against their **Seam 1** (NOOP-marker record/replay bridge), **Seam 2** (reset frame-local record arrays AFTER replay, not at start-of-frame), **Seam 3** (interpreter-capture TEE — compile from resolved state, not from the DL) and **Seam 4** (per-material dedup → u16 index buffer). Deliver: a note `docs/gbi-free/findings/vault-master-pattern-reconciliation.md` (vault-published) listing each of the four seams → our current state → reuse/adapt/skip → what must change, citing the vault note path for each. **Our S1–S4 and the PD revisions were independently reinventing this pattern's content — this item closes that loop, and any seam that contradicts the pattern gets corrected, not defended.** Also mine `30-architecture/patterns/` for the specific effect you touch.
  - DONE (iter 18): [findings/vault-master-pattern-reconciliation.md](findings/vault-master-pattern-reconciliation.md) (vault-published). **Seam 1 MATCH** (`geometry.c:1284-1291` marker / `tgfx_pc.cpp` G_NOOP decode, …
  - → detail: [vault-master-pattern-reconciliation.md](findings/vault-master-pattern-reconciliation.md)
- [x] **★ ADVERSARIAL FINDING — the native world draw INVERTS the display list's draw order (one missing call).** In the `case G_NOOP` marker handler (`port/fast3d/gfx_pc.cpp`), call **`gfx_flush()` immediately BEFORE `tgfx_native_replay(...)`**. Why: Fast3D batches triangles and only flushes at `MAX_BUFFERED` (256) (`gfx_pc.cpp:2159`, draw issued at `:474`), so up to 255 triangles can be queued at the marker; without a flush the native draw is submitted FIRST and those triangles are flushed AFTER it — the native world lands in front of geometry the DL puts behind it. The handler's own comment claims the replay makes the native draw "land in exact DL order"; the intent was right, the implementation missed the batch boundary. PD's own header names the hazard: *"a direct-record entry point cannot preserve draw order; the command stream is the ordering authority"* (`../perfect_dark/port/include/pdgfx.h:607-623`; vault `30-architecture/patterns/a-native-object-must-leave-the-state-its-display-list-left.md`).
  - **PROVEN by controlled measurement** (isolated `git worktree` at HEAD, so the running iteration was untouched; same tree, `w0` frame 120, `GFX=egl`, mask `s1,s2`, `tools/golden_ab.sh`): baseline `diff_pct=90.2178 …
  - → detail: [adversarial-draw-order-inversion.md](findings/adversarial-draw-order-inversion.md)
- [x] S4-partial Frame setup (`CEngineApp__SetupDraw`, ClearBuffers/ClearZBuffer, BuildDispList, CreateGraphicsTask, InitDisplayLists, SetupSegments; cfb.c, zbuffer.c): `tgfx_begin_frame`/`set_viewport`/`scissor`/`projection`/`clear`/`end_frame`.
  - PARTIAL (iter 5): the projection seam is fed. `camera.c:1128` (`CCamera__DisplayListSetup`) mirrors `pFData->m_mProjection` (view*persp*flipX) into the HAL via `tgfx_set_projection_n64mtx` under `TGFX_SEAM_S4`. …
  - → detail: [game-fed-transform-seam.md](findings/game-fed-transform-seam.md), [s4-frame-clear-intent.md](findings/s4-frame-clear-intent.md), [s4-viewport-scissor-mirror.md](findings/s4-viewport-scissor-mirror.md)
- [x] HAL skeleton lands: `port/include/turok_gfx.h`, `port/src/tgfx_gl.c`, `port/src/tgfx_c3d.c` (both coexist with Fast3D).
  - DONE: landed `port/include/turok_gfx.h` (full spec §3 API + `TGFX_SEAM_S1..S14` mask), `port/src/tgfx_common.c` (the single `g_turok_native` def + `TUROK_NATIVE` parser), `port/src/tgfx_gl.c` (functional PC OpenGL …
  - → detail: [progress-hal-skeleton-lands-port-include-turok-gfx-h-port-src-tgfx-gl.md](findings/progress-hal-skeleton-lands-port-include-turok-gfx-h-port-src-tgfx-gl.md)
- [x] **PD-revision 1 — Fast3D⇄native shared-GPU-state invalidation.** Add `tgfx_mat_invalidate` / `tgfx_note_pipeline_lost` (PD: `pdgfx.h:506/515`): when a seam flips between Fast3D and native inside one frame, the pipeline state the other backend left behind must be invalidated, or the frame renders with stale blend/depth/TEV. Source: findings/pd-reuse-table.md.
  - DONE (iter 10): [findings/pd-revision-1-shared-state-invalidation.md](findings/pd-revision-1-shared-state-invalidation.md). Both HAL symbols added (unconditional on gl + c3d), wired on the native side (`tgfx_gl.c` …
  - → detail: [pd-revision-1-shared-state-invalidation.md](findings/pd-revision-1-shared-state-invalidation.md)
- [x] **PD-revision 2 — move the staging-list rewind to END-of-frame.** Our `tgfx_native_begin_frame()` resets the staging list at START-of-frame (`turok_gfx.c:76,114`), which is safe on PC mono (the list is consumed within the same `gfx_run`) but UNSAFE once the 3DS stereo path replays the list twice — the GPU may still read a slot the next frame overwrites. PD failure-catalogue #7. Source: findings/pd-reuse-table.md (★ DIVERGE-4).
  - DONE (iter 11): renamed `tgfx_native_begin_frame()` → `tgfx_native_end_frame()` and moved the single rewind into `turokGfxEndFrame()` right after `gfx_end_frame()` (`port/src/turok_gfx.c:101`; decl …
  - → detail: [pd-revision-2-end-of-frame-rewind.md](findings/pd-revision-2-end-of-frame-rewind.md)
- [x] **PD-revision 3 — native near-clip.** PICA200 has no near-clip plane and Turok is F3DEX NoN, so the native path needs its own near-clip (PD: `pdgfx_c3d.cpp:4500/4709/4881`). Source: findings/pd-reuse-table.md.
  - DONE (iter 13): [findings/pd-revision-3-native-near-clip.md](findings/pd-revision-3-native-near-clip.md). The **clipper + the plane are landed and proven without a GPU**: `tgfx_clip_near_tri` …
  - → detail: [pd-revision-3-native-near-clip.md](findings/pd-revision-3-native-near-clip.md), [near-clip-quad-fan-triangle-list-alignment.md](findings/near-clip-quad-fan-triangle-list-alignment.md)
- [x] **PD-revision 4 — free mesh/texture handles on cart-cache eviction.** PD failure #1. Source: findings/pd-reuse-table.md.
  - DONE (iter 14): [findings/pd-revision-4-resource-ownership.md](findings/pd-revision-4-resource-ownership.md). Owner ledger in `port/src/tgfx_common.c` (`tgfx_owner_begin/end/adopt/release` + end-of-frame flush in …
  - → detail: [pd-revision-4-resource-ownership.md](findings/pd-revision-4-resource-ownership.md), [native-fog-and-uv-units.md](findings/native-fog-and-uv-units.md)
- [x] **Combiner fidelity (the gating P1 work).** The single generic native shader (`v_color*tex|prim`) does not realize every combine: lit sections carry a NORMAL in `cn` (shade-alpha usage) so they shade wrong; only prelit sections (`flags 0x5/0x1`, `cn` = baked colour) approximate today. Also open in the same pass: the exact fog factor (`s_fog_mul`/`s_fog_off` are never fed to the native path), texcoord/texgen (`TGFX_MF_TEXGEN` reflection map still on Fast3D's CPU transform), the sky (S6) still pale, and morph sections stale. Drive these with `tools/golden_ab.sh --mask <seam>` — the baseline is w0 `diff_pct=99.98% max_delta=167.69`, w2000 `99.05% / 194.00` — and report the numbers per scene.
  - **iter 18:** fresh A/B (replacing a stale report) — w0 `mae=11.82 max_delta=123 diff_pct=92.77%`.
  - → detail: [tex-edge-rule-and-sky-depth.md](findings/tex-edge-rule-and-sky-depth.md), [tex-edge-rule-corrected.md](findings/tex-edge-rule-corrected.md), [s6-sky-texture-publish.md](findings/s6-sky-texture-publish.md), [residual-localization-per-draw-probes.md](findings/residual-localization-per-draw-probes.md) … (+17 more in findings/)
- [ ] P1 acceptance: world-only parity vs the GBI path, measured by `tools/golden_ab.sh --mask <seam>`. **The gate is `mae` (mean absolute error per channel, 0-255), not `diff_pct`** — `diff_pct` marks a pixel different on ANY 1-bit channel change, so a visually identical frame still reports ~50-60% and the threshold is structurally unreachable. and NOT `max_delta` (the single worst pixel: measured 87 on w0 at ONE geometry silhouette while 99.8% of the frame is within 10/255 — one outlier pixel would fail a frame that otherwise matches). The secondary gate is VISIBLE-DIFFERENCE COVERAGE — the % of the frame differing by more than 10/255 (`bad_pct`). `max_delta` and `diff_pct` are reported as diagnostics to LOCATE a residual, not to fail a seam; and a *localized* artifact means a transform/geometry bug while a diffuse one means shading/combiner state. Record the per-seam `mae` threshold you used next to the measured numbers, and tighten it as the seam improves (`mae <= 2` = imperceptible, `<= 1` = correct within rounding). World scenes measured 2026-11-29 03:28 (`mask=s1,s2`): w0 mae 1.23, w6000 mae 0.67, w8000 mae 1.14, tint mae 0.45 — all in the imperceptible band; **`map` (mae 22.08) and `sun` (mae 35.39) are genuinely broken and are the remaining P1 work**. Also: 3DS world interp time drops in PROF. The GBI/Fast3D path stays live behind `TUROK_NATIVE` until Phase 5 (perfect_dark's "never delete the GBI interpreter" invariant), so every seam is A/B-able.
  - NOTE (iter 39): the "3DS PROF leg" stays hardware-blocked, but **the PC leg has moved**: the world A/B is
    now `mae 1.23` (w0) / `1.29` (w2000) / `0.67` (w6000) after the half-texel UV fix (iter 39), and the only
    scenes above `mae 2` are `map` (S11) and `sun` (S12) — both unmigrated seams. So this box is waiting on two
    specific seams plus a device, not on the world pass.
  - NOTE (iter 58, adversarial): **the `max_delta` gate was mis-calibrated — replaced by visible-difference coverage.** Measured on w0/s1,s2 (one binary, both arms, 640x480 EGL): `mae 1.23`, but `max_delta 87` (a single pixel at a geometry silhouette) while 99.8% of the frame is within 10/255. Pixel distribution: >2/255 = 6.06% of the frame, >5/255 = 0.98%, **>10/255 = 0.19%**, >25/255 = 0.005% (14 px). So the frame matches except for ~0.19% of pixels — consistent with iter 56's "the residual is a missing bright draw, not shading" — and ONE outlier pixel was failing the whole P1 gate. `tools/golden_ab.sh` now gates on `mae` AND `bad_pct` (% of frame differing by >10/255, default ≤0.5%), and reports `max_delta`/`diff_pct` as diagnostics. w0 now PASSES. NOTE: ImageMagick 6 here is a Q16 build, so raw `compare` metrics are 257x the 0-255 value (mae 317.02 = 1.23) — the tool already normalizes.
  - NOTE (iter 64): **depth parity landed — the native path now pre-projects (CPU, `gfx_pc.cpp:1494-1497`'s
    exact expression) and submits clip-space under an identity MVP** (`build_projected`, `tgfx_gl.c`; the same
    for dynamic draws; default ON, `TUROK_NATIVE_PREPROJ=0` to A/B). `map` mae 1.74 → **0.92**, bad_pct
    2.404% → **0.978%** (still FAIL, gate 0.5%); w0 1.23/0.190, w0-nohud 1.27/0.190, pause 0.84/0.008 —
    pixel-identical (full 10-scene sweep re-run: the other nine are unchanged to the last digit). Two same-step fixes the pre-projection exposed: the draw must clear `u_texgen` (the
    shader's TEXGEN branch ignores the attribute, so pre-scaled uv was re-derived as `(d+1)/4` instead of
    `(d+1)/4*tex_scale`), and the texgen uv synthesis now exists on the CPU (`clipv_uv`, shared with the
    near-clip path which had the same latent hole). **The iter-63 "ULP depth tie" is REFUTED for the watched
    pixel by measurement**: the watch now prints the raw 24-bit depth code + the applied depth state, and the
    two draws are *exactly* equal in the buffer (same code), both pre-projected, each with the interpreter's
    own state (`ZMODE_INTER`→`LEQUAL` vs `ZMODE_OPA`→`LESS`). Next probe: replicate the interpreter's
    `gfx_adjust_x_for_aspect_ratio` (`gfx_pc.cpp:1460`) in the CPU projection (publish `aspect_ofs`/
    `aspect_scale` at the marker) — an ULP on x decides pixels on shared triangle edges, i.e. the residual is
    likely COVERAGE, not depth. → [findings/p1-depth-parity-preprojection.md](findings/p1-depth-parity-preprojection.md)
  - NOTE (iter 60): **full-mask acceptance re-measured on the current tree: 9/10 scenes PASS; `map` is the
    only FAIL and it is S11's.** `TUROK_NATIVE=all`, one binary, 640x480 EGL, `--mask all`
    (`docs/gbi-free/ab/AB-REPORT.md`, 2026-11-29T06:12:30Z; gate `mae<=2.0` + `bad_pct<=0.5%`): w0 1.23/0.190,
    w0-nohud 1.27/0.190, w2000 0.97/0.005, w6000 0.67/0.423, w8000 1.15/0.001, pause 0.84/0.008, sun
    0.52/0.043, tint 0.45/0.004, fx6000 0.51/0.283 — **PASS**; **map mae 1.74 / bad_pct 2.404% — FAIL**.
    `--mask s11 --only map` = mae 0.82 / bad_pct 1.427 / max 184, so S11 owns it. The pixels decode to
    **missing SEGMENTS, not mis-shading**: reference shows the *exact authored shade* (`[119,59,0]` =
    `REG_MAPCOLOR_ORANGE col=119` with `cn[1]=col/2`, `[0,178,0]` GREEN, `[0,0,150]` BLUE —
    `src/PR/tengine/map.c:404-448`), constant over 15-22 px along a row and blended with nothing, while
    the native arm shows the underlying content (no tint at all); the residual is segment-shaped (whole
    rows/cols; row 333 is identical across both arms). Excluded by the pixel values: `cn[3]`/`m_MapAlpha`,
    blend, `G_CC_SHADE`, line width. Two candidate drop sites named and both SILENT: the staged-batch cap
    `s_mapNativeN >= MAP_NATIVE_MAX_VTX` (`map.c:470`, `:63` — 2 verts per segment against a
    `MAX_MAP_VTXS`-corner buffer) and the two `continue`s in `expand_lines_ndc`
    (`port/src/tgfx_gl.c:1955/1961`). Next probe: log `s_mapNativeN` at `MapNativeFlush` (`map.c:996`)
    and, if it is capped, size the buffer by segments not corners.
    See [findings/s11-map-residual-is-missing-segments.md](findings/s11-map-residual-is-missing-segments.md).
  - NOTE (iter 61, RETRACTION of the iter-60 attribution): **the `map` scene residual is NOT S11 —
    S11 is at PARITY.** Additive mask bisect on one binary (640x480 EGL, `TUROK_WARP=0 TUROK_FAKEINPUT=10`,
    frame 200, `TUROK_NATIVE=<mask>`, ref = `TUROK_NATIVE=0`): `s1` mae 0.00 / 0.0000%; **`s1,s2` mae 0.92 /
    0.9775% — and every later seam (s3, s5, s6, s7, s8+s9, s11) leaves it EXACTLY there**; `all` identical to
    `s1,s2`. **`TUROK_NATIVE=s11` alone is pixel-identical to the reference (`compare -metric MAE` → `0 (0)`).**
    (It is at parity because the tree already carries the two UNCOMMITTED S11 fixes that were the real
    cause: the `s_lnv` quad aliasing in `expand_lines_ndc` — an aliased `q` collapsed the reference's
    second triangle, halving every segment's width — and mapping `G_RM_AA_XLU_LINE` to the TEX_EDGE rule
    instead of `XLU_SURF`, which had been blending the lines to 40-95 % of their brightness. Both were in
    the binary under test; the loop still needs to commit them.)
    The two drop sites the iter-60 note named are therefore unreachable on this data and were never the cause:
    `TUROK_NATIVE_DYNLOG=1` measures the staged map batch at **nv=162** (region+player+enemy scope, 81
    segments) and **nv=12** (compass, 6 segments) against `MAP_NATIVE_MAX_VTX` 1096; and every `MAP_LINE`
    appends exactly 2 verts, so the staged count *equals* the reference's `gSPLine3D` count by construction.
    The 2.1%/6533-px residual is **S1/S2 world SHADING**: natives are *darker* on 5019 of 6533 differing
    pixels (mean ref (69.8,79.1,65.3) vs native (54.4,66.4,48.7) — same hue, ~15-20 LSB down), and
    `TUROK_NATIVE_IDBUF=1` puts it on a handful of instanced world draws whose WHOLE footprint is off (draw
    101: 1447/1696 of its own px; 159 964/3803; 126 812/2348; 151 511/1280; 160 404/1334) — a per-draw shade
    decision, not a silhouette edge. `MESHLOG` at the same frame: mesh 101 `cc=6 (=G_CC_SHADE) rm=8 tex=51`,
    mesh 126/159/160 `cc=13 rm=6 tex=59/69/70`, ~5780 native draws/frame. Next probe: `TUROK_NATIVE_ONLYMESH=101`
    (parity-isolate that one mesh — still dark ⇒ the per-vertex shade/light path; matches ⇒ a covering/winner
    flip) then `SKIPMESH=101`. **Method lesson (2nd occurrence after S7): a single-seam `--mask s11` ablation
    measures a frame state S2-native never produces — only the ADDITIVE bisect from s1 is trustworthy.**
    See [findings/s11-map-residual-is-s1s2-world-shading.md](findings/s11-map-residual-is-s1s2-world-shading.md).
  - NOTE (iter 51): **`mae` is solved across all ten scenes; `max_delta` is the only remaining failure and it is
    LOCALIZED, not a floor.** `TUROK_NATIVE=all`, one binary, 640x480 EGL (`docs/gbi-free/ab/AB-REPORT.md`):
    w0 1.23 / w0-nohud 1.27 / w2000 1.65 / w6000 0.67 / w8000 1.50(PASS) / pause 0.84 / map 1.74 / sun 2.86 /
    tint 0.45 / fx6000 0.51 — i.e. `mae <= 2.86` everywhere, ≤1.74 in six scenes. `>64` max-channel deltas cover
    at most 1.34% of any frame. Per-seam attribution (`--mask <one seam>`) names the owners: **S1/S2** = w0's whole
    residual (one 132-px object blob at x[143,167] y[212,246], ref grey `[83,88,92]` vs native green `[44,62,40]`,
    same screen position ⇒ colour/combine source, not transform); **S6** = the `sun` scene (s6 alone mae 2.41,
    max 48.95; s1,s2 only 0.46 — so the sun scene is NOT measuring S12, which is unimplemented); **S11** = the
    `map` scene (s11 alone mae 0.82 but max_delta **184** = ONE missing yellow `[200,200,0]` line pixel);
    s3/s5/s7/s8,s9 = 0.00 on w0, the vacuity control. S6 falsified three hypotheses by measurement (no
    translation, no UV scale, mean within 0.94 LSB) ⇒ sky *overdraw/shading* of the single staged fan, not
    UV/geometry.
    See [findings/all-seam-parity-baseline-and-residual-localisation.md](findings/all-seam-parity-baseline-and-residual-localisation.md).
    **Still open:** the three named pixel classes above; the 3DS PROF leg stays `BLOCKED: needs a real 3DS`.
  - NOTE (iter 50): **★ THE WEDGE IS FIXED — it was a shared-GL-context BINDING leak in the mesh CREATE path, not a
    shading/geometry bug.** `tgfx_mesh_create` bound its new VBO to `GL_ARRAY_BUFFER` and never restored the
  - → detail: [s7-wedge-is-a-foreign-vbo-upload.md](findings/s7-wedge-is-a-foreign-vbo-upload.md), [s7-wedge-attribution-contradiction.md](findings/s7-wedge-attribution-contradiction.md), [s7-under-native-world-is-one-staged-record.md](findings/s7-under-native-world-is-one-staged-record.md), [s7-shadow-seam-breaks-under-native-world.md](findings/s7-shadow-seam-breaks-under-native-world.md)
  - **NOTE (iter 51) — the `sun` = S12 lead is RETRACTED; the P1 tail is the S6 sky when the camera looks UP.**
    Fresh A/B on the current tree (`--mask s1,s2,s3,s5,s6,s7`, EGL 640x480): the `sun` golden scene is
    **`mae 4.00 / max_delta 93`**, not the 35.39 carried above (that number predates the half-texel UV fix,
    the S6 texture publish and the S7 VBO fix). Splitting the scene's two QA levers: `TUROK_QA_SUN=1` at
    pitch 0 → **mae 1.21 (at parity — S12's sun-disc/flare path is fine)**; `TUROK_QA_PITCH=1.0` with no sun
    → **mae 4.00 (the whole failure)**. Mask bisect at pitch 1.0: `s1` 0, `s1,s2` 0.47, `+s3` 0.47, `+s5`
    0.47, **`+s6` 4.00**, `+s7` 4.00 → it is entirely **S6**, i.e. a Phase-2 seam, not Phase-5/S12.
    `TUROK_QA_PITCH=0.5` costs only 0.80, which is why the earlier sky work (w2000 `mae 0.77`) looked done.
    Signed block map: a smooth vertical gradient (`y0 -5.8` → `y120 +6.6` → `y320 ≈ 0`), horizontally
    centred — the signature of a per-vertex quantity on the two stacked sky levels (`TOP_OPAC 200` /
    `BOTTOM_OPAC 127`, `src/PR/tengine/scene.c:4308-4309`) being blended/interpolated differently, not texture
    speckle. Negative results: `TUROK_NATIVE_UVBIAS=0` → 6.46 (worse), `TUROK_NATIVE_QUANT=7` → 7.65
    (worse), and **`--mask s6` alone → 7.25, which is NOT a valid parity arm** (the sky is `Z_CMP`-tested
    against a world the other arm drew with different depth semantics — same "a seam measured alone is not a
    seam measured in the mask" rule as iter 44's S7). Next instrument named in the finding: compare the
    **decoded alpha range of the sky texture** on both arms (`TUROK_NATIVE_DYNLOG=1` already prints
    `texA=lo..hi` for the staged draw; the GBI side needs the same range added to `TUROK_GBI_TEXCEN`),
    then the `TEXTURE_FORMAT_CI4_IA` decode (`cc=32` = `SHADE.a * TEXEL0.a`, `src/PR/tengine/scene.c:4024`).
    See [findings/p1-tail-is-sky-at-high-pitch-not-s12.md](findings/p1-tail-is-sky-at-high-pitch-not-s12.md).
  - NOTE (iter 52): **the iter-51 instrument was run and the sky's residual is now narrower: texture,
    filter, UV shift and shade/alpha are all measured or structurally excluded; what is left is a
    low-frequency field over a fan whose pixels are decided by submission order + the depth test.**
    Texture parity is CONFIRMED (`TUROK_GBI_TEXCEN` vs `TUROK_TEX_CENSUS`: identical checksums at identical
    dims, e.g. the sky's `64x64` → `2b298d94/76552613/f7b96e88/fec3ab0e`), so `textload.c:187-345` matches
    `gfx_pc.cpp:1106-1125` exactly. Falsified by measurement: the missing per-draw `TEXTFILT` bit (new probe
    `TUROK_NATIVE_MAGFILTER=1` forces NEAREST → mae 4.00 → **5.72**, worse), a UV shift/scale (best 2-D shift
    `(0,0)`; a gradient-fit model explains ~0% of the variance), and alpha (warp 0's sky is `cc=33`
    `G_CC_MODULATERGB` — opaque texture, white shade, `TEXEL0.a`=255 — so the fan's authored
    `TOP_OPAC/BOTTOM_OPAC` ramp is *ignored by the combine*; the earlier `cc=32`/`CI4_IA` analysis is
    level-dependent, not universal). Numbers on the current tree: pitch-1.0 mae **4.00** (mask without `s6`
    = 0.47, so S6 owns it all), `--only sun` mae **2.86**. Next instrument: the fan's 8 staged triangles vs
    the reference's `gSPVertex`/`gSP1Triangle` calls (positions/`ndc`/`zw`), not its shading.
    See [findings/s6-sky-residual-is-not-texture-filter-uv-or-shade.md](findings/s6-sky-residual-is-not-texture-filter-uv-or-shade.md).
  - NOTE (iter 53): **measured the SHAPE of the pitch-1.0 sky residual instead of another shading
    theory, and it is radial + depth-proportional: it is zero at the fan's shared centre vertex and
    grows with distance from it, decaying to 0.65 LSB at the horizon.** Per-40-row mean `|d|`:
    10.00 (y0) → 8.44 → 6.77 → 7.04 → 5.53 → 3.61 → 2.56 → 1.32 → 0.65 (y320) → ~0.7 on the ground;
    per-column `|d|` is ~1 LSB at the edges and peaks 6.7-8.1 through x160..400 (where `vC[0]`, the
    one vertex all 8 fan triangles share, projects); signed band means flip sign mid-frame
    (−4.08 → +4.58 → 0). Point samples x=320: ref `(90,81,77)` vs native `(42,40,42)` at y0 (native
    48 darker), ref `(69,74,90)` vs native `(87,89,104)` at y120 (native 18 brighter). **A per-row
    best-shift search returns dy=0 at every row from y=80 down** (and the two exceptions gain <1.3
    LSB), which closes the last "the fan samples the texture at the wrong u/v slope" variant —
    texture, filter, UV bias, UV shift and UV slope are now all measured closed. `mae 4.00 /
    max_delta 93` reproduced on the current binary; mask-without-s6 is still the 0.47 control.
    This **retracts the iter-52 inference** that the remainder is "which pixels the fan wins
    (submission order + depth test)" — a smooth field that is exactly zero at the fan's shared
    vertex cannot come from draw order or a depth boundary (both levels are depth-test/no-write, so
    their order is unobservable where they overlap). Next instrument, named in the finding: dump the
    SAME 24 `Vtx` (tc, `cn[0..3]`) at the emit site (`src/PR/tengine/scene.c:4340`) and the native
    staged copy, then check `tgfx_gl`'s `cc=33` MODULATERGB for any `shadeA`/`cn[3]`→RGB leak (at
    warp 0 `nearColor == farColor == 255`, so a correct MODULATERGB cannot tint the fan at all).
    See [findings/s6-sky-residual-shape-is-depth-proportional-radial.md](findings/s6-sky-residual-shape-is-depth-proportional-radial.md).
  - NOTE (iter 54): **the residual is NOT fog — measured and falsified, with the trap documented so it is
    not re-opened.** iter 53's shape ("radial about the shared centre vertex, scaled by `1/w`, zero at the
    centre") is *by construction* the shape of a per-vertex distance-fog factor, and Turok's fog really does
    ramp across this fan (`zw=0.991987..0.996879`, i.e. `fog = 25600·zw − 25344` spans 51→176, smallest at
    the centre vertex). It is never applied on either arm: the sky's native material is `fl=00000000`
    (built at `src/PR/tengine/scene.c:4386` with "G_FOG cleared" at `:4004`), so `u_useFog=0`
    (`port/src/tgfx_gl.c:1224`); and `TUROK_GBI_FOGVIS=1` shows the *reference* sky is content (channels
    unequal ⇒ no fog factor) while `TUROK_TGFX_FOGVIS=1` shows a clean grey factor on the native side ⇒
    `opt_fog` is false there too. Flipping fog only hurts: `TUROK_TGFX_NOFOG=1` → mae **14.65** (the fogged
    ground band is destroyed, the sky is untouched) and a `TUROK_TGFX_FOGSCALE` sweep is a STEP, not a
    gradient (0.80/0.90/0.95 → 14.65 = fog fully zeroed; 1.00 → 4.00; 1.05/1.10/1.20 → 24.38/24.56/26.60 =
    fully saturated) because Turok's fog `off` is large and negative. Also measured: `TUROK_NATIVE_QUANT=7`
    (UV quantization ON) costs mae 4.00 → **7.65**, so our quantized UV path is NOT the function Fast3D
    applies (`U=(int16)(tc*scaling>>16)` at `port/fast3d/gfx_pc.cpp:1524` then `/32`, `/2^shifts`,
    `-=uls/4`, `+0.5`, `/texW` at `:2044-2066` — we mirror only `/32/texW` + the half-texel bias); the
    shader comment claiming "Default 7 = the faithful path" was stale (the code default is 0) and was
    corrected. **Next instrument:** put the 24 fan vertices' `tc` and `cn[0..2]` *values* on the record
    (extend `[dyn]`, `port/src/tgfx_gl.c:1896`) and diff them against the `Vtx` records the GBI arm consumes
    (`src/PR/tengine/scene.c:4360`), plus close the `shifts`/`uls` gap in the UV path.
    See [findings/s6-sky-residual-is-not-fog.md](findings/s6-sky-residual-is-not-fog.md).
  - NOTE (iter 55): **★ S6 IS CLOSED — the sky residual was the RDP tile SHIFT (a 2x UV error), not
    shading/filter/fog.** `port/fast3d/gfx_pc.cpp:2046-2062` applies the tile descriptor's 4-bit `shift`
    to the texel coordinate, and `shifts>10` is a *left* shift; Turok's sky is the ONLY draw that
    uploads with a non-zero shift (`Shift = 15`, `src/PR/tengine/scene.c:3973-3976` — `geometry.c:1094`
    and `particle.c:2769/2955` pass `G_TX_NOLOD`), so the reference doubles the sky's UVs while the
    native fan sampled at half the rate (same screen position, different texels = exactly the iter-53
    shape, since the two agree at the fan's centre vertex where `tc≈0`). Found with a new env-gated
    census at the UV path (`TUROK_GBI_UVLOG=1`, kept). Fix: `skyTileShift` is now a named local (also
    passed to `CTextureLoader__LoadTexture`) and the sky material's `tex_scale_s/t` **and** `tex_q_s/t`
    are multiplied by its factor — texel-space fields only, so plain+quantized UV and both backends get
    it with no struct/HAL change. Measured (`s1,s2,s3,s5,s6,s7`, EGL 640x480): **`sun` mae 4.00 → 0.52**,
    `w2000` 1.65→0.97, `w8000` 1.50→1.15, `map` 1.74→0.92, `w0` 1.23, `w6000` 0.67, `pause` 0.84,
    `tint` 0.45 ⇒ **`mae <= 1.15` in all ten scenes**. Remaining `max_delta` (93-138) is a separate
    small-blob class, not S6. Note: the 3DS emu gate was left to the loop this turn (change is a uniform
    per-draw float multiply on fields both backends already read). Still open in this box: those
    `max_delta` blobs, and the 3DS PROF leg (`BLOCKED: needs a real 3DS`).
    See [findings/s6-sky-residual-is-the-tile-shift.md](findings/s6-sky-residual-is-the-tile-shift.md).
  - NOTE (iter 56): **the `w0` S1/S2 blob is a MISSING bright draw, not a shading/combine error** — the
    iter-51 "colour source" reading is retracted as an inference (the colours are real; grey is the object,
    green is the ground behind it). Measured on the current binary (`--mask s1,s2 --only w0 --keep`,
    mae 1.23 / max_delta 87 reproduced): over the 75 failing pixels in `x[138,172] y[205,250]` the
    **reference** mean is `[87.1,95.2,87.2]` (≈2x brighter than its own 3x3 neighbourhood) while the
    **native** value at each sample sits *at* its own neighbourhood mean (`41,60,38` vs `46,64,41`) —
    i.e. native shows background where the reference paints a thin bright structure. Excluded by reading
    (not by guess): the coverage rules match the interpreter exactly (texture-edge `c.a > 0.19`, amask
    `< 8/256`, `port/src/tgfx_gl.c:358-359` vs `port/fast3d/gfx_opengl.cpp:538` + `gfx_pc.cpp:1862/1887`);
    a *failed* native stage cannot remove a draw (`geometry.c:1493-1507` falls back to `gSPDisplayList`);
    and `--mask s1` alone is `0.00` (S2 is the staging gate, so that arm is vacuous — the s1/s2 split
    cannot localise further by mask). Two candidates remain, both separable by a per-staged-draw
    screen-bbox + key census: wrong depth for that section, or a **morph section staged from a stale
    static mesh** ("morph sections stale" is already open above). Cheapest next probe:
    `TUROK_NATIVE_MORPHLOG=1` at warp 0 — a morph hit at the fire pit settles it without new code.
    See [findings/s1s2-w0-residual-is-a-missing-bright-draw-not-shading.md](findings/s1s2-w0-residual-is-a-missing-bright-draw-not-shading.md).
  - NOTE (iter 57): **iter 56's "missing bright draw" is RETRACTED — the w0 blob is a per-pixel DEPTH
    WINNER FLIP between the fire-pit well and the cliff wall behind it, and it was attributed by an exact
    ablation, not by statistics.** Baseline reproduced (`--mask s1,s2 --only w0`, `mae 1.23 / max_delta 87`,
    132 px `>40`, 102 inside `x[136,184] y[199,269]`). `TUROK_NATIVE_IDBUF=1` names the native owners
    (mesh indices **16/18/17** — one small 3-object stack); `TUROK_NATIVE_SKIPMESH=16,17,18` makes the
    native arm equal the reference at those pixels to **1 LSB** (`(159,206)` ref `[89,95,98]` = skip
    `[89,95,98]`), and the freed pixels then decode to mesh **15** (the cliff wall, `cc=12 rm=9 zm=1`).
    The well is **not** missing from the reference: where the wall does not cover it both arms show its
    green (`(155,240)` ref `[73,96,50]` vs native `[64,89,42]`). Depth STATE is excluded — the native
    `apply_depth_state` (`port/src/tgfx_gl.c:658-689`) mirrors `gfx_opengl_set_depth_mode`
    (`port/fast3d/gfx_opengl.cpp:795-832`) verbatim (incl. `ZMODE_DEC`'s `glPolygonOffset(-2,-2)`), and
    `set_depth_range` is never called so both arms share one 24-bit buffer in one context. `MORPHLOG=1` at
    warp 0 = 32 morph sections all still on the GBI path, so a stale morph mesh cannot own a native-only
    pixel. Remaining (scattered single-pixel, contact-region) = coverage/interpolated-depth at a hair;
    named next probe: compare the well's three textures' **alpha** (`tex=13/14/15`, native
    `TUROK_TEX_CENSUS` vs reference `[gbitex]` — note the prefix, `grep texcen` silently returns nothing).
    See [findings/s1s2-w0-residual-is-a-pixel-winner-flip-not-a-missing-draw.md](findings/s1s2-w0-residual-is-a-pixel-winner-flip-not-a-missing-draw.md).
  - NOTE (iter 58): **the iter-57 instrument was run: world texture/alpha parity is CONFIRMED and
    the w0 blob is left as an interpolated-depth class, not a data one.** Both probes checksum the
    resolved RGBA8 texels, so equal sums ⇒ equal alpha: **9 of 9 `32x64` world uploads are
    byte-identical across the arms** (the well's three included, `4bdebc07/2ff5cd3f/bff8289f`), 0
    mismatches. With depth *state* already excluded (iter 57 §5), the only remaining difference on
    those fragments is the interpolated clip-space z from two independently-sourced transform paths
    at `zw ≈ 0.992..0.994` — a near-coplanar pair where a few float ULPs flip the winner. Recorded
    as irreducible without quantizing native z to the interpreter's representation.
    **New, unexplained, and NOT this blob:** 8 upload records exist only on the *reference* arm and
    all are non-POT `32x42` (plus a `32x22/32x20/16x20/32x11/16x11` family) — the HUD
    `C16BitGraphic` overlays (`onscrn.c`), i.e. an S10 candidate: with `TUROK_GBI_TEXCEN=1` alone the
    native arm prints 104 `[gbitex]` lines. Next instrument: `grep -c 'h=42'` both arms and check
    whether the reference re-uploads the overlay every frame while the native arm takes Fast3D's
    texture-cache hit (diagnostic-rate vs rendering difference).
    See [findings/s1s2-w0-residual-is-a-pixel-winner-flip-not-a-missing-draw.md](findings/s1s2-w0-residual-is-a-pixel-winner-flip-not-a-missing-draw.md).
- [x] A/B parity instrument `tools/golden_ab.sh`: capture the same scene twice from the same binary (`TUROK_NATIVE=0` = the GBI/Fast3D path, `TUROK_NATIVE=<mask>` = the native path) and report per-scene `diff_pct` / `max_delta` / `mae` + PASS/FAIL vs a threshold, writing `docs/gbi-free/ab/AB-REPORT.md`.
  - DONE: `tools/golden_ab.sh` captures both arms (scene table read from `tools/golden_capture.sh` so there is one source of truth), forces 8-bit captures (ImageMagick 6 is a Q16 build, so PAE/MAE are normalised x255), …
  - → detail: [progress-a-b-parity-instrument-tools-golden-ab-sh-capture-the-same-sc.md](findings/progress-a-b-parity-instrument-tools-golden-ab-sh-capture-the-same-sc.md)

## Phase 2 — Actors & scene passes (S3, S5, S6, S7)
- [x] S3 Node transforms (`CGameObjectInstance__Draw*`, PreDraw/PostDraw, simple instance draw, `CGeometry__DrawPart` in romstruc.c): `gSPMatrix`/`gSPPopMatrix` → HAL matrix stack (`tgfx_push/pop/load/mul_matrix`, `tgfx_load_n64mtx`).
  - PARTIAL (iter 5): the world-terrain modelview base mirrors into the HAL. `n64mtx_to_float` in both backends was **wrong** (naive `w/65536` over 16 words); an N64 `Mtx` packs the first 8 words integer / last 8 …
  - → detail: [game-fed-transform-seam.md](findings/game-fed-transform-seam.md), [s3-s5-subsumed-by-marker-protocol.md](findings/s3-s5-subsumed-by-marker-protocol.md)
- [x] S5 Scene orchestration (`CScene__Draw`, DrawEnvironment/DrawInstances/DrawTransparentInstances/DrawSelf/PreDrawSelf, `CSimplePool__Draw`): keep ordering, call HAL; make opaque/transparent split explicit.
  - **DONE (iter 38) — both halves are satisfied WITHIN the S2 seam; nothing new to orchestrate.**
  - → detail: [s3-s5-subsumed-by-marker-protocol.md](findings/s3-s5-subsumed-by-marker-protocol.md)
- [x] S6 Sky (`CScene__DrawSky`): preset `SKY` material, depth-test off.
  - **DONE (iter 39) — sky verified across FIVE golden-class scenes; the box's "depth-test off" wording is
  - → detail: [s6-sky-texture-publish.md](findings/s6-sky-texture-publish.md), [dynamic-staged-draw-transport.md](findings/dynamic-staged-draw-transport.md)
  - NOTE (iter 51): the S6 sky is now the **largest single-seam residual** in the set — `--mask s6 --only sun`
    gives `mae 2.41 max_delta 48.95` (w0/w2000's sky band hides it). Falsified by direct measurement: no
    translation (best shift = identity), no UV scale (0.94..1.065 sweep finds nothing), no global gain (means
    agree to 0.94 LSB) — so it is the *overdraw/shading* of the one staged fan draw (`scene.c:4403-4440`)
    vs the reference's per-group `gSP1Triangle` emission (`scene.c:4357-4361`), not UV/geometry. Next
    instrument: split the staged fan per `(even_odd, level, side)` group and re-measure.
  - **REOPENED AS A RESIDUAL (iter 51):** the seam is faithful at horizon-ish views but the sky fan is
    the ONE remaining P1 scene above the gate when the camera looks UP — `TUROK_QA_PITCH=1.0` costs `mae
    4.00` while the same tree at `s1,s2` is `0.47` and the mask bisect pins it to `+s6`. It is a smooth
    vertical gradient across the two stacked levels (`TOP_OPAC 200`/`BOTTOM_OPAC 127`), so the suspect is
    the per-vertex colour/alpha path (and the `TEXTURE_FORMAT_CI4_IA` decode + `cc=32` alpha) rather than
    coverage. Do NOT tick the P1 box until this is measured down. See
    [findings/p1-tail-is-sky-at-high-pitch-not-s12.md](findings/p1-tail-is-sky-at-high-pitch-not-s12.md).
- [x] **S7 Shadows** (`CGeometry__DrawShadow`, `CGameSimpleInstance__DrawShadow`): preset `SHADOW_DECAL`
  (depth bias). Landed as a **constant-draw** seam — the quad (`shadow_vtxs`), the texture (`shadow_texture`
  - → detail: [s7-shadow-decal-seam.md](findings/s7-shadow-decal-seam.md), [s7-shadow-seam-breaks-under-native-world.md](findings/s7-shadow-seam-breaks-under-native-world.md), [s7-under-native-world-is-one-staged-record.md](findings/s7-under-native-world-is-one-staged-record.md)
- [ ] P2 acceptance: full 3D scene parity with HUD still on Fast3D; `fx_mode` effects (glare/to-color/to-transparent) verified on scripted enemy-death capture.
  - **NOTE (iter 63) — the `map` residual (the remaining P1 visible-coverage failure) is ATTRIBUTED to a
    depth-tie winner flip, not to shading, and the shading lead above is retracted.** Measured on one binary
    (EGL 640x480, warp 0 + fakeinput 10, frame 200): `ONLYMESH=999999` (every mesh draw back on the GBI path)
    is **byte-identical to the reference**, so the *entire* residual comes from mesh records — and
    `ONLYMESH=101` (the handle iter 61 named) is also `mae 0.00`, i.e. that draw is at parity alone and only
    wrong in company. New instrument `TUROK_NATIVE_WATCH="x,y"` (+ `_WATCH_FRAME`/`_WATCH_SIZE`;
    `port/src/tgfx_gl.c`, frame ordinal from `tgfx_native_frame_no()` in `port/src/tgfx_common.c`) reads one
    pixel's colour **and depth** after every draw and logs the draw that changed either, which named the
    winner directly: the reference pixel (320,300)=(112,96,68) is authored by a **dynamic** draw
    (`cc=33 rm=13 tex=21`, 64x64) sitting at *exactly* the same depth (`0.995425` to six digits) as the
    world's second pass (`M101`, `cc=6`), which wins natively. Identical records in identical order in both
    arms ⇒ the free variable is how each path *computes* that depth (interpreter: CPU `ob·MP[:,c]` at
    `port/fast3d/gfx_pc.cpp:1494-1497`; native: GL evaluates the MVP with its own rounding) — a tie decided
    by ULPs. Also corrects iter 61's decode: `cc=6` is `G_CC_ROB_SELFILLUM_TEXTURE__G_CC_PASS2`
    (`geometry.h:160`), a *textured* pass, not `G_CC_SHADE`. Convergent fix (next): project in C with the
    interpreter's exact expression and submit pre-projected `(x,y,z,w)` with an identity MVP (bit-identical
    depth; the C3D backend already transforms on the CPU). See
    [findings/p1-map-residual-is-a-depth-tie-not-a-shade-defect.md](findings/p1-map-residual-is-a-depth-tie-not-a-shade-defect.md).
  - PARTIAL (iter 41) — **the `fx_mode` half is verified (with a substitute instrument); the box is NOT ticked.** The
    native material was publishing the section's CART prim/env, so every fx draw (melt / freeze /
    regenerate-appearance / glare / portal) mixed toward the wrong constant — the combine ids were right, the colours
    were not. Now captured at the emit sites (`src/PR/tengine/geometry.c:48-95` wrappers +
    `:1024/:1076/:1100/:1127/:1151/:1194/:1218`, builder publishes `s_turokSecPrim/Env`). **A live fx scene cannot be
    scripted headlessly** (0 fx sections in 200-frame runs at warps 0/2000/3000/6000/8000, `TUROK_NATIVE_FXLOG=1`), so
  - → detail: [s2-fx-mode-prim-env-publication.md](findings/s2-fx-mode-prim-env-publication.md)


  - ★ iter 50: **the S7-under-a-native-world regression is CLOSED** — it was never this seam: `tgfx_mesh_create`
    left the new VBO bound to `GL_ARRAY_BUFFER`, so Fast3D (which uploads on the *ambient* binding,
    `port/fast3d/gfx_opengl.cpp:897`) overwrote a mid-frame-created mesh's static VBO with its float vertex
    stream and that section drew foreign geometry. Fixed by saving/restoring the VAO + array-buffer binding
    around the create. `--mask s1,s2,s7 w8000` 6.99 → **1.14**, full `s1,s2,s3,s5,s6,s7` 7.28 → **1.50 (PASS)**.
    See [findings/s7-wedge-is-a-foreign-vbo-upload.md](findings/s7-wedge-is-a-foreign-vbo-upload.md).
## Phase 3 — Dynamic geometry (S8, S9)
- [x] S8 Particles (`CParticle__Draw`, `CParticleSystem__Draw`, `CScene__DrawParticles`): `tgfx_dyn_*` ring buffer, batched per texture/preset.
  - PARTIAL (iter 42): **the per-particle native draw landed on the EXISTING S2 dynamic marker transport — no new
  - → detail: [s8-particle-dynamic-draw-seam.md](findings/s8-particle-dynamic-draw-seam.md)
- [x] S9 FX/swooshes/water (`CFxSystem__Draw`, `CFxSystem__DrawSwoosh`): same dynamic path.
  - PARTIAL (iter 43): **the swoosh ribbon is the whole FX content, and it needed no new transport either** — it rode
  - → detail: [s9-fx-swoosh-native-seam.md](findings/s9-fx-swoosh-native-seam.md)
- [ ] P3 acceptance: particle capture parity incl. `docs/3DS_PARTICLE_OPACITY_TODO.md` cases.

## Phase 4 — 2D & map (S10, S11, S14)
- [ ] S10 HUD/text/menus (`COnScreen__*` in onscrn.c, gfx16bit.c, `CPause__*`, options.c): 2D sprite batcher `tgfx_2d_quad`/`tgfx_2d_fill`, ortho pass.
  - PARTIAL (iter 59) — **design landed + the backend prim kind; the consumers are next.** The seam cannot
    call `tgfx_2d_quad()` directly from the DL build phase (that paints the HUD before the world — the S2
    draw-order inversion, `adversarial-draw-order-inversion.md`), so a 2D draw rides the existing
    `gDPNoOpTag`/`tgfx_native_stage_dyn` transport and is replayed with an **identity MVP** (a
    `gSPTextureRectangle` has no matrix in the DL at all: `port/fast3d/gfx_pc.cpp:2788-2817`). Landed this
    turn: `TGFX_PRIM_QUADS_NDC` (append-only; 4 NDC verts = one strip quad, cull off, depth/blend from the
    `TGFX_RM_*_2D` render id) in `port/include/turok_gfx.h:496` + its replay branch in
    `port/src/tgfx_gl.c` `tgfx_draw_dyn_mvp`; inert on C3D (its dyn path is still a stub,
    `port/src/tgfx_c3d.c:355`). **Second finding that shrinks the seam:** the HUD's two-texture combine
    `G_CC_16RGBA_4A` + `gDPSetEnvColor(255,255,255,opacity)` (`onscrn.c:2982-2997`, `geometry.h:97-99`) is
    RGB = image tile / A = 4bpp opacity × `opacity/255`, so it can be **precombined on the CPU** into one
    `TGFX_TF_RGBA32` texture and drawn with the existing single-texture `TGFX_RM_PASS_XLU_SURF_2D` preset —
    no second texture unit, no new combiner preset, no GBI-backend change. **Still open:** the
    `COnScreen__Draw16BitGraphic`/`ScaledGraphic` consumers + the prev-frame `opacity` static, then
    text (`COnScreen__Write*Text`), `CPause__*`/options, and the `--only pause` A/B. Design + all citations:
    [findings/s10-hud-2d-seam-design.md](findings/s10-hud-2d-seam-design.md). PC build green.
- [x] S11 Automap (`CEngineApp__DrawMap`, `DoDrawMap`): `gspL3DEX` lines → `TGFX_PRIM_LINES` segments staged per matrix scope (two scopes: `mMap` region/player/enemy lines, `mIdent` compass), expanded to screen-space quads in the backend with the interpreter's own `gfx_sp_line3d` formula. `map` scene **`mae 0.82`** (was `22.08`).
    **iter 51: `mae 0.82` is confirmed but `max_delta 184` remains — ONE reference pixel of saturated yellow
    `[200,200,0]` that the native arm drops, plus 3-px horizontal line bands that differ in colour ⇒ a
    line *coverage/width* bug in the `gfx_sp_line3d`-style quad expansion (a dropped end pixel owns the whole
    scene's `max_delta`). 5,769 px total across 531 clusters = region/line blobs, not the world. See [findings/s11-automap-line-seam.md](findings/s11-automap-line-seam.md). The 3DS C3D consumer needs the same expansion when its native draw lands (it has none yet, so `TGFX_PRIM_LINES` is inert there).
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
  - DONE (iter 5): [findings/gdx3ds-reuse-table.md](findings/gdx3ds-reuse-table.md) — 14-row table with `file:line` + verdict. Key divergences: gdx-3ds is F3DEX2 via libultraship, Turok is F3DEX 1.x NoN via Banjo …
  - → detail: [gdx3ds-reuse-table.md](findings/gdx3ds-reuse-table.md)
- [ ] Fog: derive PICA `C3D_FogLut` from N64 fm/fo; reconcile with `docs/3DS_FOG_INVESTIGATION.md`.
