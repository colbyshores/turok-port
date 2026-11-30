---
title: "3DS-6 — the combiner rule sets do not disagree on any value the band owners read: the tool was modelling the wrong TEV chain"
type: finding
status: accepted
created: 2026-11-30
updated: 2026-11-30
source: session
iteration: 177
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, combiner, tev, 3ds-6, instrument-defect]
---

# 3DS-6 — the combiner rule sets do not disagree on any value the band owners read

iter 176 bounded the device residual (`mae 6.0475`) to two files and named this instrument as the
next unit: extend `tools/cc_const_compare.py` from the folded constant word to the full per-stage
selector decode. Doing that found that **the tool's reference model was wrong**, and the correction
turns the question from "which rule is broken" into "no rule is broken, so look elsewhere".

- Artifact (both runs, verbatim): [`ab/iter177-cc-operand-decode.md`](../ab/iter177-cc-operand-decode.md)
- Tool: [`tools/cc_const_compare.py`](../../../tools/cc_const_compare.py) — offline, no device, no build.

## 1. The defect in the instrument: the reference has three TEV chains, not one

The first version of the tool compared the native plan against the reference's `env` chain only,
assuming `buildTev`'s first pass is what a world draw runs. That assumption is false and the source
says so: `buildTev` builds **three** chains — `env`, `envC`, `envS`
([`gfx_citro3d.cpp:827`](../../../port/fast3d/gfx_citro3d.cpp) `:833`, `:836`, `:839`) — and the
per-draw selector picks one ([`gfx_citro3d.cpp:2164`](../../../port/fast3d/gfx_citro3d.cpp) `:2164`
`o2 = (usesI2 && o1 != 0xff) ? o1 + n : -1`, then `:2170` `chainSel = 0`, and `:2184-2206`).

The selection is a **code fact** for a given combiner, because `cyc1UsesI2` is derived from the
combiner alone ([`gfx_citro3d.cpp:879`](../../../port/fast3d/gfx_citro3d.cpp) `:879-886`):

| combiner | references `SHADER_INPUT_2` | cycle-1 references it | chains it can pick |
|---|---|---|---|
| `cc=12` `G_CC_TRILERP` / `G_CC_MODULATERGB2` | yes (`SHADE`) | **yes** (cycle-1 rgb `c2`, cycle-1 alpha `d`) | `envS` (INPUT_2 varies) **or** `envC` (flat) — **never `env`** |
| `cc=13` `G_CC_ROB_LIGHTED_TEXTURE` / `G_CC_FXMODE_NONE` | no | no | `env` |

So for the dominant world combiner the reference never runs the chain the first tool version assumed.
The three `*** DIFFER` rows it printed (`cc=12` cycle-1 rgb and alpha, `cc=13` cycle-0 alpha) were
artifacts of that: under `envS`/`envC` those operands deliver exactly what the native plan delivers.
**A rule comparison that models the wrong chain reports a defect in the rules where the defect was in
the model** — and this is the second time in this phase that an instrument's own premise, not the
renderer, was the thing to fix (cf. iter 148's crossed capture axes).

## 2. What the corrected tool compares, and why per-operand

A constant word cannot distinguish "both arms read `SHADE`" from "both arms read `SHADE`, one through
the interpolated slot and one through a folded register". The tool now decodes, for every one of the
≤3 source operands of every stage of both cycles and both pipes, a **(token, delivery)** pair:

- **token** — which of the 16 N64 selectors' *value* arrives (`SHADE`, `LOD_FRACTION`, `PRIMITIVE`, …);
- **delivery** — how it arrives: `texel0` / `texel1` / `primary` (the one PICA-interpolated vertex
  colour) / `prev` (the previous TEV stage) / `const` (the single per-stage constant register).

Verdict vocabulary (tool `verdict()`): `SAME`, `EQUIV(flat)` (same token, flat register vs
interpolated slot, and the token is a per-draw RDP register so the two carry the same number),
`EQUIV(flat batch)` (same token, and `envC` is *only* reached when `batchVaries(INPUT_2)` is false, so
a vertex-0 fold equals the per-vertex slot), `COLLAPSED`, `NEUTRAL(t,t,f)`, `DIFF`.

## 3. The one token-level difference, and why it cannot reach a pixel here

On the recorded population the only operand where the two rule sets deliver **different selectors** is
`cc=12` cycle 0's lerp factor (`LOD_FRACTION`, the `c` operand of `G_CC_TRILERP`, in **both** pipes):

- the native planner does not classify `LOD_FRACTION` — `c3d_cls_rgb`'s `default:` returns
  `C3D_S_UNSUP` ([`tgfx_c3d.c:1189`](../../../port/src/tgfx_c3d.c) `:1189`) and the plan's `default:` arm
  draws **the shade** instead ([`tgfx_c3d.c:1365`](../../../port/src/tgfx_c3d.c) `:1365-1368`);
- the reference delivers `LOD_FRACTION`'s own value: 255 (`1.0`) unless `G_TL_LOD` is set
  ([`gfx_pc.cpp:2318`](../../../port/fast3d/gfx_pc.cpp) `:2318-2333`), folded from vertex 0 on `envS`.
  Unlit, the native "shade" is the vertex colour `cn`, not white
  ([`tgfx_native.v.pica:205`](../../../port/fast3d/shaders/tgfx_native.v.pica) `:205` — `mul r4, inv255, incn`).

Two independent recorded facts neutralise it on the band owners:

1. **The collapse.** `TGFX_MF_TEX1` is clear on those materials — `ownmat 10 cc=12 fl=00000005 …`
   ([`docs/gbi-free/findings/3ds6-the-bands-owners-sample-at-most-one-texel-per-pixel.md:45`](3ds6-the-bands-owners-sample-at-most-one-texel-per-pixel.md))
   and `TGFX_MF_TEX1` is bit 13 ([`turok_gfx.h:251`](../../../port/include/turok_gfx.h) `:251`) — so the
   native plan maps `C3D_S_TEX1 -> GPU_TEXTURE0` ([`tgfx_c3d.c:1347`](../../../port/src/tgfx_c3d.c) `:1347`)
   and the GL twin does the same (`tgfx_gl.c:476`). `INTERPOLATE(t, t, f) == t` for *any* `f`, so the
   factor operand is **NEUTRAL(t,t,f)**. The tool prints exactly that.
2. **`cc=13`'s `PRIMITIVE`-in-alpha** is the same token on both arms, differing only in delivery
   (`const` vs `primary`); `prim_color` is a per-draw register, so the two are numerically equal.
   That is the null iter 173 measured with `nativeaprimshade 1` (+0.0136 mae, no effect) — now derived
   instead of observed.

**Verdict: for `cc=12` and `cc=13` the two rule sets deliver the same value to every operand that can
reach a pixel on the recorded population.** Combined with iter 176's two-file bound, the 3DS-6 residual
is **not** a combiner-rule difference in either `tgfx_c3d.c`'s planner or `gfx_citro3d.cpp`'s TEV
builder. What remains in those two files is *state programming and submission* — which chain is
selected per draw, the prim/env register values, stage count, and replay ordering.

## 4. The instrument is not inert (the contrast run)

`--have-tex1 1` gives the same combiner a real second tile. The `DIFF(sub)` on cycle 0's factor
reappears (`ab/iter177-cc-operand-decode.md` §2), and `COLLAPSED` becomes `SAME`. So the tool
distinguishes "the rules differ" from "the rules differ *and it shows*", and the pass above is a
property of the material class, not of the comparison being vacuous.

## 5. A second, smaller instrument defect this exposed

`c3d_plan.unsupported` is incremented **only** on a constant-register collision
([`tgfx_c3d.c:1596`](../../../port/src/tgfx_c3d.c) `:1596`, `if (s->const_collide) p->unsupported++`),
**not** on the `C3D_S_UNSUP -> shade` substitution. Every recorded `natdraw … unsup=0` line therefore
says "no constant collided", not "no operand was substituted" — and `LOD_FRACTION` *is* substituted on
the dominant world combiner. The field's name invites the opposite reading; it is left unchanged here
so recorded artifacts stay comparable, and named as a defect rather than quietly redefined.

## 6. Structural note: no other combiner in this family needs the question re-asked

`cc=12` reaches the shade through the *second* numbered input (`LOD_FRACTION` is numbered first, from
cycle 0), which is what makes `cyc1UsesI2` true. Any combiner whose first-appearing token is `SHADE`
(e.g. `cc=13`) never reaches `envS`/`envC` at all. So the instrumentation defect in §1 was confined to
the two-tile/TRILERP family, which is also the family `docs/gbi-free/findings/blend-derived-fog-gate-and-trilerp-collapse.md`
predicted it would be.

## References

- `docs/gbi-free/ab/iter177-cc-operand-decode.md` — the two runs, verbatim.
- `docs/gbi-free/ab/AB-3DS.md` — the device frame-locked A/B the residual is quoted from.
- `docs/gbi-free/findings/3ds6-the-mask-is-not-the-mechanism-the-same-material-key-realises-at-0-95-on-gl.md` — iter 176, the two-file bound.
- `docs/gbi-free/findings/blend-derived-fog-gate-and-trilerp-collapse.md` — the TEXEL1 collapse this rests on.
- `docs/gbi-free/findings/3ds6-the-bands-owners-sample-at-most-one-texel-per-pixel.md` — the `ownmat` line with `fl=00000005`.
- `docs/gbi-free/findings/3ds6-the-reference-fog-lane-can-be-mirrored-and-it-moves-no-pixel.md` — the `nativeaprimshade` null §3 now derives.
