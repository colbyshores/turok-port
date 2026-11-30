---
title: "Phase 5b mesh bake: the runtime reader + dump makes 'byte for byte' a comparison (504/504); the equality gate alone cannot prove the lookup is LIVE"
type: finding
status: active
created: 2026-12-06
updated: 2026-12-06
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, phase5b, bake, mesh, instrument, falsification]
---
# Phase 5b mesh bake: reader + dump landed; 504/504 sections match, and the gate needed a falsifier

## Finding

The mesh half's runtime reader and equality instrument exist, and the box's sentence — "must match
the PC runtime path byte for byte" — is now a **comparison**, not a construction.

- `port/include/tgfx_meshbake.h` + `port/src/tgfx_meshbake.c` mirror `tgfx_texbake.c`:
  `tgfx_bake_meshes_open/active/read/close`, plus `tgfx_bake_meshes_key()` and the dump hook.
  Enabled by `turok.cfg bake_mesh` / `$TUROK_BAKE_MESH`, payload prefix
  `$TUROK_BAKE_MESHPFX` (defaults `./meshbake`, 3DS `sdmc:/3ds/turok/meshbake`). Default OFF —
  the flash-size decision is still open.
- A bake hit copies the already-transposed, already-swapped, **unlit** vertex array and the index
  list straight into `newVertices` + `pbBakeIdx` (`src/PR/tengine/geometry.c:2533-2551`), so the
  byte-plane transpose, the `6·n` s16 swaps and the slot-map build are all skipped. The load-time
  light bake still runs (unchanged), then `turokNativeBuildSectionMesh`
  (`geometry.c:1937`) takes the prebuilt indices and still computes the content hash, so the
  re-decompress dedup is identical on both paths.
- `TUROK_BAKE_MESH_DUMP=<dir>` writes `<key>.mesh` = vertices followed by indices, i.e. exactly
  the bake payload layout (`geometry.c:2026` → `tgfx_bake_meshes_dump`). `tools/bake_check.py
  --mesh` compares each dump to `mesh.bin`, **masking `cn[0..2]` of every 16-B vertex** — the
  three bytes the PRELIT light bake overwrites, which is why the payload is deliberately unlit.
  `tools/bake_gate.sh --mesh` is the one-command gate (bake → dump 5 warps → compare).

**Measured** (retail ROM, `GFX=egl`, warps 0/2000/3000/6000/8000, 50 frames each):

| quantity | value |
|---|---|
| section meshes dumped | 504 |
| byte-identical vs the bake (shade masked) | **504** |
| mismatch / not-in-bake | 0 / 0 |
| w0 frame 120, bake ON vs OFF | **mae 0.0000** (byte-identical capture) |

## Evidence

- `tools/bake_3ds.py:475` now refuses a section whose layout is not `(ps=2, vs=16)` — measured:
  **all 3670 sections of the retail cart are `(2, 16)`** — because the runtime's facet view is a
  contiguous `WORD*` and its vertex view is 16 planes; a 4-byte facet stride would make the key
  match a section the runtime does not reproduce.
- **The key's facet half must be HOST order, not the cart's big-endian bytes.**
  `CGeometry__Decompress` swaps the facet array **in place** in the size pass (`geometry.c:2200`)
  before the build pass runs, so by the time a key can be computed the raw bytes no longer exist.
  Both sides therefore hash `struct.pack("<%dH", *facets)` / `(const unsigned char*)facets,
  nf*2` — a native u16 in memory is little-endian on x86 **and** ARM11.
  The vertex half is still the untouched raw block (`(BYTE*)vertices`, `nv*16`), and the header is
  `>II` nv/nf so the identity is host-endianness-independent.
- ★ **The falsification that found the one real bug.** With the dump gate green (504/504), I copied
  the bake, XOR'd `0x40` into every vertex's x low byte, and re-ran: the capture **still measured
  mae 0**. Cause: `tgfx_bake_meshes_read` compared the row's `ilen` (bytes) against the caller's
  `nFacets*3` (a **count**), so `nFacets*6 > nFacets*3` refused every row and the C path silently
  rebuilt every mesh — indistinguishable, in the gate's numbers, from a correct bake, because the
  reference dump is itself produced by the C path. After passing the capacity in bytes
  (`geometry.c:2541`), the corrupted bake produced **147/147 mismatches** and the good bake produced
  147/147 matches with an mae-0 frame. The rule: an equality gate proves the *payload*; only a
  deliberately broken payload proves the *lookup is exercised*.

## Applies to

Phase 5b (mesh half). The same "prove the instrument is live" defect class applies to any offline
bake + runtime-lookup pair, and to `tools/bake_check.py`'s texture mode (whose gate is likewise
satisfiable by a dead lookup — its reference dump comes from the C decode).

## Implications

- Still open in the box: (1) the **pre-swizzled RGBA5551/RGB565** texture payload (the bake ships
  RGBA8; the 3DS 16-bit repack + Morton swizzle still runs at upload), (2) the flash-size decision
  that would let either bake ship, (3) perf measurement on device (the mesh win is
  transpose+swap+slot-map skipped per re-load, not a draw-call reduction), and (4) the 188
  morph-node sections documented at iter 338 still fall back to the C path by rule.
- `tools/bake_gate.sh` now covers both halves (`--mesh`), and both keep the three non-zero guards
  (non-empty dump, no missing keys, no differing bytes) iter 336 established.
