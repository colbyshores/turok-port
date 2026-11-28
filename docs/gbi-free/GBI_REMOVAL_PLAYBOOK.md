# GBI Removal Playbook — Turok 1 (and forward)

Living document produced by the `experimental/gbi-free` ralph loop. It collects everything
learned while removing the Geometry Branch Interpreter (the Fast3D display-list interpreter)
from Turok's render path, written so the **next** GBI-removal port (Turok 2, or any Iguana-lineage
N64 engine) can reuse it without re-deriving it. Individual deep details live in
`findings/*.md`; this file is the index and the running narrative.

Companion vault location (kept in sync via the obsidian MCP / vault fallback):
`10-projects/turok/findings/`.

## Premise (what "GBI-free" means here)
Turok ships **original Iguana C source**, not a decomp. Geometry is stored as a native
**polystream** (packed 5-bit index triples) + a `Vtx` array; `CGeometry__Decompress`
*synthesizes* a `G_VTX`/`G_TRI` display list at load time, and the Fast3D interpreter walks
it every frame. "GBI-free" = stop synthesizing Gfx and draw the polystream through a small
backend-agnostic HAL (`turok_gfx.h`) on GL (PC) and Citro3D (3DS). See `GBI_FREE_SPEC.md` §0.

## Phase 0 — census & measurement
**P0.1 opcode census — DONE.** `tools/section_census.py` walks the cart tree, RNC-decodes
every geometry block (Python port of `unpack.c`/`huffman.c`, verified byte-exact against the
in-tree C decoder), decodes polystream facets + de-interleaved vertices, and reproduces the
DL that `CGeometry__Decompress` synthesizes. On both `cartdata.dat` and the retail ROM the
section opcode set is **exactly** `G_VTX / G_CULLDL / G_TRI1 / G_TRI2 / G_ENDDL`, **zero
`G_MTX`** (674 geometries, ~3670 sections, ~99k tris; `G_CULLDL` only on the
`nNodes && nVertices>24` bounds path). Two source invariants (`nFacetLoads == tri1+tri2` and
`#LASTINRUN runs == nVertexLoads`) hold on every section, so the tool doubles as the Phase-1
mesh-build parity gate. Key consequence: node matrices live in the model draw (`romstruc.c`),
**not** inside section DLs → S3 is a per-draw model matrix, and S1 only builds vertex+index
buffers. Full detail: [findings/section-polystream-census.md](findings/section-polystream-census.md).

## Phase 1 — HAL + world meshes (S1/S2/S4)
_(ralph appends here)_

## Phase 2 — actors & scene passes (S3/S5/S6/S7)
_(ralph appends here)_

## Phase 3 — dynamic geometry (S8/S9)
_(ralph appends here)_

## Phase 4 — 2D & map (S10/S11/S14)
_(ralph appends here)_

## Phase 5 / 5b — effects, Fast3D removal, offline bake (S12/S13)
_(ralph appends here)_

## Phase 6 — perf
_(ralph appends here)_

## Cross-cutting lessons
_(ralph appends here)_

## Harness / tooling notes (reusable for any GBI-removal ralph run)
- **Agent runner:** the loop drives `pi-host` (full-egress launcher) rather than `pi`
  (`pi` runs sandboxed as `piagent` with no egress except the LiteLLM proxy, so it cannot
  reach the obsidian MCP or write the vault). See `docs/gbi-free/RALPH.md`.
- **Model:** `litellm/deepseek-v4.1-flash-th`, auto-falls back to `litellm/deepseek-v4.1-flash`.
- **Knowledge base:** the obsidian MCP (`write_note`) writes to the *same* vault that lives on
  disk at `/mnt/nas/Vaults/port-docs`, so the MCP path and the on-disk fallback are the same
  destination reached two ways — the fallback is coherent, not a second vault.
- **Build gate:** `tools/build_port.sh` compiles every TU fresh to a local dir (NFS timestamps
  defeat `make`); it is fast enough to run as a per-iteration self-heal gate.
- **Prior art to mine (adapt, don't copy):** `../gdx-3ds` (F-Zero X 3DS) already removed its
  Fast3D interpreter and ships a hybrid native PICA200 renderer — see
  `../gdx-3ds/docs/NATIVE-RENDERER.md`, the interp seam in `port/3ds/gfx/gdx3ds_interp_seam.h`,
  the combiner→TexEnv mapper `port/3ds/gfx/n64/gdx_cc.cpp` + `docs/research/combiner-census.md`,
  the VBO/retained-list bake (`gdx3ds_mesh.cpp`/`gdx3ds_vbopack.h`/`gdx3ds_track_retained.h`),
  the dual-render verify harness `gdx3ds_verify.h`, and the per-feature runtime levers
  `gdx3ds_native_cfg.h` (≈ our `TUROK_NATIVE` mask). Caveat: gdx-3ds is a decomp on F3DEX2 +
  libultraship; Turok is original source on F3DEX 1.x NoN + Banjo Fast3D — architecture and
  methodology transfer, exact microcode/combiner semantics do not. Also `../perfect_dark`
  (spec §7) and TurokEX/KPFGen (spec §0/§5).
