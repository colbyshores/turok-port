---
title: "3DS-6 iter 190 — the reference upload height is the tile's declared height, not the load span: the 32x42 mip-pyramid artifact is repaired on the device, and the census proves th=32"
type: finding
status: active
created: 2026-12-05
updated: 2026-12-05
source: ralph
iteration: 190
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, texture-decode, mipmap, reference-owned]
---

# 3DS-6 — the 42-row "height" was a byte-span quotient; the tile's declared height is the fix and the census proves it is 32

**Iteration 190. Branch `experimental/gbi-free`. One reference-arm change in a shared file, `PLATFORM_3DS`-gated.
THE DEVICE GATE IS GREEN (BOOT_OK) and the `[gbimp]` census proves the override resolves to 32.**
This closes iter 189 §6.1's named unit (make `height = size_bytes / line_size` yield the *base level's* height
when the loaded span covers more than one mip level). It does **not** tick the 3DS-6 box: the box is the
*parity* verdict, and this is the reference-side repair a parity measurement needs first.

## §1 What landed (one helper, two call sites, gated)

The importer and the shader's V divisor both derived a texture's height as `size_bytes / line_size_bytes`
([`port/fast3d/gfx_pc.cpp:1082`](../port/fast3d/gfx_pc.cpp) in `import_texture_rgba16`, and
[`port/fast3d/gfx_pc.cpp:2141`](../port/fast3d/gfx_pc.cpp) in the per-draw `tex_height[i]` loop — the same
quotient feeds the shader's `v / tex_height[t]` at `:2332`/`:2340`). Iter 189 proved that quotient is 42 for
the `TEXTURE_FORMAT_MM16RGBA` lane, because the load block spans base + five mip levels (a hard-coded
`gsDPLoadBlock(..., 1372, 0)` at [`src/PR/tengine/dlists.c:65`](../src/PR/tengine/dlists.c) covers 343 words =
2746 B), and the RDP samples only the base level (the extra rows are mips it never addresses as V).

The fix is one static helper, `tex_span_height()` at [`port/fast3d/gfx_pc.cpp:1042`](../port/fast3d/gfx_pc.cpp):

```
h_span = size_bytes / line_size          // the old quotient
h_tile = rdp.texture_tile[tile].height   // the render tile's DECLARED height
if siz == G_IM_SIZ_16b && h_span is non-POT && h_tile is POT:  return h_tile
else:                                                          return h_span
```

The two conditions make it **provably narrow**: a non-power-of-two span quotient is the signature of a
multi-level load (no `1 << m_HeightShift` format can produce one, [`src/PR/tengine/textload.c:239-240`](../src/PR/tengine/textload.c)),
and a clean POT declared height is only trusted when the span is *not* one level. Every single-level 16b
import is therefore byte-identical (POT span ⇒ same value returned), and every non-16b import is untouched
(the guard is `siz == G_IM_SIZ_16b`). It is `PLATFORM_3DS`-gated, so the PC ground truth is byte-identical by
construction — a reference-arm repair for the *device* arm 3DS-6 measures against, not a change to the PC
goldens. (The native arm already reads the declared `1 << m_HeightShift`, so this brings the reference into
line with it.)

## §2 The measurement that proves the override fires (one frame-locked device boot, arm A, `debug 1`)

`tools/ralph_emu_check.sh --secs 45` built the 3DS target and booted arm A (`native 0`, `warp 2000`,
`tick 0`, `fps 0`, `capture_frame 300`): **`VERDICT: BOOT_OK`**, 96 `[gbimp]` rows as iter 189 established.
The census prints both the raw span and the **render tile's declared `th`**, so it directly answers "does the
override's `h_tile` equal 32?":

```
[gbimp] f=1 n=0 tile=0 lod=1 fmt=0 siz=2 tsiz=2 orig=2746 size=2746 line=2746 ... tline=64 tw=32 th=32 ...
[gbimp] f=1 n=1 tile=1 lod=1 fmt=0 siz=2 tsiz=2 orig=2048 size=2048 line=64   ... tline=64 tw=32 th=32 ...
```

- `size=2746, tline=64` ⇒ `h_span = 42` (non-POT).
- `tw=32 th=32` ⇒ `h_tile = 32` (clean POT).
- Both conditions hold ⇒ the helper returns **32**. Every one of the 96 rows' `size=2746` lanes reports
  `th=32` (one distinct value), so the override fires on all of them, not on a lucky one.
- The control lane (`tile=1`, `size=2048`, `line=64`) already yields 32 by the plain quotient, and stays 32 —
  the fix is inert there, which is the point.

The frame still renders: the captured `frame_capture.ppm` has **7,396 distinct colours** (vs ~7,972 before —
same order, the frame is a dense world view, not a blank). A dimension change from 32×42 → 32×32 moves the
reference's V sampling from "base level compressed into 76 % of V plus 24 % mip rows" to "base level across
the whole V extent", which is exactly the native arm's mapping.

## §3 What this does and does not settle

- **Settles:** the reference arm no longer invents a 42-row texture. The `mae` that previously priced "a
  dimension mismatch, not a shading question" (iter 189 §6) now prices a genuine sampling difference. The
  next measurement (`mae` on the standing A/B pair with the fix in place) is the honest parity number.
- **Does not settle:** two lanes iter 189 flagged as also non-POT (`22, 20, 11` on that boot) are not the
  RGBA16 mip lane and are **not touched** by this change (the guard is `siz == G_IM_SIZ_16b` and the
  census rows here are `fmt=0 siz=2` for the mip lanes). If those reach the panel they are a *separate*
  importer's quotient (CI4/CI8/32b) and a separate, equally narrow fix — recorded as the next unit, not
  bundled in. Bundling a format the evidence does not cover would trade a provable fix for a guess.
- **Not a PC change:** `PLATFORM_3DS`-gated; PC `gfx_pc.cpp` compiles the `#else` identity (verified by a
  `-fsyntax-only` PC compile of the file before the 3DS build).

## §4 NEXT (named, one unit)

1. **Measure the standing A/B pair with this fix in place** (`tools/ralph_3ds_ab.sh` or two frame-locked
   boots) and record the new `mae` + visible-coverage. That is the 3DS-6 parity number the box asks for, and
   it is only meaningful now that the reference does not carry a 32×42 decode artifact.
2. **Only if a residual remains and it prices a dimension on a non-16b lane**, extend `tex_span_height` to
   that importer with the same non-POT guard (evidence-first: a `[gbimp]` row where `size/line` is non-POT
   *and* `siz != 2`).

## §5 Reusable lessons

1. **A byte-span quotient is only the height for a one-level load — share ONE formula between the importer
   and the shader's V divisor.** Here the upload dimension and the sampler's `v / tex_height` are the *same*
   number derived in two places; fixing one without the other would upload a 32-row texture but still divide
   V by 42 (a new error). The helper is the single source both call sites now share.
2. **Make a reference-arm repair narrow enough to be provably inert.** "Prefer the tile's declared height" is
   a sweeping change; "prefer it *only* when the span quotient is non-POT and the declared height is POT" is a
   change whose non-firing cases return the identical old value. Gate the *reason* (non-POT = multi-level),
   not a config flag, when the reason is a data invariant.
3. **Gate the platform, not the concept, when repairing the measurement arm.** 3DS-6 compares native against
   the 3DS Fast3D arm; repairing that arm on the device (while leaving the PC ground truth byte-identical)
   keeps the two goals separate instead of moving every PC golden to fix a device-side decode.
