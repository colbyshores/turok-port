---
title: "3DS-6 — the reference's TEV chain choice is real, is per-batch, and cannot reach the band owners; and `unsup=0` never meant 'nothing was substituted'"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 178
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, tev, census, instrument-defect]
---

# 3DS-6 — the chain choice is real and unreachable; the substitution count was missing

**Box NOT ticked.** Device parity is still `mae 6.0475` / `bad_pct 27.3875 %`, reproduced bit-for-bit
this iteration (`md5 A d1faf4ce…`, `md5 B 9a9100fa…` — the census fields are proven inert by md5, not by
inspection). This iteration executes iter 177's named NEXT and returns **two retirements and one
instrument repair**.

## 1. What was added (measurement only)

* `natdraw … sub=%d` — a NEW counter, `c3d_plan.subst`, incremented in `c3d_plan_stage`'s `default:`
  arm, i.e. exactly where an unnamed selector is drawn as the shade
  ([`tgfx_c3d.c:1330`](../../../port/src/tgfx_c3d.c) region, planner comment, `C3dTevStage.substituted`).
* `natdraw … ref=%d` — which of the reference's three TEV chains the SAME combiner would select for
  THIS draw's batch: `0` = `env`, `1` = `envC`, `2` = `envS`
  ([`c3d_ref_chain`](../../../port/src/tgfx_c3d.c)), computed at staging time where the batch exists
  and frozen onto the retained material (`C3dNatMat.ref_chain`), because the plan is per-material and
  has no chain choice to record.
* `natdraw` now also names the first six `cc=12` draws — the other band-owner class
  ([`docs/gbi-free/findings/3ds6-the-bands-owners-sample-at-most-one-texel-per-pixel.md:45`](3ds6-the-bands-owners-sample-at-most-one-texel-per-pixel.md))
  — beside the three first draws and the six `cc=13` draws it already named.

Boot readings verbatim: [`ab/iter178-refchain-census.md`](../ab/iter178-refchain-census.md).

## 2. Retired: "the native arm's missing chain SELECTION is the band's state defect"

`it 177` established that the two implementations' combiner RULE SETS agree on every operand the band
owners read, which left "state programming and submission — which chain is selected per draw, the
prim/env register values, stage count, replay ordering" as the surface. The first item is now measured
and closed:

| draw class | `ref` | what the reference does | what the native arm does | value difference |
|---|---|---|---|---|
| `cc=12` mats 1, 2, 8 | **1** (`envC`) | folds cycle-1 INPUT_2 to a CONSTANT | shade → `GPU_PRIMARY_COLOR` (interpolated) | **none**: `envC` is only reachable when the lane is constant across the batch, and interpolating a constant *is* the constant |
| `cc=12` mats 5, 6, 7, 9, 10 | **2** (`envS`) | cycle-1 INPUT_2 → PRIMARY | shade → `GPU_PRIMARY_COLOR` | **none**: same delivery |
| `cc=13` mats 3, 4, 12, 13, 29, 30, 31 | **0** (`env`) | no cycle-1 INPUT_2 at all | — | chain choice does not exist for them |

Two facts, both new:

1. **The chain is per-BATCH, not per-material.** In one frame the same `cc=12` combiner realizes through
   `envC` on three batches and `envS` on five. The reference therefore has a per-draw state variable
   the native planner structurally cannot express. That is a real asymmetry — and it is the one the
   `md5`-identical frame above rules out as a *pixel* cause, because both chains deliver the same
   value by construction (the `i2Varies` test that selects `envC` is the same test that makes folding
   lossless; [gfx_citro3d.cpp:2165](../../../port/fast3d/gfx_citro3d.cpp) `i2Varies` →
   [`:2170`](../../../port/fast3d/gfx_citro3d.cpp) `chainSel`).
2. **The four largest residuals in the per-material table are in the class that has no chain at all.**
   mats 29/30/31 (iter 151: mat 29 = `25.59`) are `cc=13`, `ref=0`. Whatever the band is, it is not a
   chain-selection difference, including on the draws that hurt most.

What remains of iter 176's state surface for those draws is therefore **prim/env register VALUES,
stage count and replay ordering** — `ref` removes "which chain" from that list rather than emptying it.

## 3. Repaired: `unsup=0` never meant "no operand was substituted"

iter 177 recorded this as an instrument defect and deliberately left `unsupported` alone so recorded
artifacts stay comparable. The count now exists beside it, and the population is unambiguous:

| | `unsup` | `sub` |
|---|---|---|
| `cc=12` (every sampled draw) | **0** | **1** |
| `cc=13` (every sampled draw) | 0 | 0 |

Every band-owner `cc=12` draw substitutes exactly one operand — `LOD_FRACTION`, which `c3d_cls_rgb`'s
`default:` cannot name ([`tgfx_c3d.c:1189`](../../../port/src/tgfx_c3d.c)) — and every recorded artifact
from iter 151 to iter 177 read that draw as `unsup=0`. The substitution is *benign here* (iter 177: with
`TGFX_MF_TEX1` clear the native plan collapses `TEXEL1`→`TEXTURE0`, so `INTERPOLATE(t,t,f) == t` for any
`f`), but "benign" and "absent" were indistinguishable, which is the defect. `unsup` keeps its old
meaning on purpose: no recorded number changes meaning retroactively.

**A second defect, found by this iteration's own instrument, and kept because it is the lesson:** the
first cut declared `c3d_ref_chain`'s second parameter as a cycle COUNT (`ncyc < 2`) and passed the
planner's FLAG (`s_cycle_2cyc`, 0/1), so the guard fired on every draw and the field read `ref=0`. The
tell was not visible in the field — a `0` is a legal reading — it took printing the value AT THE POINT
OF COMPUTATION beside the raw selector row and the plan's stage count
(`refstage … ref=0 n=24 ncyc=2 sz=772` + `selr row=2,1,13,1,2,1,0,1,0,31,4,31,7,7,7,4`): a row that
contains `SHADE` plus three stages that are two cycles plus fog leaves the guard as the only possible
source. Two boots.

## 4. What this changes, and the next unit

* **Retired:** "the missing `env/envC/envS` chain selection is the state defect." It is real, it is
  per-batch, and it is value-neutral on this population.
* **Retired:** "the largest residuals (mats 29–31) might be a chain difference." They are `ref=0`.
* **Sharpened:** the remaining state surface for the band owners is **stage count, the prim/env folded
  VALUES in the constant register, and replay ordering** — plus the submission-side question iter 176
  could not test off-hardware (mixed per-draw PICA state/frame).
* **NEXT (named, one unit, offline first):** `c3d_stage_const`'s folded constant versus the value the
  reference actually loads for the SAME stage, for the four largest-residual materials. iter 177's
  operand decode compared *which register* each operand reads; it never compared the register's
  **value** for `cc=13`'s `PRIMITIVE`/`ENVIRONMENT` lanes against the interpreter's `prim_color` /
  `env_color` at the same draw. That is a pure offline join — boot log `mat prim=… env=…` (already
  printed by the per-stage dump) against the interpreter's `[gbref]`/`ownmat` prim/env for the same
  ordinal — and it is the last *value* lever left in the two-file space.

## 5. Rules this iteration re-confirms

* **A census field must be printed at the point where it is computed at least once.** A field that
  reads `0` cannot be told from a field whose guard fired; instrumenting the instrument cost two boots
  and would have cost another iteration of wrong conclusions if the reading had been trusted.
* **`md5` on the device pair is the inertness proof.** The frame that carried the two new fields is
  bit-identical to the committed baseline, so `mae 6.0475` after the change is the same number and not
  a new measurement of a changed build.
* **A per-draw difference between two implementations is not evidence until the VALUE side is checked.**
  The chain is chosen per batch and differs per batch, which looks exactly like a state bug; the reason
  it cannot be one is a property of the predicate that chooses it, not of the code that prints it.
