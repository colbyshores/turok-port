---
title: "3DS-6 — the uploaded texel BYTES and the PICA lane are identical on both arms, so the residual is not the texture value"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 170
confidence: high
project: turok
tags: [gbi-free, 3ds, parity, texture, census, 3ds-6, refuted]
---

# 3DS-6 — the uploaded texel bytes and the PICA lane are identical on both arms

**Box NOT ticked** (the arm's `mae 6.0475` residual is unchanged — this unit changes no rendering). This is
the named NEXT of
[`3ds6-both-register-source-lanes-are-refuted-so-the-residual-is-the-texel-value.md`](3ds6-both-register-source-lanes-are-refuted-so-the-residual-is-the-texel-value.md)
§5: a **native texture-byte census keyed by content hash, printed per-channel**, diffed against the reference
arm's own uploads. The dichotomy it was built to resolve was "the same bytes are uploaded and the PICA reads
them differently" vs "different bytes were uploaded". **The answer is: the same bytes are uploaded, and the
lane is the same code — so the texel value is not the residual.**

## 1. The instrument (two lines, one per arm, both gated on `debug 1`)

| arm | site | line |
|---|---|---|
| native | `tgfx_tex_create`, after the content-hash dedup hit returns | `[nattx] w= h= hsh= n= r= g= b= a=` ([`port/src/tgfx_c3d.c:923`](../../../port/src/tgfx_c3d.c)) |
| reference (Fast3D) | `gfx_citro3d_upload_texture`, before the upload | `[gbitx] w= h= n= r= g= b= a=` ([`port/fast3d/gfx_citro3d.cpp:1567`](../../../port/fast3d/gfx_citro3d.cpp)) |

Both sum the **decoded RGBA32 buffer** the arm is about to hand the GPU — the native arm's `texels` argument
(after [`textload.c:333`](../../../src/PR/tengine/textload.c) decode) and the reference's `rgba32` argument
(after `gfx_pc`'s `import_texture`). Four separate 64-bit sums, one per channel, so a **channel permutation is
visible** and not just a scalar difference — the property iter 169 §5 asked for. Both are inert unless
`turok.cfg debug 1`; the reference's census also collapses duplicates offline (its cache is source-ADDRESS
keyed, so a cart-cache relocation can re-upload one content).

## 2. The measurement — one frame-locked pair (`warp 2000`, `capture_frame 300`)

Arm A = `native 0`, md5 `d1faf4ce184ad37ca05fdeff03834481` (the standing reference arm, reproduced). Arm B =
`native s1,s2,s3,s4,s5,s7`, md5 `9a9100fa63e0bcd313c47465b5ca1a13`. Rows appended to
[`docs/gbi-free/ab/AB-3DS.md`](../ab/AB-3DS.md).

| arm | `[gbitx]` uploads | `[nattx]` creates | distinct `(w,h,r,g,b,a)` |
|---|---|---|---|
| A `native 0` | 39 (28 distinct) | 2 (init textures only) | 28 |
| B `native s1..s5,s7` | 21 (17 distinct) | 36 | 36 native + 17 reference, 1 in both |

**Every content the two arms share is byte-identical.** Per dimension class, over the union of both arms'
tuples (`A` = arm A, `B` = arm B's native creates, `B_gbi` folded in for the classes it owns):

| dims | A | B | shared | A-only | B-only |
|---|---|---|---|---|---|
| 16×32 | 1 | 1 | **1** | 0 | 0 |
| 32×32 | 2 | 9 | **2** | 0 | 7 |
| 32×64 | 3 | 14 | **3** | 0 | 11 |
| 64×32 | 1 | 1 | **1** | 0 | 0 |
| 64×64 | 4 | 9 | **4** | 0 | 5 |
| 16×11 | 6 | 6 | **6** | 0 | 0 |
| 16×20 | 2 | 2 | **2** | 0 | 0 |
| 32×11 | 2 | 2 | **2** | 0 | 0 |
| 32×20 | 2 | 2 | **2** | 0 | 0 |
| 32×22 | 2 | 2 | **2** | 0 | 0 |
| 32×42 | 3 | 0 | 0 | 3 | 0 |
| 8×8, 12×20, 16×16, 64×16 | 0 | 1 each | 0 | 0 | 4 |

**`A-only = 0` in every class except the non-POT 32×42 sprite class.** Zero same-dimension content mismatches:
not one dimension class has a B texture whose sums differ from a shared A texture's. Accounting for arm A's 28
distinct contents: **17** appear in arm B's reference uploader, **9** in arm B's native creates (one,
`64×64 r=250087…`, in both), and the remaining **3** are the `32×42` sprites, which arm B uploads nowhere. All
**eleven** of A's POT (world-dimension) contents are present in arm B — nine natively, and the two `32×32`
entries (`r=147985 g=147985 b=147985 a=147985` and `r=65468 g=60527 b=67814 a=228480`) through arm B's
still-reference uploader — with identical `r/g/b/a` (e.g. `32×64 r=114313 g=109365 b=83789 a=522240`,
`64×64 r=88772 g=135068 b=49553 a=402900`, `64×64 r=514086 g=363017 b=213237 a=1044480` — to the digit).

## 3. The lane is the same code, not just the same bytes

The finding's §5 said: if the bytes match, check the **lane** (which channel lands where on the PICA). Read
side by side, the two arms' packers are the same expression:

- Morton order: `c3d_tile_order[16]` ([`tgfx_c3d.c:504`](../../../port/src/tgfx_c3d.c)) and `sTileOrder[16]`
  ([`gfx_citro3d.cpp:979`](../../../port/fast3d/gfx_citro3d.cpp)) are the **same array**
  (`{0,1,4,5, 2,3,6,7, 8,9,12,13, 10,11,14,15}`).
- Channel pack: `c3d_rgba_to_abgr` ([`tgfx_c3d.c:506`](../../../port/src/tgfx_c3d.c)) and `rgba_to_abgr`
  ([`gfx_citro3d.cpp:981`](../../../port/fast3d/gfx_citro3d.cpp)) are the **same expression**
  (`((c&0xFF)<<24) | (((c>>8)&0xFF)<<16) | (((c>>16)&0xFF)<<8) | (c>>24)`).
- The tilers that consume them ([`tgfx_c3d.c:514`](../../../port/src/tgfx_c3d.c),
  [`gfx_citro3d.cpp:1008`](../../../port/fast3d/gfx_citro3d.cpp)) share the tile index arithmetic
  (`order[...] + ((x2>>2)<<4) + ((y2>>2)<<5)`) and both loop 8×8 blocks in the same order.

So the identity is at the *code* level, not a coincidence of this frame: on the shipped arm the two paths can
only hand the PICA the same texel word for the same content.

## 4. What that closes, and what it opens

**Closed:** the texel VALUE (nothing to fix in the decode — iter 169 §5's remaining branch), and the lane
(no channel permutation exists to find). Combined with iter 167's wrap/half-texel measurement (the uv-position
family bounded at ≲0.03 texel), the **entire sampler input** is now exonerated: same bytes, same lane,
same position, same wrap. Whatever differs in the band is downstream of the sampler or is not texture.

**Opened, and it is the larger number in this run:** the two arms do **not** agree on *which* world textures
are live. A uploads 11 distinct POT (world-dimension) contents; B's native path creates 24 more (7 extra 32×32,
11 extra 32×64, 5 extra 64×64, 1 64×16) in the same locked frame — 27 native-only distinct contents, 24 of them
world-dimension once the three backend built-ins are removed (`8×8` probe/self-test, `12×20` texture self-test,
`16×16` the shadow blob, [`src/PR/tengine/geometry.c:1607`](../../../src/PR/tengine/geometry.c)). Since a texture is created only because the
engine's own cache (`loadBitmap || loadPalette`,
[`src/PR/tengine/textload.c:393`](../../../src/PR/tengine/textload.c)) fired, and both arms run that same
code, the populations can only differ because **the arms draw (or record) different sets of sections**. That
is a scene-content parity question, not a shading one, and it is the first time this iteration family has
measured it: every shading lever so far assumed the two arms draw the same geometry with the same texture.

Two explanations remain live and are cheap to separate: (i) the native path retains per-section meshes, so a
section could be decoded once and re-drawn without re-touching its texture, changing *when* contents appear;
(ii) the native path reaches sections the reference's display list does not emit at this frame. A census of the
**texture-change event itself** (bitmap/palette/format key logged at the engine cache, common to both arms)
distinguishes them: identical event streams with differing create counts ⇒ (i); differing event streams ⇒ (ii).

## 5. Instrument and process notes

- Both censuses are **diagnostic-only** and cannot move a pixel: `tgfx_tex_create` reads the buffer before the
  upload, `gfx_citro3d_upload_texture` reads it before `swizzleTexture`. The arm's md5s reproduce the standing
  values (`d1faf4ce…` / `9a9100fa…`), which is the proof the lines are inert.
- The pair was run with `tools/ralph_emu_check.sh --capture-out` so both arms stop at the **same** locked frame.
  The first attempt let the harness' readiness timeout stop them at frames 60 and 61 — different populations,
  and a diff across them would have been meaningless (the numbers quoted in §2 are the frame-locked rerun).
- The guest cfg was restored byte-for-byte from a copy taken **before** any arm was set (14 lines, `native
  s1,s2,s3,s4,s5,s7` back).

## 6. Lesson

**"Same bytes?" is one boot, but only if both arms are read at the same frame and the instrument prints a
channel VECTOR, not a scalar.** A scalar sum would have passed this run too (the shared contents match) while
leaving a permutation invisible; the four-channel form is what lets §3 say "and the lane is the same" instead
of "and I did not look". The second half of the lesson is subtractive: closing a hypothesis is progress only if
you also read what the counter *did* see — the 24 extra contents were sitting in the same log lines and they
answer a question nobody had asked yet, namely whether the two arms are even drawing the same content.
