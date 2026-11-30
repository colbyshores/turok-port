---
title: "Phase 5b: the texture bake ships — key is the raw-input FNV, the population is 4745 pairs / 34.6 MiB, and the equality gate is still a named hook"
type: finding
status: active
created: 2026-12-03
updated: 2026-12-03
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, phase5b, bake, texture]
---
# Phase 5b: the texture bake, measured end to end

## Finding

`tools/bake_3ds.py` now walks the retail cart's texture sets and bakes every
(bitmap, palette) pair the runtime can ask `turokNativeDecodeTexture` for. The design follows
the iter-329 measurement — the key is an **input identity**, not the runtime content hash — and
the whole population sizes as follows (`tools/bake_3ds.py --verify`, retail `baserom.us.v12.z64`,
exit 0, 9.5 s):

| measure | value |
|---|---|
| texture sets (cart root `isTextureSets`) | **1033**, every one an RNC **method-2** block |
| (set, bitmap, palette) pairs | **4745** |
| unique input keys (FNV-1a 64 over the raw inputs) | **4723** (22 pairs are byte-identical to another slot) |
| raw decoder inputs consumed | 6 681 760 B |
| decoded RGBA8 payload | **36 577 280 B = 34.88 MiB** (deduped 34.63 MiB) |

Per format (pairs / decoded bytes): `CI4_RGBA` 2351 / 17 278 976, `CI8_RGBA` 1591 / 10 446 848,
`CI4_IA` 757 / 8 663 040, `MM16RGBA` 46 / 188 416. There are no `32_RGBA` sets in this cart.

**Three things the census measured rather than assumed:**

1. **The palette record size is per-format, not fixed.** 32 B (16 entries) for CI4_RGBA /
   CI4_IA, **512 B (256 entries) for CI8_RGBA** — exactly two sizes occur across all 1033 sets.
   A tool (or a runtime) that assumes "palette = 16 entries" under-reads every CI8 palette; the
   C decoder does not fault because it reads the cart blob, but a bake that truncated to 32 B
   would produce a wrong image for 1591 pairs. The palette slice is now kept at its natural
   block length and the whole slice is part of the key.
2. **Dedup on the input key is real but small** (4723/4745 = 0.5 %), so the flash cost is
   essentially the sum over pairs — the runtime's own dedup (`tgfx_tex_create`'s content hash)
   is what collapses the rest, and the two keys must stay separate (iter-329 note).
3. **The baked payload is 34.6 MiB of RGBA8 — bigger than the 6.5 MB cart it is derived from.**
   This is the Phase 5b item's own arithmetic, now with a number: at the 3DS's 16-bit texture
   formats (RGBA5551 / RGB565) it is still ≈17 MiB, versus the `=0` mesh half's ≈2.17 MiB. A bake
   that ships *every* texture is therefore not "free I/O saved"; it must be paired with the T1
   texture-format lever (Phase 6) or scoped to the levels on the cartridge it is installed for.

## Evidence

- `tools/bake_3ds.py --verify` (this turn): 4745 pairs, 4723 unique keys, 0 errors, deterministic
  key sequence (the tool re-walks and compares), and every emitted row bounds-checked against the
  payload file.
- `tools/bake_3ds.py --emit /tmp/texbake` wrote `texbake.idx` (4747 lines incl. 2 comment lines)
  + `texbake.bin` (36 310 016 B), first row `0x41ea4939a351974a fmt=0 32x64 off=0 len=8192`; a
  re-read asserts `off+len <= len(bin)` for all 4745 rows.
- The decode mirrors `src/PR/tengine/textload.c:186-300` field for field — that function's comment
  block is the specification, including the `5->8 = (v*255)/31` scale and the CI4 nibble order
  `(i&1) ? low : high`, which is the OPPOSITE of the usual N64 convention and therefore the
  easiest thing to get wrong.
- Set/palette sizes: `(fmt, palette block bytes)` histogram over the cart = `{(0,32):40,
  (0,512):288, (1,32):932, (3,32):105}`.
- The tool is keyed on inputs, not on ROM offsets, so it runs unchanged on the OTHER asset set:
  `--verify --cartdata src/PR/cartdata.dat` → 4800 pairs / 4777 keys / 35.16 MiB (vs the retail
  4745 / 4723 / 34.63 MiB). Two independent populations from one code path is the cheapest
  evidence that nothing in the walk is retail-specific.

## What is NOT proved (the named next gate)

**Byte-for-byte equality with the C runtime decode is not established by a Python mirror.** The
Phase 5b acceptance sentence is "must match PC runtime path byte-for-byte", and this tool cannot
assert that about itself. The cheap, honest way to close it:

> add a `TUROK_BAKE_DUMP=<dir>` one-liner to the PC build at the end of
> `turokNativeDecodeTexture` (`src/PR/tengine/textload.c:317`, right where the content hash is
> computed) that writes `rgba[]` named by the same FNV of the raw inputs, then
> `cmp` the 4723 files against `texbake.bin`. One build, one diff, and the gate is mechanical
> rather than argued.

Until that runs, the payload is "the algorithm the comment specifies", not "the bytes the
runtime produces".

## Applies to

Phase 5b (`tools/bake_3ds.py`), and any port that bakes a decoded asset: **key on the raw
inputs, keep the payload byte-identical to the runtime's own output, and measure the record sizes
in the actual cartridge instead of assuming the struct is uniform.** The mesh half remains blocked
on its own decision (iter-329 note: `lightDirection` x `CACHE_BLOCK_GETVERSION` x
`CHEATFLAG_PURDYCOLORS` are baked into `Vtx_t.cn`, `geometry.c:2497-2530`).

## Implications

- The tool's manifest is the runtime contract: `key / fmt / w / h / off / len`, one row per
  (bitmap, palette) pair; a hit is a `linearAlloc` copy of `len` bytes, skipping palette
  resolution, the `n*4` decode and (on 3DS) the RGBA8→16-bit repack + Morton swizzle.
- Flash cost is the open product decision, not a technical one: 34.6 MiB RGBA8 / ~17 MiB 16-bit
  for the whole game, or a per-level subset with the same keys.
- Next slice for the box: the `TUROK_BAKE_DUMP` equality diff (PC, headless), then the runtime
  lookup behind a `turok.cfg bake_textures 1` flag with the ordinary golden A/B as its gate.
