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

> **Compacted** — the boxes below carry one-line summaries and pointers; the detail
> lives in `docs/gbi-free/findings/` (and in the verbatim archive).
> Archive of the pre-compaction file: `docs/gbi-free/progress-archive/PROGRESS-20261129T074346Z.md`
> sha256 of the pre-compaction file: `fc088bbd3f3d075223df55ed4e1e3f4c759788fe002c4753203dc04b3461d751`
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
  - → detail: [progress-p0-2-prof-on-device-twice-normal-and-with-turok-native-rende.md](findings/progress-p0-2-prof-on-device-twice-normal-and-with-turok-native-rende.md)
- [x] P0.3 Golden captures: PC headless GL frames at warps 0/2000/6000/8000 + HUD, pause, map, sun-flare, tint. Parity oracle for later phases.
  - NOTE (iter 78): **the set is now COMPLETE (11/11) and its manifest is correct again.** `docs/gbi-free/golden/`
    was missing `fx6000.png` — the one scene that gives S9's FX ribbon a non-vacuous A/B — although `SCENES` in
    `tools/golden_capture.sh:94-106` listed it; it was captured this turn at frame 190
    (`TUROK_WARP=6000`, pixel signature `c8e202fc9ef0225411a38c826017811035696557b7501cbc9ed844b5159019b9`).
    Root cause of the missing row/file pair: `tools/golden_capture.sh` truncated `MANIFEST.md` (`: > "$MAN"`) at
    the top of EVERY run but writes only the rows it captures, so any `--only <scene>` run silently reduced the
    manifest to that one row (the file on disk was a single `particles` row when this turn started). Fixed by
    snapshotting the existing scene rows *before* the truncation and appending the rows this run does not
    re-capture (`tools/golden_capture.sh:78-81` read, `:146-152` merge) — verified by replaying the merge over a
    1-row manifest, which returns all 11 rows. The manifest itself was rebuilt from the STORED PNGs (their
    `%#` signature equals the recorded `pixel-sha256`, so no re-capture was needed) plus the `SCENES` table.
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
  - → detail: [tex-edge-rule-and-sky-depth.md](findings/tex-edge-rule-and-sky-depth.md), [tex-edge-rule-corrected.md](findings/tex-edge-rule-corrected.md), [s6-sky-texture-publish.md](findings/s6-sky-texture-publish.md), [residual-localization-per-draw-probes.md](findings/residual-localization-per-draw-probes.md)
- [ ] P1 acceptance: world-only parity vs the GBI path, measured by `tools/golden_ab.sh --mask <seam>`. **The gate is `mae` (mean absolute error per channel, 0-255), not `diff_pct`** — `diff_pct` marks a pixel different on ANY 1-bit channel change, so a visually identical frame still reports ~50-60% and the threshold is structurally unreachable. and NOT `max_delta` (the single worst pixel: measured 87 on w0 at ONE geometry silhouette while 99.8% of the frame is within 10/255 — one outlier pixel would fail a frame that otherwise matches). The secondary gate is VISIBLE-DIFFERENCE COVERAGE — the % of the frame differing by more than 10/255 (`bad_pct`). `max_delta` and `diff_pct` are reported as diagnostics to LOCATE a residual, not to fail a seam; and a *localized* artifact means a transform/geometry bug while a diffuse one means shading/combiner state. Record the per-seam `mae` threshold you used next to the measured numbers, and tighten it as the seam improves (`mae <= 2` = imperceptible, `<= 1` = correct within rounding). World scenes measured 2026-11-29 03:28 (`mask=s1,s2`): w0 mae 1.23, w6000 mae 0.67, w8000 mae 1.14, tint mae 0.45 — all in the imperceptible band; **`map` (mae 22.08) and `sun` (mae 35.39) are genuinely broken and are the remaining P1 work**. Also: 3DS world interp time drops in PROF. The GBI/Fast3D path stays live behind `TUROK_NATIVE` until Phase 5 (perfect_dark's "never delete the GBI interpreter" invariant), so every seam is A/B-able.
  - NOTE (iter 39): the "3DS PROF leg" stays hardware-blocked, but **the PC leg has moved**: the world A/B is
    now `mae 1.23` (w0) / `1.29` (w2000) / `0.67` (w6000) after the half-texel UV fix (iter 39), and the only
    scenes above `mae 2` are `map` (S11) and `sun` (S12) — both unmigrated seams. So this box is waiting on two
    specific seams plus a device, not on the world pass.
  - → detail: [p1-depth-parity-preprojection.md](findings/p1-depth-parity-preprojection.md), [s11-map-residual-is-missing-segments.md](findings/s11-map-residual-is-missing-segments.md), [s11-map-residual-is-s1s2-world-shading.md](findings/s11-map-residual-is-s1s2-world-shading.md), [all-seam-parity-baseline-and-residual-localisation.md](findings/all-seam-parity-baseline-and-residual-localisation.md) … (+11 more in findings/)
  - NOTE (iter 67): `map` is the last visible-coverage failure (`mae 0.92`, `bad_pct 0.9775%`), and it is now
    localised to **one draw's material** instead of "world shading". Added the flush-side material publish
    (`port/fast3d/gfx_pc.cpp:489`, globals `port/fast3d/gfx_pc.cpp:330`) and printed it from the reference pixel
    watch (`port/fast3d/gfx_opengl.cpp:1010`), so both arms now report what the owner triangle was drawn with.
    At `(320,300)` the first two paints agree in colour in both arms (`74,90,123` then `39,41,39`), the third
    paint writes the **same depth** (`z24 4275317502`) in both, and its **texture differs**: the reference binds a
    16x16 IA16 tile (`fmt=0401`, hash `28d0168b`) with `prim=ffffff96`, the native mesh `101` binds a 32x32 tile
    (hash `f071b3a8f0682d74`, `q=0.03125`). A different texel also explains iter 66's non-uniform channel ratio.
    Open: native `prim`/`env` are not yet printed (not comparable), and whether native mesh `101` groups several
    per-section materials. → detail: [p1-third-paint-binds-a-different-texture.md](findings/p1-third-paint-binds-a-different-texture.md)
  - NOTE (iter 68): that texture reading is **retracted** — a frame-gated census of all 404 native draws at frame 200
    finds the reference's α-150 material on 16 draws (all the S7 blob shadow, none of which covers `(320,300)`), so the
    two arms were landing *different draws* on that pixel. On `(320,399)`, a pixel **both** arms paint with the α-150
    stack, S7 coverage parity holds and the native shadow darkens ~15 LSB less (measured, not inferred).
    → detail: [p1-shadow-already-covers-the-third-paint.md](findings/p1-shadow-already-covers-the-third-paint.md)
  - NOTE (iter 74): the flush-time material publish was **one combiner AHEAD** (instrument defect, fixed).
    `gfx_sp_tri1` moves `prev_combiner` to the NEW key (`:1967`) and only then flushes the OLD batch (`:2047`),
    so every combine-change boundary reported the *next* material against the *current* triangles. Fixed by
    `gb_material_snapshot()` at the batch's first triangle. Effect, same run: the 3rd paint at `(320,385)`
    changed from `prim=ffffff96`/16x16 (a *different* draw — the S7 α-150 shadow) to `prim=e3f517ff`/32x32,
    which is **byte-identical to the native arm's mesh 101 row** — so the owner is the SAME draw, retiring
    iter 67/68's "the arms land different draws". Also published the cycle type on both arms: **both print
    `cyc=1` (2-cycle)** at that draw → the "1-cycle vs 2-cycle double-modulation = the observed ~1.76× ratio"
    theory is refuted by measurement. State of the residual: paints #1/#2 agree Δ≤1, paint #3 is one draw
    leaving `(106,90,62)` (ref) vs `(62,51,34)` (native) at the same six-digit depth — i.e. *inside* one draw's
    evaluation. Remaining blocker: `cm`'s cycle-0 fields decode as a real table row for some flushes (ref#1 =
    `G_CC_TRILERP` verbatim) but not all (ref#2 = all-ones), because a batch may hold **more than one combine**
    — a combine change only flushes when it changes the *shader program* (`:2047`), not when the key changes.
    Next instrument: per-TRIANGLE combine key (not per batch). Gate unchanged (`mae 0.9255`, `bad_pct 0.9775 %`).
    → detail: [p1-flush-time-material-was-one-combiner-ahead.md](findings/p1-flush-time-material-was-one-combiner-ahead.md)
  - NOTE (iter 69): the `map` gate did **not** move (still `mae 0.9255`, `bad_pct 0.9775%`); this turn validated the
    fog lever that iter 68 §5 named and found it unusable as a ratio knob — `TUROK_TGFX_FOGSCALE` is a **step** at 1.0
    (every value ≤0.99 renders a frame pixel-identical to `TUROK_TGFX_NOFOG=1`), because Turok's fog factor is a
    cancellation: `fg = clamp(z/w*16000 - 15744, 0, 255)` at warp 0 (`rsp.fog_mul/fog_offset` = `(16000, -15744)`, from
    `gSPFogPosition(m_FogStart, 1000)`), i.e. the whole fog ramp lives in `z/w ∈ [0.984, 0.99994]` and 1 % of the mul is
    29 % of the range. Two consequences recorded: (a) retract any fog-*ratio* reading taken from `FOGSCALE` (the iter-54
    sweep numbers cluster by side of 1.0 = the same signature); (b) fog parity is a 63x amplifier of `z/w`, which the two
    arms demonstrably agree on at the one pixel measured — so "the fog factor is wrong" is removed from the residual's
    suspect list and the next probe is the **fog colour / source colour** (`u_fogColor` ↔ `rdp.fog_color`) plus the
    reference's per-vertex fog byte(`loaded_vertices[i].fog`). → detail:
    [p1-fog-factor-is-a-cancellation-not-a-gradient.md](findings/p1-fog-factor-is-a-cancellation-not-a-gradient.md)
  - NOTE (iter 70): the iter-69 named probe was built and it **refutes** the iter-68 inference. The flush publish now
    also carries the fog term (`rdp.fog_color`, `rsp.fog_mul/offset`, `G_FOG`, and the min..max of the interpreter's own
    per-vertex fog byte for the batch) and the native watch prints its fog uniforms. On `map` @ `(320,399)`/frame 200 the
    two arms are **identical on every fog field**: colour `(72,88,120)`, `fogMul=25600`, `fogOff=-25344`, `geoFog=gFogOn=1`,
    and factor `16/255` (reference bytes `11..22`; native derived `0.990627*25600-25344 = 16.0`). So the α-150 divergence
    is NOT the fog term. Side correction: iter 69's `(16000, -15744)` is per-REGION (`gSPFogPosition(m_FogStart,1000)`), not
    per-scene — at this draw the words are `(25600, -25344)`. Also **retracted**: `(320,399)` is not a pixel both arms paint
    with the same draw (reference α-150 = `prim=e3f517ff` on a 32x32 tile; native = `M36 prim=ffffff96` on the 16x16
    `shadow02`), so iter 68's "coverage parity" and its "~15 LSB less darkening" reading compared two different stacks. The
    only same-draw paint on that pixel is the first (world: ref `(55,65,53)` vs native `(56,66,54)`, Δ≤1). The gate is
    unchanged (`mae 0.9255`, `bad_pct 0.9775%`); the next probe is a whole-frame **draw-identity census diff**, not another
    pixel. → detail: [p1-fog-term-matches-and-the-prop-parity-pixel-is-retracted.md](findings/p1-fog-term-matches-and-the-prop-parity-pixel-is-retracted.md)
  - NOTE (iter 73): the residual now has a **shape census and a both-arms, same-pixel, same-surface material diff** —
    no rendering change, **no re-run of the gate this turn** (the measurements are post-processing of iter 72's
    archived `mask=all` pair, so the standing numbers remain `mae 0.90` / `bad_pct 0.9753 %` = still FAIL). (1) **80 % of the gate population is
    one-pixel-wide structure**: on the archived `map` pair, a single 3x3 min-filter leaves 583 of 2883 px (20.2 %) at
    `>26/255`, and 1042 of 6526 (16.0 %) at `>10/255` — so the interior share a shading fix could move is 0.19 % of the
    frame. (2) Both watches armed on ONE binary (`TUROK_NATIVE_WATCH` vs `TUROK_GBI_WATCH` at `320,385`, `map` frame
    200) show `M97` ↔ reference flush#0 agreeing to Δ≤1, then `M152` (native, `cc=12 rm=9 fl=5 prim=000000ff
    env=ffffffff`, `z=0.995617`) leaving `(62,51,34)` where the reference's flush#1 (36 tris, `z=0.995616555`, same
    `prim=000000ff`, `env=ffffff64`) leaves `(106,90,62)` — the first reference reading that is an **observation**, not
    an inference. Depths agree to six digits; every published field agrees except **`env` alpha (255 vs 100)** and the
    **undecoded combiner word**, and the colour ratio (~1.76×) is not the affine iter 71 refuted. Also documented: the
    reference's `fogByte` range is per-**triangle** (`port/fast3d/gfx_pc.cpp:2064`, `:2180-2182`), not per batch — its
    apparent contradiction with the covering depth is a probe-granularity artefact, not a fog defect. Next probe:
    publish the **shade** (`loaded_vertices[i].color`) on both arms beside the fog probe. → detail:
    [p1-map-residual-is-80pct-thin-edges-and-one-interior-draw-pair.md](findings/p1-map-residual-is-80pct-thin-edges-and-one-interior-draw-pair.md)
  - NOTE (iter 72): the **SHADE channel is refuted twice**, and the UV quantizer is now the default. (1) Re-running
    the iter-71 class join over the WHOLE `bad` population (6526 px) with the texture handle added to the key shows the
    `(cc=13 rm=6)` class spread over six textures (58/69/66/62/68/63) and 29 texture owners overall — not one asset.
    (2) Two new one-line levers: `TUROK_NATIVE_LITOVERRIDE=0|1` forces the `u_lit` uniform (the reference keys shading
    off the LIVE `rsp.geometry_mode & G_LIGHTING`, `port/fast3d/gfx_pc.cpp:1587`, the native path off the stage-time
    `TGFX_MF_LIGHTING` flag, `port/src/tgfx_gl.c:1198`) — forcing it either way is much worse (mae 11.87 / 1.58 vs 0.92),
    so the flag mapping is right; and `TUROK_NATIVE_SHADEGAIN=<f>` multiplies the lit shade (`port/src/tgfx_gl.c:90-98`,
    applied `:273`) — 1.15 → 1.01, 1.28 (the 1/0.78 the class means suggested) → 1.09, i.e. a flat gain moves the wrong
    way, so the class-mean ratio was a mixture coincidence, not a multiplicative shade error. (3) LANDED: `TUROK_NATIVE_QUANT`
    bit 4 (per-vertex UV quantization — Fast3D always quantizes, `port/fast3d/gfx_pc.cpp:1585-1586`) is ON by default
    (`port/src/tgfx_gl.c:63-75`); it was only off because it measured worse BEFORE the iter-55 tile-shift fix, and it is
    now net-positive on every scene: map mae 0.92→0.90 (bad_pct 0.9775→0.9753 %, diff 50.69→46.57), sun 0.06→0.05
    (max_delta 2.46→1.86), w0 1.23→1.21, w8000 unchanged. `map` still FAILs the coverage gate (needs ≤0.5 %, has 0.9753) —
    correctness of the default, not the fix. Next probe: decode the reference's packed combiner word (`g_gbiflush_cm`,
    `port/fast3d/gfx_pc.cpp:512`) back into a `G_CC_*` id via the game's own 35-row table (`src/PR/tengine/geometry.c:623`)
    so a class-scoped two-arm ablation becomes a same-pixel A/A (the reason `TUROK_NATIVE_SKIPCLASS` was not usable: the
    reference has no class id to skip by). → detail:
    [p1-map-residual-refuted-shade-and-lit-flag-uv-quant-now-default-on.md](findings/p1-map-residual-refuted-shade-and-lit-flag-uv-quant-now-default-on.md)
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
  - → detail: [s6-sky-texture-publish.md](findings/s6-sky-texture-publish.md), [dynamic-staged-draw-transport.md](findings/dynamic-staged-draw-transport.md), [p1-tail-is-sky-at-high-pitch-not-s12.md](findings/p1-tail-is-sky-at-high-pitch-not-s12.md)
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
  - → detail: [p1-map-residual-is-a-depth-tie-not-a-shade-defect.md](findings/p1-map-residual-is-a-depth-tie-not-a-shade-defect.md), [s2-fx-mode-prim-env-publication.md](findings/s2-fx-mode-prim-env-publication.md)

  - **NOTE (iter 65) — the interpreter's X aspect adjust is now mirrored on the native CPU projection, and it
    measures EXACTLY ZERO: the iter-64 "missing `gfx_adjust_x_for_aspect_ratio` costs an ULP and flips a
    shared-edge pixel" hypothesis is refuted.** `tgfx_native_set_aspect()` publishes
    `aspect_ofs`/`aspect_scale`/`aspect_ratio`/`fbActive` at the native marker and `aspect_adjust_x()` applies
    the interpreter's expression (`gfx_pc.cpp:1458-1461`) in `build_projected`, the dynamic projection, and
    `build_clipped` (before `clipv_tri`). `map` 0.92 mae / 0.9775% bad / 102 max_delta and `w0` 1.23 /
    0.1898% / 87 — identical to iter 64 to every printed digit, because at 4:3 the factors are `(0,a,a)` for
    the same float `a` and `fl(fl(x*a)/a) == x` here. So the `map` residual is now known to be neither depth
    computation, nor depth function, nor x coverage. **The next instrument is the two-sided one: a GBI-arm
    pixel watch in `gfx_sp_tri1`** (every existing watch fires only inside the native draw
    `tgfx_draw_mesh_mvp`/`tgfx_draw_dyn_mvp`, so the reference arm is inferred from the PNG, not observed).
  - → detail: [p1-aspect-x-parity.md](findings/p1-aspect-x-parity.md)

  - **NOTE (iter 66) — the two-sided instrument iter 65 named has landed, and its first reading refutes
    the depth-tie MECHANISM while confirming all of iter 63's observations.** `TUROK_GBI_WATCH="x,y"`
    (`port/fast3d/gfx_opengl.cpp` `gfx_opengl_draw_triangles`) watches the *reference* arm — the GL
    backend of the interpreter is the only code that runs for Fast3D and never for the native path —
    logging per flush, when the pixel changes, the covering triangles' perspective-correct interpolated
    NDC `z` plus the pixel's colour/depth before/after. At `320,300` frame 200 both arms walk the SAME
    three depths (`1.0` → `0.9957258` → `0.9954249`, six digits) and the third draw PAINTS IN BOTH: the
    owner does not lose a depth test, it paints `(112,96,68)` (reference) vs `(62,52,36)` (native). So
    the `map` residual at this pixel is the owner's **shade/texel sample**, not a winner flip — and the
    channel ratios (0.554/0.542/0.529) rule out a uniform scalar multiply, pointing at a different
    texel/mip or a combiner term the native preset folds differently on `cc=6`
    (`G_CC_ROB_SELFILLUM_TEXTURE__G_CC_PASS2`). `map` aggregate unchanged (mae 0.92 / 0.9775%): an
    observation landed, not a rendering change. **Next: publish `cc`/`rm`/`fl`/texture-hash at
    `port/fast3d/gfx_pc.cpp:474`** so the GBI watch names the owner in the native probe's vocabulary and
    the two third-paint rows can be diffed field-for-field.
  - → detail: [gbi-arm-pixel-watch-owner-colour-differs.md](findings/gbi-arm-pixel-watch-owner-colour-differs.md)

  - **NOTE (iter 71) — the `map` residual is a MIXTURE, and 51 % of its interior share is ONE material class
    (`cc=13 rm=6` = lit alpha-tested world cutout).** No new instrument: the residual was joined to the axis the
    native arm already prints (`TUROK_NATIVE_MESHLOG=-1`, 385 rows of `cc`/`rm`/`tex`/AABB) by smallest-containing-box
    ownership. Result: interior `bad` px 3746 → `cc=13 rm=6` **1909**, `cc=6 rm=8` 815, `cc=12 rm=9` 487, `cc=13
    rm=9` 381. Two refutations, both one run each: (a) **no single scale error** — `native = 0.466·ref + 23.2` fits
    the `bad` set with rms 16.3 against a mean |Δ| of 15, i.e. no global affine relation exists; (b) **not the
    sampler filter** — `TUROK_NATIVE_MAGFILTER=nearest` makes it 2.7× worse (mae 0.925 → 2.652, 6529 → 17099 px),
    so bilinear is correct and the documented `TEXTFILT`-bit OPEN is struck from the `map` suspect list. Also
    recorded: `TUROK_NATIVE_IDBUF` is **unusable on this frame** (its id colour passes through the fog mix, so 89 %
    of the frame loses its label). Gate unchanged (`mae 0.925`, `bad_pct 0.9775 %`); the next probe is a
    `cc`/`rm`-SCOPED ablation (`TUROK_NATIVE_SKIPCLASS`), since handle-keyed `SKIPMESH` cannot express a class and
    handles are not comparable across arms.
  - → detail: [p1-map-residual-is-lit-cutout-foliage-not-an-affine-shift.md](findings/p1-map-residual-is-lit-cutout-foliage-not-an-affine-shift.md)


  - ★ iter 50: **the S7-under-a-native-world regression is CLOSED** — it was never this seam: `tgfx_mesh_create`
    left the new VBO bound to `GL_ARRAY_BUFFER`, so Fast3D (which uploads on the *ambient* binding,
    `port/fast3d/gfx_opengl.cpp:897`) overwrote a mid-frame-created mesh's static VBO with its float vertex
    stream and that section drew foreign geometry. Fixed by saving/restoring the VAO + array-buffer binding
    around the create. `--mask s1,s2,s7 w8000` 6.99 → **1.14**, full `s1,s2,s3,s5,s6,s7` 7.28 → **1.50 (PASS)**.
    See [findings/s7-wedge-is-a-foreign-vbo-upload.md](findings/s7-wedge-is-a-foreign-vbo-upload.md).
## Phase 3 — Dynamic geometry (S8, S9)
- [x] S8 Particles (`CParticle__Draw`, `CParticleSystem__Draw`, `CScene__DrawParticles`): `tgfx_dyn_*` ring buffer, batched per texture/preset.
  - PARTIAL (iter 42): **the per-particle native draw landed on the EXISTING S2 dynamic marker transport — no new
  - **★ REGRESSION-CLASS DEFECT FOUND (iter 76), seam not actually correct:** the `particles` scene shows the seam
    **submitting** its billboards (20+ `D-1 cc=29 rm=13` draws over the watched pixel, right texture/blend/z) and
    **none of them painting** — they are depth-*compared* against the world while the reference's measured
    render-mode word (`0xc8112478`) has `Z_CMP` clear, i.e. the interpreter runs them `GL_ALWAYS`. The native
    replay's compare comes from the state published at the marker (the world batch's), because
    `tgfx_native_stage_dyn` (`port/src/tgfx_common.c:742`) stores `mesh/mat/dyn/ndyn/prim` and **no depth state**.
    That is why the S8 note's `mae 0.00` looked clean: its scene set had no particle that owned a pixel. Fix
    direction: snapshot `gfx_compute_depth_state()` at emit time into the staged record and apply it per record.
  - **★★ ITER 77: the "depth-compared where the reference does not" mechanism above is RETRACTED by measurement.**
    The reference's covering batch word `0xc8112478` has `Z_CMP` (`0x10`) and `Z_UPD` (`0x20`) **set** (`gbi.h:655`), so
    it runs `GL_LEQUAL` *with* a depth write; the billboards lose on a depth **TIE** with an S2 world mesh
    (`z24=4260347389` on both) under `ZMODE_XLU`→`GL_LESS` — and they paint the reference's exact pixel once that mesh
    is ablated (`TUROK_NATIVE_ONLYMESH=101`). No S8 state change is needed; the open question is S2's depth/order at
    that pixel.
  - → detail: [p3-the-blobs-are-s8-particles-depth-compared-where-the-reference-does-not.md](findings/p3-the-blobs-are-s8-particles-depth-compared-where-the-reference-does-not.md), [p3-particles-paint-once-the-world-is-out-of-the-way.md](findings/p3-particles-paint-once-the-world-is-out-of-the-way.md), [s8-particle-dynamic-draw-seam.md](findings/s8-particle-dynamic-draw-seam.md)
- [x] S9 FX/swooshes/water (`CFxSystem__Draw`, `CFxSystem__DrawSwoosh`): same dynamic path.
  - PARTIAL (iter 43): **the swoosh ribbon is the whole FX content, and it needed no new transport either** — it rode
  - → detail: [s9-fx-swoosh-native-seam.md](findings/s9-fx-swoosh-native-seam.md)
- [ ] P3 acceptance: particle capture parity incl. `docs/3DS_PARTICLE_OPACITY_TODO.md` cases.
  - PARTIAL (iter 75): **the oracle scene now exists and the seam is no longer vacuous.** Added
    `particles|200|240|TUROK_WARP=0 TUROK_FAKEINPUT=5` to the `SCENES` table (particles at `zw ≈ 0.95` in
    frustum, vs `0.99989` in every pre-existing scene) and measured `--mask all`: `mae 1.48` (inside the 2.0
    gate), `bad_pct 0.5804 %` (**outside** the 0.5 % gate), `max_delta 120`. The gate population is not S8:
    1032 of 1783 differing px (58 %) are **five ~20x31 blobs evenly spaced 65.7 px apart on the vertical
    centre line**, absent (not recoloured) in the native arm, and their producer is `COnScreen__DrawParticleLensFlares`
    (`src/PR/tengine/onscrn.c:1218`, called `:1188`) → the seven-ghost `lens[]` chain (`:1311`) — a 2D
    `COnScreen__*` draw, i.e. S10/S12 work. Next instrument: count whether the flare texrects are submitted at
    all under `TUROK_NATIVE=all` (both "never built" and "built and dropped" are distinguishable by a count).
  - **★★ CORRECTED (iter 76) — the S10/S12 attribution above is RETRACTED; the residual is S8.** The count the
    note asked for was run and it kills the flare hypothesis: the new `TUROK_GBI_TEXRECT` census shows frame 200 of
    the `particles` scene emits **8 texture rectangles in BOTH arms, byte-identical** — all point-filtered,
    `envA=255`, `fmt=0 siz=2` (RGBA16 HUD), at the health cluster and the air bar. **Zero bilerp / zero `envA=24`**
    rects, i.e. `COnScreen__DrawLensFlare` (`alpha[]=24`, `G_TF_BILERP`) drew nothing in either arm. The five blobs
    are instead the **S8 particle billboards**: the interpreter pixel watch at `(320,116)` names the owner as an
    8-triangle batch at `depth 0.991939` sampling a **32x32 CI4 sprite** (`fmt=0200 bytes=512`) with
    `prim=e3f517ff`. The **native arm submits 20+ dynamic draws over that pixel** (`D-1 cc=29 rm=13`, right
    texture/blend/z) and **none changes it**. Mechanism named: the reference's measured render-mode word
    `0xc8112478` has `Z_CMP`/`Z_UPD` clear, so the interpreter runs those billboards with **no depth compare**
    (`GL_ALWAYS`) — while the native replay applies `compare=1` (the state published at the *marker*, i.e. the
    world batch's, since `tgfx_native_stage_dyn` carries no depth state) and so rejects all 20 against a world
    surface at the same depth. Fix direction: give the staged record a depth field snapshotted at emit time.
  - → detail: [p3-the-blobs-are-s8-particles-depth-compared-where-the-reference-does-not.md](findings/p3-the-blobs-are-s8-particles-depth-compared-where-the-reference-does-not.md)
  - **★★ CORRECTED AGAIN (iter 77) — the iter-76 MECHANISM is refuted (the S8 blob attribution stands).**
    `0xc8112478 & 0x10 = 0x10` and `& 0x20 = 0x20` (`gbi.h:655`), so the reference's covering batch runs
    `Z_CMP`+`Z_UPD` → `GL_LEQUAL` **with** a depth write — not `GL_ALWAYS`. The particles are rejected on a depth
    **TIE**: the S2 mesh `M101` writes `z24=4260347389`, the sprite's depth is the same code, and the dyn draw maps
    `ZMODE_XLU` → `GL_LESS` (`dst=1,0,1,0,2`, live `glf=0x201`; the same arm `gfx_opengl.cpp:813-822` uses, so the
    state is faithful). Positive control: `TUROK_NATIVE_ONLYMESH=101` (world ablated, dyn transport intact) makes
    the billboards paint the reference's **exact** pixel — `(93,77,45)` vs `(61,49,28)`, and the delta is the added
    sprite. `--mask s1,s2` on `particles` = `mae 1.48 / bad_pct 0.5788 %` ≈ `--mask all` (`1.48 / 0.5804 %`) ⇒ the
    S8 seam currently contributes nothing to the gate because every billboard is occluded, **not** because it is
    correct. The residual is an **S2** depth/order divergence at one pixel, not an S8 depth-state bug — snapshotting
    a per-record depth state (iter 76's named fix) would have changed nothing.
  - → detail: [p3-particles-paint-once-the-world-is-out-of-the-way.md](findings/p3-particles-paint-once-the-world-is-out-of-the-way.md)
  - side observation: `docs/gbi-free/golden/` has no `fx6000.png` although `SCENES` lists that scene although `SCENES` lists that scene — a
    pre-existing gap in the P0.3 set (every other scene has its golden). `particles.png` was captured this turn.
  - → detail: [p3-particle-scene-lands-and-the-residual-is-a-flare-ghost-chain.md](findings/p3-particle-scene-lands-and-the-residual-is-a-flare-ghost-chain.md)
  - **iter 79: the owning draw is named, the quantisation probe is refuted, and the iter-77 `ONLYMESH=101`
    "positive control" is RETRACTED (handle renumbering).** At `(320,116)` in `particles` both arms draw the world
    identically (`z=0.992718`, `(47,47,36)` — S2's world depth is *correct* here), and then the second draw diverges:
    the reference's flush #2 (`prim=e3f517ff env=ffffff64` 32x32 CI4, `z=0.991939425`) paints `(93,77,45)`, while the
    native arm's stage mesh `M101` (`prim=e3f517ff env=ffffffff`, `z=0.991939`) paints `(61,49,28)` and then
    depth-ties the correct dynamic `D-1` draws out. `TUROK_NATIVE_MESHLOG=101` shows `M101` is a **reused world prop**
    — 12 verts / 20 tris, an 18 x 70 x 66 box, content-hash `5ec50fe3c1797a0e` stable over 12+ placements,
    `prim=e3f517ff` flame-yellow — i.e. the torch, which the reference also draws at the same depth with the same
    prim. The colour delta is exactly additive: `(61,49,28)+(32,28,17)=(93,77,45)`, uniform across channels (not fog,
    not a gain) ⇒ the reference emits a **second, additive self-illumination pass** at this pixel that the native arm
    omits (`M101` carries `fl=0000000f` TEXGEN = the pass-1 draw). `TUROK_NATIVE_QUANT=0` reproduces the identical
    `z24=4260347389` and pixel, so iter 77's probe #1 is closed. **Retraction:** the iter-77 `ONLYMESH=101` arm paints
    `(93,77,45)` because arming the watch shows the painter there is `D-1` (dynamic), not `M101` — `mesh_skipped()`
    runs at STAGE time so ablating meshes renumbers the survivors (the documented handle-order trap,
    `s7-shadow-seam-breaks-under-native-world.md` §45). The observation (the S8 dynamic draws hit the reference pixel
    when unoccluded) stands; the inference that it proves the S8 seam correct by way of `M101` is withdrawn.
    Next: count the reference's torch-material draws against the native arm's (pass-emission gap) or decode `cc=6`
    against `geometry.c:623` for a dropped second cycle. P3 remains partial.
  - → detail: [p3-m101-is-the-torch-and-the-native-arm-omits-an-additive-pass.md](findings/p3-m101-is-the-torch-and-the-native-arm-omits-an-additive-pass.md)

## Phase 4 — 2D & map (S10, S11, S14)
- [ ] S10 HUD/text/menus (`COnScreen__*` in onscrn.c, gfx16bit.c, `CPause__*`, options.c): 2D sprite batcher `tgfx_2d_quad`/`tgfx_2d_fill`, ortho pass.
  - PARTIAL (iter 59) — **design landed + the backend prim kind; the consumers are next.** The seam cannot
    call `tgfx_2d_quad()` directly from the DL build phase (that paints the HUD before the world — the S2
    draw-order inversion, `adversarial-draw-order-inversion.md`), so a 2D draw rides the existing
    `gDPNoOpTag`/`tgfx_native_stage_dyn` transport and is replayed with an **identity MVP** (a
    `gSPTextureRectangle` has no matrix in the DL at all: `port/fast3d/gfx_pc.cpp:2788-2817`). Landed this
    turn: `TGFX_PRIM_QUADS_NDC` (append-only; 4 NDC verts = one strip quad, cull off, depth/blend from the
  - **★ iter 80 — the first CONSUMERS are landed and the arm is not yet trustworthy.** `COnScreen__Draw16BitGraphic`
    and `COnScreen__Draw16BitScaledGraphic` (`src/PR/tengine/onscrn.c:3043` `on16_tex` CPU precombine of
    image-RGB x opacity-alpha, `:3086` `on16_stage` = 4 NDC verts + one NOOP marker per block) now stage native
    quads; `tgfx_hud_ndc` (`port/src/tgfx_gl.c:776`, C3D stub `tgfx_c3d.c:357`) supplies the screen->NDC mapping.
    Verified drawing: 40 staged blocks/frame at `w0`, rects at the life-force readout
    (`x 18..87, y 248..268`); `TUROK_NATIVE=0` and `TUROK_HUD=0` stay byte-identical. **Two fixes found while
    landing it:** the texrect divisor is HALF the screen (160/120, not 320/240 — the first cut compressed the
    whole HUD toward the centre), and a `TGFX_PRIM_QUADS_NDC` quad must zero `u_uvBias` because the interpreter's
    half-texel bias is inside `if (!is_rect)` (`port/fast3d/gfx_pc.cpp:2135-2145`). **The A/B is FAIL and NOT yet
    attributable:** `--mask s10` measures `w0 mae 0.61` / `pause mae 3.77` even with zero `[hud]` lines, because
    `textload.c:407` gates the native TEXTURE decode on `TGFX_SEAM_TEXTURE_USERS` = `S2|S6|S8|S9|S10`
    (`port/include/turok_gfx.h:57`) — a seam bit is not a seam arm. Next: `--mask s2,s6,s8,s9` vs `--mask all`.
  - → detail: [s10-hud-2d-seam-design.md](findings/s10-hud-2d-seam-design.md),
    [s10-native-hud-quads-land-and-the-divisor-was-half-the-screen.md](findings/s10-native-hud-quads-land-and-the-divisor-was-half-the-screen.md)
- [x] S11 Automap (`CEngineApp__DrawMap`, `DoDrawMap`): `gspL3DEX` lines → `TGFX_PRIM_LINES` segments staged per matrix scope (two scopes: `mMap` region/player/enemy lines, `mIdent` compass), expanded to screen-space quads in the backend with the interpreter's own `gfx_sp_line3d` formula. `map` scene **`mae 0.82`** (was `22.08`).
    **iter 51: `mae 0.82` is confirmed but `max_delta 184` remains — ONE reference pixel of saturated yellow
  - → detail: [s11-automap-line-seam.md](findings/s11-automap-line-seam.md)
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
