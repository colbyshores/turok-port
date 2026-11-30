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

---

## Update 2026-12-06 (iter 341) — wiring-list step 1 is landed, and two of its premises moved

### What shipped

`tools/bake_3ds.py --emit-swz PREFIX [--swz16]` writes `PREFIX.tswz.idx` + `PREFIX.tswz.bin`: the
same 4728 keys, same input-identity FNV, payload already in the layout `C3D_TexInit` allocates. Both
tiers reproduce this note's measurement **exactly** (`--rom baserom.us.v12.z64`):

```
--emit-swz            : 4728 unique, 36445184 B (34.76 MiB), skipped 0 >1024   RGBA8 4728
--emit-swz --swz16    : 4728 unique, 18222592 B (17.38 MiB), skipped 0 >1024   RGB565 3492, RGBA4 1236
```

`skipped` exists because `c3d_tex_upload` refuses dimensions > 1024 outright
(`port/src/tgfx_c3d.c:824`, PICA's log2 size field) — a payload for such a key would be a lookup the
consumer can never honour, so it is counted rather than shipped. Zero keys are in that class today.

### Deviation 1 — the index carries `pw ph fmt`, not `key off len`

The wiring list said the key pins `(w,h)` so the length need not carry them. True for the
dimensions, **false for the tier**: the key hashes the *cart's* format word, and RGB565/RGBA4 are
payload choices made at bake time (`--swz16`), not properties of the key. A reader that had to infer
the tier from `len` could `memcpy` 2-byte texels into a 4-byte allocation and the resulting garbage
would read as a decode bug. So each row is `key pw ph fmt off len` — `pw`/`ph` are what
`C3D_TexInit` is called with, `fmt` the payload's own name (`RGBA8` / `RGB565` / `RGBA4`).

### Deviation 2 (the interesting one) — the two render arms pad a non-POT texture DIFFERENTLY

Padding matters because `C3D_TexInit` needs powers of two and 256 of the 4728 keys are not.
Reading the pad texels:

| arm | file:line | pad rule |
|---|---|---|
| native (the bake's consumer) | `port/src/tgfx_c3d.c:605` inside `c3d_tile_rgba8` | **CLAMP** — `if (sx >= w) sx = w-1` |
| Fast3D reference | `port/fast3d/gfx_citro3d.cpp:1701` inside `swizzleTexture`'s non-POT branch | **WRAP** — `(x + x2) % width`, `(y + y2) % height` |

Both avoid the failure they were written for (bleeding to black / REPEAT showing pad), but they are
not the same image: at a wrap seam a bilinear tap that lands in the pad blends the last column with
**itself** under clamp and with the **first** column under wrap. Only 256 keys are affected, and the
uv scale (`w/pw`) keeps the sampled range inside the real image, so this is a seam-quality
difference rather than a wrong-image difference — but it is a legitimate input to the 3DS-6 residual
for HUD/2D textures, and it is why **the bake must mirror the consumer's clamp, not the reference
arm's wrap.** A bake that mirrored the reference arm would make the two legs differ by construction.

### What the bake can and cannot prove about itself

Per key, `--emit-swz` runs two checks:

1. `_verify_plan(pw, ph, w, h)` — every real texel is placed at least once, and anything placed twice
   is an edge texel (that *is* the clamp). `_tile_plan` additionally refuses a non-bijective order
   table at build time (falsified: replacing one `c3d_tile_order` entry with a duplicate raises
   `tile plan incomplete` before any payload is written).
2. `_verify_payload` — un-tiles the emitted bytes and compares them to the linear decode
   (byte-identity for RGBA8; the packed word for the 16-bit tier, with the `opaque` verdict passed in
   so both sides use the same tier).

**Neither validates the tile order against the PICA** — a wrong `c3d_tile_order` would round-trip
through its own inverse. The authority remains wiring-list step 5: dump `t->tex.data` at runtime and
compare. The 34.76/17.38 MiB sizes matching iter 340's independent census (which used a throwaway
script, not this tool) is the only cross-check available this turn.

### Tooling defect worth remembering

The first 16-bit run took **7 min 6 s** for 22 s of work: `_verify_payload` called the per-texture
alpha scan *inside* the per-texel loop, making the instrument O(n²). Hoisting it fixed the runtime.
**An instrument on the inner loop of a one-shot tool is invisible until it is run over the whole
population** — and here the population is every texture in the game, so the cost was the *check*, not
the bake.
