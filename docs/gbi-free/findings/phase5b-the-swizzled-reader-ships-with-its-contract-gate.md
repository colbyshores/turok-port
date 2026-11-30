---
title: "Phase 5b: the pre-swizzled reader ships with its contract gate (4782 rows x 2 tiers), and the row must carry what the key cannot pin"
type: finding
status: active
created: 2026-12-08
updated: 2026-12-08
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, phase5b, bake, texture, swizzle, gate, contract]
---
# Phase 5b: the pre-swizzled reader ships, with the row carrying `pw ph fmt`

## Finding

Wiring-list step 2 of
`findings/phase5b-the-preswizzled-payload-costs-64-kib-and-the-16-bit-tier-halves-it.md`
is landed: `port/include/tgfx_texbake.h:58-78` + `port/src/tgfx_texbake.c:245-371` read the
`PREFIX.tswz.idx` / `.tswz.bin` pair that `tools/bake_3ds.py --emit-swz` (`:807`) writes, and hand
back the three things a consumer cannot derive for itself: the **padded dimensions** to give
`C3D_TexInit`, the **payload format**, and the bytes.

Three shape decisions were forced by facts already measured in this project, not by taste:

1. **The index carries `pw ph fmt`, and the reader validates them against the payload length.**
   The key hashes the *cart's* format word; RGB565/RGBA4 is a bake-time choice (`--swz16`), so the
   tier is not a property of the key. A reader inferring the tier from `len` could `memcpy`
   2-byte texels into a 4-byte allocation, and the resulting garbage would read as a decode bug.
   `pw`/`ph` are likewise the *padded* dims (256 of 4728 keys pad), not the texture's own.
   `tgfx_bake_textures_open_swz` therefore refuses any row where `len != pw*ph*bpp(fmt)`, `pw`/`ph`
   is not a power of two or exceeds PICA's 1024, or `fmt` is an unknown name
   (`port/src/tgfx_texbake.c:274,282`), and **reports the refusal count** — a row this reader
   cannot honour must not become a silent miss at 60 Hz, which is exactly how the mesh bake's
   capacity bug hid for a turn.
2. **The capacity is BYTES and an exact match** (`port/src/tgfx_texbake.c:337`). This is the
   iter-338 defect class (`findings/phase5b-the-mesh-bake-reader-and-the-gate-that-could-not-see-a-dead-lookup.md`:
   bytes compared against a count → every row refused → the gate could not see it).
3. **A separate table and file from the linear bake**, both openable at once. They are the same
   image in different layouts and serve different call sites: the linear payload is what
   `turokNativeDecodeTexture` compares, hashes and dumps; the swizzled one is what a GPU upload
   consumes. Sharing one table would make "which half is active" untestable.

**The gate is in the tree and it is a contract test, not a runtime test.**
`tools/bake_swz_gate.sh` compiles the reader with its own self-test
(`port/src/tgfx_texbake.c:392` `main` under `-DTGFX_TEXBAKE_SELFTEST`) and, for **both tiers**,
compares every index row's payload against a direct read at the offset the index itself names.
It also asserts the two refusal paths (an oversized capacity, an impossible key) and runs the
falsifier the vault asks for: the same key served from a **deliberately corrupted copy** must return
different bytes, or the reader is not reading the file it claims to.

```
tools/bake_swz_gate.sh                     # bake both tiers + compile + run, 44 s wall
[bake_swz] bake      rgba8 -> ...469 MiB)  rows in index 4782, reader answered 4782, failures 0
[bake_swz] bake      swz16 -> ... 17.38 MiB  RGB565 3492, RGBA4 1236
                     rows in index 4782, reader answered 4782, failures 0
PASS
```

Falsifications actually run this turn (not assumed):

| input | result |
|---|---|
| the tool's real RGBA8 index | 4782/4782 rows answer, 0 refused, payloads byte-identical |
| the tool's real 16-bit index | 4782/4782 rows answer, 0 refused, both `fmt` names seen |
| a hand-written index with `len != pw*ph*bpp`, a non-POT width, and an unknown format name | `3 row(s) refused`, the self-test reports those 3 rows unanswerable and exits 1 |
| an index where **all** rows are unusable | open fails (`no usable rows`) → the self-test exits 1, i.e. absence is not a pass |
| a payload copy with byte 0 of row 0 flipped | the reader returns the corrupted byte → the self-test *passes* that check, proving the read is live |

## Evidence

- `port/include/tgfx_texbake.h:58-78` — `TGFX_SWZ_*` ids, `open_swz` / `swz_active` /
  `read_swz(key, dst, cap, *pw, *ph, *fmt)` / `close_swz`, and the comment block recording why the
  row carries `pw ph fmt` and why this is a second table.
- `port/src/tgfx_texbake.c:245` (open, refusal accounting at `:274`/`:282`, log at `:316`),
  `:321` (`read_swz`, the byte-exact capacity check at `:337`), `:362` (close), `:392` (self-test).
- `tools/bake_3ds.py:807` — `emit_swz`, the writer this reader is checked against. Its index header
  (`:866-872`) documents the row as `key pw ph fmt off len`.
- `tools/bake_swz_gate.sh` — one command: compile → bake both tiers → run → exit non-zero. Its
  header states, in the script, what the gate does **not** prove.
- Consumers named but not wired: `src/PR/tengine/textload.c:542` (`tgfx_tex_create(w, h,
  TGFX_TF_RGBA32, rgba, hash)` — the call a swz hit would bypass), `port/src/tgfx_c3d.c:1021`
  (`tgfx_tex_create`), `:803` `c3d_tex_upload`, `:824` the 1024 refusal the bake's `skipped` count
  mirrors, `:875` the `c3d_tile_rgba8` call a swz hit would replace with a `memcpy`.

## Applies to

Phase 5b (texture half, wiring step 2), and any offline-bake pair where two implementations
(Python writer, C reader) share one row format, or where a payload's *interpretation parameters*
(padding, pixel format) are chosen by the producer and cannot be recovered from the key.

## Implications

- **What is still NOT closed, stated so it cannot be read as closed:** (a) PICA's agreement with
  the baked tile order — a wrong `c3d_tile_order` round-trips through its own inverse, so only a
  runtime dump of `t->tex.data` (wiring step 5) can say; (b) the consumer itself (step 3: a
  create-site seam so a hit is `C3D_TexInit(fmt)` + `memcpy`, and step 4: `c3d_texel_word` must
  learn the 16-bit layout in the same change or the 3DS-6 texel probe lies whenever the tier is
  on); (c) the flash-size decision, which stays a product question.
- **A key can pin the identity of the inputs and nothing about how the output is laid out.** This
  is the reader-side twin of the iter-329 finding (the key cannot be the post-decode content
  hash): the same key legitimately has two payloads (linear, tiled) and two tiers, so the index has
  to carry the layout, and the reader has to refuse a payload whose length disagrees with the
  layout it was told. Promoted to
  `50-tooling/a-writer-and-a-reader-of-one-file-format-need-a-cross-check-gate.md` (vault path:
  `/mnt/nas/Vaults/port-docs/50-tooling/a-writer-and-a-reader-of-one-file-format-need-a-cross-check-gate.md`).
- The gate is deliberately scoped: it is a **contract** gate (writer ⇄ reader) and it says so in
  its own header, because the runtime gate that will cover the rest (step 5) cannot cover this —
  a runtime dump only ever exercises the keys the game happens to load (328 of 4728 in the iter-336
  census), while this gate covers the whole population in 44 s.
