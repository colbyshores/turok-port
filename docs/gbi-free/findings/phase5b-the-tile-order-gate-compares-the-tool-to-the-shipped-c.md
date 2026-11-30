---
title: "Phase 5b: the bake's tile order is now checked against the SHIPPED C — a round-trip check could never have proved it"
type: finding
status: active
created: 2026-12-09
updated: 2026-12-09
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, phase5b, bake, texture, swizzle, gate, pica]
---
# Phase 5b wiring step 5: the tool's tile order is compared to the shipped C, not to itself

## Finding

The pre-swizzled texture bake's last host-side unknown is closed. `tools/bake_tile_gate.sh`
compiles `port/include/tgfx_pica_tile.h` — the header the 3DS backend now *includes* instead of
owning private copies — and compares its output, byte for byte, against `tools/bake_3ds.py`'s
`tile_rgba8` / `tile_tex16` on two synthetic images:

| case | size | padded | tier | result |
|---|---|---|---|---|
| `pot` | 16x16 | 16x16 (no pad) | RGB565 | **1024 B identical** |
| `pot` 16-bit | 16x16 | 16x16 | RGB565 | **512 B identical** |
| `np` | 24x40 | 32x64 (pad + edge clamp) | RGBA4 | **8192 B identical** |
| `np` 16-bit | 24x40 | 32x64 | RGBA4 | **4096 B identical** |

plus the inverse-as-bijection check (`c3d_untile_rgba8(c3d_tile_rgba8(src))` reproduces `src`
through the same channel shuffle on every slot), plus the falsifier: a single flipped byte in the
C payload must make the comparison fail — it does.

**★ Why the previous instruments could not have caught a wrong order.** Both existing checks are
tautologies for this particular defect: the payload length check counts bytes, and
`_verify_payload` un-tiles the payload and compares it to the linear source — *with the same
plan*. A Morton order that is wrong in the same way on both sides round-trips through its own
inverse and un-tiles to the original image perfectly. The only non-tautological question is
"does the tool agree with the code that will consume this payload", and that needs two independent
implementations executed against each other.

**★ Which forced the code move.** Answering it required the C tiler to be *executable off the 3DS*,
and a test that compiles a copy of the function under test proves nothing about the shipped
function (`findings/phase5b-the-swz-consumer-rides-a-key-the-create-site-does-not-have.md` is the
same rule seen from the runtime side). So `c3d_next_pot`, `c3d_tile_order`, `c3d_rgba_to_abgr`,
`c3d_tile_rgba8`, `c3d_untile_rgba8` moved out of `port/src/tgfx_c3d.c` into
`port/include/tgfx_pica_tile.h` (plain C99, `static inline`, no citro3d dependency), with
`c3d_pack16`/`c3d_tile16` added for the 16-bit tier the native backend never *builds* (it repacks
the tiled RGBA8 word in place) but the bake tool *emits from linear*. **The refactor is
behaviour-neutral by construction** — the bodies are moved verbatim, `tgfx_c3d.c` includes the
header at the same point in the file — and it was verified as such: the 3DS target rebuilds and the
emulator gate still reaches the game loop (`BOOT_OK`, native draws recorded).

**★ The gate caught its own author first.** The first cut compared the tiled ABGR word against a raw
RGBA source texel and failed on a *correct* tiler at (0,0). That is the same class of defect one
level up — an instrument that answers a different question — and it is why the driver spells out
the expectation (`c3d_rgba_to_abgr(src[...])`) instead of comparing the two words directly.

**What is still warranted rather than measured:** that PICA silicon agrees with this order. That
link is not established here and does not need to be re-established: the Fast3D route has uploaded
through `swizzleTexture`/this same order on real hardware in every shipped build. The chain is
now *tool == shipped C* (this gate, 2 s) and *C == PICA* (shipped evidence); the remaining
question about a swizzled bake on a device is only whether the lever is flipped and the payload
present, not whether the bytes are right.

## Evidence

- `port/include/tgfx_pica_tile.h` — the moved functions + the note recording why the layout lives
  in a header (four measured properties: 8x8 Morton blocks, ABGR word order, POT-only dimensions
  with edge replication, 16-bit repack in place).
- `port/src/tgfx_c3d.c:584-590` — the include that replaces the five private definitions;
  `:829-860` (the `memcpy` consumer that trusts the payload's order), `:627` (the 16-bit texel
  probe that reads the same order with `c3d_tile_order`).
- `tools/bake_tile_gate.sh` — the gate: synthetic image (identical constants on both sides), the
  C driver over the header, the Python driver importing `bake_3ds` (`tile_rgba8`, `tile_tex16`,
  `c3d_next_pot`), four `cmp`s, the bijection check, and the corrupted-payload falsifier.
- `tools/bake_3ds.py:192` (`_tile_plan`), `:248` (`tile_rgba8`), `:281` (`tile_tex16`), `:268`
  (`_pack16`), `:184` (`c3d_next_pot`).
- Verification this turn: `tools/bake_tile_gate.sh` → PASS (rc 0, ~0.2 s); `make -f Makefile.3ds`
  rebuilds `tgfx_c3d.c.o` clean and links `build_3ds/turok.3dsx`;
  `tools/ralph_emu_check.sh --shot /tmp/seam_344.png` → **BOOT_OK** (reached the game loop, native
  draws in `boot.log`); `TUROK_OUT=/tmp/turok_ralph tools/build_port.sh` green.

## Applies to

Phase 5b (texture half, wiring step 5) — and, as a rule, to any offline bake whose payload is in a
GPU-specific layout: a permutation/format that is its own inverse makes every self-consistent
check vacuous, so the acceptance test must execute the consumer's implementation against the
producer's.

## Implications

- **What is still open in the box, stated so it cannot be read as closed:** (a) the
  **flash-size decision** (39 MiB RGBA8 / 17 MiB 16-bit payload, unchanged, a product question);
  (b) the lever has never been booted with a swizzled bake installed on a device — the consumer is
  wired and default-OFF (`bake_swz`), so what remains there is a device A/B, not a code path;
  (c) mesh-half perf on device (hardware). The tile-order question is **closed**.
- **A layout function that is its own inverse needs a differential test, not a round-trip test.**
  Promoted (add-only) to
  `30-architecture/patterns/a-round-trip-check-cannot-verify-a-self-inverse-layout.md`.
