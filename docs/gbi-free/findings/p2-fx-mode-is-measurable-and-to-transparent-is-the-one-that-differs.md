---
title: "P2 — fx_mode is measurable after all; to-color and glare are pixel-exact, to-transparent is the one that differs"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
iteration: 97
confidence: high
project: turok
tags: [finding, gbi-free, p2, fx-mode, parity, golden-scenes]
---
# P2 — `fx_mode` is measurable after all; to-color and glare are pixel-exact, to-transparent differs

## What iter 94 got wrong, and what replaces it

Iter 94 recorded P2's `fx_mode` half as *unprovable*: "the `geometry.c:756` `fx_mode` census reports 0
sections at warps 0…8000, and a `TUROK_KILLALL` death lands on zero pixels", and concluded the box could
not be ticked until a real enemy melt/freeze/glare could be captured.

That conclusion was about the *live-game* route and it is correct there — but a lever that makes the route
unnecessary was already in the tree and was never used for the acceptance test: `TUROK_FXFORCE=<FXMODE_*>`
(`src/PR/tengine/geometry.c:1024-1044`) forces ONE `fx_mode` onto **every** world section. Crucially it
assigns the shared globals (`fx_mode`, `fx_color[0..4]`) **before** the display list is built, so it changes
the **scene**, not one renderer — both arms of an A/B see the same forced state, which is exactly the
precondition a parity measurement needs (vault
`30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`,
used in its *constructive* direction this time: build the state, then require the arms to differ or agree).

## What was added (permanent, not scaffolding)

Three scenes in the **oracle** table (`tools/golden_capture.sh`, so `tools/golden_ab.sh` picks them up from
its single source of truth):

| scene | env | what it names |
|---|---|---|
| `fxtotrans` | `TUROK_WARP=0 TUROK_FXFORCE=1` | `FXMODE_TOTRANSPARENT` |
| `fxtocolor` | `TUROK_WARP=0 TUROK_FXFORCE=3` | `FXMODE_TOCOLOR` |
| `fxglare` | `TUROK_WARP=0 TUROK_FXFORCE=7` | `FXMODE_GLARE` |

The three modes are exactly the ones P2 acceptance names. Golden PNGs were written to `docs/gbi-free/golden/`
(manifest merged, 14 rows) so the states are permanently covered by the oracle set, not just by this turn's
A/B.

## Measured (`--mask all`, same binary, 640×480 EGL, gate `mae ≤ 2.0` / `bad_pct ≤ 0.5 %`)

| scene | mae | bad_pct (>25/255) | max_delta | verdict |
|---|---|---|---|---|
| `fxtocolor` | **0.91** | **0.0000 %** | 23 | **PASS** |
| `fxglare` | **0.32** | **0.0000 %** | 17 | **PASS** |
| `fxtotrans` | 1.31 | **1.0667 %** | 82 | **FAIL** |
| *world baseline* `w0` | 0.90 | 0.0000 % | 18 | PASS |

So two of the three `fx_mode` effects are **pixel-exact** on the native path (`bad_pct` literally 0.0000 %,
i.e. no pixel anywhere differs visibly), which is a stronger statement than the iter-41 `mae/pae` probe
could make. The fx prim/env publication (`findings/s2-fx-mode-prim-env-publication.md`) is therefore
*verified on to-color and glare*, and the whole rest of the suite is unchanged — the full run is
**13/14 PASS** with `w0` 0.90, `w2000` 0.96, `w8000` 1.14, `map` 0.32, `sun` 0.35, `tint` 0.44,
`particles` 1.13, `fx6000` 0.04, `pause` 0.74, `w6000` 0.05 (bad 0.0007 %).

## What `to-transparent` actually is, and why it is the odd one out

`FXMODE_TOTRANSPARENT` (`src/PR/tengine/geometry.h:52-57`) sets the combiner to
`RGB = COMBINED, A = (COMBINED − 0)·ENV + 0` — alpha becomes `TEXEL0.a · ENV.a` with `ENV.a = fx_color[3]
= 200/255` — and `CGeometry__DrawSection` then picks `G_RM_FOG_SHADE_A__RM_AA_ZB_XLU_SURF_ZUPD`
(`geometry.c:1388`), i.e. **alpha blending with depth UPDATE ON**. Forcing it on every section therefore
turns the entire level into a stack of several hundred depth-writing translucent layers, which is a state
the game never enters: a real `fx_mode` belongs to **one object** (`romstruc.c:8969/9100/9160/9212/9237`),
not to the world. `to-color` and `glare` keep opaque depth for everything except the forced combiner, which
is why they can be exact.

Localisation of the 1.0667 % (3277 px):

1. **It is the world path, not 2D.** `--mask s1,s2` reproduces the number *exactly*
   (`mae 1.31 / bad_pct 1.0667 %`, `diff_pct` differing only by the HUD that is now GBI). So no S10/S11/S12
   seam contributes.
2. **It is not the TEX_EDGE discard rule** — and this is where it differs from the `map` residual. The
   lever that moved `map` (`TUROK_NATIVE_EDGEREF`) is **byte-identical here at 0.0 and 0.5**
   (`mae 1.31 / 1.0667 % / 82.00` three times). For this scene's covering material the edge bit is not set
   at all (`fl=0x1431` = FOG|CLAMP_S|CLAMP_T|ALPHA_MASK|NO_MIP), so `u_edge == 0` and the lever is inert by
   construction — a *predicted* null, not a failed hypothesis.
3. **The residual is not a shading/materials term.** Two-arm pixel watch at the max-delta pixel `(201,263)`
   (frame 120): both arms paint it, and they agree on `prim=000000ff`, `env=f02828c8` (the forced
   `fx_color`), `fogMul=25600`, `fogOff=-25344`, `fogcol` and `cyc=1`; the native row is `cc=14`
   (`TGFX_CC_LIGHTED_TEXTURE_FX_TOTRANSPARENT`) with `rm=5` (`FOG_SHADE_A_XLU_SURF_ZUPD`) — the exact
   render mode `geometry.c:1388` selects. Depth programming cannot differ either: `apply_depth_state()`
   (`port/src/tgfx_gl.c:789-818`) is a verbatim copy of the reference's own `set_depth_mode`, and both
   arms' `rm` words carry `Z_CMP`.
4. **What does differ is which covering triangle owns the pixel.** The reference's paint comes from a
   **16-triangle** batch (view-z `816.65`); the native arm resolves it from mesh `M18` (**80 triangles**,
   covering triangles at view-z `852.98` and `819.14`). Under opaque depth the winner is unique and both
   arms agree (that is why every world scene is exact). Under depth-writing translucency the *set of layers
   that blend* is what the pixel is, so a single differing covering triangle anywhere in the stack changes
   the accumulated colour — which is also why the difference image is thin foliage silhouettes plus one
   64×95 patch, and why `mae` stays at 1.31 while 53 % of pixels differ by ≤10/255.

Recorded, not chased further this turn: chasing it means proving the two arms' *layer stacks* at one pixel
are the same set, which needs a per-draw stack dump on both arms (the native watch prints the covering
triangle but not the layer list; the GBI watch prints the painting batch but not what failed depth in
front of it).

## Consequence for P2 acceptance

**Not ticked.** The box asks for the three named `fx_mode` effects verified; two are now verified to
`bad_pct = 0.0000 %` and the third is measured at 1.0667 %. That is strictly more information than the
"unprovable" note it replaces, and it re-scopes the remaining work to one mode of one seam
(S2 world draw under depth-writing translucency) instead of "needs a scripted enemy death".

Two honest caveats, both measured:

- The failing arm is the **forced** scene, which is far more aggressive than any real usage (every section
  translucent vs one object). It is possible — not established — that a real single-object
  `FXMODE_TOTRANSPARENT` (enemy dissolve) is within the gate, because the rest of the world would stay
  opaque. Deciding that needs the live capture the lever was invented to avoid.
- `TUROK_KILLALL`'s vacuity (iter 94) is **unchanged**: it is about `fx_mode` never being *entered* by a
  health→0 death, which is a property of the game's state machine, not of the instrument.

## Evidence

- `tools/golden_ab.sh --mask all --no-build --bin /tmp/turok_ralph/turok` → `docs/gbi-free/ab/AB-REPORT.md`,
  14 rows, 13 PASS / 1 FAIL (table above).
- `tools/golden_ab.sh --mask s1,s2 --only fxtotrans` → `mae 1.31 bad_pct 1.0667 % diff_pct 52.4733`-ish
  (world-only reproduces the residual).
- `TUROK_NATIVE_EDGEREF=0.0` and `=0.5` → `mae 1.31 bad_pct 1.0667 max_delta 82.00 diff_pct 53.0560`
  both times, identical to the unforced run.
- `TUROK_GBI_WATCH=201,263 TUROK_GBI_WATCH_FRAME=120` (ref) `#1 flush tris=16 … z=816.649757334
  mat cc=020dd00001080108 cm=00f781fffef9e4f1 rm=c81041f8 prim=000000ff env=f02828c8 fogByte=60..87`
  vs `TUROK_NATIVE_WATCH=201,263 TUROK_NATIVE_WATCH_FRAME=120` (native) `#1 M18 cc=14 rm=5 prim=000000ff
  env=f02828c8 fl=00001431 z=0.996415` + `cover M18 … z=852.979592787` and `z=819.136107503`.
- Pixel values: reference `srgba(74,90,123)`, native `srgba(34,46,42)` — the reference sits on the fog
  colour side of the stack (fog colour `485878` = `(72,88,120)`), the native on the texel side, which is
  what "one fewer/more translucent layer" looks like.

## Patterns applied

- `30-architecture/patterns/a-probe-scene-must-first-be-shown-to-reach-the-state-it-names.md` — the lever
  existed, so the state is reachable; the missing step was *building the golden row*, not finding a scene.
- `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`
  — the two `fx` modes that agree are only meaningful because they *could* have differed: a forced mode
  changes both arms, so agreement is real evidence about the material path.
- `30-architecture/patterns/a-check-whose-threshold-is-orders-of-magnitude-from-its-value-is-unreachable-not-passing.md`
  (sibling): a scene that passes a metric is not thereby a seam that is done — hence no box ticked on 2 of 3.
