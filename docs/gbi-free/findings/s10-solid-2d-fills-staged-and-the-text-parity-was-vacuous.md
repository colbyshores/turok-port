---
title: "S10 — the solid 2-D fills are staged now, and that is how we found out the menu TEXT is still GBI"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, s10, hud, 2d, parity-vacuity, positive-control]
---
# S10 — the solid 2-D fills are staged now, and that is how we found out the menu TEXT is still GBI

## Finding

**Migrated this turn:** `COnScreen__DrawBox` and `COnScreen__DrawBoxOutLine`
(`src/PR/tengine/onscrn.c:2184`, `:2200`) — the pause menu's selection bar, its highlight border,
the options box, and every HUD border. Both now go through one helper, `onbox_fill()`, which
stages a `TGFX_PRIM_QUADS_NDC` quad on the native path and emits the original
`gDPScisFillRectangle` otherwise. The material key is **copied** from the engine's own mode
globals (`current_combine_mode` / `current_render_mode`, `geometry.c:36-37`) instead of being
re-derived — the S2/S12 rule, so the key cannot drift from the decision tree that chose it. On the
pause frame those globals read `cmb=25` (`G_CC_PRIMITIVE__G_CC_PRIMITIVE`) and `rm=21`
(`G_RM_XLU_SURF__G_RM_XLU_SURF2`), exactly what `COnScreen__InitBoxDraw` set at `onscrn.c:2154`.

### 1. Why this consumer was invisible to the A/B for eight iterations

A rect *fill* is not a GBI draw the native path can disagree with: the interpreter renders
`G_FILLRECT` through its own shared `gfx_draw_rectangle` (`port/fast3d/gfx_pc.cpp:3175-3186`), which
**both arms call**. So `pause`'s `mae 0.73` was, for the menu box, guaranteed by the pixels being
drawn by Fast3D in *both* arms — the same vacuity class the S8 billboard box had
(`p3-the-blobs-are-s8-particles-depth-compared-where-the-reference-does-not.md`).

The fix for "is my seam actually reached" is the same one that worked then: **a positive control,
not an argument.** The block stager already had one (`TUROK_NATIVE_HUDLOG`, `onscrn.c:3118`); the
box stager got the same probe, and the pause frame (`TUROK_FAKEINPUT=9`, frame 90) reports
**145 `[hud] box` lines** with `cmb=25 rm=21` under `TUROK_NATIVE=all`. Before the change the same
frame reported zero box lines — the probe is capable of both answers.

### 2. Measurement (`tools/golden_ab.sh --mask all`, 11 scenes, same binary)

All 11 PASS. The migration is not free, and the size of the cost is the useful number:

| scene | before | after | note |
|---|---|---|---|
| w0 | 0.91 | 0.90 | HUD borders staged |
| w2000 | 0.95 | 0.96 | |
| w6000 | 0.05 / bad 0.0000 % | 0.05 / bad **0.0007 %** (2 px) | box edges move a few LSB |
| pause | 0.73 | 0.74 | |
| map | 0.32 / max_delta 13.84 | 0.32 / max_delta **17** | |
| sun | 0.32 | 0.35 | |
| tint | 0.33 | **0.44** | largest move |
| w8000 / fx6000 / particles | 1.14 / 0.04 / 1.13 | unchanged | |

Attributing the `pause` delta: the box **interior** differs by `mean 0.06/255`, `max 3` (a diffuse
sub-LSB, not a rect that is off by a pixel — a one-pixel geometry error on a 180×180 box at α=150
would show deltas of ~100, and the frame's `bad_pct` stays `0.0000 %`). The frame's remaining
residual is a **pre-existing** left-strip (`x 0..60`, `mean 2.88/255`) that this change did not
touch. So the fill is faithful in the body and only its edges/rounding move a couple of LSB; the
cost is inside both gates with room to spare, and it buys what matters below.

### 3. ★ The reason it matters, and the correction it forces

In the **P5** build Fast3D is not linked. Every consumer still on the GBI path does not get slower —
it **disappears**. So a GBI-only fill is not a cosmetic gap; it is the pause menu losing its
selection bar.

That is how this turn found the real state of S10. Wiring the probe into the box stager made it
cheap to ask "which 2-D draws *are* staged", and the answer is not what the `pause` verdict
implied:

| 2-D consumer | path | state |
|---|---|---|
| `Draw16BitGraphic` / `ScaledGraphic` (HUD blocks, digits, icons, flares, legal/intro art) | `on16_stage` | **staged** |
| `DrawBox` / `DrawBoxOutLine` / `DrawHilightBox` (menus, HUD borders) | `onbox_stage` | **staged this turn** |
| `COnScreen__WriteText` → `DrawFontTexture` (`onscrn.c:2751`, `gSPTextureRectangle` at `:2793`) | GBI | **NOT staged** |
| `WriteSmallText` → `DrawSmallFontTexture` (`:2800`, rect at `:2829`) | GBI | **NOT staged** |
| `DrawBarGraphic` (health/ammo bar, `:2465`, rect at `:2509`) | GBI | **NOT staged** |

So `pause`'s 0.74 does **not** cover the menu text, and `w0`'s 0.90 does not cover the big font
numerals — those pixels were drawn by Fast3D in both arms. The iter-59/81/84/89 narrative
("the S10 consumers are HUD graphics + fonts + boxes, all staged") was wrong on *fonts*: the ENV
latch those iterations fixed (`s_on16_env`) is real and does apply to the flares/weapon icons, but
`COnScreen__SetFontColor` feeds a draw that never reaches it.

### 4. What the three remaining draws actually are (so the next turn does not re-derive it)

All three are **two-tile `G_IM_FMT_I` 4bpp** texrects under
`G_CC_MULTIBIT_ALPHA__G_CC_PASS2` + `G_RM_XLU_SURF__G_RM_XLU_SURF2` (combine id 26 is already in
`g_turok_cc_selectors`):

- the font glyph (16×16 I4, `gDPLoadTextureBlock_4b`) **times** the `FontRamp` 16×16 I4 ramp block
  loaded once by `COnScreen__InitFontDraw` (`onscrn.c:2637`), tinted by
  `COnScreen__SetFontColor`'s PRIM/ENV pair;
- the small-font glyph (16×8 I4);
- the bar: `BarGradient` 256-wide I4 block **times** `GradientOverlay`, with PRIM = right rgb
  (139,78,59) and ENV = left rgb (193,172,106) + `opacity` in ENV.a (`:2484-2500`).

That is the same shape as the HUD's existing 2-tile `G_CC_16RGBA_4A` precombine (`on16_tex`,
`onscrn.c:3127`) — a CPU fold of (block × ramp × PRIM/ENV) into one RGBA32 texel, then a
`TGFX_PRIM_QUADS_NDC` quad — but with I4 nibbles on *both* tiles instead of RGBA16 + I4, so the
existing converter cannot be reused as-is. Order matters for the alpha: `MULTIBIT_ALPHA`'s alpha
row is what carries the glyph coverage, so the precombine must put `ramp[nibble] * glyph[nibble]`
(and the colour) in RGB and the *coverage* in A, exactly as `16RGBA_4A` carries `TEXEL1.a*ENV.a`.

## Patterns applied

- **`30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`**
  (vault). The box scene's identity was produced by *both* arms running the same interpreter
  function, not by the native path being right — the pattern's exact failure mode, and the reason
  its remedy is step 1 ("a path witness that fires only on the path under test") and step 2
  ("confirm it fires in the arm that should take the path and not in the arm that should not")
  before step 3 ("only then read the pixels"). Applied literally: `TUROK_NATIVE_HUDLOG` box lines,
  145 under `TUROK_NATIVE=all`, zero under `TUROK_NATIVE=0`.
- **`30-architecture/patterns/a-call-site-existing-is-not-a-call-being-emitted.md`** (vault), in
  its S10 form: a *consumer* existing in the source is not that consumer being staged. The parity
  table only ever spoke about pixels the seam produced; the font/bar call sites are live, compile,
  and emit real `gSPTextureRectangle` DL entries — that is exactly the state that goes unnoticed
  until the fallback is removed.

## Evidence

- `TUROK_NATIVE_HUDLOG=200` on the `pause` scene frame 90: 145 `[hud] box` lines, `cmb=25 rm=21`;
  zero before the change.
- `docs/gbi-free/ab/AB-REPORT.md` (regenerated this turn): 11/11 PASS, worst `mae 1.14`, every
  scene `bad_pct <= 0.0007 %`.
- `tools/golden_ab.sh` same-binary repeatability is 4 decimal places; build-to-build drift ~0.02 %,
  so the `>0.02 %` moves in the table above are real and the unchanged rows are genuinely unchanged.

## Retraction / supersession

Supersedes the claim in the iter-59 S10 design note and the iter-84/89 S10 bullets that S10's
consumer list was complete once the HUD blocks and boxes landed. Boxes landed **now**; fonts and
the bar are still open, and every S10 parity number measured before this turn excluded them.
