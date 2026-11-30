---
title: "Phase 5b: the pre-swizzled consumer is wired, and its blocker was a KEY the create site does not have"
type: finding
status: active
created: 2026-12-08
updated: 2026-12-08
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, phase5b, bake, texture, swizzle, wiring, key]
---
# Phase 5b wiring step 3: the swz hit is now consumed — via a handed-over key, not a guessed one

## Finding

Wiring step 3 of
`findings/phase5b-the-swizzled-reader-ships-with-its-contract-gate.md` is landed: a
pre-swizzled bake hit is now `C3D_TexInit(pw, ph, fmt)` + one `memcpy` into
`t->tex.data` instead of the decode→tile pass, and step 4 of that list (the 3DS-6 texel
probe learning the 16-bit layout) is landed with it so the instrument cannot lie about a
tier that is now reachable.

**★ The step was blocked on a fact from the key work, not on C3D plumbing.** The upload site
(`c3d_tex_upload`) is called from `tgfx_tex_create`, which is handed the **content hash**
(FNV over the decoded RGBA8, `src/PR/tengine/textload.c:552`) while the bake index is keyed by
the **input identity** (FNV over the raw cart bytes + format word,
`tools/bake_3ds.py:91`). Iter 329 already established the two are not derivable from each
other — the content hash is computed *after* the decode the bake exists to skip — so a lookup
keyed on what the create site has would have missed 100 % of rows while looking implemented.
The key is therefore **handed over**: `CTextureLoader__Load` (the one site with the raw bytes)
computes it once for both tables and arms `g_tgfx_pending_bake_key` immediately around the
`tgfx_tex_create` call (`src/PR/tengine/textload.c:564`), and the upload consumes-and-clears it.
The decode site clears it too, so a create that never reaches an upload cannot leak a stale
key into the next one — a stale-key association would be a *wrong texture*, not a miss.

Two smaller decisions, both forced by the reader's own contract:

1. **The row is asked for its metadata before anything is allocated** —
   `tgfx_bake_textures_swz_info` (`port/src/tgfx_texbake.c:323`) returns `pw ph fmt len` without
   copying. `read_swz`'s capacity check is an **exact byte equality**, and the consumer cannot
   know the tier (`--swz16`) or the padded dimensions until it has asked, so probing by
   allocating a guessed tier would mean `C3D_TexInit` → `C3D_TexDelete` on every 16-bit hit.
   The allocation is then exactly the row's own `len`, which is `pw*ph*bpp` by the reader's own
   validation, so the contract holds by construction rather than by the caller's arithmetic.
2. **A failed read falls back and is counted, not silent.** If the index announces a row but the
   payload bytes cannot be read, the allocation is deleted and the decode→tile path runs
   (`port/src/tgfx_c3d.c:899`). A silent fallback is exactly how the mesh bake's capacity defect
   hid for a turn (`findings/phase5b-the-mesh-bake-reader-and-the-gate-that-could-not-see-a-dead-lookup.md`).

**The consumer is default-OFF behind `bake_swz` / `$TUROK_BAKE_SWZ`**
(`port/src/config.c:74`, parsed at `:618`, saved with the rest of the bake family), because the
payloads (39 MiB RGBA8 / 17 MiB 16-bit, per the iter-341 measurement) are the same open
flash-size decision as the linear bake. ★ It is also **incompatible with `nativemip 1` by
design**: a baked payload is level 0 only, so a hit keeps a single level rather than rebuilding a
chain from the linear image the bake exists to avoid — stated here so "the chain stopped
building" is never mistaken for a regression once the lever is flipped.

**Step 4, the honest instrument.** `C3dTex.swzfmt` (`port/src/tgfx_c3d.c:116`) records the
payload format that is actually resident, and `c3d_texel_word` (`:670`) decodes 16-bit words
(RGB565 / RGBA4, R in the high bits, the packing `_pack16` writes) when it is set. Without this,
the 3DS-6 texel probe would read 32-bit words over a 16-bit payload and report a confident wrong
colour — the "instrument answers a different question" failure that counter family exists to
avoid.

## Evidence

- `port/include/tgfx_texbake.h:82` (`swz_info`), `:94` (`g_tgfx_pending_bake_key` + the
  two-hashes rationale).
- `port/src/tgfx_texbake.c:321` (the global), `:323` (the metadata lookup — same binary search as
  the reader, no bytes copied).
- `port/src/tgfx_c3d.c:834` (the fast path: `swz_info` → `C3D_TexInit(fmt)` → `read_swz` with the
  row's own `len`), `:856` (the counted fallback), `:122` (`swzfmt`), `:614` (the 16-bit texel
  decode).
- `src/PR/tengine/textload.c:436` (the one-shot probe: `$TUROK_BAKE_SWZ` / `g_cfg_bake_swz`),
  `:448` (the key is now computed for EITHER table), `:564` (arm/clear around the create),
  `:552` (the content hash it is *not* keyed by).
- `port/src/config.c:74`, `:618` (`bake_swz` in the bake family's cfg idiom).
- Verification this turn: `tools/build_port.sh` green; `make -f Makefile.3ds` links
  `build_3ds/turok.3dsx`; `tools/bake_swz_gate.sh` still **PASS** on both tiers (4782/4782 rows
  byte-identical, capacity enforced in bytes, a corrupted payload visible) — the reader's
  contract is unchanged by adding a metadata entry point beside it.

## Applies to

Phase 5b (texture half, wiring steps 3 + 4), and any runtime whose offline bake is keyed by
*inputs* while the upload site is keyed by *outputs* — the key has to travel with the call, not be
recomputed where it is needed.

## Implications

- **What is still open, stated so it cannot be read as closed:** (a) **step 5**, PICA's agreement
  with the baked tile order — a wrong order round-trips through its own inverse, so only a runtime
  dump of `t->tex.data` at a known texel can say; the gate's own footer says so too; (b) the
  flash-size decision (a product question, unchanged); (c) the lever has not been booted with a
  bake installed on the device this turn, so every claim above is about *code paths and the
  reader's contract*, not about a rendered frame.
- **A fast path whose key lives on the wrong side of the skip is unimplementable, not just
  inefficient.** The linear bake could look correct with the content hash as a key because it is
  looked up *inside the decode*; the swizzled one is looked up *after* the decode site returns,
  where only the handed-over key remains. Same file, two different "obvious" keys — worth
  recording because the next person to wire a consumer will reach for `content_hash` again.
