---
title: "3DS-6 — the two fog-lane populations finally read side by side: they disagree on exactly the translucent cc=13 draws, and the REFERENCE is the approximating arm"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 172
confidence: high
project: turok
tags: [gbi-free, 3ds, parity, fog, combiner, alpha, 3ds-6, census, reference-approximation]
---

# 3DS-6 — the fog-lane populations, both arms, same frame

**Box NOT ticked** (`mae 6.0475` unchanged — no render change). This unit instantiates the premise
[`3ds6-the-fog-stage-is-required-in-every-region-and-the-interior-is-native-after-all.md`](3ds6-the-fog-stage-is-required-in-every-region-and-the-interior-is-native-after-all.md)
and [`ab/AB-3DS.md`](../ab/AB-3DS.md) both left unmeasured: `natfogref` (what the **reference** chooses for
its fog factor's channel) had only ever been read on arm B, where the reference is left with the eight cmds
the native mask does not claim — i.e. **never on the world**. The histogram is now readable on arm A, and the
first side-by-side reading says the two gates disagree, that the disagreement is *localised*, and that the
native arm is the faithful side of it.

## 1. Why the datum did not exist: the line was inside a native-only early return

`natfogref` was printed from `c3d_census_report` ([`port/src/tgfx_c3d.c:3804`](../../../port/src/tgfx_c3d.c)),
whose first statement is `if (!s_cen.draws) return;`. Arm A (`native 0`) stages **no** native draw, so the
report returned before printing and the reference's own split was unreachable on the one arm where it
describes the whole frame. The line moved to its own function, `c3d_fogref_report`
([`port/src/tgfx_c3d.c:3792`](../../../port/src/tgfx_c3d.c)), called from the **frame boundary**
(`tgfx_c3d_native_frame_reset`) *before* the guarded report, so it prints on either arm. The counters are
untouched and still zeroed from the same place, so `natfogc`/`natfogref` still describe one frame.

A second, per-draw line was needed because a count cannot name *which* predicate differs: `[gbreffog]`
([`port/fast3d/gfx_citro3d.cpp:2406`](../../../port/fast3d/gfx_citro3d.cpp), capped at 24 lines/frame under
`debug 1`) prints, per **fogged** reference draw, the lane (`V` per-vertex / `D` per-draw / `H` hardware
FogLut) beside the decision's own inputs — `au` = the reference's `alphaUsed`
(`stUseAlpha | opt_texture_edge | opt_alpha_threshold`), `ash` = its `alphaUsesShade` — and the combiner id.
The native side gained the same two predicates on its existing `natdraw` line (`au=`, `as=`), computed by the
native gate's own helpers (`c3d_plan_alpha_consumed`, `c3d_sel_alpha_uses_shade`/`c3d_sel_rgb_uses_shade_alpha`),
so the two arms now name the same fact.

## 2. The measurement (one frame-locked pair, `warp 2000`, frame 300)

Guest cfg copied before any arm was set and restored byte-for-byte after (`md5 2f7c616b…`, verified after both
arms). Both captures reproduce their standing md5s — the arm-identity check, and the inertness proof for two
debug-only lines:

| arm | `native` | PPM md5 | `natfogref` at f=300 | `natfogc` at f=300 |
|---|---|---|---|---|
| A (reference) | `0` | `d1faf4ce184ad37ca05fdeff03834481` | **pervertex=12 perdraw=3 hw=2 fogged=15 of 23 fast3d cmds** | — (no native draws) |
| B (native) | `s1,s2,s3,s4,s5,s7` | `9a9100fa63e0bcd313c47465b5ca1a13` | hw=2 fogged=2 of 8 fast3d cmds | **pervertex=32 perdraw=0 off=0 pre=32 of 32 native draws** |

Read the pair, not either column: on the **same** frame the reference fogs **3 of its 15 world draws
per-draw (20 %)**, while the native planner takes the per-draw branch **0 times in 32 draws**. The 8 cmds arm
B leaves to the reference carry the same `hw=2` as arm A's, so the non-world remainder is consistent and the
difference is entirely in the claimed population.

## 3. What the three draws are

`[gbreffog]` names them, and the native arm's own census names the counterpart draws in the same frame:

```
[gbreffog] #2  id=d000d00001080108 lane=D au=1 ash=1 bl=1 te=1 th=1      ← reference: per-draw fog
[gbreffog] #3  id=d000d00001080108 lane=D au=1 ash=1 bl=1 te=1 th=1
[gbreffog] #1  id=1000020d0000818a lane=V au=0 ash=1 bl=0 te=0 th=0      ← reference: per-vertex fog
[gbreffog] #11 id=d000d00001080108 lane=V au=0 ash=1 bl=0 te=0 th=0      ← same combiner, opaque instance

[tgfx3ds] natdraw mat=3 cc=13 nst=3 blend=1 6/7 dep=1/1 cull=0 at=1/192 zc=0 fog=1 tex=1 au=1 as=0
[tgfx3ds] natdraw mat=4 cc=13 nst=3 blend=1 6/7 dep=1/1 cull=0 at=1/192 zc=0 fog=1 tex=1 au=1 as=0
```

`id=d000d00001080108` decodes per `gfx_cc.h`'s 4-bit packing (rgb abcd, then alpha abcd, cyc0 in the low 32
bits): cycle 0 = `TEXEL0, 0, INPUT_1, 0` on **both** pipes, cycle 1 = `COMBINED` pass-through — i.e. exactly
`G_CC_ROB_LIGHTED_TEXTURE`, the native arm's **`cc=13`**. And #11 is the same combiner on an **opaque** draw
(`au=0`), which both arms fog per-vertex.

So the population is not "translucent draws" in general either: it is the translucent instances of one
combiner — native `mat 3`/`mat 4`, `blend=1 at=1/192`.

## 4. Why the gates disagree — the reference's `alphaUsesShade` fires on a PRIMITIVE token

The two predicates are *not* the same predicate, and the difference is already documented in
[`3ds6-the-band-owner-const-lane-is-unused-and-the-difference-is-the-cycle-1-shade-operand.md`](3ds6-the-band-owner-const-lane-is-unused-and-the-difference-is-the-cycle-1-shade-operand.md)
§3.2: [`gfx_pc.cpp:808-814`](../../../port/fast3d/gfx_pc.cpp) numbers each pipe's inputs **separately**, so
`SHADER_INPUT_1` is the **shade** in the rgb pipe and the **primitive** in the alpha pipe, while `tevSrc`
([`gfx_citro3d.cpp:662-668`](../../../port/fast3d/gfx_citro3d.cpp)) is pipe-agnostic and returns
`GPU_PRIMARY_COLOR` for both.

* the reference's `alphaUsesShade` is the literal test "`SHADER_INPUT_1` appears in the effective alpha pipe"
  ([`gfx_citro3d.cpp:2266-2274`](../../../port/fast3d/gfx_citro3d.cpp)) → **true** for cc=13, whose alpha pipe
  is `TEXEL0, 0, PRIMITIVE, 0`;
* the native `as` tests the N64 token itself (`G_ACMUX_SHADE` / `G_CCMUX_SHADE_ALPHA`) → **false** for the same
  combiner.

With `alphaUsed` true on both sides (`blend=1`), the reference therefore routes these draws to the **per-draw**
lane — one flat factor for the whole draw — where the native arm keeps the per-vertex gradient, *and* its alpha
pipe multiplies by the interpolated **shade** alpha where the N64 multiplies by **PRIM.a**. (A second
reference-only wrinkle, visible in `[gbreffog]`: an `au=1 ash=1` draw can still land on `H`, the f24 FogLut,
when its chain has no fog stage — a stage-budget fallback the native arm does not take. Two such draws exist
in both arms' remainder, so it is not a divergence.)

**Direction of the defect: the native arm is the faithful side of both substitutions.** Its per-vertex factor
preserves the distance gradient the N64 interpolates, and its alpha is `TEXEL0.a × PRIM.a` as authored. The
reference's per-draw lane on this population is a *documented approximation* of its own one-interpolant TEV
model, not the target.

## 5. Where that leaves the residual (host-side, from the stored captures)

Re-reading the standing pair with the fog stage **ablated** (`C = /tmp/iter162_fog0.ppm`, B with `nativefog 0`)
prices the fog family over each named region (`tools/ppm_ab.py … --cond-max 0 C --partition`):

| region | `mae` (A vs B) | fogged share | `mae` on the fog-**inert** subset | n |
|---|---|---|---|---|
| stripe | 8.06 | 61.6 % | 4.11 | 2152 |
| interior | 1.32 | 45.3 % | **0.00 (100.0 % bit-identical, maxΔ 2)** | 18890 |
| top band | 9.04 | 86.3 % | 6.37 | 146 |
| bottom band | 9.11 | 76.4 % | 18.99 (7.7 % of the band) | 2222 |

Every region's residual is dominated by its **fogged** population, and the interior's fog-inert population is
bit-exact. That is consistent with §4 — but read it with its own bound: the interior is the region the unmasked
`s6` sky occupies, and the sky is drawn by *the reference in both arms*, so the bit-exact subset bounds the
fog-inert interior rather than proving the native world is exact there. The honest statement is the one the
census supports: **the fog lane is the residual's owner family, and the two arms' lanes differ on a named,
enumerable population.**

## 6. Named next unit

A parity-maximising lever that emulates the reference's approximation **on both substitutions at once**, since
each half alone was measured and neither can move the other's population:

| lever | substitution | measured |
|---|---|---|
| `nativeaprimshade 1` | cc=13 alpha `PRIM` → interpolated shade | inert alone: `mae 6.0475 → 6.0452` (iter 169) |
| (new) per-draw fog on that same population | per-vertex factor → the draw's average | untested |

The prediction is directional and large: the union should move the translucent cc=13 pixels toward A and the
rest of the frame should be **byte-identical** to the standing arm, so the pair is falsifiable without a
population mask. If it does not move `mae` by more than the sum of its halves, the flat-vs-gradient factor is
not what those pixels are reading and the residual is the alpha lane alone.

## 7. Process notes

- Two build gates before any device run (PC `tools/build_port.sh`, `make -f Makefile.3ds`), two device boots,
  `VERDICT: BOOT_OK` each, both captures reproducing their standing md5s.
- `[gbreffog]` is capped at 24 lines/frame but prints on **every** debug frame (the record path, not the
  frame-locked report), so a debug boot's `boot.log` grows to ~5.4 k lines at frame 300 in both arms. Render-inert
  (proven by the md5s), but it is I/O on a console whose boot.log is open/close-per-line — if a later unit needs
  the volume back, gate it on `turokGfxRenderFrame() == capture_frame` the way the census report already is.
- Guest cfg restored byte-for-byte after each arm; `md5 2f7c616b…` verified against the pre-run copy, not
  assumed.

## 8. Lesson

**An instrument behind a "this arm produced nothing" early return is an instrument that cannot measure the
one case where the other arm is the whole frame.** `natfogref` existed for eleven iterations and was only ever
read on the arm where the population it describes is the leftovers; moving one call out of
`if (!s_draws) return;` turned an assumption ("the two gates agree") into a measurement ("20 % vs 0 %, on these
draws, for this reason"). The second reusable half: when two arms' *counts* disagree, print the **predicates**
each arm's decision is a function of, on the same line as the decision — a named predicate pair
(`au`/`ash` vs `au`/`as`) located a divergence that four iterations of population arithmetic had not.
