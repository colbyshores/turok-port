---
title: "The P4 residual was an uninitialised `mat.key.flags` — iter 106 deleted the staged block's only initialiser while writing a refutation comment"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
iteration: 108
confidence: high
project: turok
tags: [finding, gbi-free, p4, s10, acceptance, instrument, uninitialised-state]
---
# P4 is closed: the residual was uninitialised material flags, not a render-model guess

Iter 107 narrowed the `pause`/`map` residual to **one consumer** (`on16_stage_uv`, the staged
`C16BitGraphic` block draw) and proposed a *state* hypothesis: that the hand-deriven
`TGFX_RM_PASS_XLU_SURF_2D` / `TGFX_CC_MODULATERGBA` key did not mean what the reference's
`G_RM_PASS__G_RM_XLU_SURF2` / `G_CC_16RGBA_4A__G_CC_PASS2` means. **That hypothesis is wrong.**
The residual was `mat.key.flags` being **never initialised** and then OR-ed into — and it got that
way in iter 106, in the same edit that added a comment explaining why a *different* flag was
unnecessary.

## 1. The measurement that isolated it

The final PNG cannot distinguish "the wrong texture was sampled" from "the right texture was drawn
with the wrong state", so this turn added the missing instrument: `TUROK_NATIVE_TEXDUMP=<dir>`
(`src/PR/tengine/onscrn.c:3341`), which writes each staged block's **precombined RGBA32 texel block**
out as raw bytes, next to the staged-quad census (`TUROK_NATIVE_HUDLOG`, `onscrn.c:3594`).

At `pause` frame 90 the frame stages exactly 9 quads in a known order — `(18,204 32x22)`,
`(39,204 32x20)`, `(71,204 16x20)`, three `16x11` at y=208, `(16,16 32x32)`, `(16,48 32x11)`,
`(46,48 16x11)` — and the reference's own `TUROK_GBI_TEXRECT=90` census lists the *same nine rects*,
so geometry is not in question. Comparing every texel whose precombined alpha is 255 against the
pixel the reference puts there (the composite must equal the texel exactly when a=1):

| quad | alpha=255 texels | native mismatches |
|---|---|---|
| `43` (18,204 32x22) | 1492 | **1491 (99.9 %)** |
| `44` (39,204 32x20) | 872 | 0 |
| `45` (71,204 16x20) | 264 | 0 |
| `46` (42,208 16x11) | 36 | **36 (100 %)** |
| `47` (51,208 16x11) | 44 | **44 (100 %)** |
| `47` (60,208 16x11) | 44 | **44 (100 %)** |
| `48` (16,16 32x32) | 1876 | 0 |
| `49` (16,48 32x11) | 124 | 0 |
| `50` (46,48 16x11) | 24 | 0 |

Four quads draw **the background** where the reference draws the block; five are pixel-exact (delta 0).
The precombined bytes are correct in all nine cases — where a quad *does* draw, its texel matches the
reference to the digit. So: right texture, right rect, right precombine, **wrong draw state on 4 of 9
calls**.

## 2. The bug

`on16_stage_uv` (`src/PR/tengine/onscrn.c:3577`) builds a `TGfxMaterial` on the stack and never
assigns `key.flags` — it only OR-s into it:

```c
mat.key.flags |= (uint32_t) TGFX_MF_TEX_POINT;   /* onscrn.c:3675 */
mat.key.flags |= (uint32_t) TGFX_MF_TEX1;        /* onscrn.c:3686, two-unit glyph path */
```

The only assignment, `mat.key.flags = (TGFX_MF_CLAMP_S | TGFX_MF_CLAMP_T);`, **was deleted by iter
106** and replaced by the `NO_MIP`-refutation comment. That comment is correct about `NO_MIP` and was
never about CLAMP: the diff reads as "replace the flag line with a paragraph explaining why a mip flag
does not belong here", and the *initialisation* went with it. From then on every staged block carried
whatever the previous call had left in that stack slot, which is:

* **deterministic** per call site (the same leftovers every frame — which is why it looked like a
  content difference on specific quads rather than nondeterminism), and
* **active**, because every bit in that field is consumed: `TGFX_MF_TEXGEN` (`tgfx_gl.c:1323`,
  `:2516`) makes the vertex shader derive uv from the **vertex normal** (the quad collapses onto one
  texel — for block 43 that texel has alpha 0, i.e. the block renders as whatever is behind it),
  `TGFX_MF_TEX1` (`tgfx_gl.c:1328`, `:1528`) evaluates `TEXEL1` with no second tile bound, and a
  missing `TGFX_MF_CLAMP_*` (`tgfx_gl.c:1460`) turns the binding to `GL_REPEAT`, which wraps the
  opposite edge column into a 0..1 uv that is exactly one half-texel short at each edge.

Fix: initialise it, with CLAMP restored, at the point the comment block says it belongs
(`onscrn.c:3647`) — `mat.key.flags = (TGFX_MF_CLAMP_S | TGFX_MF_CLAMP_T);`.

## 3. Result

Same binary, full suite (`tools/golden_ab.sh --mask all`, 16 scenes):

| scene | before (HEAD `9f8e962`) | after |
|---|---|---|
| `pause` | 1.06 / **0.3633 %** / 189 | **0.88 / 0.0000 % / 18.00** |
| `map` | 1.33 / **0.5690 %** / 179 | **1.08 / 0.0000 % / 24.00** |

All 16 scenes PASS; 14 of 16 are at `0.0000 %`, the two stragglers are `w6000` 0.0007 % and
`pflame` 0.0010 % (gate 0.5 %), worst `mae` 1.14. `pause` reproduces exactly the numbers iter 106 quotes from the 06:46 committed report
(0.88 / 0.0000 / 18.00), which is the independent confirmation that this was the regression iter 106
introduced, not a new one. `docs/gbi-free/ab/AB-REPORT.md` is regenerated from this build, so
the artifact the loop quotes now describes HEAD.

## 4. What this closes

**P4 acceptance (PC leg): menu, HUD and map are at parity, and the 2-D text is exact.**
`pause` 0.0000 %, `w0` 0.0000 %, `map` 0.0000 %.

Text specifically, measured rather than asserted:

* The pause menu's "text" *is* a 16-bit graphic block (`onscrn.c`'s `COnScreen__Draw16BitGraphic`) —
  the iter-106 note that `TUROK_NATIVE_FONT` is inert in `pause` is correct behaviour, not a dead
  lever. Each of those blocks is now **per-texel exact**: after the fix, all 9 quads report
  `mism=0, worst=0` on every alpha=255 texel.
* `title`'s large-font glyph path is the *only* live glyph A/B, and it is now live and bounded:
  `TUROK_NATIVE_FONT=0` (GBI glyph) vs `=2` (staged two-unit glyph) at frame 1500 = **AE 13932 px,
  peak delta 6/255 per channel, 0 px above the 10/255 visible-difference threshold**. That residue is
  the reference RDP's 8-bit fixed-point bilinear versus GL's float bilinear sampling two independent
  tile1/tile0 pairs, not a placement or combiner error; making it bit-exact would mean implementing
  fixed-point bilinear in the shader, which the gate does not ask for.

## 5. Failures worth keeping

1. **A refutation comment can silently delete the line it replaced.** The iter-106 edit's *conclusion*
   (NO_MIP is wrong here) was measured and true; the *edit* also destroyed the initialisation of the
   very field it was commenting on, because both lived on one line. When replacing a line with a
   comment, re-read what else that line did. The tell was already in the iter-107 data ("the staged
   block was pixel-clean then and is not now") — and it pointed at the exact commit.
2. **Uninitialised stack state is deterministic, so it mocks a content bug.** "4 of 9 identical draws
   are wrong, 5 are perfect" reads like a per-texture problem (atlas vs rect, wrap, format). The
   discriminator is dumping the *input* (texels) and comparing it to the reference's *output* for the
   same draw; the final PNG cannot separate input from state.
3. **The guessy hypothesis cost a turn.** Iter 107's leading hypothesis — hand-derived render mode vs
   the engine's globals — was plausible and would have changed code that was already correct. The
   cheap probe that killed it (write the texel block, compare) is now a lever.
4. **`AE 0` is only evidence if the lever is live** (iter 106's own lesson, re-confirmed): the small
   font has no live A/B at `pause` frame 90, so the "pixel-exact" claim for it must be made through
   the block path (which it now can be, per-texel), not through the font lever.

## Instrument added

`TUROK_NATIVE_TEXDUMP=<dir>` — writes `on16_<seq>_<w>x<h>.rgba` (row-major RGBA32, `w*h*4` bytes, the
exact buffer handed to `tgfx_tex_create`) plus a `[texdump] <path> hash=<h> envA=<a>` line. Env-gated,
inert by default, kept so the next "is it the texture or the state" question is one capture away.

## Not claimed

- Nothing about the 3DS leg of the staged 2-D transport (still the `tgfx_c3d.c` dyn stub); the emu
  gate is `BOOT_OK` on this change but it cannot exercise the staged path.
- The `title` glyph residue's exact per-texel cause is stated as fixed-point-vs-float bilinear by
  elimination (placement, clamp and mip are excluded), not by a dump of the two bilinear samples.
