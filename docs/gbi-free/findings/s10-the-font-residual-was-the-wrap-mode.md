---
title: "S10 — the whole 2-D residual, glyphs included, was a missing CLAMP"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 103
confidence: high
project: turok
tags: [finding, gbi-free, s10, hud, font, texture-wrap, parity, p4]
---
# S10 — the whole 2-D residual, glyphs included, was a missing CLAMP

## What the previous two iterations had cornered

`iter 103` left the staged glyph path 0.2 `mae` behind the GBI draw it replaces, with two staged
arms (single-texture precombine and true two-unit `G_CC_MULTIBIT_ALPHA`) agreeing with **each
other** to 0.07 LSB while both differed from the reference
(`docs/gbi-free/findings/s10-two-tile-glyph-refutes-the-precombine-filter-theory.md`). That is the
signature of a factor common to the *transport* rather than to the combiner: both arms stage the
same quad through `on16_stage_uv`, so anything that function sets wrong is invisible to an arm-vs-
arm comparison and shows up only against the interpreter.

The iter-103 "next probes" were (a) hand-decode a glyph, (b) cycle-2 `COMBINED` semantics, (c) the
texcoord the staged quad actually uploads. Probe (c) turned out to be answerable without a new
instrument, because the answer was not in the uv at all.

## The mechanism

The staged 2-D material set **no wrap flags**. `apply_wrap` maps "no flag" to `GL_REPEAT`
(`port/src/tgfx_gl.c:1459-1462`, and the `TGFX_MF_CLAMP_S`/`TGFX_MF_CLAMP_T` bits it tests are
`port/include/turok_gfx.h:201`). Every onscreen block the game draws is loaded with
**`G_TX_CLAMP, G_TX_CLAMP`**:

- the small-font glyph tile — `gDPLoadTextureBlock_4b(..., G_TX_CLAMP, G_TX_CLAMP, 4, 3, ...)` at
  `src/PR/tengine/onscrn.c:2943-2948`;
- the large-font glyph tile — the static `font_texture_load_16x16_dl` RENDERTILE, `G_TX_CLAMP` /
  masks 4,4, at `src/PR/tengine/onscrn.c:2806-2810`.

The staged quad's uv spans exactly `0..1` (`onscrn.c`, `v[i].u = 0.0f/1.0f`,
`v[i].v = 0.0f/1.0f`). Under a `REPEAT` binding the two half-texel edge bands *wrap*, so the quad's
first and last pixel columns blend the **opposite** edge of the glyph into themselves; the
interpreter's texrect copy of the same draw is clamped and does not. This is a few isolated
pixel runs at the horizontal extremes of each glyph cell, which is exactly the shape the iter-103
difference image had (`2716 px > 10/255`, all on the text rows, worst pixels a uniform ~0.67
multiplicative darkening of bright runs).

Note the ramp tile is the one tile the DL loads `G_TX_WRAP` (`_gDPLoadTextureBlock_4b(FontRamp,
..., G_TX_WRAP, G_TX_WRAP, 4, 4, ...)`, `src/PR/tengine/onscrn.c:2711-2715`). The staged two-unit
path binds unit 1 with unit 0's wrap policy (`port/src/tgfx_gl.c`, the `tgfx_bind_material` unit-1
block), so it gives the ramp CLAMP where the DL says WRAP. With the uv spanning `0..1` this is a
sub-pixel band and, measured, it does not matter: the two-unit arm is now *the best* of the three
(0.73, identical to the reference). If it ever starts to matter, the per-unit wrap is the next
lever — not the shader.

## The measurement

Same binary, `tools/golden_ab.sh --mask all --only pause` (gate: `mae <= 2.0` **and**
`bad_pct <= 0.5 %`):

| arm | mae | bad_pct | max_delta |
|---|---|---|---|
| GBI draw (reference arm, `TUROK_NATIVE_FONT=0`), before and after | 0.73 | 0.0000 % | 18 |
| precombine (`=1`) **before** the clamp fix | 0.96 | 0.2777 % | 79 |
| two-unit (`=2`) **before** the clamp fix | 0.93 | 0.2780 % | 78 |
| precombine (`=1`) **after** | 0.75 | 0.0000 % | 18 |
| two-unit (`=2`) **after** | **0.73** | **0.0000 %** | 18 |

The fix is one line — the staged 2-D material key now carries
`TGFX_MF_CLAMP_S | TGFX_MF_CLAMP_T` (`src/PR/tengine/onscrn.c`, `on16_stage_uv`). It is not a font
fix: the same missing flag was degrading **every** staged 2-D quad, which is why the neighbouring
scenes improved with it:

| scene | before | after |
|---|---|---|
| `w0` (HUD blocks) | mae 1.23 | mae 0.91 / 0.0000 % |
| `map` | mae 0.82 | mae 0.32 / 0.0000 % |
| `sun` (lens flare) | mae 2.40 → 0.0358 % bad (iter 89) | mae 0.32 / **0.0000 %** |
| `pause` | 0.96 / 0.2777 % | 0.73 / 0.0000 % |

`TUROK_NATIVE_FONT` now **defaults to 2** (the exact two-unit glyph); `=1` keeps the precombine as
an A/A control and `=0` keeps the GBI draw as the escape hatch, so the seam stays A/B-able.

## Coverage: the 2-D family is now completely native

With the font defaulted on, the reference-arm texrect census (`TUROK_GBI_TEXRECT=1`, which logs the
per-frame count unconditionally so a zero is visible rather than silent) reports **0 texrects** at
the captured frame of both 2-D-heavy scenes:

- `pause` frame 90: `total=0` (was **348**, every one `cyc=1 lin=1 fmt=4 siz=4b wh=16x8` — the
  glyph pass and nothing else);
- `w0` frame 120: `total=0`.

So the only 2-D that was still crossing the interpreter was the font, and it is now native. S10's
consumer list (`COnScreen__*` in onscrn.c, gfx16bit.c, `CPause__*`, options.c) all draw through
those same `COnScreen__*` entry points, which is what makes one census cover them.

## What this retires, and what it does not

- **Retired:** the iter-96 inference that no CPU precombine can be pixel-exact, and the iter-103
  follow-on that the residual must be something in the combiner/sampling of the staged quad. The
  staged quad *is* pixel-exact once it is bound the way the DL binds it.
- **Still true:** the two-unit path is the faithful route for any genuinely two-tile combiner
  (`G_CC_16RGBA_4A`'s `TEXEL1.a`, the bar's `BarGradient` pair) and it is now the default for
  glyphs. The 3DS half of the two-unit path remains a stub in `tgfx_c3d.c` (see the constraint
  recorded at `TGFX_MF_TEX1`'s declaration, `port/include/turok_gfx.h`) — this turn changes nothing
  for 3DS, whose staged path is still the stub.
- **Not claimed:** anything about the 3DS leg. `apply_wrap` and this material key are GL-only
  (`port/src/tgfx_gl.c` is wrapped whole in `#if defined(PLATFORM_PORT) && !defined(PLATFORM_3DS)`,
  line 16), so the PC numbers above say nothing about the C3D backend.

## Method note

Probe (c) — "dump the texcoord the staged quad uploads" — was listed as the third thing to try and
would have found nothing, because the texcoord was already right: the interpreter's `+0.5` texel
correction sits inside `if (!is_rect)` (`port/fast3d/gfx_pc.cpp:2186`), so a texrect legitimately
samples the texel corner and the staged corner uv matches it. The lesson is the vault's: an
A/A-identical pair localizes the fault to what the two arms **share**, and sampler *state* set by
the shared transport is part of that shared set — the uv is only the part of sampling that the
material struct carries explicitly. `port/src/tgfx_gl.c`'s wrap mapping is
`30-architecture/patterns/a-diagnostic-flag-that-quietly-does-nothing.md`'s sibling: a binding
default nobody set is a variable nobody counted.

## One more residual it closes: `fxtotrans`

The full `tools/golden_ab.sh --mask all` sweep passes **15/15 scenes** on this binary, worst `mae`
1.14 (`w8000`), and one of them is a residual that was left open three phases ago: `fxtotrans`
measured **1.31 / 1.0667 %** at `iter 97` and is now **0.92 / 0.0000 %**. The only change in the
window between those two measurements is the 2-D clamp, so the inference recorded for that scene
("world-only, S2 under depth-writing translucency") does not survive: the 1.07 % of visibly
differing pixels it named were staged 2-D, not world geometry. The observation stands; its
attribution is superseded. `fxtocolor` 0.91 / 0.0007 % and `fxglare` 0.32 / 0.0000 % are unchanged
in kind (both still PASS).

| scene | iter 97 / 101 | now |
|---|---|---|
| `fxtotrans` | 1.31 / 1.0667 % FAIL | 0.92 / 0.0000 % PASS |
| `fxtocolor` | 0.91 / 0.0000 % | 0.91 / 0.0007 % |
| `fxglare` | 0.32 / 0.0000 % | 0.32 / 0.0000 % |
| `particles` | 1.13 / 0.0000 % | 1.13 / 0.0000 % |
| `pflame` | 0.05 / 0.0010 % | 0.05 / 0.0010 % |
