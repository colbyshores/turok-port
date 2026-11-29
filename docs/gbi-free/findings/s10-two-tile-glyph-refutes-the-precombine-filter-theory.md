---
title: "S10 — the true two-tile glyph reproduces the precombine, so the residual is NOT the fold"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-30
source: ralph
iteration: 103
confidence: high
project: turok
tags: [finding, gbi-free, s10, hud, combiner, texture-sampling, parity, two-texture-unit]
---
# S10 — the true two-tile glyph reproduces the precombine, so the residual is NOT the fold

## What was built

The second texture unit now exists end to end, because `G_CC_MULTIBIT_ALPHA` is a genuine
two-tile combiner and there was no way to evaluate it natively at all:

- `TGFX_MF_TEX1` (`1u << 13`) + `TGfxMaterial.tex1` (`port/include/turok_gfx.h`). The flag is part
  of the material KEY, so per-draw dedup can never hand a two-tile draw a one-tile binding.
- `tgfx_gl.c`: `uniform sampler2D u_tex1` / `uniform int u_useTex1`; the fragment shader's
  `TEXEL1` is `texture(u_tex1, v_uv)` when the flag is set and the old `t1 = t0` approximation
  otherwise (so every existing one-tile draw is bit-identical). Unit 1 is bound in
  `tgfx_bind_material` with unit 0's wrap/filter policy (the RDP applies one filter to both tiles),
  `s_bound_tex1` joined the dedup test, and `u_useTex1` is published in
  `upload_material_uniforms` — the per-DRAW path — so a de-duped bind cannot leave it stale.
  Both tiles are sampled at the SAME uv, which is what the RDP texrect does; no second attribute.
- `onscrn.c`: `onfont_tex2()` expands the glyph and the `FontRamp` block into two RGBA32 tiles
  (TILE0: `a = rgb = nibble*17` = coverage; TILE1: `rgb = nibble*17` = the ramp, `a = 255`), cached
  on the BLOCK BYTES only (the tint now rides the PRIM/ENV uniforms instead of being baked into
  texels), and `TUROK_NATIVE_FONT=2` selects it. `=1` keeps the iter-95 precombine as the A/A
  control, `0` (still the default) keeps the GBI draw.

## The measurement that matters

Same binary, `tools/golden_ab.sh --mask all --only pause`:

| glyph arm | mae | bad_pct | max_delta |
|---|---|---|---|
| GBI texrect (default, `TUROK_NATIVE_FONT=0`) | 0.73 | 0.0000 % | 18.00 |
| precombine, one texture (`=1`) | 0.96 | 0.2777 % | 79.00 |
| true two-tile (`=2`) | 0.93 | 0.2780 % | 78.00 |

And comparing the two staged arms **to each other** (`/tmp/n1.png` vs `/tmp/n2.png`):
**0 pixels differ by more than 10/255**, summed per-channel error 20 973 over 307 200 values
(mean 0.07 LSB). They are the same image.

## What that rule out

`iter 96` concluded the residual was the precombine's arithmetic — that
`bilinear(ramp) * bilinear(cov)` (what the RDP does) cannot equal `bilinear(ramp * cov)` (what one
texture can do), so "no CPU precombine of an I4 x I4 pair can be made pixel-exact". **That
inference is refuted by measurement**: the exact two-sample route produces the precombine's frame to
0.07 LSB. The two expressions are numerically indistinguishable at these sampling positions, so the
fold was never the residual. (The observation behind it stands — the staged glyph IS 0.2 mae worse
than the GBI draw — but the mechanism was wrong.)

What survives, and is now the only unexplained direction: something **common to every staged 2-D
glyph quad** and absent from the interpreter's texrect. The difference image is still glyph-shaped
(2 716 px > 10/255, all on the text rows), and its worst pixels are a handful of *bright* reference
pixels that the staged arm renders darker — e.g. `(199..203, 156)` ref `(218,219,152)` vs staged
`(146,143,102)`, and `(418,156)` ref `(239,239,165)` vs `(163,161,115)`: roughly a uniform
multiplicative darkening of ~0.67 on isolated runs, not a blur. The mean SIGNED error is only
-6.1/channel with 47 % of differing channels negative, i.e. it is not a global tint either: it is a
few runs of pixels where the staged path lands on a different ramp/alpha value. Next probes, in
order: (a) the same dump of one glyph's nibbles decoded by hand against the two arms' actual pixel
values (the iter-95 finding's probe (a), still unrun); (b) whether the reference's *cycle-2* PASS2
feeds `COMBINED` or re-reads the tiles — with the two-unit path now available this is directly
testable by setting cc = the two-tile mode with `2cyc` on/off; (c) the texcoord the staged quad
actually uploads at the offending rows (`TUROK_NATIVE_HUDLOG` shows the rect, not the sample).

## Consequence for S10 / P4

- `TUROK_NATIVE_FONT` stays **0** (default): the two-tile path is measurably worse than the GBI
  draw it would replace, exactly like the precombine, and neither is a candidate for the default
  until the common factor above is found. S10 stays **partial**; P4's "text pixel-exact on PC" is
  still open.
- The second texture unit is no longer missing capability: any two-tile combiner
  (`G_CC_16RGBA_4A`'s `TEXEL1.a`, the bar's `BarGradient` pair) can now be expressed exactly, on PC.
  The 3DS half is a stub (`tgfx_native_draw_supported() == 0`, `tgfx_draw_dyn_mvp` draws nothing) and
  the step-3 constraint is recorded at the flag's declaration in `turok_gfx.h`: whoever fills that
  stub must bind `tex1` to `GPU_TEXUNIT1` and widen the TEV mapping for
  `TGFX_CC_MULTIBIT_ALPHA_PASS2` in the same change.
- Method note for the vault: the precombine-vs-two-unit A/A (same binary, one env lever) is what
  turned "the exact route will close it" into "the exact route proves the fold was not it" in one
  run. Build the control arm before trusting a mechanism — the applicable cross-project patterns are
  `30-architecture/patterns/a-control-arm-is-an-arm-count-its-variables-too.md` (a control arm is an
  arm: count its variables) and
  `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`
  (an identical pair is only a falsifier if both arms actually execute the changed path), and the
  same trap is recorded for this port at
  `docs/gbi-free/findings/s10-solid-2d-fills-staged-and-the-text-parity-was-vacuous.md`.

## Measurement log

| run | binary | `pause` |
|---|---|---|
| `TUROK_NATIVE_FONT=2`, first cut (PRIM/ENV left at white) | iter 103 | mae 14.55 / 11.9525 % — every glyph quad white, at full opacity |
| `=2` after latching the live PRIM/ENV pair | iter 103 | mae 0.93 / 0.2780 % / max 78 |
| `=1` precombine (control) | iter 103 | mae 0.96 / 0.2777 % / max 79 |
| `=0` GBI draw (reference) | iter 103 | mae 0.73 / 0.0000 % / max 18 |
