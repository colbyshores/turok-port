---
title: "P2 — to-transparent was failing on the ALPHA COMPARE (section flag vs emitted OTHERMODE word), not on the blend or the covering triangle"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
iteration: 99
confidence: high
project: turok
tags: [finding, gbi-free, p2, fx-mode, alpha-compare, alpha-mask, coverage, parity, alpha-0-depth-writer]
---
# P2 — `to-transparent` was failing on the alpha compare, not on the blend

## Result

`fxtotrans` is **fixed and the parity half of P2 is closed**: 1.31 mae / 1.0667 % bad (FAIL) →
**0.92 mae / 0.0000 % bad / 18.00 max_delta (PASS)**, with the whole oracle suite at
**14/14 PASS** (`docs/gbi-free/ab/AB-REPORT.md`, same binary `/tmp/turok_w99/turok`, `--mask all`).

The fix is four lines in `src/PR/tengine/geometry.c` and it changes **nothing** outside an `fx_mode`
object: the native material's `TGFX_MF_ALPHA_MASK` flag is now derived from the alpha-compare word the
display list has **actually emitted**, not from the `MATERIAL_MASK` section flag.

## Retraction (inference, not observation)

Iter 97 concluded, from two one-pixel watches, that "what differs is **which covering triangle owns
the pixel** (ref: a 16-triangle batch at view-z `816.65`; native: `M18`, 80 triangles at `852.98` /
`819.14`)" and scoped the remaining work to "the blend stack of a depth-writing translucent scene".

**That inference is wrong and is retracted.** The covering triangle is the *same triangle in both
arms*: the native mesh `M17` contains index `t5` with view-z `816.649757334`, barycentrics
`0.0499/0.7486/0.2015`, `uv = 0.955827,0.260493` and NDC `(-0.4216,0.0540)(-0.3676,-0.1551)
(-0.3676,0.0770)` — identical to the reference's row to every printed digit. What differed was never
*which* triangle covered the pixel; it was whether that triangle's fragment **survived to write
anything at all**.

## The instrument that settled it (permanent, `TUROK_NATIVE_WATCH_ALL=1`)

`pixwatch_draw` only fires when the watched pixel *changes*, so it can answer "who painted last" but
not "who ever covered it" — and the interesting case here is a draw that changes **nothing**. The new
cover-all arm (`port/src/tgfx_gl.c`, armed separately so the default trace is untouched) runs
`pixwatch_cover` for **every** mesh drawn on the watch frame and prints one `[coverall]` line with the
material key next to it. The union over the frame is the pixel's candidate stack, in draw order:

```
[coverall] M17 cc=14 rm=5 fl=00000431 amask=1 edge=0 ref=0.000 dst=1,1,1,0,0
[watch]   cover M17 t5 k=clip n=16 z=816.649757334 ... uv=0.955827,0.260493
```

`M17` covers the pixel at the reference's exact depth, is submitted (the CLIFF fan, `n=16`), and yet
leaves **no colour and no depth** — while the reference's copy of the same triangle writes
`depth=0.996400595` with the colour unchanged (an alpha-0-ish layer that occludes everything behind
it: exactly the `XLU_SURF_ZUPD` semantic). A fragment that is submitted, covers, and leaves no trace
was **discarded**, and there are only two discard rules: the edge rule and the alpha threshold. Here
`edge=0`, `amask=1`.

## Root cause

`TGFX_MF_ALPHA_MASK` was set from `matFlags & MATERIAL_MASK` (`geometry.c:864` before this turn). But
the `< 8/256` discard Fast3D performs does not come from a section flag — it comes from
`gDPSetAlphaCompare(G_AC_THRESHOLD)`, an OTHERMODE word the DL emits at exactly **one** site
(`geometry.c:1389`, inside the `fx_mode == FXMODE_NONE` masked branch) and resets to `G_AC_NONE` at
the end of such a section (`geometry.c:1527`). Under any `fx_mode` (dissolve / glare / to-color) that
branch is **never taken**, so no threshold is emitted and the reference rasterises fragments with
`c.a < 8/256` — under `Z_UPD` they still write depth, so they still block the layers behind them. The
native arm discarded them, so the layer behind (`M18`, view-z `819.14`) painted where the reference's
pixel stayed on the backdrop/fog colour. That is the entire 1.07 % residual, in both its parts: thin
foliage silhouettes *and* the 64×95 patch are the same "one layer too few".

## The fix

`geometry.c` — a port-gated `static int s_dl_ac_thresh`, written at the two emission sites
(`= 1` where `G_AC_THRESHOLD` is emitted, `= 0` where `G_AC_NONE` is), and read by
`turokMaterialFromSection` in place of the section flag:

```c
if (s_dl_ac_thresh)
    flags |= TGFX_MF_ALPHA_MASK;
```

This is *state*, not a heuristic: it is the same word the interpreter is holding when it replays the
same section, including the sticky part (the threshold emission is inside a `SetRenderMode` cache-hit
`if`, so a re-used render mode does not re-emit and the state must persist — a tracker reproduces that
for free). In normal play (`fx_mode == NONE`) the two expressions coincide on every section, which is
why the rest of the suite is untouched: `w0` 0.91 / 0.0000 % before and after, `w2000` 0.95, `w8000`
1.14, `map` 0.32, `particles` 1.13, `fx6000` 0.04.

## Why this is a real defect and not a forced-scene artifact

Iter 97's caveat was that the forced scene turns *every* section translucent, "a state the game never
enters". That caveat does not apply to this cause: a **single-object** `FXMODE_TOTRANSPARENT` dissolve
goes through the same `CGameObjectInstance__PreDraw` → `fx_mode != NONE` path, so an enemy's
alpha-masked sections would hit exactly this divergence — the native renderer would punch holes in a
dissolving object where the N64 kept a depth-writing transparent layer. The forced scene only made it
*measurable*, which is what the lever was built for.

## Evidence

- `tools/golden_ab.sh --mask all --no-build --bin /tmp/turok_w99/turok` → 15 rows, **15 PASS**
  (`fxtotrans` 0.92 / 0.0000 % / 18.00; was 1.31 / 1.0667 % / 82).
- `TUROK_NATIVE=all TUROK_WARP=0 TUROK_FXFORCE=1 TUROK_NATIVE_WATCH=201,263
  TUROK_NATIVE_WATCH_FRAME=120 TUROK_NATIVE_WATCH_ALL=1` → the `[coverall] M17 … amask=1` block above.
- Before the fix the same command's `[watch]` trace painted `(34,46,42)` from `M18` at
  `z=0.996415`; after the fix `M17` still leaves the colour alone but now writes the depth, and no
  `M18` paint appears — the reference's `(74,90,123)` survives.

## Patterns applied

- `30-architecture/patterns/a-probe-scene-must-first-be-shown-to-reach-the-state-it-names.md` — the
  forced scene is a *state builder*, and this turn is the payoff: an unreachable-by-play state, made
  reachable by a lever, produced a defect that real play can also reach.
- `30-architecture/patterns/a-check-whose-threshold-is-orders-of-magnitude-from-its-value-is-unreachable-not-passing.md`
  (sibling, inverted): a scene *failing* by 1.07 % was treated as "a blend-stack property of a
  saturated state" for two iterations — the residual was a single boolean.
- New, worth generalising: **when one arm of an A/B is *missing a fragment* and the other is not,
  instrument "who COVERED the pixel", not "who PAINTED it"** — a painter-only probe cannot see a draw
  whose correct behaviour is to change nothing (an alpha-0 depth writer is the canonical case, and
  N64 translucent modes are full of them).
