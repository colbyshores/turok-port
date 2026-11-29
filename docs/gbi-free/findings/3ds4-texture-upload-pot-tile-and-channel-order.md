# 3DS-4 — the texture upload, measured in two halves: a CPU round-trip that caught a design error, and a rasterized quadrant that is the only thing PICA will answer

**Iteration:** 116 · **Seam:** 3DS-4 (texture decode + PICA swizzle + `C3D_TexInit` + `C3D_TexBind`) ·
**Verdict:** closed for RGBA8 level 0 — decode, tile order, channel order, padded-dimension uv scale and
replay-time bind are each observed on the device. Mip chains and the full-level FCRAM cost are named and open.

## The result, in one line

A texture uploaded through `tgfx_tex_create` and bound at REPLAY time samples on the GPU as exactly the image that
was uploaded — four quadrant colours in the four quadrants, no flips, equal areas — and the CPU-side round-trip
self-test proves the tile permutation and the ABGR channel order independently, which is how the **non-power-of-two
`C3D_TexInit` rejection** was found before it could be mistaken for a heap problem.

## Why this was split into two measurements

The question "did the texture upload land right" has two halves and **only one of them is answerable on the CPU**:

| question | who can answer it | instrument |
|---|---|---|
| is the tile permutation a bijection, is the channel order the documented one, is the pad band the replicated edge | the CPU | `tgfx_c3d_tex_selftest` (boot.log, every boot) |
| does PICA *agree* that this is the layout | only the GPU | `nativedrawprobe 2` + a screenshot |

Neither alone is evidence. A CPU round-trip passes for the identity permutation (which would be wrong on hardware);
a rasterized image passes for a scrambled-but-symmetric test image (which is why the test image is a 2×2 quadrant,
not a checker — a checker scrambles into something that still reads as a checker).

## What was built

`port/src/tgfx_c3d.c`
- `c3d_tile_rgba8(src, dst, w, h, pw, ph)` — linear RGBA8 → PICA-tiled ABGR8. Source reads are **clamped** to
  `[0,w)×[0,h)`, and that clamp *is* the padding: the pad band repeats the last real row/column, so a bilinear tap
  that reaches it filters the edge instead of bleeding to black, and no scratch buffer is needed — the destination
  is the GPU allocation itself.
- `c3d_untile_rgba8` — the inverse, used only by the self-test (see the finding below).
- `c3d_tex_upload` — format gate → `c3d_next_pot` → `C3D_TexInit(GPU_RGBA8)` → tile → sampler params → `us/vs`.
- `tgfx_tex_create` now uploads (was `TODO(S3DS)`), `tgfx_tex_release` / `tgfx_shutdown` release with
  `C3D_TexDelete` (**never** `linearFree`: citro3d owns `tex.data`).
- `tgfx_c3d_tex_gpu(handle, &tex, &us, &vs)` — the handle→GPU-object seam for the record/replay queue.
- `tgfx_c3d_apply_native_uv(mp, us, vs)` — the per-draw uv scale (it was a hardcoded identity until this phase).

`port/fast3d/gfx_citro3d.cpp`
- `NatDraw` gains `const void *tex; float us, vs;`; `gfx_citro3d_native_queue` gains the three.
- `nativeProbeTexState` — stage 0 `REPLACE(TEXTURE0)`, stages 1..5 pass-through, `C3D_TexBind(0, tex)`.
- `replayRange`'s native branch binds the texture **at replay time**.

`port/src/config.c` — `nativedrawprobe` keeps its numeric value (`0` off, `1` flat 3DS-3 probe, `2` textured).

## The two hazards this box named, and what actually happened with each

**"`C3D_TexInit` needs multiples of 8"** — true but insufficient, and the insufficiency is the finding.

The first cut padded to a multiple of 8 (12×20 → 16×24). The boot log said:

```
[tgfx3ds] tex: C3D_TexInit FAILED (linear heap) - draw will skip
[tgfx3ds] texselftest: 8x8 tile roundtrip mism=0 ch0=04030201 (expect 04030201)
[tgfx3ds] texselftest: FAILED - no 12x20 GPU image
```

The 8×8 uploaded and the 16×24 did not, in that order, 1,536 bytes apart on a heap with **39 MB free**. That pair
of facts refutes "the linear heap is full" without any further instrumentation — and it is the message *I* wrote
(`FAILED (linear heap)`) that does the mis-attributing. **PICA's texture size register is log2, so the dimensions
must be powers of two**; 16×24 is not, 8×8 is. Padding to `c3d_next_pot` (the same policy the Fast3D route applies
before its own `C3D_TexInit`, `gfx_citro3d.cpp:964` + `:1330`) fixes it:

```
[tgfx3ds] texselftest: 12x20 -> 16x32 pad-replicate ok
```

Reusable rule: **a failure message that names a cause is a hypothesis, not an observation.** This one was written by
the same author as the bug and would have sent the next session to chase FCRAM. What broke the tie was having a
*second* data point in the same log (a smaller allocation succeeding immediately before it).

**Vault `3ds-linearalloc-has-no-lock-every-caller-must-take-the-same-one`** — no new lock was introduced. This path
only ever allocates from the main thread (`tgfx_tex_create` ← the cart loader/textload, and the boot self-test), so it
inherits the existing single-caller discipline. The moment a bake/worker or a second thread creates a texture this
becomes live again; noted in the code at the upload site rather than silently assumed.

**Vault `fast3d-cache-node-default-sampler-is-a-no-op-before-upload`** — honoured literally: `C3D_TexSetFilter` /
`C3D_TexSetWrap` are called *after* `C3D_TexInit`, because before the upload the param block they write does not
exist.

## The measurement

`turok.cfg`: `nativedrawprobe 2`, `debug 1`, `warp 2000`. `tools/ralph_emu_check.sh --no-build --secs 45 --shot`.
Verdict **BOOT_OK**, and the top panel of the capture:

```
panel bbox 427x256
TL ((255, 0, 255), 13832)      magenta
TR ((0, 255, 255), 13832)      cyan
BL ((255, 255, 0), 13832)      yellow
BR ((255, 255, 255), 13832)    white
```

i.e. the source image's 2×2 arrangement (`left = magenta/yellow`, `right = cyan/white`) reproduced with **no flip on
either axis, four equal quarters, and no 8×8 noise inside any quarter**. Reproduced identically on a second run
(same four counts), so it is not a lucky frame.

What that single image rules in/out, and why each colour was chosen:
- **tile order correct** — a wrong Morton order scrambles each quarter into 8×8 noise.
- **channel order correct** — a RGBA-vs-ABGR mix-up keeps the 2×2 structure and changes *which* colour appears;
  magenta/cyan/yellow/white were chosen so any rotation lands on a colour that is visibly not one of the four
  (`white` is the only rotation-invariant one, and it is deliberately the one quadrant that proves nothing).
- **uv scale correct** — an 8×8 has `us = vs = 1`, so this image says nothing about padding. That is the self-test's
  job (`pad-replicate ok`), and the two instruments are deliberately non-overlapping.

## ★ What this does NOT say (the honest boundary)

- **No mip chain.** `C3D_TexInit`, not `C3D_TexInitMipmap`. The GL arm calls `glGenerateMipmap`, so a minified
  native surface will alias where the reference does not — this becomes a *predicted* 3DS-6 residual, not an
  unexplained one. It is deferred rather than skipped because the sampler lives on the TEXTURE while the mip
  decision lives on the MATERIAL (`TGFX_MF_NO_MIP`, set for the non-MM16RGBA sections that run `G_TL_TILE`), so
  "generate always, select per draw" needs a per-draw `C3D_TexSetFilter` on shared state — a real design decision,
  not a one-liner.
- **No FCRAM number for a real level.** The upload is gated on `g_turok_native & TGFX_SEAM_TEXTURE_USERS`, and a
  120 s run with `native s2` armed never reached a drawn world section (the harness is llvmpipe on a box with six
  co-tenant emulator instances), so `tex: N uploaded … linFreeKB=` reported only the self-test's 8×8. The census
  line is committed, so the next run that draws a level answers it in one grep. **Do not claim a budget until that
  number exists.**
- **One texture, one format.** `TGFX_TF_RGBA32` is the only format any caller produces (`textload.c` decodes every
  N64 format to RGBA8 first; `onscrn.c` pre-combines to RGBA8). RGBA16/IA8/IA16/I8 are *deliberately* not decoded
  on speculation — an unexercised decoder is a bug farm — and log once with the format instead.
- **No `TGFX_MF_TEX_POINT`.** Per-draw filter is a material flag, the sampler is a texture property; unchanged from
  the GL arm's own `OPEN`, and measured inert at the HUD's 2× magnification (iter 82).

## Cost

Five emulator runs (`--secs` 40–120 each) plus one PC build. No PC-visible path was touched: `tgfx_c3d.c` and
`gfx_citro3d.cpp` are `PLATFORM_3DS`-only, and the two shared edits are an additive `#define` in `turok_gfx.h` and a
parse tweak for a 3DS-only key in `config.c` (syntax-checked on the PC target; the last full PC build, after all
shared edits, was green).
