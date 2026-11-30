---
title: "3DS-6 — the native per-draw line now carries the bound content hash (the binding census's native half)"
type: finding
status: active
created: 2026-12-04
updated: 2026-12-04
source: ralph
iteration: 183
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, instrument, binding-census]
---

# 3DS-6 — instrument the per-draw BINDING, starting with the native half

**Box NOT ticked, no renderer change, no new default** (an instrument only, plus the adversarial-review
defect fix). Carries out iter 182's promoted next unit at its first, bounded step.

## 1. What iter 182 asked for

[`3ds6-the-residual-is-two-mechanisms-and-the-fine-one-is-not-a-resampling.md`](3ds6-the-residual-is-two-mechanisms-and-the-fine-one-is-not-a-resampling.md)
§3 promoted: *"for draw N of frame 300, which content did each arm bind?"* — one line per draw on each side,
keyed by draw ordinal + texture content hash + `cc`. It observed that iter 170 compared uploaded **contents**
across the cache and iter 171 compared engine texture-change **events**, but neither answers the per-draw
question. The two arms fetch different texels (fine-band correlation `0.222`, `ac-x 0.16/0.48`) while their
uploaded data is byte-identical (iter 170/171), so the divergence is downstream of content and upstream of the
fragment — i.e. **which handle a given draw binds**.

## 2. The change (native half)

The native draw already logs `[tgfx3ds] natdraw mat=… cc=… …` for a capped sample (first 3 draws + first 6
`cc=12` + first 6 `cc=13`, the band owners). That line named the material and the combiner but **not the
bound texture**. The draw knows its handle — `nm->mat.tex`, a 1-based index into the file-scope `s_textures[]`
— and every `C3dTex` carries the content `hash` it was created from
([`port/src/tgfx_c3d.c:77`](../../../port/src/tgfx_c3d.c) `uint64_t hash`). So the sample now prints
`th=%016llx` = that texture's content hash, guarded on `mat.tex > TGFX_NULL && ti in [0,s_ntex) &&
s_textures[ti].used`
([`port/src/tgfx_c3d.c`](../../../port/src/tgfx_c3d.c) `c3d_native_tf`-adjacent, the `[tgfx3ds] natdraw`
snprintf block).

`th=0000000000000000` is the **untextured / no-GPU-image** state, deliberately distinct from any real content
hash (a real hash is never 0), so "the draw bound no texture" and "the instrument did not run" cannot be
confused — the vault rule the iter-182 note invokes
(`findings/3ds6-the-residual-is-two-mechanisms-and-the-fine-one-is-not-a-resampling.md` §5 — `absence-must-not-read-as-zero`). `th` is the same `content_hash` the reference's `[gbitx]`
([`port/fast3d/gfx_citro3d.cpp:1590`](../../../port/fast3d/gfx_citro3d.cpp)) and this arm's `[nattx]`
([`port/src/tgfx_c3d.c:942`](../../../port/src/tgfx_c3d.c)) already print per upload, so a native `natdraw
th=X` can be read straight against the reference's upload census for the same draw ordinal.

## 3. Why this is one half, not the whole census

The reference side is a **batch**, not a per-draw primitive: Fast3D flushes triangles in `draw_triangles` and
the reference's `[gbiwatch]` prints per batch with the material, while the bound texture's identity there is
the upload-time `[gbitex]` sum. Matching the two by draw **ordinal** across a batch-vs-per-draw boundary is
the next step and needs a reference-side per-batch `th` field; this iteration lands the native per-draw `th`
that such a diff will read against. Doing both sides at once would conflate an instrument bug with the parity
bug the instrument is meant to localize.

## 4. Verification

* PC: `TUROK_OUT=/tmp/tb_i183 tools/build_port.sh` → green (77 game TUs + 105 libaudio TUs, linked).
* 3DS object: `make -f Makefile.3ds build_3ds/obj/port/src/tgfx_c3d.c.o` → compiles clean under devkitARM
  (`-std=gnu11`, the mid-block declaration is C99-legal; the file already uses declarations-after-statements).

## 5. NEXT

Add the matching `th` to the reference's per-batch line (`[gbiwatch]` in
[`port/fast3d/gfx_opengl.cpp`](../../../port/fast3d/gfx_opengl.cpp), where the bound texture's sum is already
computed for `[gbitex]`), then diff one frame-locked pair's `natdraw th=` vs `gbiwatch th=` to find the first
ordinal where the two arms bind **different content** — or prove they never do, which moves the search back
to the texel-value path the iter-184 note's predecessors already left open.
