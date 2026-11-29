---
title: Both arms now watched at the same pixel — the `map` residual pixel sits at IDENTICAL depth in both, and only the owner's colour differs
status: landed, measured
date: 2026-11-29 (iter 66)
seams: S2 (native world), observation only — no rendering change
continues [findings/p1-aspect-x-parity.md](p1-aspect-x-parity.md) (iter 65), [findings/p1-map-residual-is-a-depth-tie-not-a-shade-defect.md](p1-map-residual-is-a-depth-tie-not-a-shade-defect.md) (iter 63)
---

# Both arms watched at the same pixel: the depth is equal, the colour is not

## What was missing

Every attribution instrument in the tree observes the **native** draw: the PIXEL-WATCH probe
(`pixwatch_draw`, `port/src/tgfx_gl.c:1594`) is called from `tgfx_draw_mesh_mvp` and
`tgfx_draw_dyn_mvp` only, so under `TUROK_NATIVE=0` — the Fast3D/GBI arm — it never fires. The
reference arm's answer to *"which draw painted this pixel, at what depth"* was therefore an
**inference from the final PNG**, while the native arm's answer was an **observation**. Three
successive hypotheses were refuted against that asymmetry (iter 63 depth tie
[findings/p1-map-residual-is-a-depth-tie-not-a-shade-defect.md](p1-map-residual-is-a-depth-tie-not-a-shade-defect.md),
iter 64 pre-projection [findings/p1-depth-parity-preprojection.md](p1-depth-parity-preprojection.md),
iter 65 aspect [findings/p1-aspect-x-parity.md](p1-aspect-x-parity.md)).

iter 65 named the fix: a GBI-arm pixel watch. It landed this iteration.

## What landed

`port/fast3d/gfx_opengl.cpp` `gfx_opengl_draw_triangles` — the GL backend of the interpreter, the
one function that runs for the Fast3D arm and never for the native arm — now optionally reads back
the watched pixel after each flush and logs, **only when the pixel's colour or depth changed**:

- the flush ordinal and the batch's triangle count, plus the live `GL_VIEWPORT`;
- for **each triangle of the batch whose screen-space coverage contains the pixel** (barycentric,
  `1e-3` slack for edges): the interpolated NDC `z`, the same value as a 24-bit depth code, and the
  three lambdas — the datum the native pre-projection is compared against;
- the pixel's colour *and* depth before/after.

`TUROK_GBI_WATCH="x,y"` (+ `_WATCH_FRAME`, default 200; `_WATCH_SIZE`, default 640x480). Gated by
env **and** frame; never armed in a normal run. Same shape and same rationale as `pixwatch_draw`.

## Measurement (one binary, EGL 640x480, warp 0 + `TUROK_FAKEINPUT=10`, frame 200, px `320,300`)

Reference arm, `TUROK_NATIVE=0` (`[gbiwatch]`, pasted as logged; `z` = the interpolated NDC z of the
covering triangle, `depth` = the depth-buffer value read back):

```
[gbiwatch] #0 flush tris=2   cover=1 t1[z=-1.000000000]            depth=1.000000000 -> (74,90,123,255)
[gbiwatch] #1 flush tris=36  cover=1 t22[z=707.618887979]          depth=0.995725811 -> (39,41,39,255)
[gbiwatch] #2 flush tris=7   cover=1 t2[z=671.009244541]           depth=0.995424926 -> (112,96,68,255)
[gbiwatch] #3 flush tris=46  cover=0                               depth=1.000000000 -> (112,96,68,255)
```

Native arm, `TUROK_NATIVE=all` (`[watch]`, existing probe, trimmed to the fields being compared):

```
[watch] #0 M97   cc=13 rm=9  ... z=1.000000 -> (74,90,123,255)
[watch] #1 M152  cc=12 rm=9  ... z=0.995726 -> (39,41,39,255)
[watch] #2 M101  cc=6  rm=8  ... z=0.995425 -> (62,52,36,255)
```

Read against each other:

| step | reference | native | same? |
|---|---|---|---|
| backdrop paint | `(74,90,123)` at `depth 1.0` | `(74,90,123)` at `z 1.0` | **yes** |
| second paint | `(39,41,39)` at `depth 0.995725811` | `(39,41,39)` at `z 0.995726` | **yes** |
| third paint (the owner) | `(112,96,68)` at `depth 0.995424926` | `(62,52,36)` at `z 0.995425` | **NO — colour only** |

And the probes agree with the captures they were watching — the two PNGs at `320,300` are
`srgba(112,96,68,1)` (reference) and `srgba(62,52,36,1)` (native), i.e. exactly the two values each
arm's probe reported as its owner's paint. The instrument is faithful to the frame, not a proxy.

Reference flush `#3` (46 tris, no coverage) drives `depth` back to `1.0` while leaving the colour
alone: that is the mid-frame z-clear in front of the viewmodel, and it is where the reference's
depth history for this pixel ends.

## What this settles, in both directions

- **The depth-tie mechanism does not apply at this pixel.** Both arms pass through the same three
  depth values to six digits (`1.0` → `0.9957258` → `0.9954249`), and *the third draw paints in both
  arms*. There is no `z`-comparison for a winner flip to lose: the owner wins in both arms and simply
  paints a different colour. iter 63's *observations* survive intact and are re-confirmed (the two
  candidate draws, the `0.995425` depth, `cc=6` = `G_CC_ROB_SELFILLUM_TEXTURE__G_CC_PASS2`,
  `src/PR/tengine/geometry.h:160`) — it is the mechanism inferred from them that this refutes.
- **So the residual at this pixel is in the owner's shade/texel sample.** The channel ratios are
  `62/112 = 0.554`, `52/96 = 0.542`, `36/68 = 0.529`: **not** one scalar multiply (which the
  iter-65 aspect work established would have to be uniform), so it is a different *sample*
  — a different texel/mip level, or a combiner term the native preset folds differently — not a
  uniform exposure/scale bug.
- Nothing about the `map` aggregate moved: `mae 0.92 / bad_pct 0.9775%`, unchanged, because this
  iteration added an observation, not a rendering change.

## The next step this names (and the reason it is next)

The GBI watch logs the *geometry*, but not the owner's **material** — so the two arms are now
comparable in the depth vocabulary and still not in the material vocabulary. The small follow-through
is to publish `combine`/`render`/`flags` and the resolved texture hash from `gfx_pc.cpp` just before
`gfx_rapi->draw_triangles` (`port/fast3d/gfx_pc.cpp:474`), so the GBI watch can print the owner in the
same `cc=/rm=/fl=/tex=(w x h h=…)` form the native probe already prints. Then the third-paint rows of
the two arms can be diffed field-for-field instead of by colour, which is the only way to decide
between "different texel/mip" and "different combiner constant" on `cc=6`.

Guard against the trap this iteration just escaped: **do not name a mechanism from one arm's
numbers again.** Both arms are now observable; every future claim about the `map` residual should be
stated as a difference between two logged rows.

## Lessons

1. **A one-sided instrument silently licenses one-sided conclusions.** Three hypotheses died not
   because the measurements were wrong but because the *reference* was never observed — only
   inferred from the final image. When a residual resists two rounds of attribution, the deficit is
   usually in the instrument's coverage, not in the hypotheses.
2. **Equal depth is a cheap, decisive control.** Before theorising about a winner flip, log both
   arms' depth at the pixel: the same value to six digits converts "the depth decides it" into "the
   paint differs", and it cost one readback per flush.
3. The interpolation used to reproduce the hardware's depth must be **perspective-correct**
   (`Σλ·z/w ÷ Σλ·1/w`); linear `Σλ·z` would have looked plausible and been wrong, which is exactly
   the class of error that made the earlier depth comparisons unusable.
