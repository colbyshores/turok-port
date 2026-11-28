---
title: gdx-3ds native-renderer reuse table (cross-cutting)
project: turok
branch: experimental/gbi-free
date: 2025-11-28
status: reference
tags: [gbi-free, native-renderer, gdx-3ds, reuse, playbook, 3ds]
related:
  - game-fed-transform-seam.md
  - material-mapper-mode-ids.md
  - gbi-free-hal-skeleton.md
---

# gdx-3ds native-renderer reuse table

`../gdx-3ds` (F-Zero X → 3DS) is the closest prior art: it **already removed Fast3D from its
hot path** and ships on hardware. Read with its `docs/NATIVE-RENDERER.md` (495 lines) +
`docs/STATUS.md`. It is a **hybrid**, like Turok's plan: Tier 1 replaces the whole F3DEX2
interpreter; Tier 2 bypasses it for the expensive geometry; both stay switchable behind
independent levers, and menus are deliberately left on the interpreter.

## Semantics divergences that bound every "reuse"

* **GBI generation.** gdx-3ds is **F3DEX2** (via libultraship's interpreter, vendored at
  `port/3ds/vendor/lus/`). Turok is **F3DEX 1.x No-Nearclipping** already interpreted by
  Banjo's `gfx_pc.cpp`. Macro/opcode encodings differ (F3DEX2 packs `G_MTX`/`G_GEOMETRYMODE`
  differently; Turok has no near-clip microcode). Any code that parses raw `Gfx` words must be
  re-derived, not lifted.
* **Where matrices come from.** gdx-3ds reads live matrix state **inside** the interpreter
  (design 2a). Turok's chosen model is a **game-fed mirror** at the emit sites (design 2b,
  see `game-fed-transform-seam.md`) because Turok builds the whole DL before Fast3D runs.
* **Segments/addressing.** gdx-3ds walks a registered-list + segment model; Turok's sections
  are host-pointer `gSPDisplayList`s (segment 0 pass-through). The mesh-walk logic is
  conceptually portable; the address resolution is not.

## Component table

| gdx-3ds component (file:line) | What it does | Turok verdict |
|---|---|---|
| `gdx3ds_interp_seam.h:1-13,274-342` — interpreter-side contract every native replay is written against; virtuals for `SpTri`/reg snapshots + `G_NOOP` markers (`p=0x5A…0x6E`) for track/fx/gadget hooks | Decouples replays from the concrete interpreter | **Adapt (concept only).** Turok's Hal (`turok_gfx.h`) + game-fed mirror is the analogue; Turok needs **no** marker protocol for world geometry because the game already separates build from interpret. Revisit markers only for dynamic passes (S8/S9). |
| `n64/` owned interpreter + `gdx3ds_seam_lus.cpp:1-40` LUS adapter | Two interpreters behind one seam; `interp=1` swaps them | **Skip.** We keep Banjo `gfx_pc.cpp` as the single fallback until Phase 5. Owning a second interpreter is the 2a path we rejected for the world draw. |
| `gdx3ds_mesh.h:1-20` + `gdx3ds_mesh.cpp` — bake a registered static list (`Gfx[126]`) into material runs + in-place vertex chunks + u16 indices, draw one indexed PICA call per run | **Retained-list bake** for 30 machines × 5 LODs | **Reuse the idea, not the code.** This is exactly S1's `turokNativeBuildSectionMesh` (per-section `TGfxMesh` + content hash). gdx-3ds confirms the shape: one mesh per material run, CPU T&L, indexed draw. |
| `gdx3ds_native_tri.h:1-15` + `gdx3ds_track_replay.cpp` — "exact first tri, fast rest": first tri after a state change goes through the interpreter's own `SpTri` then is adopted; the rest take the fast path | Keeps state resolution honest while fast-pathing bulk tris | **Adapt — valuable pattern.** Turok's `DrawSection` already knows the combine/render mode, so `turokMaterialFromSection` resolves state directly; but the "adopt the first draw from Fast3D, fast-path the rest" idea is a good parity guard for the S2 draw if any state differs. |
| `gdx3ds_vtx_math.h:1-20` — CPU T&L **transcribed verbatim** from the interpreter (same expressions / op order / integer truncations), header-only float | Guarantees native verts == interpreter verts | **Reuse the discipline; verify against `gfx_pc.cpp`.** Turok's HAL GPU-transforms instead (Fast3D does MVP on CPU; the 3DS PICA vertex shader consumes clip-space floats). Our equality target is `gfx_sp_matrix` + the vertex transform in `gfx_pc.cpp` — see the parity proof in `game-fed-transform-seam.md`. |
| `gdx3ds_texswz.h` — RGBA32 → PICA Morton/tiled texel swizzle | Texture upload for the native path | **Reuse concept.** Turok's chunk **already has** the PD-derived swizzle in `gfx_citro3d.cpp` (`scratchToLo16`, Morton 8×8). The S2 texture seam should reuse that swizzle, not gdx-3ds's. |
| Combiner→TexEnv mapper (inside `gfx_citro3d.cpp`, huge) | N64 CC → PICA TEV | **Skip — use PD's.** Turok's `TGfxCombine`/`TGfxRender` enums already mirror the game's own numeric mode ids (`material-mapper-mode-ids.md`); the PD `gfx_citro3d.cpp` TEV builder is the sibling oracle. |
| `gdx3ds_native_cfg.h:1-24` + `gdx3ds_native_cfg.c` — `[native]` ini, `all=`/per-lever, `2=verify` sentinel, read once at boot | Per-feature runtime levers + verify mode | **Reuse pattern.** Turok's `TUROK_NATIVE=s1,s2,…` mask (`tgfx_common.c`) is the analogue; adopt gdx-3ds's **`2 = verify`** convention so a lever can run native *and* Fast3D side-by-side. |
| `gdx3ds_verify.h:1-9` + `[nverify]` — per-batch differential: mode 1 records `{kind,state-hash,vbo-hash}`, mode 2 re-hashes and compares without touching the GPU | Dual-render parity harness | **Reuse idea — our highest-value borrow.** Turok's parity oracle is the golden PNG + pixel hash; a state/vbo hash differential is stronger and cheaper than a screenshot. Consider a `TUROK_NATIVE_VERIFY` that hashes `TGfxMaterialKey`+vertex floats per draw vs an Fast3D recording. |
| `gdx3ds_gpucensus.c` / `gdx3ds_gpu_prof.{c,h}` / `gdx3ds_xf_census.c` — per-draw/per-section GPU + transform cost attribution | On-device profiling | **Reuse pattern.** Needed for P0.2 (currently BLOCKED on a device) and the Phase 6 CPU-cull/LOD work. |
| `gdx3ds_hud_capture.c` + `gdx3ds_hud_record.h` | Record/replay the HUD to speed menus | **Skip for now.** Turok leaves HUD/menus on Fast3D until S10; PD's `onscrn` 2D batcher is the better sibling. |
| `gdx3ds_stereo*.{h,cpp}` (stereo frame) | Single-pass stereo for a racing game | **Skip.** Turok's stereo is already solved in `gfx_citro3d.cpp` (`sEyeSwap`, per-eye shear). |
| `gdx3ds_c3d_diet.{c,h}` + vendored `citro3d/…/gdx_submit.c` | Byte-identical citro3d submission diet (fewer VS uniform writes) | **Adapt later (Phase 6).** Matches the PD lesson "redundant per-draw state is both a perf and a HW-bug lever"; Turok already dedups TEV/blend state. A submission diet is a New-3DS perf lever once native draws exist. |
| `gdx3ds_track_retained.cpp` / `gdx3ds_track_resident.cpp` — GPU-resident per-(slot,LOD) buffers | Keep baked geometry in VRAM | **Reuse idea for Phase 5b.** Turok's offline bake (`tools/bake_3ds.py`) is the same goal (resident vertex/index blobs keyed by content hash). |

## Top three borrows, ranked

1. **`[nverify]` state/vbo differential** — a stronger, cheaper parity oracle than golden PNGs;
   directly serves P1/P2 acceptance.
2. **Retained-list bake shape** (`gdx3ds_mesh.h`) — already independently arrived at by S1;
   confirms one-mesh-per-run + CPU T&L + indexed draw is the right structure.
3. **Per-feature `2 = verify` lever convention** — lets any Turok seam run native AND Fast3D in
   the same frame for A/B, extending the `TUROK_NATIVE` mask.

## Explicitly not transferable

* The `G_NOOP` marker protocol (Turok's build/interpret split removes the need for world geo).
* The F3DEX2 opcode/segment parsing.
* The combiner→TexEnv mapper (use PD's).
* Stereo (already solved here).
