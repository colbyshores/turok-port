---
title: "3DS-6 — the fog's PLACEMENT is not the residual's owner: the reference-shaped texel mix is measurably worse in both forms"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 140
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, fog, metric, ablation]
---

# 3DS-6 — the fog's placement is not the residual's owner

**Box NOT ticked.** Device parity is still `mae 6.05`. This iteration (a) answers both questions
`docs/gbi-free/findings/3ds6-the-fog-stage-carries-six-luma-of-the-band.md` §5 left open **from the boot log
rather than from a new frame statistic**, and (b) turns its first survivor — "name what the fog mixes toward"
— into an arm, then refutes the arm. The reference's fog is placed differently from ours, and matching the
reference's placement is **measurably worse in every form tried**. The fog stays where it is; the residual's
next owner is the bright cells that carry no fog stage at all.

## 1. Two of iter 139 §5's questions answered by one census line

`bandd` now carries the fog stage's index, its frozen constant and the gate's two live bits
(`port/src/tgfx_c3d.c:2827`), printed for the band's owners:

```
[tgfx3ds] bandd #0 mat=1 cc=12 nst=3 fog=1 fsi=2 fc=000000 fg=1 fd=1 blend=0 6/7 at=0/0 dep=1/1 …
[tgfx3ds] bandd #2 mat=3 cc=13 nst=3 fog=1 fsi=2 fc=000000 fg=1 fd=1 blend=1 6/7 at=1/1 dep=1/1 …
```

* **`fc=000000`** — what the fog mixes toward on every one of the eight band owners sampled at frame 60 is
  **black**, i.e. at that point in the level the operator is a darkening by `(1-f)`, not a lift toward a grey.
  (The lift iter 139 measured is real, so the colour is *not* black at the capture frame — Turok's fog colour
  follows the region. That is exactly why the census now prints it per draw instead of once.)
* **`fg=1 fd=1`** — the gate agrees with the interpreter on all eight: `G_FOG` is set **and** the render mode's
  blend alpha / P source is FOG, so `c3d_mat_wants_fog`'s OR (`port/src/tgfx_c3d.c:1788`) is not
  over-applying anywhere in this frame. iter 139 §5 item 2 is retired as a *cause* (it stays a latent risk for
  a future render mode, which is what the line is for).

`natfogc` gained the arm's population (`pre=`), so "the arm moved no pixel" can be told from "the arm was
never taken": `[tgfx3ds] natfogc f=60 pervertex=60 perdraw=0 off=0 pre=0 of 60 native draws` on the shipped
plan, `pre=60` with the arm.

## 2. The arm: put the fog where the reference puts it

The reference mixes the fog into the **texel**, before the combiner, and hands that value to the combiner as
its TEXEL0 input: `texel = vec4(mix(texel.rgb, vFog.rgb, vFog.a), texel.a)` —
`port/fast3d/gfx_opengl.cpp:530-537`. This planner appends the fog **after** the combiner
(`c3d_plan_fog`, `port/src/tgfx_c3d.c:1313`). For any combiner that post-multiplies the texel the two differ
by `f · C · (1 - shade)`, which is a mix toward a constant whose magnitude depends on the per-vertex shade —
the *shape* iter 139 §2 measured. So the placement was not a coincidence but a candidate.

`turok.cfg nativefogpre 1` (`port/src/config.c:139`, parsed at `port/src/config.c:450`, saved at
`port/src/config.c:527`) takes the arm: `c3d_plan_fog_first` (`port/src/tgfx_c3d.c:1364`) moves the fog stage
next to the texel and rewrites the later stages' TEXEL0 sources to PREVIOUS, so the chain carries the fogged
texel exactly where the reference does.

**Neutrality first.** With `nativefogpre 0` the device capture is `cmp`-identical to the iter-130/139 native
arm every number in this family was taken from (`/tmp/iter140_def.ppm` `md5 fea50491…` = `/tmp/iter139_def.ppm`
= `/tmp/iter130_B.ppm`). The lever and the census moved no pixel.

## 3. The measurement — the arm loses, in both forms

Frame-locked capture, `warp 2000`, `capture_frame 300`, mask `s1,s2,s3,s4,s5,s7`, `nativemip 0`, scored by
`tools/ppm_ab.py` against `/tmp/iter130_A.ppm` (the Fast3D reference).

| arm | whole frame `mae` | `bad_pct` | band `0,0,39,400` `mae` | rest `39,0,240,400` `mae` | frame luma sd (ref 14.63) |
|---|---|---|---|---|---|
| shipped (fog appended) `/tmp/iter130_B.ppm` | **6.0475** | 27.39 % | **10.77** | **5.13** | 12.94 |
| pre, fog stage at index 0 `/tmp/iter140_pre.ppm` | 9.3738 | 40.18 % | 10.15 | 9.22 | 15.55 |
| pre, fog after the texel stage `/tmp/iter140_pre2.ppm` | 9.3590 | 40.11 % | 10.15 | 9.21 | 15.55 |

**Two forms, because the first was diagnosed and fixed.** Moving the fog to index 0 rewrites the TEXEL0
operand of *every* later stage, which destroys a stage that reads TEXEL0 and TEXEL1 together — the
TRILERP / MULTIBIT texel lerp, which `cc=12` (the band's largest owner) is built on. The second form inserts
the fog immediately **after** the first stage that consumes a texel, leaving that stage's two-texture blend
intact. It changed 0.02 of `mae`: the trilinear collapse was **not** what moved the number, so the placement
itself is the loss.

Residual conditioned on the reference's luma, whole frame:

| A luma | n | resid shipped | resid pre (after texel stage) |
|---|---|---|---|
| 0–24 | 642 | +5.70 | +5.63 |
| 25–49 | 19 752 | +8.18 | +7.28 |
| 50–74 | 56 539 | **+0.64** | **−6.58** |
| 75–99 | 18 468 | −3.77 | −4.90 |
| 100–124 | 491 | −24.89 | −25.03 |
| 125+ | 108 | −44.19 | −44.19 |

The arm darkens everything above the mid tone by ~5-7 and leaves the bright cells exactly where they were
(−25.03 / −44.19, identical to the shipped arm's −24.89 / −44.19). **The band's remaining error is the same
number under both placements**, which is the strongest single fact here: the bright end of the residual is
untouched by anything the fog stage does, in either position.

## 4. What this retires, and what it leaves

**Retired:** the fog's *placement* as an explanation of the band. Both reference-shaped forms are worse than
the shipped one, and the shipped one's appended position is therefore the closer approximation of the two —
an empirical answer, not a preference. Also retired: the gate over-application hypothesis (§1, `fg=1 fd=1`
on all eight owners) and, from iter 139, the per-draw channel (`perdraw=0`).

**Left, and now the only survivor with a number attached:** the bright cells — bottom-right
`192-216,288-312` and `216-240,288-312`, 23-32 % darker in the native arm, and the right-edge surface at
`72-96,360-384`, 29 % darker (`3ds6-the-residual-is-a-contrast-loss-in-the-viewmodel-band.md` §3). Those
cells carry **no fog stage** (iter 139 §2 fact 1, unchanged here) and their residual did not move by a single
unit under either fog placement. They are 3-D surfaces drawn by a native seam whose combiner post-multiplies
by the shade — the same class the fog arm was aimed at, but the deficit is *insufficient* light, not excess
fog. That points at the *shade* itself (the vertex-stage lighting / the shade-alpha fold) rather than at any
frame- or section-level constant, and it is where the next iteration should spend its boot.

**One honest caveat.** The pre arm being uniformly darker above mid-tone is the signature of *more* effective
fog, and this finding cannot separate "the reference does not fog these draws at all" from "our factor is too
large": the native gate matches the interpreter's bits, but there is no *reference-side* per-draw fog census on
this backend to match draw-for-draw. What is settled is the placement question that was asked.

## Applies to

* **A structural difference from the reference is a hypothesis, not a fix — even when you can quote the
  reference line.** The reference mixes fog into the texel (`gfx_opengl.cpp:530-537`); ours mixes it after the
  combiner; every term says the two must differ by `f·C·(1-shade)`. Matching the reference was still worse
  (6.05 → 9.36). Quote the reference, then *measure the arm* before believing the derivation — a shared term
  elsewhere in the chain (a factor, a colour, a gate) can dominate what the derivation isolates.
* **When a rewrite collapses a two-input stage, fix the rewrite and re-measure; if the number does not move,
  the rewrite was not the cause.** Here the TEXEL0→PREVIOUS remap destroyed TRILERP's texel1 term and cost
  nothing measurable — which is what told us the fog's *position* (not the remap) was the loss.
* **Print the population of the thing you are about to blame, in the same line as the thing itself.** `pre=`
  next to `pervertex`/`perdraw`, and `fc`/`fg`/`fd` on the owner line, cost one boot and retired two of iter
  139's five open questions before any ablation ran.
