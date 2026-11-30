---
title: "3DS-6 — the band owners' stage-constant VALUE is equal on every half either arm reads; the reference's register is never read at all, so iter 178's last value lever is retired"
type: finding
status: active
created: 2026-12-03
updated: 2026-12-03
source: ralph
iteration: 179
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, tev, stage-constant, instrument]
---

# 3DS-6 — the stage constant's VALUE is not the residual, and the reference does not even read it

**Box NOT ticked.** Device parity is untouched this iteration — no boot, no render change, no new default:
`mae 6.0475` / `bad_pct 27.3875 %` at `warp 2000`, frame 300, arm B `native s1,s2,s3,s4,s5,s7`
([`docs/gbi-free/ab/AB-3DS.md:12`](../ab/AB-3DS.md)). What this iteration did is execute the unit iter 178
named (the folded constant's **value**, not which register it comes from). It retires that lever and, in
doing so, corrects one premise inside the question.

## 1. The question, exactly as iter 178 left it

iter 177 compared, per operand, **which of the 16 N64 selectors' value arrives and how it is delivered**
([`findings/3ds6-the-combiner-rule-sets-deliver-the-same-value-and-the-tool-modelled-the-wrong-chain.md`](3ds6-the-combiner-rule-sets-deliver-the-same-value-and-the-tool-modelled-the-wrong-chain.md) §3).
It never compared the **number** in the one register both arms can fold into — PICA's single per-stage
TEV constant. Within iter 176's two-file bound
([`findings/3ds6-the-mask-is-not-the-mechanism-the-same-material-key-realises-at-0-95-on-gl.md`](3ds6-the-mask-is-not-the-mechanism-the-same-material-key-realises-at-0-95-on-gl.md) §2)
that was the last *value* lever, so it was the named NEXT.

## 2. The join, computed offline (one tool, no boot)

`tools/cc_const_compare.py --const-values` now folds both implementations' constant words from the same
material and prints them side by side. Sources, transcribed:

* native `c3d_stage_const` ([`port/src/tgfx_c3d.c:1965`](../../../port/src/tgfx_c3d.c)) → `c3d_const_abgr`
  ([`port/src/tgfx_c3d.c:1948`](../../../port/src/tgfx_c3d.c)), RGB half from the RGB pipe's constant class,
  alpha half from the alpha pipe's, and a pipe that names **no** constant fills its half from the *other*
  pipe's class (the `cv` fallback, [`port/src/tgfx_c3d.c:1984`](../../../port/src/tgfx_c3d.c)) — else the
  word is the white `0xFFFFFFFF` ([`port/src/tgfx_c3d.c:1982`](../../../port/src/tgfx_c3d.c)).
* reference `stageConst` ([`port/fast3d/gfx_citro3d.cpp:2325`](../../../port/fast3d/gfx_citro3d.cpp)) → the
  recorded `cRgbSrc`/`cASrc` for that stage
  ([`port/fast3d/gfx_citro3d.cpp:2331`](../../../port/fast3d/gfx_citro3d.cpp)), folded from vertex 0 of the
  batch — for a PRIMITIVE/ENVIRONMENT lane that is the per-draw RDP register itself. `recConst` only runs
  for a shader `tevSrc` flags as needing the constant register
  ([`port/fast3d/gfx_citro3d.cpp:661`](../../../port/fast3d/gfx_citro3d.cpp),
  [`port/fast3d/gfx_citro3d.cpp:714`](../../../port/fast3d/gfx_citro3d.cpp)), so a pipe that does not read
  the register keeps `0xFF` and the fold leaves it **white**
  ([`port/fast3d/gfx_citro3d.cpp:2356`](../../../port/fast3d/gfx_citro3d.cpp)).

Recorded material = the four largest-residual band owners' own dump, `mat prim=000000ff env=ffffffff
fog=000000 fa=-1` ([`findings/3ds6-the-light-set-is-refuted-and-the-cc13-plan-is-correct.md`](3ds6-the-light-set-is-refuted-and-the-cc13-plan-is-correct.md)
§2). Verbatim run: [`ab/iter179-const-value-join.md`](../ab/iter179-const-value-join.md).

```
=== const-register VALUE join — cc=13  G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_NONE ===
  material  prim=000000ff  env=ffffffff
  cyc0  native=ff000000  reference=ffffffff  [READ-HALF SAME]  const sources native rgb=- alpha=['PRIMITIVE'] / reference rgb=- alpha=-  UNUSED half differs: rgb
  cyc1  native=ffffffff  reference=ffffffff  [READ-HALF SAME]  const sources native rgb=- alpha=- / reference rgb=- alpha=-
VALUE SUMMARY: every READ half of every stage constant is bit-identical; only unread halves differ
```

## 3. What that says — and the premise it corrects

1. **No read half differs.** The native word's alpha half is `0xff`, i.e. the primitive's own alpha — the
   same number the reference multiplies in, except the reference delivers it through the **interpolated
   primary sample**, not the constant register. So the two arms read the *same value* from *different
   mechanisms*, which is exactly the `EQUIV(flat)` class iter 177 established for this lane
   ([`findings/3ds6-the-combiner-rule-sets-deliver-the-same-value-and-the-tool-modelled-the-wrong-chain.md`](3ds6-the-combiner-rule-sets-deliver-the-same-value-and-the-tool-modelled-the-wrong-chain.md) §3).
2. **The only differing word halves are halves neither arm reads** — the native arm fills st0's unused RGB
   half from the alpha pipe's class (`0x000000` for a black prim), the reference leaves white. An unread
   half cannot reach a pixel, so this is not a residual candidate; it is recorded so the *next* reader does
   not rediscover the two words differ and call it a defect.
3. **The premise iter 178 wrote down is wrong in a way worth keeping:** the reference does not "load a
   value for the same stage" — on this combiner it records **no constant source at all** (`rgb=- alpha=-`).
   A question phrased as "compare what each arm loads" implies both load; asking it precisely showed that
   `c3d_stage_const` is a **native-only lane**, so its correctness is a question about the native fold
   alone, and the reference's only role is to say what value must arrive (the per-draw register, which it
   delivers by interpolation).
4. **The provenance of the register is not a gap either.** Native folds `mat.prim`, which is captured at
   the display list's own emit sites — `s_turokSecPrim` is written by the `gDPSetPrimColor` wrappers and
   copied into the material ([`src/PR/tengine/geometry.c:761`](../../../src/PR/tengine/geometry.c)) — and
   the reference folds `rdp.prim_color` from that same emitted command. Same register, captured on the way
   out instead of read on the way in.

**Consequence for 3DS-6.** With this, `tgfx_c3d.c` has no *rule* difference (iter 177), no *chain* difference
and no *constant-value* difference (this iteration) left for the band owners. What remains inside iter 176's
two-file bound is **state programming and submission**: which chain is selected per draw, the stage count,
the per-draw prim/env **register writes**, and replay ordering. That is the population the next unit must
measure, and it is measurable on the device without touching either rule set.

## 4. Instrument note (honesty about the tool, not a fix)

`--const-values` models the reference's fold with the **native** classification's token list for the
value table (`_const_ops`), and separately asks the reference's own operand decode which halves it reads
(`_ref_const_token`). That split is deliberate — the two arms classify the same token into different
delivery classes, and modelling the reference's read-set off the native one is precisely the iter-177
defect that made a rule comparison report a defect in the rules. The tool prints both source lists so the
two questions stay separate.

## 5. Playbook

**"A 'value' question can be the wrong shape: check that BOTH implementations read the thing before
comparing what they put in it."** The named NEXT said "the value the reference actually loads for the same
stage". The reference loads nothing there — its constant register is written white and never read, and the
value arrives through another mechanism. Asking "does A's number equal B's number" would have produced a
difference (`ff000000` vs `ffffffff`) that reads like a residual and is entirely unreachable. Split the
question into *which halves are read* (per arm) and *what those halves contain*; only then is a difference
a candidate.

## 6. NEXT (named, and it is a device unit)

Per-draw **register-write census** on the device: for the four largest-residual materials, print the
`prim`/`env` actually written by `c3d_mat_apply` for the draw ordinal, beside the interpolation the
reference uses, and the TEV stage count + which of the three chains the draw would take. This is the
"state programming and submission" half that §3 leaves open, and it needs no rule change — one boot,
`renderstub 0`, `warp 2000`, frame 300, arm B `native s1,s2,s3,s4,s5,s7`, compared against the standing
`md5 B 9a9100fa` for inertness.
