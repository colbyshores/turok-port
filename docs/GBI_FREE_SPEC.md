# Turok 1: GBI-Free Native Renderer (as-built)

Status: complete. The interpreter (Fast3D `gfx_pc.cpp` + `gfx_cc.cpp`) is deleted;
this document records what was built, not what is planned. The migration process
docs (playbook, ledger, per-iteration reviews) were retired with it; per-decision
rationale lives in the vault (`10-projects/turok/findings/`, index in `docs/gbi-free/FINDINGS_INDEX.md`; cited by code comments).

Scope: Turok: Dinosaur Hunter, PC (OpenGL) + 3DS (Citro3D/PICA200).

---

## 0. Premise (what made this possible)

The leaked Iguana C source (`src/PR/tengine/`, ~137K LOC) is the game — nothing is
byte-matched, so anything could change. Two facts shaped the design:

- ROM sections store a native **polystream** (packed 5-bit index triples) plus a `Vtx`
  array. The old `CGeometry__Decompress` *synthesized* a `G_VTX`/`G_TRI` display list
  from it at load; the native path decodes the polystream straight into index/vertex
  buffers instead (TurokEX's KPFGen proves the decode).
- Actors are **rigid node hierarchies**: one matrix per node, no bone/skin stitching.
  "Bone upload" is a per-draw model matrix.

## 1. Architecture: the native ordered command stream

The game builds its frame; where it used to emit Gfx words, it now stages native draws
in stream order. `turokGfxRun` replays the staged list (`tgfx_native_replay_all`,
watermarked per gfx task) instead of walking a display list. There are no display lists
anywhere in the native build — `tools/gbi_census.sh` asserts ZERO GBI commands in the
preprocessed game TUs, and `tools/check_no_fast3d.sh` asserts no interpreter/rasteriser
symbols in the linked ELF.

- **Frame lifecycle** (`port/src/tgfx_frame.c`, both platforms): window/rendering API
  init, per-frame target bind + clear + native frame-clear wash, present; viewport/
  scissor conversion; texture-cache seam stubs.
- **Meshes**: `TGfxMesh` (static VBO+IBO) built once per section in `CGeometry__Decompress`,
  content-hash cached. Dynamic draws (particles, FX, HUD, automap, tint) ride
  `tgfx_native_stage_dyn` into a per-frame pool.
- **Materials**: `TGfxMaterial` computed from the same decision tree the GBI path used
  (`SetCombineMode`/`SetRenderMode`); one fixed preset table per backend (GL shader
  variants / C3D TexEnv stages). No per-frame combiner translation.
- **Transforms**: the game feeds the native modelview stack at build time
  (`turok_native_walk_matrix_n64` decodes the N64 `Mtx` at the emit site); each staged
  draw snapshots its MP at stage time. Fog/combiner/depth/aspect/lights/lookat are
  captured the same way (`turok_native_capture_state` + light snapshot). Replay
  publishes the record — never recomputed from live state. The MVP is composed once
  per draw into a shader uniform; the GPU/Pica200 vertex shader transforms every
  vertex. No per-vertex CPU transform, no display-list walk.
- **Lighting/fog**: 7 dir lights + ambient + fog colour/mult/offset; geom-fog and
  blend-derived draw-fog bits; cycle type; depth state (test/update/compare/src-prim/
  zmode); aspect triple. All captured per draw, all published at replay.
- **2D/HUD/map**: staged quads (`QUADS_NDC`), lines expanded to quads on 3DS (no line
  primitive), fullscreen tint as a staged NDC quad.

## 2. Seam table (as-built; every row native on both targets)

| # | Subsystem | Native mechanism |
|---|---|---|
| S1 | World/model mesh build | polystream → `tgfx_mesh_create` at decompress |
| S2 | Section material + draw | `turokMaterialFromSection` → `tgfx_native_stage` |
| S3 | Node transforms | `TUROK_MATRIX`/`TUROK_POP_MATRIX` → native stack |
| S4 | Frame setup | `tgfx_native_frame_open` (bind/clear/native wash) |
| S5 | Scene orchestration | unchanged ordering; opaque/transparent passes explicit |
| S6 | Sky | staged fan, `tgfx_draw_dyn_mvp` |
| S7 | Shadows | staged static quad |
| S8 | Particles | staged quads, batched per texture/preset |
| S9 | FX/swooshes/water | staged dynamic strips, per-rung matrices CPU-baked |
| S10 | HUD/text/menus | staged NDC quads + 2D sprite batcher |
| S11 | Automap | CPU NDC expansion to quads |
| S12 | Sun/lens flare | CPU ray (no Z-readback); flare quads staged |
| S13 | Screen effects | staged tint quad; letterbox bands via real clears |
| S14 | Title/attract | falls out of S4 + S10 |

Interface: `port/include/turok_gfx.h` (plain C, no N64 types except the explicit
`n64mtx` helpers). Backends: `port/src/tgfx_gl.c`, `port/src/tgfx_c3d.c`; shared
logic in `port/src/tgfx_common.c`.

## 3. Verification (the gates that stay)

- `tools/gbi_census.sh 0` → `0 file(s), 0 command(s)` (C5: mechanical, runs in CI-less
  tree by hand).
- `tools/check_no_fast3d.sh <elf>` → no rasteriser symbols; residue matches contract.
- `tools/golden_capture.sh` → captures vs `docs/gbi-free/golden/` (the parity oracle).
- `tools/ralph_emu_check.sh` → Mandarine BOOT_OK + frame-locked capture.
- `tools/hw_cycle.sh` (branch `hw-soak`) → unattended Old 3DS soak.

## 4. Known gaps (see handoff docs)

- 3DS-6 near-band shading residual (vault note
  `10-projects/turok/gbi-free-3ds6-handoff-2026-12-05-verbatim.md`, parked).
- Old 3DS perf profile of the walk-free frame (the payoff measurement) — device work,
  see the vault note `10-projects/turok/hw-soak-agent-instructions.md`.
- Title top-band pixel residual on PC (mae 1.444, small).

REFERENCE: Perfect Dark GBI-removal work at ../perfect_dark (Citro3D backend pieces,
state-dedup mechanism, parity workflow). Turok's polystream decode and material presets
are its own (derived from `SetCombineMode`/`SetRenderMode`).
