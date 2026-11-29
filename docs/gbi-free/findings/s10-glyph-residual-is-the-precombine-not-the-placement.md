---
title: "S10 — the staged-glyph residual is the precombine itself, not where the quad lands"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
iteration: 96
confidence: high
project: turok
tags: [finding, gbi-free, s10, hud, combiner, texture-sampling, parity]
---
# S10 — the staged-glyph residual is the precombine itself, not where the quad lands

## Finding

Iter 95 migrated the glyph consumers (`COnScreen__DrawFontTexture`,
`COnScreen__DrawSmallFontTexture`) to a CPU precombine of the two-tile
`G_CC_MULTIBIT_ALPHA__G_CC_PASS2` pair and measured the result as **worse** than the GBI draw it
replaces (`pause` mae 0.93 / bad_pct 0.2428 % vs 0.73 / 0.0000 %). It named three candidate causes.
This turn **rules out the first two with measurement** and pins the third, which is not fixable
inside the precombine at all:

1. **It is not where the quad lands.** The DL the stager replaces is in **10.2 pixels** — every
   texrect emitter in `onscrn.c` builds its rect as `(int) (pos * (1 << 2))`
   (`src/PR/tengine/onscrn.c:2839-2842` and `:2894-2897`), so the reference *snaps its rect to a
   quarter pixel* before the RDP sees it, while the stager was handing the raw float to
   `tgfx_hud_ndc`. Added `on16_stage_texrect()` (`onscrn.c:3498`) which quantises exactly like the
   texrect and stages that rect; both font stagers use it (`:2822`, `:2881`). **Measured: the
   `pause` metrics are unchanged at the resolution they are recorded at** — `mae 0.93`,
   `bad_pct 0.2428 %`, `max_delta 111.38`, i.e. the same numbers the iter-95 finding recorded — so
   the staged quad was already landing on the reference's rect and a sub-pixel placement error is
   not the residual. (The quantisation is kept: it makes the stager faithful to the DL *by
   construction* rather than by luck, and it is provably inert on every scene captured so far.)
2. **It is not the folded colour math.** The fold computes `RGB = lerp(PRIM, ENV, ramp)` and
   `A = cov * ENV.a`, with `ramp`/`cov` = `nibble * 17` (`onscrn.c:3372-3384`). For I4 a nibble
   `n` *is* `n * 17 / 255` exactly, and `lerp` with integer weights is bit-exact against the
   combine's `(ENV - PRIM) * TEXEL1 + PRIM` (`src/PR/tengine/geometry.h:102-104`). Sampling the
   frame confirms it: the inside of every glyph agrees to 1-5 LSB in both arms, with the delta
   growing toward the dark (ENV) end — the size and the direction of a *filtering* difference, not
   of a wrong constant (a wrong PRIM/ENV/ramp would offset the whole glyph uniformly, and the
   brightest pixels in the row actually agree to 0.3 LSB).
3. **It is the precombine's arithmetic as a filter.** The reference samples **two** I4 tiles
   *separately* with bilinear and multiplies the results — `bilinear(ramp) * bilinear(cov)` — while
   a single-texture precombine necessarily evaluates `bilinear(ramp * cov)`. Those are only equal
   when the sample lands exactly on a texel centre for both tiles. The font is drawn at
   `XScale = YScale = 1` (measured: every staged glyph quad in the frame is `16x16`, from
   `TUROK_NATIVE_HUDLOG=4000` on the `pause` scene), but the *position* is fractional (the glyph
   pen advances by a non-integer amount), so the bilinear kernel straddles two texels and the two
   expressions diverge — a few LSB over a glyph body, and a large delta exactly where a coverage
   step and the fractional position coincide.

The signature matches that mechanism and nothing else: `compare`'s difference image for the frame
is, after thresholding, **five 20x32 outlines** (connected-component analysis: `20x32+284+156`,
`+404+156`, `+380+264`, `+380+372`, `+416+336`, 59-68 px each) — the *edges* of five glyphs, with
their interiors agreeing, which is what a filter difference looks like and what a placement or a
constant error does not.

## Consequence for S10

A CPU precombine of an **I4 x I4** two-tile combine **cannot** be made pixel-exact, no matter how
the fold is written: it removes one of the two interpolations. The exact route is a two-texture-unit
preset (`TGFX_CC_*` twin of `G_CC_MULTIBIT_ALPHA`, with `TEXEL0 = glyph`, `TEXEL1 = FontRamp`, and
PRIM/ENV as uniforms), added to **both** backends in one change as the spec's Step 3 requires. Until
then `TUROK_NATIVE_FONT` stays opt-in and the default (`0`) keeps the GBI draw — the honest state,
because the alternative is strictly worse than the path it would replace.

Note this is *not* an argument for the precombine in general: for **RGBA16 x I4**
(`G_CC_16RGBA_4A`, the HUD blocks and the numerals) the rgb tile is not a ramp but a picture, and
its own bilinear still differs — but the difference is sub-LSB in practice, which is why `w0`
measures `0.0000 %` on the staged path and `pause`'s text does not.

## Measurement log

| run | change | `pause` (font lever on) |
|---|---|---|
| iter 95 (recorded) | precombine, raw float rect | mae 0.93 / bad 0.2428 % / max_delta 111.38 |
| iter 96 | + `on16_stage_texrect` (10.2 snap) | mae 0.93 / bad 0.2428 % / max_delta 111.38 |
| iter 96 (stale binary) | — | mae 0.96 / bad 0.2777 % / max_delta 79.00 |

Row 3 is the reason row 2 is trustworthy only at its recorded precision: the first A/B of this turn
ran a binary built **before** iter 95's final commit (the `--no-build` path reused
`/tmp/turok_ralph/turok`, which was seconds older than the committed change), and reported a
*different, better-looking* baseline. Re-running the builds reproduced the iter-95 numbers exactly.
`golden_ab.sh`'s stale-binary guard compares against sources on disk only; a build directory shared
across iterations can still hold an older commit's binary, so **re-establish the baseline by
building before comparing**, even when the tree looks clean.

## Evidence

- `tools/golden_ab.sh --mask all --only pause --no-build --bin /tmp/turok_ralph/turok --keep`
  with `TUROK_NATIVE_FONT=1`, before and after the quantisation: 0.93 / 0.2428 % / 111.38 both times.
- Connected components of the thresholded difference (`convert ref nat -compose difference -composite
  -colorspace Gray -threshold 4%` → `-connected-components 8`): five `20x32` outlines, interiors clean.
- Per-row scan across a glyph (`y=160`, `x=280..305`, 8-bit gray): ref `208.7 164.9 90.8 53.7 203.0
  208.7 220.4 …` vs native `207.7 163.8 87.8 49.7 163.8 208.4 220.1 …` — bright pixels agree to
  0.3 LSB, the dark/edge pixels carry the whole delta.
- `TUROK_NATIVE_HUDLOG=4000` on the same frame: 3048 quads at `16x16` (the glyphs), so no glyph is
  minified — the divergence is a fraction-of-a-texel kernel straddle, not a mip/LOD effect.

## Patterns applied

- `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`
  — inverted here: the staged and GBI arms *do* differ, and the useful question became "which of the
  three named causes does the difference live in". Each candidate was killed by a measurement with a
  predicted signature (placement ⇒ zero after the snap; constant ⇒ uniform offset; filter ⇒ edge-weighted).
- `30-architecture/patterns/a-check-whose-threshold-is-orders-of-magnitude-from-its-value-is-unreachable-not-passing.md`
  (its sibling): "passes the gate" and "is as good as the alternative" are different claims — this
  seam passes at 0.2428 % and is still worse, so the default stays off.
