---
title: "Phase 5b mesh half: bake the Vtx array UNLIT (pure function of the raw block), because the shade cannot leave the load"
type: finding
status: active
created: 2026-12-03
updated: 2026-12-03
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, phase5b, bake, mesh, lighting]
---
# Phase 5b mesh half: bake the Vtx array unlit

## Finding

The Phase 5b box's remaining halves are "decisions rather than measurements" (the iter-336
playbook entry says so). This turn makes the mesh one, with the evidence that decides it.

**(1) `CACHE_BLOCK_GETVERSION` is GAME DATA, not an address artifact.** The previous finding listed
"the cache-block version" as a runtime input a baked blob would have to key on, and the name invites
the reading that it comes from wherever the cart cache happened to place the block. It does not: the
two version bits are OR'd into the *requested ROM address* from the instance's own flags —

```
romstruc.c:2405  rpGeometryAddress |= CACHE_BLOCK_VERSION(pThis->m_dwFlags & STATIC_INSTANCE_GEOMVER_MASK);
cart.h:249-251   CACHE_BLOCK_VERSION_MASK 0xc0000000;  CACHE_BLOCK_GETVERSION(addr) ((DWORD)(addr)>>30)
romstruc.h:597   STATIC_INSTANCE_GEOMVER_MASK = (GEOMVER0 | GEOMVER1)
```

and the consumer reads it back off that same address (`geometry.c:2500`). So a section's lighting
rotation is a *per-instance authored property* (which of 4 quarter-turns the model's normals were
authored for), fully deterministic, and already resolved before the block is requested. The
texture path does the same thing with a constant: `particle.c:1555` ORs version **1** in.

**(2) The shade and the normal are the SAME FOUR BYTES.** `Vtx_t.v.cn[4]` and `Vtx_tn.n[3]+a` are the
same union tail (`lib/ultralib/include/PR/gbi.h:1071-1086`). The light bake *reads* the normal and
*overwrites* it with the computed colour:

```
geometry.c:2551-2556
    dot = ((pVert->n.n[0]*dir[0] + pVert->n.n[1]*dir[1] + pVert->n.n[2]*dir[2]) + 16384) >> 9;
    dot = clamp(dot, 0, 63);
    pVert->v.cn[0..2] = light_table_red/green/blue[dot];
```

So a shade-baked blob has **destroyed the normal**, which makes it valid for exactly one
`(dir, version)` pair — it cannot be re-lit at draw time, and it cannot be rotated by 90° the way the
raw asset can. There is no "move shade to draw time" variant of a *baked* blob; the two are mutually
exclusive (the earlier finding's option (b) implies rebuilding the normal channel, i.e. not baking
the light at all).

**(3) What that costs if you insist on baking shade anyway.** A complete shade bake needs one blob per
`(section, level light direction, version 0..3)` plus the `CHEATFLAG_PURDYCOLORS` variant (the bake is
skipped entirely when it is set — `geometry.c:2497-2498`, toggled live at `cheats.c:537`), so ≈5× the
2.17 MiB measured vertex+index payload = **≈10.9 MiB of romfs**, on top of a cart blob that does not
shrink (the `TUROK_GBI_DL=0` build still reserves each section's display-list space,
`geometry.c:2661-2676`). The thing being bought with that 10.9 MiB is skipping a loop of `nVertices`
table lookups — the cheapest part of the section load; the expensive parts (RNC decode, the
byte-plane transpose, 6 `ORDERBYTES` per vertex, the content-hash) are all skipped by the unlit blob
just as well.

## Decision

**Bake the section Vtx array UNLIT and keep the light bake at load time.**

- Payload = exactly the bytes `tgfx_mesh_create` receives today, *minus* the shade: the de-interleaved,
  big-endian-swapped `Vtx[nVertices]` with bytes 12..15 left as the raw stream's planes carry them
  (i.e. the normals for `MATERIAL_PRELIT` sections, the authored vertex colours otherwise).
- Key = FNV over the **raw input bytes only** (the transposed vertex planes + the facet WORD stream),
  which is a pure function of the compressed block and therefore relocation-stable — the same
  input-identity argument the texture half already won on.
- The light bake stays where it is (`geometry.c:2497-2556`), unchanged, so per-instance version
  rotation, per-level `m_LightDirection`, and the live `purdycolors` cheat all keep working, and the
  blob is valid for every one of them.
- Sizing: unchanged at ≈2.17 MiB (`105 036` vertices × 16 B + `99 381` triangles × 3 × 2 B), the
  census in the earlier finding.

The win that remains is the one that matters on the Old 3DS: a section load becomes
`read(blob) → light-bake if prelit → upload`, dropping the transpose (`16·n` byte stores), the
`6·n` byte swaps and the content hash on every re-load — which the texture half proved is a
per-FRAME cost class, not a per-level one (`bake lookup ... the decode runs 200 times per frame`).

## Evidence

- `src/PR/tengine/romstruc.c:2405` (version from instance flags), `src/PR/tengine/cart.h:249-251`
  (mask/shift), `src/PR/tengine/romstruc.h:597` (`STATIC_INSTANCE_GEOMVER_MASK`).
- `src/PR/tengine/particle.c:1555` — the texture path pins version 1 the same way.
- `lib/ultralib/include/PR/gbi.h:1071-1086` (`Vtx_t` / `Vtx_tn` / union — `cn[4]` ≡ `n[3]+a`).
- `src/PR/tengine/geometry.c:2497-2556` (bake gate + the four rotations + the dot/clamp/table write).
- `src/PR/tengine/geometry.c:2661-2676` (the DL space is reserved even at `TUROK_GBI_DL=0`).
- Payload sizing + per-section walk already exist offline: `tools/section_census.py:430`
  (`decode_vertices`), `:459` (`walk_sections` yields `vert_raw` + `facets` + `n_vertices`), so the
  tool half needs no new decoder.
- Builds on [phase5b-the-bake-key-cannot-be-the-content-hash-and-the-mesh-blob-bakes-runtime-light.md](phase5b-the-bake-key-cannot-be-the-content-hash-and-the-mesh-blob-bakes-runtime-light.md)
  — that finding's diagnosis stands (the key must be an input identity; a shade-baked blob is not a
  function of the raw bytes); this one **decides** its open question and corrects two of its details:
  the version bits are authored instance data rather than a placement side effect, and "move shade to
  draw time" is not reachable for a baked blob because the bake consumes the normal.

## Applies to

Phase 5b (`tools/bake_3ds.py` mesh emit + a `tgfx_meshbake` runtime reader mirroring
`port/src/tgfx_texbake.c`), and any GBI-removal port that bakes "the vertex buffer the runtime
already built": **check whether the vertex channel your lighting consumes is the same storage as the
channel you would bake.** On the N64 the colour-and-normal union makes load-time lighting a
destructive transform, so the bakeable payload stops *before* it — and the part it stops before is
the cheap part.

## Implications

- The mesh blob's equality gate is the ordinary one: the same input-identity key on both sides, the
  runtime dumps the post-decode array with the same 4 shade bytes masked out (or dumped pre-bake),
  and a byte compare over the remaining 12 bytes per vertex — the texture half's `bake_check.py`
  shape, with the mask written down rather than assumed.
- Do not add `(lightDir, version, purdy)` to the key: it buys nothing (the loop it would skip is a
  table lookup per vertex) and costs ~5× flash plus an invalidation rule on a live cheat toggle.
- The same "is the transform destructive?" test applies to the still-open **pre-swizzled
  RGBA5551/RGB565** half: there the repack is non-destructive (a pure function of the RGBA8), so it
  *can* be baked — that is the remaining Phase 5b half that wants code, not a decision.
