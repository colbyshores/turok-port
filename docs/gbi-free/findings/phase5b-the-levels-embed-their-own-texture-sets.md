---
title: "Phase 5b: the three 'bake misses' are LEVEL-embedded texture sets — a population the bake never walked, not a dropped block load"
type: finding
status: active
created: 2026-12-07
updated: 2026-12-08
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

---

# Addendum (iter 336) — the coverage gap WAS the whole residual, and the gate that
# could not see it now fails on it

## Finding

The prediction above is exact, on a fresh dump and a fresh bake, and the third artifact of the
three-turn chase turns out to be the gate itself: `tools/bake_check.py` **exited 0 on a
`not-in-bake` key**, printing a `WARN`. The box's sentence is "must match the PC runtime path
byte for byte"; a texture the bake cannot serve does not match it, so the check reported success
on a state it was built to reject. That is why a 3-key enumeration gap read as a mystery for
three turns instead of as a failure on the first one.

Two things changed this turn:

1. **`tools/bake_check.py` fails on `not-in-bake`** (exit 1) with `--allow-missing` as the only,
   explicit, opt-out. Byte mismatches failed before; coverage gaps did not. And it fails on an
   **empty dump**: `dumped 0` is "the instrument never fired", not "everything matched".
2. **`tools/bake_gate.sh`** turns the three-command recipe (bake → dump N warps → compare) into
   one command that exits non-zero, in ~30 s wall. A recipe in prose is a measurement, not a gate
   — the same lesson `p5-acceptance-the-native-only-artifact-is-built-gated-and-boots.md` drew
   about the Fast3D link census.

## Evidence

```
tools/bake_gate.sh                                            # current tree
[bake_gate] bake      -> /tmp/bake_gate/tex
emitted           : /tmp/bake_gate/tex.idx (4728 unique), /tmp/bake_gate/tex.bin (34.69 MiB)
[bake_gate] warp 0 / 2000 / 3000 / 6000 / 8000   dumps 123 → 157 → 202 → 273 → 328
[bake_gate] compare   /tmp/bake_gate/dump vs /tmp/bake_gate/tex
dumped 328  matched 328  mismatch 0  not-in-bake 0  formats [0, 1, 3, 4]
[bake_gate] PASS      every runtime-decoded texture is in the bake and byte-identical
```

**The gate is falsifiable** — replaying the pre-fix bake through it fails, on exactly the three
keys this note identified (the run used the old global-only bake under `/tmp/texbake`, 4723 keys):

```
python3 tools/bake_check.py /tmp/bake_gate/dump /tmp/texbake
  ! NOT-IN-BAKE 7eace41433e0b1a7.bin (4096 B)  — the runtime decoded inputs the bake walk never visits
  ! NOT-IN-BAKE 842f9d942aa72abe.bin (16384 B)
  ! NOT-IN-BAKE 9180483d2aa7728d.bin (16384 B)
dumped 328  matched 325  mismatch 0  not-in-bake 3  formats [0, 1, 3, 4]
FAIL: 3 texture(s) … absent from the bake (a coverage gap, not a rounding difference)
exit=1                       # same inputs, before this change: WARN + exit 0
```

With `--allow-missing` the same comparison returns 0 and says so — the opt-out is visible in the
output rather than being the default.

The same defect class had a second instance one line further: an **empty dump** (the instrument
never fired — no `TUROK_NATIVE=all`, or `TUROK_BAKE_DUMP` unset, or the run died before the first
texture) printed `dumped 0  matched 0  mismatch 0  not-in-bake 0` and exited **0**, i.e. "compared
nothing" read as "compared everything". Now:

```
mkdir -p /tmp/emptydump
python3 tools/bake_check.py /tmp/emptydump /tmp/bake_gate/tex
dumped 0  matched 0  mismatch 0  not-in-bake 0  formats []
FAIL: nothing was dumped from /tmp/emptydump — the instrument did not fire …
exit=1
```

The dump population is also slightly larger than the 295 of the original run (328), because the
instrument was re-run over the same five warps on a later tree; every extra key is a byte match.

## Applies to

Phase 5b; any equality gate whose "the two sides disagree" and "one side cannot answer" are
reported on different exit paths; any bake/lookup keyed on an input identity.

## Implications

- **A checker with a WARN path is a checker that cannot fail.** Ask, of every gate, what its
  *absent* case does: here "the bake has no entry" must be as fatal as "the bytes differ",
  because both are the same claim ("does not match"). Promoted to
  `50-tooling/a-gate-that-warns-on-the-defect-it-exists-to-catch-is-unfalsifiable.md` in the
  knowledge base, with the replay-the-known-bad-input rule and the "the instrument must not be
  served by the thing under test" rule (this run left `TUROK_BAKE_TEXTURES` off, so the dump is
  the C decode, not the bake echoed back).
- **Phase 5b's texture half is now closed at the equality sentence**, on a population of 328
  runtime decodes spanning formats 0/1/3/4 (CI8_RGBA, CI4_RGBA, CI4_IA, MM16RGBA), with the
  gate in the tree rather than in the finding.
- **Two literal pieces of the box remain open, and they are not equality questions:**
  (a) the **mesh half** — per-section vertex/index blobs — which the bake deliberately does not
  do yet, because a mesh blob would bake live scene light
  ([findings/phase5b-the-bake-key-cannot-be-the-content-hash-and-the-mesh-blob-bakes-runtime-light.md](phase5b-the-bake-key-cannot-be-the-content-hash-and-the-mesh-blob-bakes-runtime-light.md));
  and (b) the box's **"pre-swizzled RGBA5551/RGB565"** payload, which the bake does not emit —
  the payload is RGBA8 (the byte sequence the runtime decode produces, which is what makes the
  equality check meaningful) and the 16-bit repack + Morton swizzle still happens at upload in
  `tgfx_tex_create` (see `port/include/tgfx_texbake.h`).
