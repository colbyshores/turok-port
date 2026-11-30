---
title: "Phase 5b mesh emit: 3482 of 3670 sections bake to 1.95 MiB deduped; the 188 it cannot serve are the morph nodes, not a parser gap"
type: finding
status: active
created: 2026-12-06
updated: 2026-12-06
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, phase5b, bake, mesh, morph]
---
# Phase 5b mesh emit: 3482/3670 sections, 1.95 MiB deduped, 188 morph nodes excluded by rule

## Finding

`tools/bake_3ds.py --emit-mesh` now writes the mesh half the iter-337 finding decided: the
de-interleaved, six-s16-swapped, **UNLIT** `Vtx` array plus the `u16` index list, keyed by an FNV-1a 64
over the **raw** decoder inputs (the transposed vertex planes + the facet stream exactly as the
RNC payload holds them).

Measured on the retail ROM (`--verify`, 11 s wall):

| quantity | value |
|---|---|
| sections walked | 3670 (matches `section_census.py`) |
| baked | 3482 |
| **morph-skipped** | **188** |
| empty (0 verts or 0 facets) | 0 |
| unique keys | 3345 (137 baked sections are byte-identical repeats) |
| vertices | 97 616 |
| indices | 266 856 (= 88 952 triangles) |
| payload | 2 095 568 B = **2.00 MiB**, deduped **1.95 MiB** |

Two results matter beyond the numbers:

**(1) The morph exclusion is the only structural gap, and it is by rule.** The 188 skipped sections
are exactly the nodes the runtime also refuses to bake: `nParts >= 3` is `CGeometry__Morph`'s own
gate (`src/PR/tengine/geometry.c:2686-2702`), and a morph node rewrites its Vtx array in place every
frame, so a blob built once at decompress is stale *and* built from a different part than the one
being submitted. They are reported with which `(graphic object, node, part, section)` they are, so
the count can never silently drift into "a parser gap".

**(2) The slot map is asserted, not trusted.** `build_indices` mirrors
`turokNativeBuildSectionMesh`'s half-reload slot map (`geometry.c:1957-2010`) and **drops** a
triangle whose three fields index an unloaded slot, as the runtime does. A silent drop would bake a
mesh that renders fewer triangles than the reference. `mesh_payload` therefore refuses a section
whose index count is not exactly `3 * n_facets`; all 3482 baked sections pass, independently
confirming the documented "0 uninitialised slots" census on this data set.

**Payload structural check** (offline, over the emitted files): 3482 rows reference 3345 unique
payloads; the unique intervals tile `mesh.bin` exactly (no gap, no overlap, end == file length);
every index is `< nv`; `vlen == 16*nv`, `ilen == 2*ni`, `ni % 3 == 0`; no key maps to two different
payloads; the key sequence is identical across two independent walks.

**Delta from the iter-337 sizing estimate:** that estimate (≈2.17 MiB) assumed every section bakes
and did not dedupe. Excluding the 188 morph nodes and deduplicating 137 repeats brings the shipped
payload to **1.95 MiB** — the estimate was conservative in the right direction, and the decision it
supported is unchanged.

## Evidence

- `tools/bake_3ds.py` — `mesh_sections` (walk + morph flag), `deinterleave_swap` (mirrors
  `geometry.c:2472-2495`), `build_indices` (mirrors `geometry.c:1957-2010`), `verify_mesh`,
  `emit_mesh`.
- `src/PR/tengine/geometry.c:1933` (`turokNativeBuildSectionMesh`), `:2469-2526` (transpose + swaps),
  `:2497-2556` (the light bake that is deliberately *not* baked), `:2686-2702` (`nParts >= 3` gate).
- `tools/section_census.py` (`iset_header`/`uset_header`/`rnc_block_at`/`be16`, reused rather than
  reimplemented; the section walk is the same shape as `walk_sections`, extended to carry `nParts`).
- `docs/gbi-free/findings/phase5b-the-mesh-blob-keeps-shade-at-load-time.md` — the decision this
  implements.

## Applies to

Phase 5b (mesh half). Next step is the runtime reader (`tgfx_meshbake.c` mirroring
`port/src/tgfx_texbake.c`) + a `TUROK_BAKE_DUMP`-style vertex dump so the equality sentence
("must match PC runtime path byte for byte") becomes a comparison instead of a construction.

## Implications

- The mesh half's `mae`-equivalent gate is a byte compare over the 16-B stride, **with the shade
  bytes either dumped pre-bake or masked**: the runtime currently overwrites `cn[0..2]` for
  `MATERIAL_PRELIT` sections, so an unmasked compare would fail on exactly the sections the bake is
  supposed to help. Write the mask down in the checker; do not assume it.
- The bake key must be computed from the same two inputs on the runtime side. Both are in hand at
  the build site (`facets`, `newVertices`' *source* planes — note the runtime has already
  de-interleaved and swapped `newVertices` by the time it builds the mesh, so the key has to be
  taken from `vertices`/`usVertices` *before* the transpose, or the tool and runtime must agree on a
  post-transpose-but-pre-swap identity). This is the one design choice left, and it is an
  implementation detail, not a decision.
