---
title: "Polystream facet vertex fields index RSP vertex-cache SLOTS, not absolute vertices"
type: finding
status: active
created: 2026-11-28
updated: 2026-11-28
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# Polystream facet vertex fields index RSP vertex-cache SLOTS, not absolute vertices

## Finding
Each 16-bit polystream facet packs three 5-bit vertex fields (`VA`/`VB`/`VC` at
bit 0/5/10, `POLYSTREAM_GETVA/VB/VC`). Those fields are **RSP vertex-cache slot
indices (0..31)**, *not* absolute section-vertex indices. `CGeometry__Decompress`
issues `gSPVertex(&newVertices[cVertex], count, v0)` in **half-reloads** — the first
load places up to `VERTEX_CACHE_SIZE` (32) vertices at slot 0, and every later load
places `VERTEX_CACHE_SIZE/2` (16) vertices at slot 0 *or* 16 (alternating,
`(cVertexLoad & 1) ? 0 : 16`), **retaining the other half of the cache**. So a facet in
load-run *k* may legally reference a vertex that was loaded in an earlier run and is
still resident in the untouched half of the cache.

The absolute vertex behind a slot therefore depends on the **load history**, not on a
simple `base + field` formula. A builder that treats the field as `newVertices[field]`
(or `base + field`) produces garbage indices for **every multi-load section** (887 of
3670 on retail; 24% of all sections, and all the large ones).

Correct model: maintain a persistent `slot[0..31] -> absolute vertex` map, apply each
`gSPVertex` load to it, then resolve each facet's three fields through the map. This
reproduced **0 uninitialised slots and 0 out-of-range vertices across all 3670 retail
sections / 298,143 index fields**.

A useful corollary: the `G_TRI1`/`G_TRI2` emit distinction does **not** change the
triangle set. `gSP2Triangles` emits one triangle for the current facet and one for the
*next* facet; every facet still contributes exactly one triangle `(VA,VB,VC)`. So the
native index list is simply, per facet in order, `VA,VB,VC` — `ni == 3 * nFacets`.
(The pair-loop matters only for the DL opcode count, which the S1 census validates.)

## Evidence
- **Load loop** — `src/PR/tengine/geometry.c` build pass (~1645-1760): first load
  `gSPVertex(&newVertices[cVertex], min(nVertices,32), 0)`; later loads
  `min(nVertices-cVertex, 16)` at `v0 = (cVertexLoad & 1) ? 0 : 16`. The inner
  `do { … } while (!POLYSTREAM_ISLASTINRUN(poly))` draws the facets belonging to that
  run. `#LASTINRUN runs == nVertexLoads` is a source ASSERT (and the census checks it),
  so run *k* ↔ load *k*.
- **Probe 1** (`/tmp/probe_idx.py`, throwaway): over the 887 multi-load retail sections,
  a naive window test `v0 <= field < v0+count` FAILS on 22,236/196,161 fields — e.g. a
  facet in run 1 (window `newVertices[32..47]` at slots 0..15) references slot 30, which
  still holds `newVertices[30]` from run 0. This is the retained-half behaviour.
- **Probe 2** (`/tmp/probe_idx2.py`): a persistent `slot[32]` map (apply each load, then
  resolve facets through it) gives **0 uninit, 0 OOB, max referenced vertex 705** over
  all 3670 sections. This is the model S1 implements.
- **Implication for the census tool**: `tools/section_census.py` reproduces the DL
  *opcode sequence* (which it does correctly) but its "index range check" masks each
  field with `(VERTEX_CACHE_SIZE-1)` and compares `< VERTEX_CACHE_SIZE` — a tautology
  that can never fire. It does not catch a wrong slot interpretation; the mesh build is
  the first place the field→vertex mapping is exercised.

## Applies to
- **Seam S1** (`CGeometry__Decompress` mesh build, `src/PR/tengine/geometry.c`): the
  `turokNativeBuildSectionMesh` helper reproduces the slot map and emits the tri index
  list. Verified non-regressive: `TUROK_NATIVE=s1` vs `=0` gives **byte-identical**
  PC golden frames at warps 0/2000/6000/8000 (S1 only builds meshes; nothing draws them
  until S2).
- The **bounds-check vertices** (`nNodes && nVertices > 24`) are a *separate* 8-vertex
  array prepended before `newVertices` and loaded only for `gSPCullDisplayList`; they are
  NOT part of the mesh. The triangles reference `newVertices` slots only.
- Any Iguana-lineage port decoding this polystream (Turok 2), and TurokEX/KPFGen's
  `models.c` (worth checking whether their converter made the same mistake — if it did,
  their multi-load meshes are wrong).

## Implications
- **A polystream is not "packed 5-bit absolute indices".** Before building a mesh,
  reproduce the `gSPVertex` half-reload schedule and keep a slot→vertex map. Any port
  using `field` directly, or `base + field`, silently corrupts every section larger than
  one cache load — which is exactly the geometry (big terrain/level sections) that
  matters most.
- The mesh needs no separate triangle-order pass: one triangle per facet in stream order,
  indices resolved through the slot map.
- For the offline bake (Phase 5b), the *baked* index list is the resolved absolute one;
  the slot map is a load-time-only concern and must not leak into the bake.
