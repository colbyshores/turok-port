---
title: "3DS-6 iter 188 — the three substituted world textures are ONE source decoded at TWO HEIGHTS (32x42 vs 32x32), not two images and not a palette"
type: finding
status: active
created: 2026-12-05
updated: 2026-12-05
source: ralph
iteration: 188
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, instrument, texture-decode, texel-count, height]
---

# 3DS-6 — the substituted pairs differ in *decoded texel count*, not in palette or image

**Iteration 188. Branch `experimental/gbi-free`. No box ticked, no default changed.** This closes iter 187
§5's named unit (put the reference's per-channel byte sums on the native per-draw census too, then *price*
the three substituted pairs) and it answers in the branch that ends the "quantiser vs different image"
question — by refuting both: **the two arms decode the same engine texture event into different
DIMENSIONS**. All three reference-only world contents are uploaded at **32 x 42 = 1344 texels**; all three
native-only ones at **32 x 32 = 1024 texels**; the sums scale by exactly the texel-count ratio in the alpha
channel and land within 0.8–2.2 % per texel in RGB. So the residual's per-surface mechanism is a **height
difference in the decode**, and the height can only be created on the reference side.

## §1 What changed (behaviour-neutral, proven pixel-identical)

1. **`C3dTex` gained the four channel sums** (`cr/cg/cb/ca`, `uint32`) and `c3d_bytes_sums` computes them
   beside `c3d_bytes_hash` from the same decoded RGBA32 ([`port/src/tgfx_c3d.c:949`](../port/src/tgfx_c3d.c),
   filled at [`port/src/tgfx_c3d.c:1006`](../port/src/tgfx_c3d.c)). `uint32` is ample (1024·1024·255 < 2^28).
2. **The reference arm keeps the identical four sums per pool slot** (`sTexSum[4][TEX_POOL_SIZE]`,
   [`port/fast3d/gfx_citro3d.cpp:466`](../port/fast3d/gfx_citro3d.cpp)), filled in the same `g_cfg_debug`
   block that already computes `sTexBHash` ([`:1659`](../port/fast3d/gfx_citro3d.cpp)) and cleared when the
   slot is freed ([`:1059`](../port/fast3d/gfx_citro3d.cpp)) — the same lifecycle as the hash it sits beside.
3. **Both per-draw lines now carry them:** `natcov … tr= tg= tb= ta=`
   ([`port/src/tgfx_c3d.c:4444-4452`](../port/src/tgfx_c3d.c)) and `[gbdraw] … tr= tg= tb= ta=`
   ([`port/fast3d/gfx_citro3d.cpp:2027`](../port/fast3d/gfx_citro3d.cpp)). Because both arms print identity
   *and* price on the same line, the pairs are priced in one boot with no offline join — which is the defect
   iter 187 §5 was one step away from (its per-channel sums lived on the upload line, which carries no
   identity at all).
4. **Null, proven:** the standing pair reproduces its exact md5s — arm A (`native 0`)
   `d1faf4ce184ad37ca05fdeff03834481`, arm B (`native s1,s2,s3,s4,s5,s7`)
   `9a9100fa63e0bcd313c47465b5ca1a13` (`docs/gbi-free/ab/AB-3DS.md`). An instrument that moves no pixel is
   the correct null.

## §2 The read (two frame-locked device boots, `warp 2000`, `tick 0`, `fps 0`, `capture_frame 300`, `debug 1`)

Both `VERDICT: BOOT_OK`; arm A printed 23 `[gbdraw]` rows for 23 recorded cmds (the cap at
[`port/fast3d/gfx_citro3d.cpp:2011`](../port/fast3d/gfx_citro3d.cpp) did not bite — the truncation check
iter 187 introduced), arm B printed 32 `natcov` rows matching the aggregate 19 on-panel / 13 off-panel.

Priced pairs (the three on-panel substitutions iter 187 named, plus the two shared contents as controls):

| pair | arm A (reference) | arm B (native) | sums ratio R/G/B/A | mean/texel A | mean/texel B |
|---|---|---|---|---|---|
| `4bd95f5e` ↔ `28c215a8` | **32x42** n=1344 r=65832 g=79851 b=50410 a=342720 | **32x32** n=1024 r=50995 g=61605 b=39254 a=261120 | 1.291 / 1.296 / 1.284 / **1.3125** | 48.98 / 59.41 / 37.51 / 255 | 49.80 / 60.16 / 38.33 / 255 |
| `10b9d23f` ↔ `fb38e716` | **32x42** n=1344 r=45583 g=44912 b=39820 a=342720 | **32x32** n=1024 r=35497 g=35001 b=31013 a=261120 | 1.284 / 1.283 / 1.284 / **1.3125** | 33.92 / 33.42 / 29.63 / 255 | 34.67 / 34.18 / 30.29 / 255 |
| `ad1756b0` ↔ `446630dd` | **32x42** n=1344 r=114848 g=112225 b=92119 a=342720 | **32x32** n=1024 r=88251 g=86278 b=70936 a=261120 | 1.301 / 1.301 / 1.299 / **1.3125** | 85.45 / 83.50 / 68.54 / 255 | 86.18 / 84.26 / 69.27 / 255 |
| `8722d239` (shared) | 64x64 n=4096 r=88772 g=135068 b=49553 a=402900 | 64x64 n=4096 r=88772 g=135068 b=49553 a=402900 | 1.000 / 1.000 / 1.000 / 1.000 | — | — |
| `e5640a42` (shared) | 64x64 n=4096 r=159389 g=229010 b=116671 a=689265 | 64x64 n=4096 r=159389 g=229010 b=116671 a=689265 | 1.000 / 1.000 / 1.000 / 1.000 | — | — |

Three facts fall out of the table, and they are what make this decisive:

1. **The shared controls are byte-for-byte equal** — dims *and* all four sums, including partially
   transparent alpha (`a=402900` of a possible 1 044 480). So the sums are a valid cross-arm currency (same
   decode, same scale, same RGBA order), and the instrument is not systematically biased by the encoding path.
2. **Alpha is exactly `255 x n` on all six divergent sides** (`342720 = 255*1344`, `261120 = 255*1024`), so
   every texel of every one of these six textures is fully opaque — the pairs are opaque world textures, and
   the alpha ratio `1.3125 = 1344/1024` is *purely* the texel-count ratio, not a coverage difference.
3. **RGB means differ by only 0.8–2.2 %** (reference slightly darker in all three), while the *sums* differ
   by 28–31 %, i.e. by the texel ratio. Subtracting gives the extra 320 texels' means — 46.4, 31.5, 83.1 —
   each just below its texture's own mean (48.98, 33.92, 85.45). **The surplus rows are image-like, not
   noise**, which is exactly what you get if the reference reads rows *contiguous past* the block: Turok's
   bitmaps arrive as ONE `CIndexedSet` block whose entries are stored consecutively ([`src/PR/tengine/textload.c:222`](../src/PR/tengine/textload.c)),
   so an over-read lands in the next bitmap and still looks like a picture.

## §3 Which side can produce the height — and it is the reference

The engine's own texture format has **no non-power-of-two dimension field**: `m_WidthShift`, `m_HeightShift`
only ([`src/PR/tengine/romstruc.h:1048-1051`](../src/PR/tengine/romstruc.h)); the native decode is literally
`w = 1 << pFormat->m_WidthShift; h = 1 << pFormat->m_HeightShift`
([`src/PR/tengine/textload.c:239-240`](../src/PR/tengine/textload.c)). 42 is not a power of two, so **42
cannot come from the engine's format** — while `32 x 42` *can* come from the reference's height derivation,
which divides a byte span by a line size and is not constrained to powers of two:

```
tex_size_bytes = rdp.loaded_texture[rdp.texture_tile[tile].tmem].orig_size_bytes;   // gfx_pc.cpp:2043
tex_height[i]  = tex_size_bytes / line_size;                                        // gfx_pc.cpp:2050
```

That is the *only* place in either arm that can emit a 42-row texture, and it is also the place that already
carries a documented 32-bit-LOD hack ([`port/fast3d/gfx_pc.cpp:1349-1353`](../port/fast3d/gfx_pc.cpp)). For a
32-wide CI4/CI8/MM16 load, `84` 64-bit words (rather than the 64 a 32x32 needs) is exactly the difference
between 42 and 32 rows.

**Why this matters for the residual, and why it *looks* like the native arm is the softer one:** the sampler's
V is divided by the reference's own `tex_height` ([`port/fast3d/gfx_pc.cpp:2249`](../port/fast3d/gfx_pc.cpp)),
so a 42-row decode spanning the *same* UV range as a 32-row one is vertically **compressed by 42/32 = 1.31**.
Compression raises spatial frequency, and the measured residual has been, all along, "the reference arm
carries more fine detail / the native arm attenuates it" (iter 180 §2, iter 181 §3, iter 182 §2). This finding
supplies a per-texel mechanism for that symptom that is **on the reference side**, and it does so without
contradicting a single earlier number: it retracts only the *interpretation* "a different or differently
quantised image reaches the draw" (iter 186 §3.2, iter 187 §4), not the observations that produced it.

## §4 Honest limits (what this boot does NOT decide)

- **Same-source is inferred from arithmetic, not from an identity join.** `[gbitex]` proves the two arms walk
  the same engine texture events (753 identical tokens, iter 187 §4) and the sums prove the images agree
  per-texel within 2 %, but the *pairing itself* is still the iter-187 ordinal bijection. The next unit closes
  that: print the decoded source address (the reference already has it in `sTexSrcAddr`,
  [`port/fast3d/gfx_citro3d.cpp:1641`](../port/fast3d/gfx_citro3d.cpp)) and the native `nBitmap`/format on the
  same two lines, so the pair is joined by **source**, not by draw order.
- **The 42 is measured, not yet explained mechanically.** `lrs`, `line_size_bytes` and `orig_size_bytes` at
  those three loads are what would name the arithmetic (a 32x32 CI4 load *should* be 64 words). That is one
  `[gbld]` line on the reference arm — no new instrument beyond a print.
- **A taller decode is not automatically wrong-looking.** 42 rows over 42 rows of real data is a fair
  (if unintended) image; 42 rows over 32 rows of real data plus 10 rows of the neighbouring bitmap is a
  subtly wrong one. The subtraction in §2 is consistent with both; only the byte-span print separates them.

## §5 NEXT (named, one print + one boot)

Add `addr=`/`lrs=`/`linesz=`/`nbytes=` to the reference arm's load-block path for the three contents, and
`bmp=`/`fmt=`/`w=`/`h=` to `natcov`; re-boot the same frame-locked pair. If `nbytes` = 84 words for a source
whose `CROMTextureFormat` says `HeightShift 5`, the reference is over-reading and the divergence is
**reference-owned** — at which point the parity target itself needs a decision (match the interpreter's
over-read, or fix the derive and accept a documented, deliberate difference). If instead the source really
does hold 1344 texels, the engine's `HeightShift` is not the height the artist shipped and the native decode
is the one to extend. Either way, the third possibility — "two different images" — is now closed by
measurement.

## §6 Reusable lessons

1. **Hash first, then price.** A content hash proves *differentness*; four channel sums prove *how much*.
   The moment the sums were printed on the same line as the hash, the "quantiser vs different image" fork
   collapsed into a third answer that neither arm of the fork could express.
2. **Put the price and the identity on ONE line, at the moment both exist.** Iter 187's sums lived on the
   upload line (no identity) and its identity on the draw line (no sums) — a join that can only be done
   offline, by hand, and unverifiably. One added field per line replaced a whole experiment.
3. **Check the currency with a control before reading a difference.** Two *shared* draws that cancel exactly
   (dims and all four sums) is what licenses reading the three that differ. Without them, a 1.31 ratio could
   as easily be an encoding-order or scale artefact of the instrument.
4. **A texel-count ratio shows up as a uniform ratio in every channel including alpha.** If alpha divides out
   to exactly `255 x n` on both sides, the pair is opaque and the remaining ratio is *geometry*, not colour —
   look for the dimension before looking for the colour.
