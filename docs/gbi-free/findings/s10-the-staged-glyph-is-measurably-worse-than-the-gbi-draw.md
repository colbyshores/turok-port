---
title: "S10 — the staged glyph path is measurably worse than the GBI draw, so it ships opt-in"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, s10, hud, combiner]
---
# S10 — the staged glyph path is measurably worse than the GBI draw, so it ships opt-in

## Finding
`COnScreen__DrawFontTexture` / `DrawSmallFontTexture` were the last two 2-D consumers drawn by the
interpreter in BOTH A/B arms, which made every "text is at parity" claim for `pause` / `w0` vacuous.
They are now migrated — a CPU precombine of the two-tile `G_CC_MULTIBIT_ALPHA__G_CC_PASS2` pair into one
`TGFX_TF_RGBA32` block, staged through the existing `TGFX_PRIM_QUADS_NDC` transport with
`TGFX_CC_MODULATERGBA` — **and the migration is measurably WORSE than the draw it replaces**, so it is
gated behind `TUROK_NATIVE_FONT=1` (default off).

Numbers (one binary, `tools/golden_ab.sh --mask all --only pause,w0 --no-build`):

| scene | glyphs staged (`TUROK_NATIVE_FONT=1`) | glyphs on GBI (default) |
|---|---|---|
| `pause` | mae **0.93** / bad_pct **0.2428 %** / max_delta **111.38** | mae 0.73 / bad_pct 0.0000 % / max_delta 18.00 |
| `w0` | mae 0.91 / 0.0000 % / 18.00 | mae 0.91 / 0.0000 % / 18.00 |

`w0` is identical on both arms because its HUD numerals go through `on16_tex` (RGBA16 x I4), not the
font path — the lever only moves the glyph/bar consumers, as intended.

## Evidence
- Migration sites: `src/PR/tengine/onscrn.c` — `onfont_tex()` (the two-I4-block precombine, content hash
  over both blocks + dims + the live PRIM/ENV pair), `on16_stage_uv()` (the `u1` clip for the bar),
  `COnScreen__DrawFontTexture` / `DrawSmallFontTexture` stagers, `on16_prim()` latched at the two
  `gDPSetPrimColor` sites in `COnScreen__DrawText`.
- Combiner decode: `G_CC_MULTIBIT_ALPHA` is `(a-b)*c+d` on both rows (`src/PR/tengine/geometry.h:102-104`)
  → `RGB = (ENV-PRIM)*TEXEL1 + PRIM`, `A = TEXEL0.a * ENV.a`. `TEXEL0` must therefore be the glyph and
  `TEXEL1` the `FontRamp`, and the quad must use `TGFX_CC_MODULATERGBA` (its alpha row is the only
  carrier of coverage; `TGFX_CC_MODULATERGB` is `G_CC_MODULATEI`, alpha `0,0,0,SHADE` = opaque — the
  iter-83 regression).
- `TUROK_TEX_CENSUS=1` shows the precombined blocks ARE created and ARE re-created per distinct tint, so
  the fold runs; the residual is in the folded VALUES (ramp index / alpha), not in the staging transport.
- The lever is the inverse of the old `TUROK_NATIVE_2DOFF` A/B probe, which existed only to make this
  exact comparison; it is kept as the same instrument, defaulted to the safe side.
- Side fix landed with this: `on16_stage_uv` had dropped its `mat.tex_q_s/tex_q_t = 0` initialisation.
  `mat` is an uninitialised stack struct and `upload_uv_uniforms` reads those fields unconditionally
  (`port/src/tgfx_gl.c:1349`), so leaving them unset fed garbage into a uniform even though the
  `TGFX_PRIM_QUADS_NDC` branch never quantises. Restored.

## Applies to
S10 (HUD/text/menus) and P4 acceptance. Any Fast3D→native port that migrates an **I4×I4 two-tile**
combine: the single-texture precombine is the right shape (no second texture unit, no new preset), but
the ramp index and the alpha row must be validated against the two-cycle result before the default flips.

## Implications
1. **Do not flip a seam's default on the strength of "it passes the gate".** `pause` PASSED at
   bad_pct 0.2428 % (gate 0.5 %), yet it was strictly worse than the alternative and gave back a
   residual P1 had already driven to 0.0000 %. The A/A control — same binary, one env lever — is what
   turned "it renders" into "it is better/worse than what it replaces".
2. S10 stays **partial**: the remaining work is not the transport but the folded value. Next probes, in
   order: (a) dump `s_onfont_pix` for one glyph and hand-decode the same nibbles against
   `geometry.h:102-104`; (b) check whether the reference's cycle-0 output feeds cycle-1 as `COMBINED`
   rather than re-reading `TEXEL1` (a 2-cycle one-pass assumption would explain a ramp-shifted glyph);
   (c) the bar's latched `ENV.a` under a per-frame fade (`COnScreen__DrawBarGraphic`) is a separate,
   already-documented sub-question.
3. The stored golden set is not an oracle (iter 83): `golden_ab.sh` re-captures its own reference, which
   is why these numbers are same-binary and trustworthy.
