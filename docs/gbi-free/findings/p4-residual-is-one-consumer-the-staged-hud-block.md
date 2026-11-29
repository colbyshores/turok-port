---
title: "The whole P4 residual is ONE consumer — the staged 16-bit-graphic block draw — and it is 1:1 point sampling, not the font"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
iteration: 107
confidence: high
project: turok
tags: [finding, gbi-free, p4, s10, acceptance, attribution, instrument]
---
# The residual has an owner: `on16_stage` on a C16BitGraphic block

The previous iteration left P4 with a residual it could only name by *layer* ("`--mask s10` reproduces the
whole `bad_pct`") and a suspicion aimed at the wrong consumer (the glyph stager). This iteration adds the
missing instrument — a per-consumer arm — and the residual collapses to **one draw call family**, to the
digit, on both scenes.

## 1. The lever, and the measurement it bought

`TUROK_NATIVE_BLOCK=0` (`src/PR/tengine/onscrn.c:252`, consumed at `onscrn.c:4026`) leaves the
`C16BitGraphic` **blocks** on the GBI draw (`COnScreen__Draw16BitTexture`) instead of staging them through
`on16_tex`/`on16_stage`. It is the block twin of the existing `TUROK_NATIVE_FONT` lever
(`onscrn.c:290`) and defaults to staged, so nothing changes unless it is set.

Same binary (`/tmp/turok_107/turok`, built from HEAD `9f8e962` + this lever), same frame, same instrument
(`tools/golden_ab.sh --mask all --only pause,map`):

| arm | `pause` mae / bad_pct / max | `map` mae / bad_pct / max |
|---|---|---|
| `TUROK_NATIVE_BLOCK=1` (default) | 1.06 / **0.3633 %** / 189 | 1.32 / **0.5596 %** / 179 |
| `TUROK_NATIVE_BLOCK=0` | 0.87 / **0.0000 %** / 18.00 | 1.07 / **0.0000 %** / 17.68 |

**Attribution is total**: taking the block consumer off the native path removes the *entire* residual
(`bad_pct` to exactly `0.0000 %` on both scenes, `max_delta` 189/179 → 18/17.68). Nothing else in the S10
seam contributes a visible pixel at these frames — not the box fills, not the glyphs, not the first-person
HUD overlays.

It also pins the regression window: the `BLOCK=0` numbers are the numbers
[AB-REPORT.md](../ab/AB-REPORT.md) recorded from the 06:46 build (`pause` 0.88/0.0000/18.00, `map`
1.07/0.0000/17.68). So the staged block draw *was* pixel-clean then and is not now, which puts the change
in the staged-block pixel path — i.e. in the iters 102-105 rendering commits (`tgfx_gl.c`'s second texture
unit, `TGFX_MF_TEX1`, the glyph stager + its new default) rather than in the world, the scheduler retrace,
or the front-end camera work.

## 2. What kind of draw the blocks are (the census, corrected)

`TUROK_GBI_TEXRECT=90` on the reference arm (`TUROK_NATIVE=0`), `pause` frame 90:

```
[texrect] f=90 rect=18,204..50,226  tile=0 lin=0 envA=255 cyc=1 fmt=0 siz=2 wh=32x22
[texrect] f=90 rect=39,204..71,224  tile=0 lin=0 envA=255 cyc=1 fmt=0 siz=2 wh=32x20
[texrect] f=90 rect=71,204..87,224  tile=0 lin=0 envA=255 cyc=1 fmt=0 siz=2 wh=16x20
[texrect] f=90 rect=42,208..58,219  … 16x11     (x3)
[texrect] f=90 rect=16,16..48,48    … 32x32  /  rect=16,48..48,59 …32x11  /  rect=46,48..62,59 …16x11
[texrect] f=90 total=9 bilerp=0
```

`wh` is the **source tile** size (`gb_texrect_probe`, `port/fast3d/gfx_pc.cpp:2990-2997`), so every one of
these is a **1:1 copy**: source 32x22 into a 32x22 rect, 16x11 into 16x11. All are RGBA16 (`fmt=0 siz=2`),
**point filtered** (`lin=0`), single-tile, and — the number to remember — **1-cycle (`cyc=1`)**.

Three consequences, all of which retire a hypothesis:

1. **Not a magnification problem.** The earlier "small font magnifies 16x8 → 16x11" story is about a draw
   that does not happen at this frame; these blocks are 1:1.
2. **Not the filter, and not mips.** The reference is point-sampled at 1:1; the staged latch is point
   (`s_on16_tex_point = 1`, `onscrn.c:3787`) and 16x11/32x22 are not power-of-two, so no mip chain is
   even eligible. Consistent with the iter-106 refutation.
3. **Not placement.** Rolling the native capture by ±1 px in x or y *raises* the visible difference from
   1116 px to 6724-7285 px, so the quad lands where the reference rect lands; the difference is per-pixel
   content/blend, not a shift.

The differing pixels sit exactly on the two block groups (px bands `y 32..120` and `y 400..455`,
`x 32..160` — the 2x-scaled N64 groups at y 16..60 and y 200..228), `mae` 0.19-0.25 with `max_delta`
189/179: a few high-contrast pixels per block, which is what a blend/alpha disagreement at a block edge
looks like.

**Correction to the previous turn's framing.** `TUROK_NATIVE_FONT` being inert in `pause` is *correct
behaviour*, not a dead lever: at frame 90 the pause menu's text is drawn as these **16-bit graphic blocks**
(the 16x11 tiles at 1:1), not as font glyphs. So P4's "text pixel-exact on PC" claim for `pause` reduces to
the block consumer — which is exactly the one this iteration isolated. `title`'s large font remains the only
live glyph witness.

## 3. The leading hypothesis for the next probe (not yet tested)

`on16_stage_uv` hardcodes the material's render mode to `TGFX_RM_PASS_XLU_SURF_2D` (`onscrn.c:3605`) and
the combine to `TGFX_CC_MODULATERGBA` (`onscrn.c:3604`), derived by hand — but the census says these
draws are **`cyc=1`**, and a `_PASS2` (two-cycle pair) render mode is not the same state as the one-cycle
mode the reference is in. The project's own rule for the box stager and for S2/S12 is the opposite of
hand-deriving: **copy the key straight from the engine's mode globals** (`onbox_stage` does exactly that,
`onscrn.c:3760-3761` with `current_combine_mode`/`current_render_mode`). Applying that rule to the block
stager is a one-line change and the first thing to try; if the state is the cause, it should take
`bad_pct` to 0 with the block staging *kept*.

Second, independent probe if that fails: bisect the shared shader (`port/src/tgfx_gl.c`, the iters 102-105
`u_tex1`/`u_useTex1`/`TEXEL1` additions) with `TUROK_NATIVE_BLOCK=1` — one build with the second-unit code
made inert, `--only pause,map`.

## Not claimed

- The cause is **not** identified; what is established is the owner (the staged block draw), the draw's
  shape (1:1 point-sampled RGBA16 copy, 1-cycle in the reference), and that the residual is not
  placement, filtering, mip selection, magnification, the world seams, the glyph stager, or the box fills.
- Nothing about the 3DS leg (the staged 2-D transport is still a stub there, `tgfx_c3d.c`).
- P4 stays open: with the default arm the `map` scene still fails the 0.5 % gate.
