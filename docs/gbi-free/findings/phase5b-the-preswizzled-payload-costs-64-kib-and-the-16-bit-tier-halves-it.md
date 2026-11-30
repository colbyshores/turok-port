---
title: "Phase 5b: the pre-swizzled payload costs +64 KiB over the linear one, and the 16-bit tier halves it — the flash-size objection to shipping either bake is dead"
type: finding
status: active
created: 2026-12-06
updated: 2026-12-06
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, phase5b, bake, texture, pica, swizzle, og3ds, measurement]
---
# Phase 5b: the pre-swizzled texture payload's cost, measured

## Finding

The Phase 5b box names two payload properties that do not exist yet: **pre-swizzled** (so the
runtime upload is a lookup + copy rather than a per-texel tile) and **RGBA5551/RGB565** (so the
OG-3DS 16-bit tier is shipped instead of re-derived at upload). Both were gated on a flash-size
decision. This turn measured the sizes on the retail cart before writing any code, and the decision
is not close:

| payload | bytes | MiB |
|---|---|---|
| linear RGBA8 (what `tools/bake_3ds.py --emit` ships today) | 36 379 648 | 34.69 |
| **PICA-tiled RGBA8** (POT-padded, `c3d_tile_rgba8`'s layout) | 36 445 184 | 34.76 |
| **PICA-tiled 16-bit** (RGB565 / RGBA4, same tile order) | 18 222 592 | 17.38 |
| tiled-RGBA8 minus linear (the whole swizzle premium) | **65 536** | **0.06** |

So "pre-swizzled" is **+64 KiB** on 34.7 MiB — only 256 of 4728 unique keys are non-POT and pad at
all — and the 16-bit tier *halves* the payload (−16.6 MiB). 3492 of the 4728 keys are fully opaque
(→ RGB565, no banding) and 1236 have alpha (→ RGBA4); that is exactly the split rule the Fast3D
upload path already applies (`port/fast3d/gfx_citro3d.cpp:1123` `scratchToLo16`, driven by
`sLomem` at `:541`).

Census: 4782 (bitmap, palette) pairs, 4728 unique keys, 6.3 s to decode all of them on this host.

## Evidence

- `python3 /tmp/swz_measure.py` (throwaway, imports `tools/bake_3ds.py`'s own `walk_texture_sets`
  at `:203` so the population is the tool's, not a re-implementation):
  `pairs 4782 unique 4728 … linear 36379648 / tiled 36445184 (+256 padded keys) / 16-bit 18222592`.
  POT rounding is `c3d_next_pot` (`port/src/tgfx_c3d.c:573`) with a floor of 8; the tile order is
  `c3d_tile_order` + the 8x8 block walk of `c3d_tile_rgba8` (`port/src/tgfx_c3d.c:590`), whose pad
  band is source-clamped (`sx >= w → w-1`), i.e. it is a pure function of `(rgba, w, h)` — which is
  what makes it bakeable at all.
- `python3 /tmp/swz_alpha.py`: `unique 4728 opaque(RGB565) 3492 alpha(RGBA4) 1236 (6.3 s)`, using
  the tool's `decode_rgba` (`tools/bake_3ds.py:107`) with the all-`0xFF` alpha test.
- The consumer today is a per-texel loop, not a copy: `c3d_tex_upload`
  (`port/src/tgfx_c3d.c:803`) calls `c3d_tile_rgba8` into the `C3D_TexInit` allocation
  (`:867`, `GPU_RGBA8`) — 9 111 296 padded texel writes plus an ABGR shuffle each, per cart load.
  The bake reader stops one layer too early: `tgfx_bake_textures_read`
  (`port/src/tgfx_texbake.c:130`) fills the *linear* RGBA8 buffer at
  `src/PR/tengine/textload.c:436`, so the tiling still runs.

## Applies to

Phase 5b (texture half). It also closes the sibling question for the mesh bake: that payload is
already emitted post-transform (`docs/gbi-free/findings/phase5b-the-mesh-bake-reader-and-the-gate-that-could-not-see-a-dead-lookup.md`),
so neither half is waiting on flash any more.

## Implications

- **The remaining Phase 5b work is now a wiring list, not a decision.** In dependency order:
  1. `tools/bake_3ds.py`: `--emit` gains a second section — `<prefix>.tswz.idx` / `.tswz.bin` with
     rows `key off len` like the linear one, `len == pw*ph*4` (or `*2`), produced by a Python port
     of `c3d_tile_rgba8` + `c3d_rgba_to_abgr`. The key already pins `(w, h)` — the key hash includes
     the format word and both shifts (`tools/bake_3ds.py:89`), so a given key has exactly one
     `(pw, ph)` and the payload length need not carry them.
  2. `port/src/tgfx_texbake.c`: `tgfx_bake_textures_read_swz(key, dst, cap)` — the same sorted row
     table plus a second `FILE *`; `cap` is the caller's *byte* capacity (the iter-339 defect was a
     bytes-vs-count comparison, so validate `len == cap` in bytes on both sides).
  3. `port/src/tgfx_c3d.c`: the fast path. `c3d_tex_upload` does not know the key, so the seam belongs
     at the create site — a `tgfx_tex_create` variant (or an extra `const void *swz` + `int swzlen`
     argument) that the caller (`src/PR/tengine/textload.c`) can fill from the lookup, which is where
     the key lives. On a hit: `C3D_TexInit(fmt)` then `memcpy(t->tex.data, swz, len)`.
  4. `c3d_texel_word` (`port/src/tgfx_c3d.c:651`) is the 3DS-6 texel probe and assumes 4-byte words;
     it must learn the 16-bit layout **in the same change** or the probe lies whenever the tier is on.
  5. The gate: `tools/bake_check.py --swz` compares a runtime dump of `t->tex.data` against the
     payload — and per the iter-339 lesson it needs a deliberately corrupted payload to prove the
     lookup is *exercised*, not merely equal.
- Keep the 16-bit tier a lever (`nativetex16`, default off) until a device A/B exists: the native
  path has never shipped RGB565/RGBA4, and the OG-3DS alpha-edge behaviour was the reason the
  Fast3D route kept RGBA8 on New 3DS (`port/fast3d/gfx_citro3d.cpp:539-541`).
