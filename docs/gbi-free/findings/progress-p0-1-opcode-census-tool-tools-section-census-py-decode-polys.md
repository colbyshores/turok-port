---
title: "Progress detail — - [x] P0.1 Opcode census tool `tools/section_census.py`: decode polystream+vertices per se"
project: turok
branch: experimental/gbi-free
date: 2026-11-29
status: reference
confidence: high
tags: [gbi-free, checklist, progress-detail]
---

# Progress detail — - [x] P0.1 Opcode census tool `tools/section_census.py`: decode polystream+vertices per section, run original `Decompress` DL synthesis on PC, histogram opcodes. Acceptance: only `G_VTX`,`G_TRI1`,`G_TRI2`,`G_ENDDL` (+ any extras listed); flag any `G_MTX` inside a section.

This note preserves, verbatim, the checklist note that was compacted out of
`docs/gbi-free/PROGRESS.md` (archive: `docs/gbi-free/progress-archive/PROGRESS-20261129T051153Z.md`).

- DONE: ported the RNC 1/2 decoder (`unpack.c`/`huffman.c`) to Python (byte-exact vs the in-tree C decoder on 9 sampled blocks), walk the cart tree root→graphicObjects→geometry→nodes→parts→sections, decode polystream facets + de-interleaved vertices, and reproduce `CGeometry__Decompress`'s emit sequence (`tools/section_census.py`). Cross-checked against the source's own `nFacetLoads` formula + `LASTINRUN-runs == vertexLoads` invariant on every section. Result on BOTH cartdata.dat (3678 sections) and retail ROM Path B (3670 sections): opcodes are exactly `G_VTX 7802 / G_CULLDL 1183 / G_TRI1 1775 / G_TRI2 48803 / G_ENDDL 3670`, **zero `G_MTX`**, 0 failures, exit 0. `G_CULLDL` appears only on the `nNodes && nVertices>24` bounds-check path (spec's listed "extras"). Still open: none for P0.1; the census is the Phase-1 mesh-build reference.
