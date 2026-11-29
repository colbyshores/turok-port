---
title: "S10: the ENV colour is DL state — the staged 2-D quad was carrying none of it, and that was the WHOLE `sun` residual"
project: turok
kind: finding
phase: 4
iteration: 89
status: fixed + measured (sun 2.3968 % -> 0.0358 % visible diff)
created: 2026-12-05
tags: [gbi-free, phase4, s10, hud, 2d, combiner, env-colour, lens-flare, fonts, sun]
---

# Summary

The `sun` scene was the worst failing A/B scene (`mae 1.35`, visible-difference coverage
`bad_pct 2.3968 %`). It is **not** a sun/sky/effects seam: an additive-mask bisect from `s1`
attributes **100 % of it to S10**, and the cause is that the staged 2-D quad ignored the
`ENVIRONMENT` colour entirely — a colour its callers re-set per draw.

Fixed by latching the whole ENV (not just its alpha) at every `gDPSetEnvColor` that can precede a
staged block and baking it into the precombine texel. **`sun` 1.35 / 2.3968 % → 0.50 / 0.0358 %
PASS.** The full `--mask all` set now passes everywhere except `map` (0.77 / 0.6784 %).

# The attribution (do this before touching pixels)

The scene is called `sun`, and the open work list had `sun` filed under S6/S12 (sky / lens flare).
That is a name, not evidence. The additive bisect from `s1` (`--mask s1`, `s1,s2`, … `all`, same
binary, `--no-build`) is one line per arm and it is decisive:

```
s1                        mae 0.00  bad 0.0000 %   PASS
s1,s2                     mae 0.45  bad 0.0361 %   PASS
s1,s2,s3                  mae 0.45  bad 0.0361 %   PASS
s1,s2,s3,s5               mae 0.45  bad 0.0361 %   PASS
s1,s2,s3,s5,s6            mae 0.49  bad 0.0361 %   PASS      <- S6 (sky) costs 0.04
s1,...,s7                 mae 0.49  bad 0.0361 %   PASS
s1,...,s9                 mae 0.49  bad 0.0361 %   PASS
s1,...,s9,s10             mae 1.35  bad 2.3968 %   FAIL      <- S10 costs ALL of it
s1,...,s11                mae 1.35  bad 2.3968 %   FAIL
all                       mae 1.35  bad 2.3968 %   FAIL
```

`S6` — the seam the scene is named after, and the one this project spent iters 51-55 closing —
costs **0.04 mae**. `S10` costs 0.86 mae and 2.36 points of visible coverage. The residual's
shape agrees: the worst pixels are a row of evenly-spaced blobs across the middle of the frame
(`y 200..280`, roughly every 120 px in x) — the **lens-flare ghost chain**, which is seven
`COnScreen__Draw16BitScaledGraphic` calls, i.e. S10's staging path.

# Root cause

`COnScreen__Init16BitDraw` sets `G_CC_16RGBA_4A__G_CC_PASS2`, and that combiner is
(`geometry.h:97-99`, `(a-b)*c+d`):

```
RGB   = TEXEL0 * ENVIRONMENT
ALPHA = TEXEL1 * ENVIRONMENT      (TEXEL1 = the 4bpp I opacity block)
```

So ENV multiplies **both** rows. The native path collapsed the two textures into one precombined
RGBA32 texel — correct — but folded in only **ENV.a**, and it read that from `s_on16_opacity`, a
latch written *only* by `COnScreen__Init16BitDraw`. Every caller that re-sets ENV for its own draw
was therefore invisible to the native arm:

| site | what it sets ENV to | drawn as |
|---|---|---|
| `onscrn.c:1448` `DrawLensFlare` (sun) | `255,255,255, 255*Opacity` | `SunFlareOverlay` |
| `onscrn.c:1469` `DrawLensFlare` (ghosts) | `color[cnt], alpha[cnt]*Opacity` = tint, **a=24** | `LensFlareOverlay` ×7 |
| `onscrn.c:1520/1529` `DrawWeaponSelectItem` | `192+mod` pulsing grey / `alpha/2` grey | weapon icons |
| `onscrn.c:3014/3039` `COnScreen__AddGameText` | the text colour + `Opacity` (shadow row is /4) | font glyph blocks |

Consequence: the seven ghosts staged at the **latched** alpha (255, or `255*(1-opacity)` from
`DrawSun`) instead of 24 — ~10× too opaque — and with **no tint at all** (they are meant to be red,
green, blue, magenta…). Measured on the native arm vs the reference in the ghost band: native
(145.9,150.0,160.9) where the reference had (81.8,96.8,113.2) — brighter and neutral-grey, exactly
"alpha far too high, tint dropped". The fonts had the mirror-image defect (their colour ignored);
`pause` was already passing only because its text is near-white.

# The fix

1. `s_on16_opacity` → `s_on16_env[4]` + `on16_env(r,g,b,a)` (onscrn.c:221-232), latched at
   `COnScreen__Init16BitDraw` **and** at all six per-draw `gDPSetEnvColor` sites above.
2. `on16_tex` bakes the full row: `texel.rgb = expand555(texel) * ENV.rgb / 255`, and
   `texel.a = nibble*17 * ENV.a / 255`. The combiner stays `TGFX_CC_MODULATERGBA` (TEXEL0*SHADE) —
   ENV is folded into the texel, so no second texture unit and no new combiner preset.
3. `on16_hash` keys on all four ENV bytes, so a retint is a different cache entry (the old key was
   `…, alpha` only — retinting without changing alpha would have returned the stale block).
4. `s_on16_tex_point = 0` at the two flare sites, mirroring the `gDPSetTextureFilter(G_TF_BILERP)`
   those paths emit (`DrawSun :1335`, `DrawLensFlare :1387`); reset to `1` by `Init16BitDraw` (:3273).

**Why this cannot regress the HUD:** for every plain HUD block ENV is `255,255,255,opacity`, and
`x*255/255 == x` — every R/G/B byte and every alpha byte is arithmetically unchanged. Confirmed by
measurement: `w0` 1.21/0.1895 → 1.21/0.1895, `w2000` 0.96/0.0055 unchanged, `pause` improved
0.88/0.0127 → 0.84/0.0078 (the font tint now correct rather than assumed white).

# Measured result (`tools/golden_ab.sh --mask all`, 640x480, 12 scenes)

```
w0        1.21 / 0.1895 %  PASS      pause     0.84 / 0.0078 %  PASS
w0-nohud  1.24 / 0.1895 %  PASS      map       0.77 / 0.6784 %  FAIL  (only failure left)
w2000     0.96 / 0.0055 %  PASS      sun       0.50 / 0.0358 %  PASS  (was 1.35 / 2.3968)
w6000     0.62 / 0.4043 %  PASS      tint      0.45 / 0.0033 %  PASS
w8000     1.14 / 0.0010 %  PASS      fx6000    0.45 / 0.2845 %  PASS
                                     particles 1.37 / 0.2923 %  PASS
```

# What this changes in the plan

`COnScreen__DrawSun` and `COnScreen__DrawLensFlare` are **done** — they are ordinary S10 consumers
and they now render at parity. S12 (Phase 5) therefore reduces to the one thing the spec actually
asks for there: replacing the `CSun__ReadZDepth` framebuffer read. Nothing else in S12 needs to
re-implement the flare.

# Lesson (generalizable)

**A combiner's `ENVIRONMENT` operand is pipeline state, exactly like the texture filter or the
alpha reference — and unlike a vertex colour you cannot bake it at emit time unless you latch it
where it is *set*.** The native path had already learned this for `Init16BitDraw`'s opacity and for
`G_TF_POINT`/`G_TF_BILERP`, and still missed the general case: any consumer is allowed to re-set
ENV between draws, and three of this file's own callers do. When collapsing a two-texture combiner
into a one-texture precombine, enumerate **every** input to both rows (`a`, `b`, `c`, `d` for
colour *and* alpha) and ask, per input, "who writes this, and is my latch on the *writer* or on one
caller?" A latch on one caller is a constant only by coincidence.

Second, narrower: **the scene NAME is not the seam.** `sun` failed for eight iterations filed
against S6/S12 while the bisect says S6 contributed 0.04 and S10 contributed everything. The
additive mask bisect is cheap (2 captures per arm, same binary) and it is the only attribution
that has never lied in this project — run it before reading a single pixel.
