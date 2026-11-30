---
title: "Phase 5b: the bake key cannot be the runtime content hash (it is post-decode), and the mesh blob bakes runtime light state — so the texture half ships first"
type: finding
status: active
created: 2026-12-02
updated: 2026-12-02
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, phase5b, bake, content-hash]
---
# Phase 5b: the bake key is the problem, not the payload

## Finding

`PROGRESS.md`'s Phase 5b item says *"per-section vertex/index blobs + pre-swizzled … textures to
romfs keyed by the runtime content hash"*. Measured against the code, **the runtime content hash
cannot be that key**, and the mesh half has a second, independent problem. Both change the plan
before any line of the tool is written.

**(1) Both content hashes are POST-decode, so a lookup keyed on them cannot skip the decode.**

| half | key is computed over | raw inputs, already in hand | built at |
|---|---|---|---|
| mesh | the *decoded, byte-swapped, light-baked* `newVertices` + the expanded `idx` list | the polystream + vertex blocks | `src/PR/tengine/geometry.c:2003` |
| texture | `(format,widthShift,heightShift,nBitmap,nPalette)` + the *decoded RGBA8* bytes | `pFormat`, `pBitmap`, `pPalette` | `src/PR/tengine/textload.c:317-326` |

`turokNativeHash` (`src/PR/tengine/geometry.c:1920-1931`, FNV-1a 64) is called with
`newVertices`/`idx` at `geometry.c:2003` — i.e. *after* the de-interleave + `ORDERBYTES` loops
(`:2475-2491`), the vertex-cache expansion, and the light bake (`:2495-2556`). `newVertices` does not
exist until the decode has already run, so "look up the section by content hash, then skip the
decode" is circular. The same shape holds for textures: the FNV is over `rgba[]` at
`textload.c:317`, while the bytes a bake would hash are `pBitmap`/`pPalette`, read at
`textload.c:212-233`.

So the bake key must be an **input identity**, not a content identity — FNV over the raw block
bytes (whose lengths are derivable from the block counts: `nFacets` WORDs, `nVertices` Vtxs;
`w*h` texels in the format's own bpp + `nPalettes`×32 B). That is also *more* relocation-stable than
the current key: RNC decode is a pure function of the compressed source, so the raw bytes hash
identically every time the cart cache re-decompresses a block at a new address.

**(2) The decoded mesh is NOT a pure function of those raw bytes — the blob would bake runtime
state.** The shade `v.cn[0..2]` is written by the engine from live scene state:

| input | site |
|---|---|
| `GetApp()->m_Scene.m_LightDirection`, **rotated by the cache-block version** (`CACHE_BLOCK_GETVERSION(addr) = addr>>30`, `src/PR/tengine/cart.h:251`, four 90° cases) | `src/PR/tengine/geometry.c:2497-2530` |
| `CHEATFLAG_PURDYCOLORS` — lighting is **skipped entirely** when set (`cheats.c:537` toggles it live) | `src/PR/tengine/geometry.c:2497-2498` |

`Vtx_t.cn[4]` (`lib/ultralib/include/PR/gbi.h:1071-1078`) is inside `sizeof(Vtx)`, so it is inside
the hash and would be inside the blob. A raw-byte-keyed blob is therefore wrong whenever the light
direction differs, the block is used at a different rotation, or purdy-colors is on.

**So the split is:** textures are bake-safe (their decode is a pure function of the raw bytes —
`textload.c:186-193` documents the exact palette/CI4/CI8/IA16/RGBA32/MM16 mapping); meshes are not,
unless the key grows the three runtime inputs **or** the blob keeps geometry only and shade moves to
draw time (a rendering change — the lit material reads `cn.nrm`, and today the engine bakes colour
into `cn` — not a bake change).

## Evidence

**Payload sizing is trivial and byte-for-byte by construction.** The HAL vertex *is* the N64 Vtx:
16 bytes, same fields, same order (`port/include/turok_gfx.h:71-78` vs
`lib/ultralib/include/PR/gbi.h:1071-1078`). A section
blob is therefore `16·nVtx + 2·nIdx` and is **identical to the bytes `tgfx_mesh_create` already
receives** — "must match the PC runtime path byte-for-byte" is a property of the payload, not
something the tool has to engineer. The tool only has to name it.

Whole-cartridge population (reproduce: `python3 tools/section_census.py --json /tmp/census.json`,
retail ROM, exit 0):

```
geometries 674   sections 3670   vertices 105036   facets 99381
bounds-check sections 1183 (nVertices > 24)   multi-load sections 887 (nVertices > 32)
```

→ vertex payload `105 036 × 16 B = 1 680 576 B`, index payload `99 381 × 3 × 2 B = 596 286 B`,
**≈ 2.17 MiB for every section of the whole game**. That is *additive* to the 6.49 MB cart blob the
CIA already bundles (the `=0` build still reserves each section's display-list space —
`geometry.c:2661-2676` — so the cart blob does not shrink), i.e. a baked CIA grows ~9.2 → ~11.4 MB.

Two coverage exclusions any percentage must subtract:

- **morph sections are never baked.** `nParts >= 3` keeps the Gfx display list by design
  (`geometry.c:2689-2706`: `CGeometry__Morph` rewrites a section's Vtx array in place every frame).
  The census JSON does not carry `nParts`, so that population is still unmeasured — name it as open
  rather than assuming "all 3670".
- bounds-check/multi-load sections are *not* excluded (they only change the DL shape, which a baked
  blob ignores entirely).

## Applies to

Phase 5b (`tools/bake_3ds.py`), and any GBI-removal port that bakes "the vertex buffer the runtime
already built": the tempting key is the dedup hash that is right there in the create call, and it is
the one key that cannot be used, because it is defined on the far side of the work being skipped.
Compare `../perfect_dark/docs/gbi_removal/SPEC-dyntex-uv-mirror.md` (PD keys its texture work on
*dynamic* identity, which is why PD never hit this).

## Implications

- **Implement the texture half first.** It is a pure function of raw bytes, the win is large (skip
  palette resolution + `n*4` decode + the RGBA8→RGBA5551/RGB565 repack + the PICA Morton swizzle,
  all per texture change), and its A/B is the ordinary golden diff.
- **Mesh half needs a decision, not more code:** extend the key with
  `(lightDirection[3], cacheBlockVersion, purdyColorsFlag)` — making the bake **per-level-instance**
  and invalidating it on the cheat toggle — or move shade to draw time first, with its own A/B.
- **Do not key on the content hash even as a secondary check**: `tgfx_tex_create`/`tgfx_mesh_create`
  still dedup on it at runtime, so the two keys coexist (input key → file, content hash → GPU
  table); conflating them makes the "hit" untestable.
- Update the Phase 5b item's wording ("keyed by the runtime content hash" → "keyed by the raw input
  bytes"), since as written it specifies an impossible key.
