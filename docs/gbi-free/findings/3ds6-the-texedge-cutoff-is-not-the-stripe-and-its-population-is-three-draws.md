---
title: "3DS-6 — the texedge alpha cutoff is now a number, and its population (3 of 32 draws, 72 px) refutes it as the stripe's residual"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 160
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, alpha-test, texedge, population, metric]
---

# 3DS-6 — the cutoff is numeric; the population kills the hypothesis it was aimed at

**Box NOT ticked** (device parity `mae 6.0475` / `bad_pct 27.3875 %`). One seam change landed, one named
hypothesis refuted with numbers, one new lead opened from an image rather than from a table.

This iteration's **first unit** named a falsifiable pair: *give the native plan a numeric texedge threshold and set it to `0xC0`;
if the stripe's `mae` does not fall, the mechanism is refuted.* It did not fall. It did not move at all.

## 1. The change: `at_ref` stopped being a copy of the enable bit

`C3dMatPlan` carried `at_en` **and** `at_ref`, both effectively booleans: `at_ref` was set to `1` whenever
any test was wanted and `c3d_mat_apply` then issued `C3D_AlphaTest(true, GPU_GREATER, 0)`
([`port/src/tgfx_c3d.c:1580`](../../../port/src/tgfx_c3d.c#L1580) before this turn). So **every** coverage
rule the native arm applied was "discard `alpha == 0`".

The arm it is measured against does not do that. Fast3D's 3DS backend branches on exactly the two facts
this planner already has ([`port/fast3d/gfx_citro3d.cpp:2425`](../../../port/fast3d/gfx_citro3d.cpp#L2425),
[`:2431`](../../../port/fast3d/gfx_citro3d.cpp#L2431)):

```c
cmd->alphaTest = prg->cc.opt_texture_edge || prg->cc.opt_alpha_threshold;
cmd->alphaRef  = prg->cc.opt_texture_edge ? 0xC0 : 0x08;
```

`0xC0` is not a tuning constant: it is this project's HW-confirmed foliage anti-rim fix (CLAUDE.md §10,
"3DS FOLIAGE BLUE RIM" — the bilinear faded-alpha edge is tinted toward an ENV/PRIM constant by the
combiner, and the N64's coverage AA hid it; a hard test at a low ref reveals it). The native plan can now
express it, 1:1 with the reference:

| plan input | threshold | why |
|---|---|---|
| `TGFX_RM_*_TEX_EDGE` / `_TEX_EDGE_NODEPTH` (`opt_texture_edge`) | `0xC0` | the reference's own value |
| `TGFX_MF_ALPHA_MASK` (`opt_alpha_threshold`) | `0x08` | the reference's, and `8.0/256` in the GL arm ([`port/src/tgfx_gl.c:497`](../../../port/src/tgfx_gl.c#L497)) |
| `zero_cov` (3DS-5c, no coverage at all) | `0x00` | `discard alpha == 0`, as before |
| none | test off | |

`at_en` is now only the ENABLE, `at_ref` only the THRESHOLD, and the dedup keys on both
(`s_st.aten`/`s_st.atref`, [`port/src/tgfx_c3d.c:1977`](../../../port/src/tgfx_c3d.c#L1977)) — the shadow
field for the second one already existed and was unused, which is the shape of a field that was meant to
carry a value and was never given one.

**Why keep it even though it wins nothing measurable here:** on real hardware this rule *is* the foliage
fix, and a native path that replaces Fast3D for those draws has to carry it or the blue rim comes back on
the console — a class Mandarine's HLE blend cannot show (`docs/gbi-free/HW_ORACLE.md`). What the device
pair below establishes is the *other* half: the change does not disturb parity.

## 2. The measurement: 72 pixels of 96 000, all in the top band

`tools/ralph_3ds_ab.sh --no-build --mask s1,s2,s3,s4,s5,s7` (new row in
[`docs/gbi-free/ab/AB-3DS.md`](../ab/AB-3DS.md)):

| | before | after |
|---|---|---|
| arm A md5 (reference) | `d1faf4ce…` | `d1faf4ce…` (unchanged, as it must be) |
| arm B md5 (native) | `fea50491…` | **`9a9100fa…`** |
| frame `mae` | 6.0475 | **6.0475** |
| `bad_pct` | 27.3927 % | **27.3875 %** |
| pixels differing A→B | — | **72 of 96 000**, max channel Δ 31 |
| of those | — | 36 closer to A, 34 further, 2 equal; `Σ|err|` 2345 → 2351 |

The change is **not inert** (the arm md5 moved) and it is **not a win** (`Σ|err|` over the changed pixels
goes *up* by 6 out of 2345). Every changed pixel is at capture row ≤ 50 — the top band — and the region
partition the first unit built is unmoved to two decimals on **both** pairs:

| region | px | mae (before) | mae (after) | eq% | bad% |
|---|---|---|---|---|---|
| stripe `0,40,96,280` | 23 040 | 8.06 | **8.06** | 4.7 | 41.48 |
| interior `96,40,240,280` | 34 560 | 1.32 | **1.32** | 58.7 | 2.83 |
| top band `0,0,240,40` | 9 600 | 9.04 | **9.04** | 0.3 | 45.33 |
| bottom band `0,280,240,400` | 28 800 | 9.11 | **9.11** | 0.8 | 39.60 |

## 3. Why it was never going to work: the population

The refutation is not "the lever moved nothing" (a lever can be inert because it was never taken). It is a
counted population, printed by a new per-frame line
([`port/src/tgfx_c3d.c`](../../../port/src/tgfx_c3d.c), `natatc`, cleared at the frame boundary with every
other census counter):

```
[tgfx3ds] natatc f=300 cut=3 zc=1 mask=0 off=28 of 32 native draws
```

**Three of thirty-two** native draws in the captured frame carry the texedge cutoff; one carries the
zero-coverage discard; twenty-eight have no alpha test at all. The class the hypothesis named covers 72
pixels. The residual it was supposed to explain covers 23 040. A rule cannot own a residual 320× larger
than its own coverage — and that comparison only became available because the cutoff was made *countable*
by §1, which is the general reason to convert a boolean into the quantity it stands for even when the first
A/B is flat.

Corroborating, from the same boot: `bandc band=23 of 32` — 23 of the 32 staged draws reach the edge band,
and the `bandd` owner lines that were printed for it are all `at=0/0` (mats 6, 7, 10, 11, 12, 14, 15, 17,
`cc=12`/`cc=13`). The band's owners do not have a coverage rule; they are opaque.

**Retired:** the first unit's §4 — "the native texedge alpha test discards at 0 where the reference discards at
`0xC0`, so the native arm blends in the semi-transparent leaf body" — as the explanation of the stripe.
(The code-level divergence was real and is now fixed; the mechanistic claim about the residual is dead.)

## 4. A numerical correction to the first unit's §2

The partition table in the first unit's §2 carried the `mae` of a **different rect** for two of its four rows: the
stripe row (`y 40..280`, n = 23 040) quoted 8.01, which is the `y 60..280` row's value (n = 21 120), and the
top-band row (`y<40`, n = 9 600) quoted 8.50, which is the `y<60` row's value (n = 14 400). Measured on the
same pair with the rects as written: **8.06** and **9.04**. The error shares the first unit derived from those
rows move by <1 % (stripe 32.0 % → 32.2 %, top band 15.0 % → 15.5 %) so no conclusion changes — but the
project's own rule is that a number must name the switch it came from, and here two numbers named a rect
they were not measured over. The rects themselves are fine; only the column was transposed.

## 5. The lead the image gives, which the tables did not

`--region` cannot show *what* the top band is, so the pair was looked at. In capture-relative crops the
upper-left of both arms is the **same** scene — the same trunks, branches and silhouette edges, at the same
pixel positions — with a large tonal difference: A's haze is blue-grey, B's is yellow-green, and B's foliage
is markedly brighter and more saturated. That is not displacement (the first unit's §1 already
refuted it) and not detail loss (its §3.1). It is a **colour** difference on geometry the two arms agree about.

The important structural fact that makes this a seam question rather than a shading question: **the sky is
not in the mask.** Arm B is `native s1,s2,s3,s4,s5,s7`; the sky seam is unmasked, so the sky is drawn by the
*same Fast3D code* in both arms. A sky that differs by `mae 9.04` with `eq 0.3 %` therefore cannot be a
native-vs-Fast3D shading difference in the sky draw itself. Only three things can produce it:

1. **shared per-object C3D state** — the native planner and the Fast3D arm share the texture cache by
   content hash, and the native path re-asserts wrap / filters / LOD ceiling **per draw** precisely because
   those are properties of the shared `C3D_Tex` object
   ([`port/src/tgfx_c3d.c`](../../../port/src/tgfx_c3d.c), `C3dMatPlan.wrap_s` block). The Fast3D arm
   establishes the same properties at *create* time. A native draw that changes them therefore hands the
   Fast3D arm a texture whose sampling state it never asked for;
2. **translucent composite** — the sky is `CLD_SURF`-style blended, so a different world behind it changes
   the composite without changing the sky draw (this one is *content*, not a defect);
3. **draw-list order** — a native draw inserted where the reference had none changes what is behind a
   translucent surface.

(1) and (2)/(3) are separated by one measurement: dump, per texture object, the filter/wrap/maxLevel the
Fast3D arm *believes* it set at create time and the value in the object when its first draw runs. If they
disagree, it is (1) and the fix is the same dedup discipline the native path already applies — the Fast3D
arm must re-assert per-object sampling state per draw (or the native path must restore it), which is the
documented "a lever written at create time is overwritten per draw" defect class (CLAUDE.md §10).

## 6. Rules this iteration re-confirms

* **A falsifiable pair must be run even when you expect the other branch.** The pair was run; the
  interesting branch was the negative one, and it is what turned a plausible mechanism into a counted
  refutation in the same turn.
* **Convert a boolean into the quantity it stands for before measuring its effect.** `at_ref` could only be
  0 or 1, so "how many draws does this rule cover" was unaskable. One field later, the answer (3 of 32) is
  what refutes the hypothesis — the instrument and the lever were the same edit.
* **A lever that changes the render is not the same as a lever that changes the residual.** The arm md5
  moved and `mae` did not: always report both, or a 72-pixel change reads as either "no effect" or "the fix"
  depending on which one you quote.
* **A number in a table must name the rect it was measured over.** A transposed `mae` column survived a
  review pass because the *conclusion* it supported was right; the conclusion being right is not evidence
  that the number was.

## 7. Next unit (named, one boot pair)

The top band's **unmasked** content differs, which no native shading rule can explain. Measure the shared
`C3D_Tex` state at the moment a Fast3D draw first binds a texture a native draw touched this frame: print
`(filter, wrap_s, wrap_t, maxLevel)` from the object beside the value the Fast3D arm set at create time, for
the sky's own texture. One boot (arm B only, `debug 1`). If they disagree, that is the seam: make the
per-object sampling state per-draw on **both** arms (the native path already does), and the prediction is
that the top band's `mae` falls while the interior stays identical — a clean binary either way.
