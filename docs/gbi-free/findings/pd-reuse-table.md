---
title: "Perfect Dark native-renderer reuse table (spec §7 REFERENCE)"
project: turok
branch: experimental/gbi-free
date: 2026-11-28
status: reference
confidence: high
tags: [gbi-free, native-renderer, perfect-dark, reuse, playbook, 3ds]
related:
  - gdx3ds-reuse-table.md
  - game-fed-transform-seam.md
  - material-mapper-mode-ids.md
  - native-draw-seam.md
  - native-texture-seam.md
  - gbi-free-hal-skeleton.md
---

# Perfect Dark native-renderer reuse table

`../perfect_dark` is a **parallel in-flight port doing the IDENTICAL job** — replacing the Fast3D
GBI interpreter with a native Citro3D renderer on 3DS — and it is **well ahead of Turok** on many
seams. Its mature native HAL is `port/include/pdgfx.h` (+ the `pdgfx_*.h` family) and its
implementation is `port/src/pdgfx_c3d.cpp` (11k lines) over the shared
`port/fast3d/gfx_citro3d.cpp`. This note is the spec §7 deliverable: the reuse / adapt / skip
table, the HAL diff, the divergences in code we already wrote in iters 2–7, and the transferable
failure catalogue + dead ends.

Spec §7: *"Output first: a table of PD components with reuse / adapt / skip and one line of
reasoning each. Do not write code until that table is reviewed."* — This retro-validates S1–S4
(written before it existed). Verdict at the bottom: **our architecture is sound and matches PD's
proven shape; four specific mechanisms should be revised** (flagged **★ DIVERGE** below).

---

## Semantics divergences that bound every "reuse"

* **Microcode / GBI generation.** PD is a **decomp on F3DEX2** (via libultraship-style macros and
  its own retained-DL lifter). Turok is the **original Iguana source on F3DEX 1.x No-Nearclipping**
  via the Banjo-derived Fast3D. Opcode/`Gfx`-word parsing, macro encoding and the near-clip story
  differ; anything that reads raw `Gfx` must be re-derived.
* **Where geometry comes from.** PD *lifts* geometry out of walked display lists (that is the whole
  reason its failure catalogue is about capture-tee callees). Turok **builds meshes from a native
  polystream** at `CGeometry__Decompress` — the spec §0 correction. We do NOT need PD's DL-to-mesh
  lifter (`PdMESH` capture, bone-slot extraction from a walk); Turok's S1 already produces
  `TGfxMesh` directly, and the P0.1 census proved node matrices are **not** in section DLs.
* **Actors are rigid, not skinned.** PD's model path is a bone-palette GPU skinning machine
  (`pdgfxSetBonePalette`, ≤20 affine bones, `pdgfx.v.pica` `mova a0.x, inbone`). Turok models are
  **rigid node hierarchies** (one `gSPMatrix` per node, then a part draw) — no cross-matrix vertex
  stitching per the P0.1 census. **The whole bone-palette mechanism is skipped** (see table).
* **Our Fast3D/Citro3D backend is already PD-derived.** `port/fast3d/gfx_citro3d.cpp` in this repo
  is copied from PD's — so much of PD's *backend* (swizzle, TEV builder, fog LUT, stereo replay)
  is already physically present here; "reuse" for those means **use the copy we already vendored**,
  not re-import.
* **Where matrices come from.** PD reads live matrix state **inside the walk**. Turok builds the
  whole DL first; the S2 marker/replay path (iter 7) hands the native draw the interpreter's live
  `rsp.MP_matrix` *at the marker*, which is functionally PD's in-walk snapshot. See **★ DIVERGE-1**.

---

## Component table

Citations are `../perfect_dark/<file>:<line>` unless noted.

### A. Retained resources / mesh build

| PD component | What it does | Turok verdict |
|---|---|---|
| `port/include/pdgfx.h:118` `PdMeshDesc` (+ `:378` `pdgfxMeshCreate`); impl `port/src/pdgfx_c3d.cpp:1194` | Retained mesh: static stream (`uv f32 + pos s16 + bone u8`, `pdgfx.h:103-136`), varying colour stream, `u16` index buffer, material **batches** | **Adapt.** Turok's `tgfx_mesh_create` (`port/src/tgfx_gl.c`, `tgfx_c3d.c`) has the same shape (linearAlloc VBO/IBO + content hash) but takes the **native N64 `TGfxVtxN64`** layout, not PD's normalized one. One `TGfxMesh` per Turok **section** = one material run, so PD's batch array is unnecessary (see D). Keep the separate static/varying split idea for morph/dynamic recolour. |
| `pdgfx.h:99-100` handles are **opaque pointers** with `pdgfxMeshFree`/`pdgfxMaterialFree` + a documented ownership contract (`pdgfx.h:487-492`, impl `pdgfx_gbi.c:56-70`) | Guaranteed release, no leak | **Reuse the contract.** Our open S1 item *"mesh handles not freed on cache-entry eviction"* is exactly what PD's ownership rule exists for — and it is **failure-catalogue #1** (pool-id recycling) waiting to happen. Add `tgfx_mesh_release`/`tgfx_tex_release` calls on cart-cache eviction. |
| `pdgfx.h:378` `pdgfxMeshCreate` returns NULL; `:386-405` `pdgfxMeshFailStage/MainKB/LinKB`, `:421` live/peak KB, class-peak string | 5 distinct alloc-failure paths + measured footprint | **Adapt (diagnostics).** Directly serves our P0.2/Old-3DS fit question once a device is available. Not needed for PC parity. |
| `pdgfx_c3d.cpp:1645` `pdgfxMeshUpdateColors`, `:1696` `pdgfxMeshUpdateUV` | Dirty-region re-upload into the varying/static stream | **Adapt later (S3 morph / S8 dynamic).** Maps to our *"morph sections mutate verts in place so a VBO would be stale"* open item. |

### B. Material / TEV

| PD component | What it does | Turok verdict |
|---|---|---|
| `pdgfx.h:100,168` `PdMaterial` "owns a precompiled TEV chain + texture refs + state"; `:459` `pdgfxMaterialCreate`; impl `pdgfx_c3d.cpp:3172` `applyMaterial` | TEV chain built **once at create**; per-draw bind is a dedup'd state apply | **Reuse the model, derive the chain ourselves.** Our `TGfxMaterial` is a value struct (key+tex+prim/env+tex_scale), and the C3D backend has **no TEV builder yet**. When `tgfx_c3d.c` native draw lands, build the TEV stages exactly as PD's `applyMaterial` does (via `gfx_citro3d.cpp applyCmdState` / its `buildTev`). |
| `pdgfx.h:483` `pdgfxMaterialSetTileScroll`, `:484` `pdgfxMaterialSetPrimEnv` | Animated tile scroll / prim+env update per frame | **Adapt.** Turok has animated world textures (torch flames etc.) and prim/env changes; the `set..`-on-material idiom is cleaner than re-keying. |
| `port/fast3d/gfx_citro3d.cpp` (PD-derived, already vendored here) `applyCmdState` + `buildTev` + per-stage words | The N64 CC → PICA TEV translator | **Reuse the vendored copy.** This is already physically in our tree; PD's field-by-field diff lesson (SPEC.md §3.5: include TEV **scale** + **buffer** words) applies to it. |
| `pdgfx.h:164-188` `PdMaterialDesc` carries `shader_id0/_id1` as **log-normalised** ids + a folded `foldPrg`, with a long warning that round-tripping a shader id through `gfx_generate_cc` synthesises a **non-existent combiner** (`pdgfx.h:170-187`) | The single most expensive PD bug class (phantom programs) | **★ DIVERGE-2 (in our favour).** We do NOT re-derive a program from an interpreter id. `turokMaterialFromSection()` copies the game's own `current_combine_mode`/`current_render_mode` (1:1 numeric enums, `_Static_assert`-ed to `geometry.h`) straight into `TGfxMaterialKey`. That is drift-proof by construction and avoids PD's phantom-combiner class entirely. Keep it. |

### C. Per-frame transforms / uniforms

| PD component | What it does | Turok verdict |
|---|---|---|
| `pdgfx.h:518` `pdgfxSetModelView`, `:521` `pdgfxSetProjection`, impl `pdgfx_c3d.cpp:2600/2636` | Per-frame object→view and view→clip | **Adapt — but see ★ DIVERGE-3.** PD's replay gets the live MVP from the walk; our S3/S4 game-fed mirror (`tgfx_set_projection_n64mtx` at `camera.c:1128`, `romstruc.c:2522`) is now **redundant** for the world draw because the S2 marker replay already receives `rsp.MP_matrix`. |
| `pdgfx.h:519` `pdgfxSetBonePalette` (`≤20` affine 4×3 bones), `pdgfx_c3d.cpp:2613` | GPU skinning palette | **Skip.** Turok actors are rigid nodes (P0.1 census: zero `G_MTX` in sections); a per-node matrix is a plain modelview load — no palette, no `mova`. |
| `pdgfx.h:520` `pdgfxSetLights` (`PdLights`, `:366`, ambient + ≤2 dirs) | Frame lights | **Adapt.** Turok's N64 supports up to 7 dirs + ambient; our `tgfx_set_lights` already takes `n≤7`. PD caps at 2 because PD's game uses 2 — do not copy the cap. |
| `pdgfx.h:533` `pdgfxSetLiveFog(mul,offset,colorABGR)` + `:559-561` Get/Restore/RecordSetFog | Live fog values are **pending state** snapshotted per record at its stream position (because they are global animated registers) | **★ Reuse — important.** Turok's fog (`docs/3DS_FOG_INVESTIGATION.md`) is the same "global animated register" shape. Do NOT freeze fog into the mesh; snapshot at replay, same as PD. Our `tgfx_set_fog` is currently unfed. |
| `pdgfx.h:592` `pdgfxSetAspect(scaleK,ofs,enabled)` | Letterboxed-panel aspect fold, reset per frame | **Adapt.** Turok has widescreen Hor+ (`g_turok_aspect`) and a 270°-rotated 3DS panel; the aspect fold belongs in the native transform chain, reset per frame. |
| `pdgfx.h:506` `pdgfxMatCacheInvalidate`, `:515` `pdgfxNotePipelineLost`, impl `pdgfx_c3d.cpp:4361` `applyMaterialCached` | Shadow the last-applied effective material; **any other code that programs shared state must invalidate it** | **★ Reuse — required for the C3D coexistence.** Our `tgfx_gl.c` has `s_bound_key` dedup; the **C3D backend will share the GPU with Fast3D**, so when Fast3D's `applyCmdState` programs depth/blend/alpha/TEV the native shadow is stale. PD has the exact hook. Add `tgfx_mat_invalidate()`/`tgfx_note_pipeline_lost()` to `turok_gfx.h` (see merged interface). |

### D. Frame / ordering / record-replay

| PD component | What it does | Turok verdict |
|---|---|---|
| `pdgfx.h:607-623` + `pdgfx_gbi.c:1-40` — the **permanent oracle** rule: never delete the GBI path; it is the PC-GL reference and the A/B oracle | The single most important transferable *policy* | **★ Reuse the policy verbatim.** Our spec §7 Phase 5 "remove Fast3D from the game path" must mean **gate it off, keep it buildable** (Fast3D stays as the debug/reference backend), not delete it. Adopt PD's `SPEC-finish §1.1`. |
| `pdgfx.h:624` `pdgfxDraw` no-op + the long `:607-623` note: a **direct-record entry point cannot preserve draw order**; "the command stream is the ordering authority"; record from **inside the walk** | The ordering rule | **★ DIVERGE-1 (reconsider).** Our S2 marker (`TGFX_NATIVE_TAG_MASK 0x74520000`, `gfx_pc.cpp case G_NOOP → tgfx_native_replay(idx, rsp.MP_matrix)`) is *game-emitted* — which is exactly the "marker" design PD's header says the code does **not** use (PD's `0x4E41` is never emitted; PD records from inside the walk). Functionally ours is **equivalent to PD's in-walk record** because the marker is consumed at the section's DL slot and receives the live `MP`; the ordering property is preserved. The difference is transport (a consumed DL word vs a direct call). It works and is verified, but PD deliberately moved away from it — worth revisiting if we hit DL-slot pressure or a NOOP-range collision. |
| `pdgfx.h:736` `pdgfxRecordNative`, `:756` `pdgfxReplayNative`, `pdgfx_c3d.cpp:5860` | Snapshot a draw's per-record state; replay per eye | **Reuse the compaction (S4/frame).** Our staging list (`tgfx_common.c`) is the same idea with far less per-record state. PD snapshots projection/palette/aspect/fog/texgen/lights per record — we currently snapshot only `mesh+material`; PD's list is the checklist for what the C3D replay must carry. |
| `pdgfx.h:639` `pdgfxFrameBegin` (rewinds frame pools), with the **end-of-`end_frame` placement** rule (`pdgfx.h:630-638`) | Reset the frame-scoped record/imm pools **after both eyes** | **★ DIVERGE-4 → failure-catalogue #7.** Our `tgfx_native_begin_frame()` resets the staging list at **start-of-frame** (`turok_gfx.c:76,114`). Safe on PC mono (list consumed within the same `gfx_run` before the next StartFrame), **unsafe once 3DS stereo replays the list twice** — the GPU may still read a slot the next frame overwrites. Move the reset to end-of-frame for the C3D/stereo path. |
| `pdgfx.h:91-99` backend selection (`PDGFX_BACKEND_C3D` vs `_GBI`), both backends keep *behaviourally identical* semantics | Two backends behind one API; the GBI one is the oracle | **Reuse the pattern.** Our `tgfx_gl.c` / `tgfx_c3d.c` split is the same. PD's `pdgfx_gbi.c` (`:1-40`) is the best reading for what each HAL call must *mean*. |
| `pdgfx_c3d.cpp:4500` `pdgfxNearClipEnabled`, `:4709` `ncClipTriangle`, `:4881` `ncClampTriangle` (PD's CPU near-clip) | The native replay has **no** near-clip; the interpreter does (§29), so PD re-implements Sutherland–Hodgman + all-behind clamp | **★ Reuse — critical for Turok's `gfx_c3d.c`.** Turok's Fast3D is **F3DEX NoN** (no hardware near-clip) and `gfx_pc.cpp` software-near-clips straddling tris. Our **GL** native path is safe (GL hardware-clips in clip space), but the **PICA has no near-clip** — the C3D native draw MUST reproduce the interpreter's clip, exactly as PD does. |

### E. Immediate / dynamic geometry (S8/S9/S10)

| PD component | What it does | Turok verdict |
|---|---|---|
| `pdgfx.h:685` `pdgfxImmMaterial`, `:691` `pdgfxImmQuad`, `:694` `pdgfxImmTris`, `:698-702` clone/commit/free | Frame-scoped bump pools for per-frame 2D/FX geometry (no calloc, no texture pin) | **Reuse the pattern** for our S8/S9 `tgfx_dyn_*` and S10 `tgfx_2d_*`. PD's pool rewound at frame end (not start) is the same #7 rule. Vertex order for a rect is documented as ul/ll/lr/ur + tri(ul,ll,ur)+tri(ll,lr,ur) `/byte-identical to gfx_draw_rectangle`/ — adopt for our 2D batcher. |
| `pdgfx_hud.h:1-40` — game-side HUD 2D **record** path; `pdgfx_imm.h` — native immediate path | Stop building GBI words for HUD; carry state words in a shadow | **Adapt later (S10).** Our S10 will need the same "record state + rect" idea; PD's `PDHUD_C_OM` shadow class list (`pdgfx_hud.h:108`) is a ready checklist. |
| `pdgfx_frame.h:1-40` — `PD_FRAME_LIST`: the game appends an entry and writes `G_ENDDL` into the old marker slot; the executor walks each chunk then replays the entry | Replaces "the walk reaches a marker" with "the game appended an entry" | **Skip (for now).** Superseded by S2's marker protocol for Turok's single-DL-per-frame world; revisit only if we need to remove the walk for HUD/FX ordering. |

---

## PD HAL vs our HAL — the spec §7 diff + merged interface

**What PD has that we don't (worth adopting):**
1. **`pdgfxMatCacheInvalidate()` / `pdgfxNotePipelineLost()`** — mandatory for a Fast3D/native C3D
   coexistence (`pdgfx.h:506,515`). **Add to `turok_gfx.h` as `tgfx_mat_invalidate()` /
   `tgfx_note_pipeline_lost()`** and call them from `gfx_citro3d.cpp`'s state sites once the C3D
   native draw exists.
2. **A material that owns a compiled TEV chain + pinned textures** (`PdMaterial`), vs our value
   `TGfxMaterial`. Our GL backend re-derives state per bind; the C3D backend will need the compiled
   chain. **Recommendation:** keep `TGfxMaterial` as the *key/description* (drift-proof, DIVERGE-2)
   and let `tgfx_c3d.c` internally cache a compiled TEV chain keyed by it — the best of both.
3. **Explicit frame-scoped pools with end-of-frame rewind** (`pdgfxFrameBegin` placement). Adopt
   the placement rule.
4. **`tgfx_set_aspect(scaleK, ofs, enabled)`** — add to the HAL.
5. **`tgfx_set_bone_palette`** — **do NOT add** (rigid nodes).
6. **Per-record state snapshots** (fog/lights/texgen/aspect) — the checklist for what the C3D
   replay records. Our staging list must grow these when C3D lands; do not freeze them in the mesh.

**What we have that PD should not overwrite (Turok-specific wins):**
* `TGfxCombine`/`TGfxRender` **1:1 with the game's own numeric mode ids** (`turok_gfx.h:...`,
  `_Static_assert` in `geometry.c`) — no shader-id round-tripping (PD's phantom-combiner class).
* **Native polystream mesh build** (no DL-lift, no capture tee) — sidesteps PD failure #s 1–4,6.
* `tgfx_native_draw_supported()` backend capability query so a backend that cannot draw natively
  keeps Fast3D — PD uses build-flag backend selection; ours is a runtime query. Both fine.

**Proposed merged `turok_gfx.h` additions (no removals):**
```c
void tgfx_mat_invalidate(void);         /* Fast3D programmed shared state; drop the native shadow */
void tgfx_note_pipeline_lost(void);     /* interpreter pipeline bound; native must rebind       */
void tgfx_set_aspect(float scaleK, float ofs, int enabled);
void tgfx_native_end_frame(void);       /* rewind the staging list AFTER both eyes (C3D/stereo) */
```

---

## Divergences in code we already wrote (S1–S4, iters 2–7)

| # | Where | PD's approach | Verdict |
|---|---|---|---|
| **1** | S2 marker `TGFX_NATIVE_TAG_MASK 0x74520000` (`turok_gfx.h`, `gfx_pc.cpp` `G_NOOP`) | PD records from **inside the walk**; its `0x4E41` marker is *documented but not emitted* (`pdgfx.h:607`) | **Works, ordering-correct; flagged for reconsideration.** Cosmetic transport diff; do not churn while it verifies byte-identical. |
| **2** | `turokMaterialFromSection()` copies game numeric modes | PD captures interpreter shader ids then folds a program (phantom-risk) | **We are better.** Keep. |
| **3** | S3/S4 game-fed mirror (`camera.c:1128`, `romstruc.c:2522`) | PD reads live MVP inside the walk | **Redundant for the world draw now** (the S2 replay gets `rsp.MP_matrix`). Keep only if a pass needs state absent from the DL; otherwise it is dead weight. |
| **4** | `tgfx_native_begin_frame()` at **start-of-frame** (`turok_gfx.c:76,114`) | PD rewinds at **end of end_frame** after both eyes | **Must change before the C3D/stereo native draw** (failure-catalogue #7). Safe on PC mono today. |
| **5** | `TGFX_VTX` uv as s16 10.5 + shader `tex_scale` | PD bakes `u*su, 1-v*sv` into f32 UVs at compile | **Adapt if the f24 texcoord-magnitude class bites.** PD's bake removes it; ours re-introduces it. |
| **6** | Mesh/texture handles not freed on eviction (S1 open item) | PD has an explicit ownership contract + `*Free` | **Fix** — failure-catalogue #1. |

---

## Transferable failure catalogue (PD `docs/gbi_removal/SPEC.md:§3`) → Turok applicability

1. **Texture-pool ids recycled under retained draws** → applies (our unfreed handles, #6).
2. **View-dependent culling frozen into a retained mesh** → our S1 meshes are built with full
   section geometry and cull per-frame in GL/PICA — **inherently safe**, keep it that way.
3. **Per-material dedup destroys painter's order** → our sections are single-material and emitted
   in DL order; **do not introduce material batching** that reorders (S8/S9 must batch per *run*,
   not globally).
4. **Draw-time texture/UV rewrites lost** → morph sections (S1 open item) are the same class.
5. **Per-draw GPU state not mirrored (incl. TEV scale/buffer)** → the C3D `applyMaterial` must be a
   field-by-field mirror of Fast3D's `applyCmdState`.
6. **A guard inside the replaced path fires once** → n/a until we substitute a pass.
7. **Frame-ordering of the record array** → **★ DIVERGE-4** (our start-of-frame rewind).
8. **Bone slots keyed by walk order** → n/a (rigid nodes, no bones).
9. **Partition by triangle, never vertex** → n/a (no bone partition).
10. **Fixed memory budgets starve other configs** → adopt PD's measured-sizing discipline for the
    3DS linear heap (relevant to our Old-3DS tier).

## Proven dead ends to NOT retry (PD `SPEC-finish §6`)

* **Cache-flush coalescing** — wedges the real GPU; attack primitive *count*, not flush position.
* **GPU-MVP** — "−22% on hardware, removed". **BUT read the scope correction
  (`../perfect_dark/docs/3ds_native_gfx_spec.md:54-80`):** that −22% measured GPU transforms
  *bolted onto the interpreter* (walk stayed, CPU still touched every vertex, trivial-reject
  disabled). **Native retained-mode GPU T&L is the proven architecture** (Forsaken, DaedalusX64).
  ⇒ Our spec §3 "PICA vertex shader does the MVP" is correct; do **not** interpret the dead end as
  a veto on native GPU MVP — only as a veto on a GPU-MVP retrofit of the Fast3D interpreter.
* **Native draw-call batching** (`adjIn=0`, already one batch per material) → do not build
  adjacent-batch coalescing; the lever is atlasing.
* **DL/DrawCmd cache, per-triangle state memoization, pack hoist, direct emit, lazy variance scan**
  → hardware washes.
* **`PD_PDGFX_XLU_UNSAFE`** (−3 rooms), **`PD_PDGFX_BSP_SORT`** (no-op on single-leaf data),
  **>60-bone models** (empty family) → n/a to Turok.

## Top borrows, ranked

1. **The permanent-oracle policy** (`SPEC-finish §1.1`) — gate Fast3D off, never delete it.
2. **The native near-clip** (`pdgfx_c3d.cpp:4500/4709/4881`) — mandatory for the PICA C3D native draw
   (Turok is NoN; PICA has no near-clip).
3. **Material-cache invalidation on interpreter state changes** (`pdgfx.h:506/515`) — required for
   the Fast3D ⇄ native C3D coexistence.
4. **Live-fog-per-record / end-of-frame pool rewind** — the two per-frame-state rules that PD
   learned the hard way (failure #7, §44.331).
5. **PD `applyMaterial` as the TEV-chain reference** for `tgfx_c3d.c`.

## Implications

* **No architectural rework needed.** S1 (polystream mesh), S2 (numeric-mode material + marker
  draw), S3/S4 (transform) all match PD's proven shape; the numeric-mode material is *better* than
  PD's folded-program route for this codebase.
* **Four concrete revisions** before the C3D native draw: (1) add mat-invalidate/pipeline-lost,
  (2) move the staging rewind to end-of-frame, (3) add the native near-clip, (4) free mesh/texture
  handles on eviction. None of these block the current PC-only S2 work.
* **Forward note for any GBI-removal port:** read PD's SPEC.md §1–§3 and this table *before*
  writing the native backend; the failure catalogue + dead ends save whole sessions.
