---
title: "Phase 5b: the texture bake matches the runtime byte-for-byte on 292/295 decoded textures; the 3 residues are decodes of inputs the cartridge does not contain"
type: finding
status: active
created: 2026-12-04
updated: 2026-12-04
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, phase5b, bake, texture, equality-gate]
---
# Phase 5b: the bake equality gate, run

## Finding

Phase 5b's acceptance sentence is "must match PC runtime path byte-for-byte", and a Python mirror
cannot assert that about itself (iter-330 note). This turn closed it mechanically:

1. `src/PR/tengine/textload.c` `turokNativeDecodeTexture` now has a **`TUROK_BAKE_DUMP=<dir>`
   instrument** that writes the decoded `rgba[]` of every texture the run actually decodes to
   `<dir>/<key>.bin`, named by the **same input-identity FNV** `tools/bake_3ds.py:texture_key`
   computes (FNV-1a 64 over the 6-byte `fmt/wshift/hshift/nBitmap/nPalette` word, then the exact
   raw bitmap bytes the decoder reads, then the palette block). `TUROK_BAKE_DUMP_RAW=1` also
   writes those raw inputs (`<key>.raw`), so a disagreement can be located in the cartridge by
   byte search. Both are inert unless set; the instrument costs one `getenv` per texture change.
2. `tools/bake_check.py <dumpdir> <prefix>` is the gate: it looks each dumped key up in
   `prefix.idx`/`prefix.bin` and compares bytes, and it separates **"missing from the bake"** from
   **"byte mismatch"** — a distinction the bake can otherwise blur into one error count.

Measured over a run of warps 0 / 2000 / 3000 / 6000 / 8000 (50 frames each, retail
`baserom.us.v12.z64`, `TUROK_NATIVE=all`):

| measure | value |
|---|---|
| textures the runtime decoded | **295** |
| byte-identical to the bake | **292** |
| byte mismatches | **0** |
| dumped keys the bake cannot account for | **3** |
| formats exercised | **0, 1, 3, 4** (CI8_RGBA, CI4_RGBA, CI4_IA, MM16RGBA) |

So the Python mirror in `tools/bake_3ds.py` is validated against the runtime's own output on
292 textures across all four formats present in this cartridge — including the two places the
mirror is easiest to get wrong (the `5->8 = (v*255)/31` scale and the CI4 nibble order
`(i&1) ? low : high`, which is the opposite of the N64 convention).

**The three residues are not differences of interpretation.** Each is a decode whose *inputs do
not exist in the cartridge's texture sets*:

| key | fmt | dims | bitmap/palette bytes |
|---|---|---|---|
| `0x9180483d2aa7728d` | 1 CI4_RGBA | 64x64 | 2048 / 32 |
| `0x842f9d942aa72abe` | 3 CI4_IA | 64x64 | 2048 / 32 |
| `0x7eace41433e0b1a7` | 3 CI4_IA | 32x32 | 512 / 32 |

What was ruled out, in order:

- **key-formula drift** — impossible in principle here: every one of the 292 matches is a key
  match, so the prefix/order/length convention is right; a formula error would fail wholesale.
- **palette record length** (the iter-330 trap) — the two big ones dump `pal=0/32B`, the
  CI4/CI4_IA size; the CI8 512 B case is exercised too (`fmt=0` keys match).
- **bitmap truncation** — the dump hashes exactly `n*bpp` bytes (`n` for CI8, `n/2` for CI4,
  `2n` for MM16), the same slice the bake hashes.
- **a set outside the bake's walk** — the walk visits all 1033 root-3 sets (block counts
  `{3: 1033}`, formats `{0:164, 1:738, 3:105, 4:26}`, 0 census errors), so "the tool skipped a
  set" is out.
- **a different input slice of a real set** — searched for, and not found: for each residue, the
  bitmap content is **absent at every 8-byte shift inside every decompressed root-3 set**, and
  the whole cart (all 11 roots, every RNC block decompressed) does not contain it either.
- **a legitimate 4th source of texture sets** — none: the runtime's decode is fed by
  `pThis->m_pceTextureSet`, a root-3 cache entry.

Everything remaining is a *runtime pointer* question, and the shape of it is visible in the runs:
all three misfires happen **early in a level load** (warp 0 produced one at decode #20; warps 6000
and 8000 produced the others as their first decode), and each reports an otherwise-normal set
(`nb=1 np=1`, sane `fmt`/dims, a 32 B palette). That is the signature of a **transient/stale
texture-set block pointer while the level is being constructed** — the same class as the
collision-buffer relocation the port already guards (`PORT_REGION_BAD` /
`CScene__NearestRegion` re-acquire): the cart cache moves a block, a texture load is issued
against the old address, and one garbage texture gets decoded and uploaded. It is consistent with
everything else measured: the golden A/B is 16/16 PASS (`mae` ≤ 1.14), so those three uploads are
either never sampled or sampled identically in both arms — i.e. **one wasted decode per affected
level load, not a visible defect**. It is a *runtime* bug worth its own probe, not a bake bug.

## Evidence

- `src/PR/tengine/textload.c` — `turokFnv1a64`, `turokNativeBakeDump`, and the call site inside
  `turokNativeDecodeTexture` (the `TUROK_BAKE_DUMP` block immediately before the content hash).
  Externs rather than `<stdio.h>` for the engine-header reason (`fx.c:991` idiom).
- `tools/bake_3ds.py --emit /tmp/texbake` → `4723 unique`, `34.63 MiB` (unchanged from iter 330).
- `tools/bake_check.py /tmp/bd2 /tmp/texbake` →
  `dumped 295  matched 292  mismatch 0  not-in-bake 3  formats [0, 1, 3, 4]`, exit **0**: the 3
  `NOT-IN-BAKE` rows are a `WARN` (a miss is not a failure *of the bake*); only a byte mismatch
  prints `FAIL` and exits 1.
- The absence search: the residue bitmaps' 12-byte windows were looked for at offsets 0/8/16/32/64
  in every decompressed root-3 set payload, then in every decompressed block of all 11 roots —
  zero hits; `blob.find()` over the raw cart blob also zero.
- Builds: PC `tools/build_port.sh` (`GFX=egl`) green; 3DS `make -f Makefile.3ds` green
  (`build_3ds/turok.3dsx`, 1 196 636 B) — the instrument is inside `#ifdef PLATFORM_PORT`, which
  the 3DS shares, so it compiles on ARM too and stays inert unless the variable is set.

## Applies to

Phase 5b (`tools/bake_3ds.py` + `tools/bake_check.py`), and any port that ships a pre-decoded
asset bake. Two transferable rules:

1. **The equality gate for a bake must be the runtime's own dump, and the dump must be named by
   the same key the bake indexes** — then the gate is a file compare, and the key convention is
   proven by the matches instead of argued from the source.
2. **Separate "missing from the bake" from "byte mismatch" in the gate.** They mean opposite
   things: a mismatch is a decoder disagreement (the bake is wrong), a miss is inputs the bake's
   walk never visits (the *runtime* is reading something else — here, almost certainly a stale
   block pointer). Collapsing them into "N errors" hides the only actionable distinction.

## Implications

- Phase 5b's texture half now has a mechanical equality result: **292/295 byte-identical, 0
  mismatches, all 4 formats**. The remaining acceptance work is not "does the bake agree" but
  (a) the runtime lookup itself, behind a `turok.cfg` flag, gated by the ordinary golden A/B; and
  (b) the flash-size decision (34.6 MiB RGBA8 / ≈17 MiB at 16-bit vs a per-level subset).
- The 3 stale decodes are a **named, separate runtime probe**: instrument `pThis->m_pceTextureSet`
  against the cart cache's current block address at the decode site and confirm the pointer moves
  under the load. Until then the bake lookup must treat them as ordinary misses (fall back to the
  C decode) — they cannot be given bake entries, because their inputs are not in the cartridge.
- The mesh half is still blocked on the iter-329 decision (light direction / `CACHE_BLOCK_GETVERSION`
  / `CHEATFLAG_PURDYCOLORS` are baked into `Vtx_t.cn`), so the tool remains texture-only.
