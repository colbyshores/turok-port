---
title: "S2 material mapping: 1:1 HAL enums against the game's numeric combine/render mode ids, and the transform coupling that gates the native draw"
type: finding
status: active
created: 2026-11-28
updated: 2026-11-28
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# S2 material mapping: 1:1 HAL enums against the game's numeric combine/render mode ids

## Finding
`CGeometry__SetCombineMode` and `CGeometry__SetRenderMode` (`src/PR/tengine/geometry.c`) are
not free-form: every branch passes one of a **fixed, numbered** set of macros declared in
`src/PR/tengine/geometry.h` — `G_CC_*__G_CC_*` 0..34 ("Valid combine modes") and
`G_RM_*__G_RM_*` 0..26 ("valid render modes"). These numeric ids are the switch case labels,
and `CGeometry__SetCombineMode`/`SetRenderMode` already store the chosen id in the file-scope
`current_combine_mode` / `current_render_mode` globals before emitting the `gDPSetCombineMode`/
`gDPSetRenderMode` command.

So the HAL material mapper does **not** need to re-walk `DrawSection`'s decision tree (which is
what the spec §4 Phase 1 step 3 implies). Instead:

- `TGfxCombine` / `TGfxRender` (`port/include/turok_gfx.h`) are declared **in the exact
  same order** as geometry.h's ids, and `geometry.c` asserts it at compile time:
  `_Static_assert((int)TGFX_CC_BLACK_PRIMALPHA_PASS2 == G_CC_ROB_BLACK_PRIMALPHA__G_CC_PASS2)`
  and the render equivalent. A reorder on either side fails the build.
- `turokMaterialFromSection()` copies `current_combine_mode` / `current_render_mode` straight
  into `out->key.combine` / `out->key.render` — **one decision tree, zero drift risk**. The
  non-combiner material fields (fog/lighting/cull/texgen/clamp/mirror flags, prim/env colours,
  texscale) are derived from `CGameSection.m_dwMatFlags` and mirror `DrawSection`'s geometry-mode
  block exactly (notably fog is ON *unless* `MATERIAL_SHADE_ALPHA`).

Coverage was verified with an env-gated census (`TUROK_MAT_CENSUS=1`) that logs every distinct
`(combine, render, flags)` triple the live game produces. Warps 0/2000/3000/6000/8000 emit only
in-range ids (cc ≤ 19, rm ≤ 11) and **zero UNMAPPED**. The full 0..34 / 0..26 enums are still
filled because particles/fx/onscrn/romstruc (later seams) use the higher ids.

## Evidence
- Mode ids: `src/PR/tengine/geometry.h:154-208` (combine 0..34), `:210-240` (render 0..26).
- Emit + global store: `geometry.c` `CGeometry__SetCombineMode` (sets `current_combine_mode`),
  `CGeometry__SetRenderMode` (sets `current_render_mode`).
- Mapper: `geometry.c` `turokMaterialFromSection` (PLATFORM_PORT block before `CGeometry__DrawPart`).
- Enum + asserts: `port/include/turok_gfx.h`, `geometry.c` top-of-file `_Static_assert`s.
- Census run (retail ROM, TICK=0/FPS=0, 140 frames each): no `[matcensus] UNMAPPED`; distinct
  world triples seen e.g. warp0 `cc=13 rm=9/10/11/6/8`, `cc=19 rm=8/10`, `cc=4 rm=1`, `cc=6 rm=8`.
- Default unaffected: `tools/golden_capture.sh` w0/w6000 pixel-SHA-256 identical to the committed
  golden; 3DS `ralph_emu_check.sh` BOOT_OK (foggy-temple frame renders).

## Applies to
- **S2** (this seam) and any later seam that produces a `TGfxMaterial` (S5-S14 reuse the enum).
- **Any GBI-removal port whose engine dispatches combine/render through a fixed enum.** If the
  engine keeps a "current chosen mode" global (common: it needs it to skip redundant emits), map
  the HAL enum 1:1 to that id and static-assert it, instead of porting the whole decision tree a
  second time. This is the difference between one source of truth and two that drift.
- **Backend implementers:** `TGfxRender` is most usefully a *semantic* set (opaque / xlu /
  xlu+zupd / cloud / alpha-test / 2D / invisible); the 27 N64 ids collapse onto it. `apply_render_state`
  in `tgfx_gl.c` groups them.

## Implications
1. **The native draw (S2 part 2) is blocked on the transform, not the material.** Turok builds
   the *entire* frame's display list first (`BuildDispList`) and only then runs Fast3D over it
   (`turokGfxRun` → `gfx_run`, `port/src/turok_gfx.c`). `CGeometry__DrawSection` is called during
   **build**, so at that moment Fast3D has no live modelview/projection — the `gSPMatrix` commands
   are still sitting in the buffer and `gfx_pc`'s `rsp.MP_matrix` is one frame stale. A native
   `tgfx_draw_mesh` emitted from `DrawSection` therefore has no correct matrix unless the game also
   feeds a CPU-side mirror.
2. **Two viable designs for the draw**, both used by prior art:
   - *Interpreter-recorded* (what PD/gdx-3ds do): record the native draw into a retained list, or
     dispatch it from inside the interpreter when it reaches the section's `gSPDisplayList`, and
     read `gfx_pc`'s live matrices there; replay/execute once per gfx task. Needs a small, contained
     handoff in `gfx_pc.cpp` (currently off-limits per the task template unless the spec authorises it).
   - *Game-fed mirror*: emit `tgfx_load_n64mtx`/`tgfx_mul_n64mtx`/`tgfx_set_projection` wherever the
     game emits `gSPMatrix` (camera.c projection ~line 1128; romstruc.c object/node matrices). This
     is the S3+S4 seam and is the spec's stated model ("top uploaded as a uniform per draw", §2 S3),
     but it means **S2 cannot fully render in isolation** — it renders only once S3/S4 feed the stack.
3. Consequence for the execution order: the checklist's S2 → S4 → (Phase 2) S3 order is fine for
   *material* work, but the first *visible* native pixels will need the transform seam whichever
   design is chosen. Next turn should implement the draw with an explicit decision between (2a) and
   (2b), and document it.
