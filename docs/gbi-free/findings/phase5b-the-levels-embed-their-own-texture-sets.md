---
title: "Phase 5b: the three 'bake misses' are LEVEL-embedded texture sets — a population the bake never walked, not a dropped block load"
type: finding
status: active
created: 2026-12-07
updated: 2026-12-07
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, phase5b, bake, texture, negative-result]
---
# Phase 5b: the bake missed three textures because 37 LEVELS embed their own texture set

## Finding

The bake's residual — "292 of 295 runtime decodes match, 3 do not" — was chased for three
iterations as a *runtime* defect (a stale block pointer, then a dropped block load, then runtime
synthesis). It is none of those. **It is a coverage gap in the offline tool:** Turok's cart has
**two** texture-set populations, and `tools/bake_3ds.py` only ever walked one of them.

1. **The global population** — `CART_ROOT_isTextureSets = 3`: 1033 sets, 4745
   (set, bitmap, palette) records, 4723 unique keys. This is the whole of what the bake walked.
2. **The level-embedded population** — every LEVEL block (cart root index 6) carries its own
   texture set as **child index 5**: `CART_LEVEL_isTextureSet = 5`. 37 of the 51 levels have one;
   they yield **37 records and 5 keys the global population does not contain**, from levels
   1, 4, 8, 14 and 46.

The three runtime residues are exactly those keys. All three recompute to their `.raw` dump file
names with `bake_3ds.texture_key` (so the dumps are the runtime's real inputs), and each one sits
in the new population **at the same format and dimensions** the runtime reported:

| residue key | runtime decode | level-embedded key at |
|---|---|---|
| `9180483d2aa7728d` | fmt 1 CI4_RGBA 64×64, 2048 B bmp + 32 B pal | level 4 |
| `842f9d942aa72abe` | fmt 3 CI4_IA 64×64 | level 8 / 14 / 46 |
| `7eace41433e0b1a7` | fmt 3 CI4_IA 32×32 | level 1 |

Verified structurally on level 4: its block child 5 is an `CIndexedSet` of 3 whose child 0 is the
6-byte format word `[1, 2, 6, 6, 255, 0]` — fmt 1, playback 2, `widthShift` 6, `heightShift` 6,
effect 255, effectmode 0 — i.e. a **64×64 CI4_RGBA set with one 2048-byte bitmap and one 32-byte
palette**, and that bitmap occurs byte-for-byte 48 bytes into the decompressed level-4/5 payload.
Nothing about the runtime was wrong: it decoded a real, correct, cart-resident texture.

## Evidence

```
python3 tools/bake_3ds.py --verify            # BEFORE this change
texture pairs     : 4745      unique keys : 4723
python3 tools/bake_3ds.py --verify            # AFTER
texture pairs     : 4782      unique keys : 4728       (site global 4745/4723 + level:* 37/5)
emitted           : /tmp/texbake_ext/tex.idx (4728 unique), tex.bin (34.69 MiB)
errors            : 0
```

The corrected absence search (this is the measurement the earlier turns could not make — see the
addendum in
[phase5b-the-three-bake-miss-inputs-are-coherent-texture-data-not-stale-pointers.md](phase5b-the-three-bake-miss-inputs-are-coherent-texture-data-not-stale-pointers.md)):

```
# every decompressed cart block, every byte offset — 20380 nodes, 39,049,354 B decompressed
9180483d2aa7728d 64x64  bitmap_hits: [('root/6/4/5', 48), ('root/6/4/5/1', 16), ('root/6/5/5', 48), ...]
842f9d942aa72abe       bitmap_hits: [('root/6/8/5', 48), ('root/6/8/5/1', 16), ...]
7eace41433e0b1a7 32x32 bitmap_hits: [('root/6/1/5', 48), ('root/6/1/5/1', 16), ...]
```

`root/6` is `CART_ROOT_isLevels`; `…/5` is the embedded texture set; `…/5/1` is its `isBitmaps`
child, whose first bitmap begins at offset 16 (8-byte header + an 8-byte offset table). The
palette of each residue occurs in 67 / 181 / 181 decompressed nodes — the CI4_IA ramp is shared by
hundreds of sets, which is what made the earlier "the palette is real cart data" reading true but
uninformative about *where* the bitmap came from.

Reproduce:

```
python3 tools/bake_3ds.py --verify                     # 4782 pairs / 4728 keys, 0 errors
python3 tools/bake_3ds.py --emit build_3ds_bake/tex
```

## Applies to

Phase 5b (`tools/bake_3ds.py`), every bake/lookup that keys on an *input identity* for a
relocating asset stream, and any port whose asset root is a directory of heterogeneous blocks.

## Implications

- **The bake was not lying, it was short.** "295 dumped / 292 matched / **3 not-in-bake**" was
  read as a runtime anomaly for three iterations. A miss counter with no coverage model says
  nothing about the runtime: the right question at the first miss was *"which enumeration produced
  a key the tool cannot address?"*, and the tool's own docstring answered it — it walked root 3 and
  nothing else.
- **Two populations exist and the second is small but not optional.** 37 embedded sets / 5 keys is
  0.1 % of the bake, yet those are precisely the 3 decodes that made the coverage question look
  like a correctness question.
- **`walk_texture_sets` now enumerates both** (`texture_set_payloads`), every record carries a
  `site` (`"global"` / `"level:<n>"`), and `--verify` prints per-site pair and new-key counts so a
  future gap is visible as a site with pairs and no bake, instead of as a runtime mystery.
- **Open:** the extended bake has not yet been re-diffed against a fresh runtime dump
  (`TUROK_BAKE_DUMP=/tmp/bd3 … python3 tools/bake_check.py /tmp/bd3 <dir>`). Expect
  **295 dumped / 295 matched / 0 not-in-bake**; if a residue survives, the next question is again
  "which enumeration", not "what did the runtime do wrong".
