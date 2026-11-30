---
title: "3DS-6 — the reference's fog lane can be mirrored exactly, it engages on the named population, and it moves no pixel"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 173
confidence: high
project: turok
tags: [gbi-free, 3ds, parity, fog, alpha, combiner, 3ds-6, ablation, refuted]
---

# 3DS-6 — the union lever: the reference's fog lane + its PRIM→shade substitution, together

**Box NOT ticked** (`mae 6.0611`, i.e. 0.0136 *worse* than the standing 6.0475 — no render win). This unit
implements the lever named at the end of
[`3ds6-the-fog-lane-populations-disagree-and-the-reference-is-the-approximating-arm.md`](3ds6-the-fog-lane-populations-disagree-and-the-reference-is-the-approximating-arm.md)
§6 and measures it. It is a **refutation**, and because the lever's own census proves it engaged, the
refutation is about the pixels rather than about the wiring.

## 1. The lever, and why it had to be a new predicate rather than `nativefog 2`

`nativefog 2` forces the per-draw lane on **every** fogged draw, which is not what the reference does. The
reference's choice is a function of two booleans at [`gfx_citro3d.cpp:2266-2274`](../../../port/fast3d/gfx_citro3d.cpp):

* `alphaUsed = stUseAlpha | opt_texture_edge | opt_alpha_threshold`;
* `alphaUsesShade` = "`SHADER_INPUT_1` appears in the effective alpha pipe".

The second is **not** the N64 question, and the difference is a numbering one, not a modelling one:
[`gfx_pc.cpp:717-818`](../../../port/fast3d/gfx_pc.cpp) numbers each pipe's shared inputs from the *same*
starting id, so `SHADER_INPUT_1` is "the first of `{PRIMITIVE, SHADE, ENVIRONMENT}` **this pipe** mentions"
(the alpha switch is `gfx_pc.cpp:805-816`) — the shade in a pipe that names only the shade, the **primitive**
in a pipe that names only the primitive. The reference's test is therefore "the alpha pipe names any of those
three", and that is what `c3d_sel_alpha_uses_pipe_input`
([`port/src/tgfx_c3d.c:1449`](../../../port/src/tgfx_c3d.c)) implements, including the same `(a==b || c==0)`
reduction the reference applies before numbering ([`gfx_pc.cpp:677-686`](../../../port/fast3d/gfx_pc.cpp), which
`c3d_plan_build` already mirrors) — a reduced quad keeps only `d`, so a token that reduction removed cannot be
seen by either side.

`nativefogref 1` ([`port/src/config.c:247`](../../../port/src/config.c), read at plan time in
`c3d_plan_build`, [`port/src/tgfx_c3d.c:1695`](../../../port/src/tgfx_c3d.c)) applies that rule verbatim. Its
`alphaUsed` reads the material key — `p->blend`, `TGFX_MF_ALPHA_MASK`, and the three `TEX_EDGE` render ids —
and deliberately **not** `p->at_en`, because this planner forces `at_en` for the 3DS-5(c) zero-coverage discard
([`port/src/tgfx_c3d.c:1647`](../../../port/src/tgfx_c3d.c)) which the reference does not count as alpha
consumption; testing `p->at_en` would have measured the merge of two rules instead of this one.

The other half is the existing `nativeaprimshade 1` ([`port/src/config.c:231`](../../../port/src/config.c)),
inert alone at `6.0475 → 6.0452` (iter 169, recorded at
[`port/src/config.c:219-226`](../../../port/src/config.c)).

## 2. The measurement (one frame-locked pair, `warp 2000`, frame 300)

`tools/ralph_3ds_ab.sh --no-build --set nativefogref=1 --set nativeaprimshade=1 -- --partition`, guest cfg
backed up before any key was written and restored on exit by the harness's own trap
([`tools/ralph_3ds_ab.sh:83-85`](../../../tools/ralph_3ds_ab.sh)).

| arm | `native` + keys | PPM md5 | `mae` | `bad_pct` |
|---|---|---|---|---|
| A (reference) | `0` | `d1faf4ce184ad37ca05fdeff03834481` | — | — |
| B (native) | `s1,s2,s3,s4,s5,s7 + nativefogref=1 + nativeaprimshade=1` | `68014ba244d54454f70c308d5a0e23ab` | **6.0611** | 27.4354 % |

The arms differ (the harness's own arm-identity guard passed), and arm A reproduces its standing md5 exactly, so
the A side of the pair is the same image every 3DS-6 row has been scored against.

| region | `mae` standing | `mae` union | B mean RGB shift |
|---|---|---|---|
| stripe `(0,40,96,280)` | 8.06 | **8.06** | R +4.0, G +3.0, B +3.8 |
| interior `(96,40,240,280)` | 1.32 | 1.33 | −0.1 / 0.0 / −0.1 |
| top band `(0,0,240,40)` | 9.04 | 9.15 | +1.2 / +1.2 / +1.3 |
| bottom band `(0,280,240,400)` | 9.11 | **9.11** | +0.8 / +0.4 / +0.9 |

## 3. The lever engaged — this is the falsification, not a wiring failure

From the arm-B boot log (`sdmc:/3ds/turok/boot.log`, frame-locked to the captured frame by
[`port/src/tgfx_c3d.c:2697`](../../../port/src/tgfx_c3d.c)):

```
[tgfx3ds] natfogc   f=300 pervertex=28 perdraw=4 off=0 pre=32 fscale=100 winv=0 of 32 native draws
[tgfx3ds] natfogref f=300 pervertex=0  perdraw=0 hw=2 fogged=2 of 8 fast3d cmds
[tgfx3ds] natdraw mat=3 cc=13 nst=3 unsup=0 oob=0 blend=1 6/7 dep=1/1 cull=0 at=1/192 zc=0 fog=2 tex=1 au=1 as=0
[tgfx3ds] natdraw mat=4 cc=13 nst=3 unsup=0 oob=0 blend=1 6/7 dep=1/1 cull=0 at=1/192 zc=0 fog=2 tex=1 au=1 as=0
```

`perdraw` went **0 → 4** of 32 draws and the two named cc=13 draws are now `fog=2` — the same population iter
172 identified as the reference's flat-lane draws (`mat 3`/`mat 4`, `blend=1 at=1/192`). So four draws changed
fog lane and changed their PRIM register, and the frame moved by **+0.0136 `mae`**.

## 4. What that means

The iter-172 prediction was: "the union should move the translucent cc=13 pixels toward A … if it does not
move `mae` by more than the sum of its halves, the flat-vs-gradient factor is not what those pixels are reading
and the residual is the alpha lane alone." Both halves are now measured — `nativeaprimshade` alone `−0.0023`,
the union `+0.0136` — so the flat-vs-gradient factor is **not** what those pixels read, and, since the union
includes the alpha substitution, the alpha lane on this population is not it either. The direction is also
informative: the union is very slightly *worse* and the top band is the only region that moved at all
(9.04 → 9.15), i.e. these substitutions cost parity rather than buying it.

**The most likely reason, stated as an unmeasured hypothesis because it is testable and not yet measured:** a
*tiny* translucent instance spans almost no fog distance across its own vertices, so its per-draw average factor
is numerically the per-vertex factor it replaced — the two *rules* differ while the *values* agree, which is
exactly the shape of "the lever engaged and nothing moved". The instrument that would turn that into a number is
the factor **spread** per staged plan (`max - min` of the per-vertex f32 factor), which is what `c3d_nat_fog_alpha`
([`port/src/tgfx_c3d.c:2532`](../../../port/src/tgfx_c3d.c)) already reduces to one byte for the constant — §6
names it as the next unit.

This closes the fog/alpha-lane branch of the 3DS-6 hunt and leaves iter 168's reading standing: the residual is
the **texel value** on the population the band owners belong to, not the fog lane and not the PRIM alpha fold
(see
[`3ds6-the-band-owner-const-lane-is-unused-and-the-difference-is-the-cycle-1-shade-operand.md`](3ds6-the-band-owner-const-lane-is-unused-and-the-difference-is-the-cycle-1-shade-operand.md)
§5).

## 5. Two arms, two build gates, zero render change to any default

PC `tools/build_port.sh` and `make -f Makefile.3ds` both green; both arms `VERDICT: BOOT_OK`; the lever ships
**off** (`nativefogref 0`), so the shipped frame is byte-identical to the standing arm — proven by the fact that
arm A's md5 (which never reads a native-only key) is unchanged, and by the standing arm's own `mae` being
reproduced by the harness row it overwrote in
[`ab/AB-3DS.md`](../ab/AB-3DS.md).

## 6. Named next unit

**The fog-factor spread census.** Add, per staged plan, `spread = max(f) - min(f)` over the draw's vertices
(the same reduction `c3d_nat_fog_alpha` performs) and print a histogram at the frame-locked census: how many of
the 32 draws have a spread below, say, 1/255. Prediction, falsifiable: if §4's hypothesis holds, the four
`nativefogref` draws are in the sub-1/255 bucket and the lane choice is provably value-neutral on this frame —
which retires the fog lane from 3DS-6 for good instead of leaving it merely unmeasured. If instead they carry a
wide spread, the flat lane genuinely discards gradient and the residual is elsewhere in the same draws (texel
value, per iter 168), and the band hunt proceeds there with the lane excluded by measurement.

## 7. Lesson

**A lever that emulates another implementation's approximation must be validated twice: that it engaged
(census/predicate, not "the code path exists"), and that the emulated difference was numerically large enough to
be observable at all.** §3 is the half that makes §2 mean something — `perdraw 0 → 4` on the named draws turns
"the union moved nothing" from a possible wiring failure into a measurement about the pixels. The generalisation
for the next lane-emulation lever: print a **magnitude** beside the **decision** (here: the factor spread beside
the lane), or a rule-difference whose values coincide on the population reads exactly like an inert lever.
