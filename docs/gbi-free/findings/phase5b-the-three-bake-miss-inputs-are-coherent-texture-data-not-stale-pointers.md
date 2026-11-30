---
title: "Phase 5b: the three bake-miss bitmap inputs are coherent CI4 texture data that exists in neither cart — which refutes the 'stale block pointer' inference"
type: finding
status: active
created: 2026-12-07
updated: 2026-12-07
source: ralph
confidence: medium  # body mechanism superseded by the 2026-12-07 addendum
project: turok
tags: [finding, gbi-free, phase5b, bake, texture, runtime-probe]
---
# Phase 5b: the miss inputs are coherent texture data, so the stale-pointer story does not hold

## Finding

`phase5b-the-texture-bake-matches-the-runtime-byte-for-byte-except-three-stale-decodes.md`
(iter 331) left three decodes that the bake cannot account for and inferred the mechanism:
"a **transient/stale texture-set block pointer** while the level is being constructed … the cart
cache moves a block, a texture load is issued against the old address, and one garbage texture
gets decoded and uploaded." **That inference is refuted by measuring the residue inputs
themselves.** The observation (3 decodes whose inputs the bake cannot serve) stands unchanged;
only the *mechanism* changes, and with it the next probe.

Four measurements on the three residue `<key>.raw` files already sitting in `/tmp/bd2` (written by
the `TUROK_BAKE_DUMP_RAW` instrument at `src/PR/tengine/textload.c:346`-`432`, no rebuild needed):

1. **The full bitmap appears nowhere — searched exhaustively, not sparsely.** The iter-331 search
   probed offsets `0/8/16/32/64` inside each decompressed root-3 set. Searching the *whole* cart
   slice at **every byte offset** (`tools/section_census.py:508` `load_cart_blob` → the 6,489,336 B
   blob): **0 hits** for all three full bitmaps (2048/2048/512 B). Also 0 in the **whole 8 MB ROM**
   — which matters, because the cart slice ends at `0x6323F8` and ~1.8 MB of ROM beyond it is
   invisible to every census tool in `tools/` — and 0 in the v49 leak `src/PR/cartdata.dat`.
2. **They are not garbage.** Against a real fmt-3 64×64 cart bitmap as reference (nibble entropy
   3.67/4, high-nibble adjacency coherence 0.19, zero bytes 3 %), the residues measure entropy
   **3.77 / 2.71 / 2.24** of 4, coherence **0.17 / 0.35 / 0.39**, zero bytes **2 % / 0 % / 18 %**.
   A stale pointer into a cart cache struct, a freed pool run, or an uninitialised allocation
   reads as mostly zeros or as clustered pointer-like bytes; it does not read as a *smooth,
   dithered CI4 image*.
3. **The palette IS real cart data.** Residue `9180483d…`'s 32-byte palette occurs at 6 distinct
   cart offsets; residues `842f9d94…` and `7eace414…`'s palette matches **323** bake records (all
   of set 1's fmt-3 64×64 bitmaps, which share one CI4_IA ramp). So the runtime was reading a
   textbook-shaped set: a real shared palette, one bitmap block, the right block sizes.
4. **Not a nibble-convention or read-offset shift either.** Comparing the residues against all 757
   fmt-3 bake records at equal length: zero matches for a 4-bit left or right shift of any cart
   bitmap (a mis-rotated read would match here), and the longest in-cart common prefix of any
   residue bitmap is **18 B / 13 B** of 2048 / 512 (chance, at ~1-in-2^18 over 6.5 MB).

**What a stale pointer cannot produce is (2)+(3)+(1) together.** A wrong address gives
non-texture bytes *or* a wrong structure; it does not give a structurally perfect set, a genuine
cart palette and a well-formed CI4 image whose bytes are absent from both cartridges. The
surviving reading is the opposite one: the *set* and the *palette* the decode held were correct,
and the **bitmap buffer's contents had been produced at runtime** rather than streamed from the
cart. In this engine that is the shape of a **dropped block load**, which the port already
documents as silent: `CCartCache__Alloc` returns NULL under pool pressure and
`CCartCache__RequestBlock` `(src/PR/tengine/cart.c, the `if (pData || alreadyRetreiving)` guard)`
deallocates the notify and never loads the block, leaving the buffer holding the previous
occupant's bytes (`CLAUDE.md` §10, the level-2 invisible-enemy entry). A texture set whose bitmap
block lost that race would decode exactly this: correct set, correct palette, foreign-but-coherent
texel data.

## Evidence

| measure | residue `9180483d…` | `842f9d94…` | `7eace414…` |
|---|---|---|---|
| format / dims | fmt 1 CI4_RGBA 64×64 | fmt 3 CI4_IA 64×64 | fmt 3 CI4_IA 32×32 |
| full bitmap in cart slice (every offset) | no | no | no |
| full bitmap in whole 8 MB ROM | no | no | no |
| full bitmap in v49 `src/PR/cartdata.dat` | no | no | no |
| palette occurrences in cart | 6 | 323 records | 323 records |
| nibble entropy (of 4) | 3.77 | 2.71 | 2.24 |
| hi-nibble adjacency coherence | 0.17 | 0.35 | 0.39 |
| zero-byte fraction | 2 % | 0 % | 18 % |
| longest in-cart common prefix | 18 B | 0 B | 13 B |
| 4-bit-shift match vs all 757 fmt-3 records | — | none | none |

Reproduce (no build; `/tmp/bd2` is a `TUROK_BAKE_DUMP=/tmp/bd2 TUROK_BAKE_DUMP_RAW=1` run over
warps 0/2000/3000/6000/8000):

```
python3 tools/bake_check.py /tmp/bd2 /tmp/texbake      # 295 dumped / 292 matched / 0 mismatch / 3 not-in-bake
python3 - <<'EOF'                                      # the exhaustive search + the statistics above
import sys; sys.path.insert(0,'tools')
import section_census as sc, bake_3ds as bk
blob,_ = sc.load_cart_blob("rom","baserom.us.v12.z64")
for k in ("9180483d2aa7728d","842f9d942aa72abe","7eace41433e0b1a7"):
    raw=open("/tmp/bd2/%s.raw"%k,"rb").read(); fmt,ws,hs=raw[0],raw[1],raw[2]
    n=(1<<ws)*(1<<hs); nb={0:n,1:(n+1)//2,3:(n+1)//2,4:n*2}[fmt]
    print(k, "bitmap-in-cart:", raw[6:6+nb] in blob, "palette-in-cart:", raw[6+nb:] in blob)
EOF
```

- Key/naming surface used unchanged: `src/PR/tengine/textload.c:275` `turokNativeTexKey`,
  `:432` the lookup site, `tools/bake_3ds.py:150` `walk_texture_sets` (4745 rows / 4723 keys),
  `tools/bake_check.py` (the miss-vs-mismatch split that made this question askable at all).
- The cart slice boundary: `tools/section_census.py:508` returns
  `rom[0x1F00 : 0x1F00+6489336]`, i.e. ends at `0x6323F8` of an `0x800000` ROM.

## Applies to

Phase 5b, and any port doing bake-vs-runtime equality on streamed assets. Three transferable
rules, each of which cost a measurement here:

1. **"Absent from the asset" must be searched at *every* offset in *every* slice the runtime can
   read — including the bytes past the last one your tools look at.** The cart slice is 6.49 MB of
   an 8 MB ROM; ~1.8 MB of ROM that every census in `tools/` ignores is still readable by a
   mis-offset block pointer. And an "8-byte shift" search is a *sparse* search: a read that landed
   at an arbitrary offset is invisible to it.
2. **Characterise the mystery bytes before naming a mechanism.** A nibble histogram, an adjacency
   coherence and a zero-byte fraction cost four lines of Python and separate "foreign asset" from
   "stale memory": stale/pointer memory is zero-heavy and clustered, texture data is high-entropy
   and locally smooth. The iter-331 inference ("stale block pointer") survived a whole iteration
   because the inputs looked like noise in principle and nobody summarised them.
3. **A structurally perfect record is evidence.** The residue sets have the right block counts,
   the right block sizes and a *palette that occurs 323 times in the cart*. That combination
   points at a bad *buffer* behind a good *set*, not at a bad set pointer — and the two need
   different probes (`CCartCache__RequestBlock`'s silent drop vs. a pointer re-acquire guard).

## Implications

- **The next probe is named and different:** at a bake miss, walk *all* bitmaps of
  `pThis->m_pceTextureSet` (not just `nBitmap`) and test whether the decoded buffer equals one of
  the set's *other* bitmaps, or any other texture the run has already decoded. A hit proves the
  buffer holds a prior occupant (a dropped load / a reused allocation); a miss leaves runtime
  *synthesis* (a format-side bug producing bytes that are not in the cart at all) as the
  alternative — and that is a different, also-cheap probe (decode one residue block through
  `tools/bake_3ds.py`'s own `decode_rgba` and compare against the runtime's `<key>.bin`).
- **Nothing about the bake's correctness changes.** 292/295 byte-identical with 0 mismatches, all
  four formats, stands; `mae 0.0000` / 0 differing pixels with the lookup on vs off stands
  (`phase5b-the-runtime-bake-lookup-is-pixel-identical-and-the-decode-runs-200-times-per-frame.md`).
  These three decodes remain ordinary misses that fall back to the C decode.
- **Do not "fix" this with a re-acquire guard yet.** The stale-pointer framing would have
  justified a `PORT_REGION_BAD`-style pointer check at the decode site; on the current evidence
  that guard would be aimed at the wrong object. Measure which of the two mechanisms it is first —
  the same order the port got right for the collision buffer (re-acquire the *resource*, don't
  NULL the handle).


## Addendum (2026-12-07, iter 335) — the absence search was run on COMPRESSED bytes, and redone properly it names a coverage gap, not a dropped load

Two corrections, one of which replaces this note's mechanism with a measured one.

**(a) Measurement #1 above searched the wrong bytes.** `tools/section_census.py:508`
`load_cart_blob` returns the ROM cart slice *as stored* — RNC-compressed. `census`/`bake_3ds`
decompress block-by-block with `rnc_block_at` (`tools/section_census.py:313`), and all **1033**
texture-set blocks are method 2 (`methods: {2: 1033}`). So "the full bitmap appears nowhere in the
cart slice, every byte offset" was a search of ciphertext for plaintext: it could only ever return
0. The measurement that follows from it — "absent from the asset, so the buffer held runtime-
produced bytes" — is therefore **retracted as an inference**; the observation that the dump files
are not explained by the bake is untouched.

**(b) Redone over decompressed data, the bitmaps are IN the cart — in the LEVEL blocks.**
Walking every decompressed block reachable from the cart root (20380 nodes, 39,049,354 B) and
searching at every offset finds all three residue bitmaps:

```
9180483d2aa7728d 64x64  -> root/6/4/5 (offset 48), root/6/5/5 (48), root/6/4/5/1 (16), ...
842f9d942aa72abe 64x64  -> root/6/8/5 (48), root/6/9/5 (48), root/6/8/5/1 (16), ...
7eace41433e0b1a7 32x32  -> root/6/1/5 (48), root/6/2/5 (48), root/6/1/5/1 (16), ...
```

`root/6` = `CART_ROOT_isLevels`, `…/5` = the texture set each level block embeds, `…/5/1` = its
`isBitmaps` child (first bitmap at offset 16). Level 4's child 5 parses as a textbook set —
format word `[1, 2, 6, 6, 255, 0]`, one 2048-byte bitmap, one 32-byte palette — which is exactly
residue `9180483d…`'s shape. **So the runtime decoded a correct, cart-resident texture that the
offline bake never enumerated**: 37 levels embed their own texture set and contribute 5 keys
absent from the 4723-key global population; the three residues are among them. Detail and the fix:
[phase5b-the-levels-embed-their-own-texture-sets.md](phase5b-the-levels-embed-their-own-texture-sets.md).

**What survives from the body above:** the observation (3 decodes the bake cannot serve), the
statistics that ruled out "garbage/stale memory" (nibble entropy, adjacency coherence, zero-byte
fraction, a real shared palette, no 4-bit-shift match) and rule #1's lesson that an absence must be
searched in every slice the runtime reads. **What is retracted:** the "dropped block load leaves the
previous occupant's bytes" mechanism — a previous occupant would itself be cart data, and cart data
is now shown to contain these bitmaps, so the buffer had nothing foreign in it at all.
