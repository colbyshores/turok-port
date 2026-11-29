---
title: "S10 native HUD quads land; the texrect divisor is HALF the screen, and a seam mask also flips the texture path"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, s10, hud, 2d, texrect, ab-harness]
---
# S10 native HUD quads land; the texrect divisor is HALF the screen, and a seam mask also flips the texture path

## Finding

S10's first consumer slice is in: `COnScreen__Draw16BitGraphic` and
`COnScreen__Draw16BitScaledGraphic` now stage native screen-space quads instead of
`gSPTextureRectangle`, exactly as designed in `s10-hud-2d-seam-design.md`. Three things were learned
landing it, one of them a real arithmetic bug that would have silently compressed the whole HUD.

1. **★★ The texrect vertex divide is by HALF the screen, not the screen.** The interpreter builds a
   texrect's four vertices as `x / (4 * HALF_SCREEN_WIDTH) - 1` and `-(y / (4 * HALF_SCREEN_HEIGHT)) + 1`
   with `HALF_SCREEN_WIDTH (SCREEN_WIDTH / 2.f)` = **160** and `HALF_SCREEN_HEIGHT` = **120**
   (`port/fast3d/gfx_pc.cpp:53-54`, `:2801-2806`); the `/4` is the U10.2 de-scale. Writing the obvious
   `px / 320 - 1` / `1 - py / 240` shrinks every 2-D rect's offset from the centre by 2x, which reads as
   "the HUD is drawn but everything is pulled toward the middle". `tgfx_hud_ndc`
   (`port/src/tgfx_gl.c:776`) now carries that with the derivation next to it — it is the one place a
   backend-side 2-D consumer should get its NDC from, so the same 2x can't be reintroduced.
   Detection was cheap and decisive: the staged-rect probe printed `px=(18,248)` mapping to
   `ndc -0.033`, and `py = 248` cannot be 3 % below the centre of a 240-line screen.

2. **A single-seam mask is not a single-seam arm, for a second reason.** `--mask s10` was measured at
   `w0 mae 0.61 / bad_pct 1.48 %` and `pause mae 3.77 / bad_pct 7.88 %` **before any HUD geometry existed
   in the arm at all** — the first probe run printed zero `[hud]` lines while the A/B still differed.
   Cause: `textload.c:407` gates the whole native texture decode on
   `g_turok_native & TGFX_SEAM_TEXTURE_USERS`, and `TGFX_SEAM_TEXTURE_USERS` is
   `S2|S6|S8|S9|S10` (`port/include/turok_gfx.h:57`). Enabling **S10 alone** therefore also switches the
   *texture* path on, so an `s10`-only arm silently bundles a texture change. This is the S11 lesson again
   (a single-seam arm can be a false arm) with a different mechanism: not an ablated renumbering, but a
   bit-set that a *different* seam consumes.

3. **★ The 2-D path must not take the interpreter's half-texel bias.** The interpreter adds
   `u += 0.5f; v += 0.5f;` for linear filtering **only inside `if (!is_rect)`**
   (`port/fast3d/gfx_pc.cpp:2135-2145`), so a texrect samples texel *corners*. `tgfx_draw_dyn_mvp`'s
   `TGFX_PRIM_QUADS_NDC` branch now zeroes `u_uvBias` for the same reason the `TGFX_PRIM_LINES` branch
   already did; without it every staged 2-D quad shifts half a texel, which on the HUD's 1-pixel font
   strokes is a visible ripple.

What is verified vs open: the seam draws (40 staged blocks/frame at `w0`, rects at the expected
life-force readout positions `x 18..87, y 248..268`), `TUROK_NATIVE=0` and `TUROK_HUD=0` remain
byte-identical to their pre-change captures, and both consumers are exercised (the big-font glyphs go
through `COnScreen__Draw16BitGraphic` too, so text rides the same path — `onscrn.c:2482`, `:2508`).
The A/B residual is **not yet at parity** and is **not yet attributable**, because of finding 2: the
`s10` arm cannot be compared against mask 0 without also flipping the texture path.

## Evidence

- `port/fast3d/gfx_pc.cpp:53-54` (`HALF_SCREEN_WIDTH/HEIGHT`), `:2801-2806` (the texrect vertex math).
- `port/fast3d/gfx_pc.cpp:2135-2145` (the `if (!is_rect)` bias — the negative half of finding 3).
- `port/src/tgfx_gl.c:776` (`tgfx_hud_ndc`), `port/src/tgfx_c3d.c:357` (the C3D stub — that backend's
  native 2-D draw lands later; `tgfx_native_draw_supported()` is 0 there so no caller stages one).
- `port/include/turok_gfx.h:57` (`TGFX_SEAM_TEXTURE_USERS` includes S10), `src/PR/tengine/textload.c:407`
  (the consumer that makes it a global side-effect).
- `src/PR/tengine/onscrn.c:3043` (`on16_tex`, the CPU precombine), `:3086` (`on16_stage`, the staged quad
  + marker), `:2482`/`:2508` (the big-font glyph path through the same walker).
- Combine + ENV: `src/PR/tengine/onscrn.c` `COnScreen__Init16BitDraw`, `src/PR/tengine/geometry.h:97-99`.
- Probe: `TUROK_NATIVE_HUDLOG=1` prints one line per staged block (`[hud] tex= px= ndc=`) — kept,
  env-gated, because it is the only way to tell "wrong rect" from "wrong pixels".

## Applies to

Every seam in this port (and PD's): **check what else consumes a seam bit before trusting a
`sXX`-only A/B arm.** A mask that is a set of bits will be read by any `& MASK_OF_SEVERAL` test in the
game, and those are exactly the "enable the whole subsystem" gates. The usable arms are
`<all-but-one>` compared against `<all>`, not `<one>` against `0`, whenever a multi-bit consumer exists.
And for any 2-D/Fast3D port: the N64 texrect coordinate is a **U10.2 pixel divided by half the screen**,
and a texrect takes **no half-texel bias** because the interpreter applies it only to non-rect draws.

## Implications

- Next instrument for the S10 residual: run the arm as `--mask s2,s6,s8,s9` vs `--mask all` (i.e. add
  S10 to an arm that already has the texture path on) so the only delta is the HUD quads. That is the
  first measurement this seam actually needs.
- Then, if the residual survives, the named suspect is **sampler filter**: the game's 2-D path sets
  `G_TF_POINT` (`COnScreen__Init16BitDraw`) while `tgfx_tex_create` uploads with mipmaps +
  `GL_LINEAR_MIPMAP_LINEAR` (`port/src/tgfx_gl.c:885`), so the native quad is bilinear where the
  reference is nearest. That difference is largest on exactly the high-contrast font strokes that
  dominate the `pause` residual.
- `on16_tex` returns `TGFX_NULL` above `ONSCRN_NATIVE_MAXPIX` (320x128 texels), and the caller then
  falls through to the GBI emit, so an oversized block degrades rather than vanishing. The counter to
  watch is a block that *never* stages; the `[hud]` probe would simply not print it.
