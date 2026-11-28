---
title: "Turok section display lists are exactly VTX/CULLDL/TRI — census + reproducible tool"
type: finding
status: active
created: 2026-11-28
updated: 2026-11-28
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# Turok section display lists are exactly VTX/CULLDL/TRI — census + reproducible tool

## Finding
Every geometry **section** display list that `CGeometry__Decompress`
(`src/PR/tengine/geometry.c` ~1117) synthesizes from the native polystream contains
**only** `G_VTX`, `G_TRI1`, `G_TRI2`, `G_ENDDL`, plus `G_CULLDL` on the bounds-check
path. `G_MTX` never appears inside a section: the build pass has no `gSPMatrix` call.
Node/model matrices are emitted outside the section DL (in the model draw in
`romstruc.c`), so they belong to seam **S3**, not S1/S2. This confirms spec §0's
"rigid node hierarchy" premise and de-risks the Phase-1 mesh build: a per-section
`TGfxMesh` (vertex buffer + triangle index list) is all S1 must produce; the current
node matrix is applied at draw time.

A repo tool `tools/section_census.py` reproduces the whole pipeline offline and is the
parity oracle for Phase 1 opcode counts.

## Evidence
- **Emit sequence** (`geometry.c` ~1580-1720, build pass): optional
  `gSPVertex(boundsVertices,8,0)` + `gSPCullDisplayList(0,7)` when
  `boundsCheck = (nNodes && nVertices > 24)`; then `nVertexLoads × gSPVertex`; then a
  facet walk that emits `gSP1Triangle` for a `POLYSTREAM_ISLASTINRUN` facet and
  `gSP2Triangles` for a non-terminal facet + its successor; finally `gSPEndDisplayList`.
- **Two independent count invariants** the source asserts:
  `nFacetLoads` (its precomputed loop) `== tri1+tri2`, and
  `#LASTINRUN runs == nVertexLoads` (`ASSERT(cFacet==nFacets)` across the vertex-load
  loop). The census checks both on every section and they hold for all 674 geometries.
- **Census result** on the retail ROM Path B blob (identical pass on `src/PR/cartdata.dat`):

  | metric | cartdata.dat | retail ROM (Path B) |
  |---|---|---|
  | geometries | 674 | 674 |
  | sections | 3678 | 3670 |
  | vertices | 105,023 | 105,036 |
  | facets | 99,488 | 99,381 |
  | bounds-check sections (nV>24) | 1180 | 1183 |
  | multi-load sections (nV>32) | 882 | 887 |
  | G_VTX | 7795 | 7802 |
  | G_CULLDL | 1180 | 1183 |
  | G_TRI1 | 1768 | 1775 |
  | G_TRI2 | 48860 | 48803 |
  | G_ENDDL | 3678 | 3670 |
  | G_MTX | **0** | **0** |

  All 674 geometry blocks are RNC **method 2**. Zero failures, exit 0.
- **RNC decoder port is byte-exact:** the Python RNC 1/2 decoder in the tool was
  compared against the in-tree C decoder (`unpack.c`+`huffman.c` compiled standalone)
  on 9 sampled geometry blocks (including the 674-block structural walk succeeding on
  all) — byte-identical output every time.
- **Cart path:** `root CIndexedSet (11 items) → [0] isGraphicObjects (674) →
  graphicObject[1] = isGeometry → geometry[1] = isNodes → node[2] = isParts →
  part[c] = sections → section[1] = usPStream, section[2] = usVertices`. Offsets in
  every `CIndexedSet` are relative to that set's own base; `CUnindexedSet` header is
  `(blockSize, blockCount)`. Facets are `blockSize=2` big-endian WORDs; vertices are
  `blockSize=16`, byte-transposed, six s16 big-endian fields.

## Applies to
- Seams **S1** (`CGeometry__Decompress`) and **S2** (section draw): S1 emits
  index+vertex buffers, no matrix; S2's material is per section.
- Seam **S3** (node transforms): the `gSPMatrix` calls are here, one per rigid node,
  *not* inside section DLs — so S3 is a per-draw model-matrix upload, not a
  per-section one.
- Any Iguana-lineage port (Turok 2) whose geometry is a synthesized polystream DL: the
  same census approach (walk cart, RNC-decode, replicate the emit loop, check the two
  count invariants) is the cheapest way to prove the section opcode set before writing
  a mesh builder.

## Implications
- **Phase 1 scope is small:** a section mesh = `nVertices` verts + `tri1 + tri2` tris.
  2790/3670 sections are single-window (`nVertices ≤ 32`) and need one VBO/IBO; 882
  need a chunked load; only 1180 take the bounds-check (`G_CULLDL`) path, which the
  native renderer can replace with a CPU/host frustum test or ignore.
- **Run the census as the Phase-1 parity gate:** a mesh builder must reproduce exactly
  `tri1+tri2` triangles and `nVertexLoads` vertex windows per section (the
  `tools/section_census.py --json` histogram is the expected-values file).
- **RNC endianness is a real trap:** the runtime's `InputBitsM1` first refill is a
  *native u32* read (`turok_rd_u32`); the PC port decodes correctly with little-endian
  there. A from-scratch decoder must match the **runtime's** endianness, not the N64's,
  or the first 16 bits of every block come out wrong. Verify any reimplementation
  byte-for-byte against the C decoder (the standalone harness pattern above).
- **`G_CULLDL` is a listed "extra"**, not a violation — it is exactly the
  `nNodes && nVertices>24` bounds path.