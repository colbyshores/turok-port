---
title: "3DS-6 — the 1-px scanline refutes the '16 px displaced peak', and the residual is an alpha-tested-foliage band around a bit-identical interior"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 160
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, scanline, error-budget, alpha-test, metric]
---

# 3DS-6 — the scanline refutes the displacement; the residual is one alpha-tested band

**Box NOT ticked.** Device parity is still `mae 6.0475` / `bad_pct 27.3927 %` (arm B
`native s1,s2,s3,s4,s5,s7`, `warp 2000`, `capture_frame 300`). This iteration is **measurement-only**:
it changes no render behaviour (the only edited file is `tools/ppm_ab.py`), so the 3DS binary is inert by
construction — there is no device pair to md5 because no device code changed.

It does four things:

1. **Runs the unit iter 159 named** — the 1-px scanline at `y = 303` — and it **refutes** the "16.7 px
   displaced peak." Best 1-D shift is `dx = 0` on the named row; the whole-rect `--shift` agrees for both
   regions. The "displacement" was an artifact of the 5×5 box mean over a region whose *lower* rows differ.
2. **Replaces the error-mass claim.** "The mass of the frame is the world" is true only as a denominator
   74 % of the frame *is* the world rect. Partitioned by the bad-pixel map, the frame splits into a **large
   bit-identical interior** (`mae 0.839`, 64 % fully identical — already PASS) and **edge bands** that carry
   the residual.
3. **Kills the frame-wide "blur/filter" reading.** Inside the interior, `sdB/sdA` is 0.93–1.05 — no detail
   loss. The earlier 0.80–0.93 "blur signature" was the stripe contaminating a rect that spanned it.
4. **Names a concrete divergence** — the 3DS native texedge alpha rule is `discard alpha == 0`; the 3DS
   Fast3D reference is `discard alpha <= 0xC0`. That predicts exactly the measured signature (extra
   semi-transparent foliage blended in → contrast compression, no displacement). **Not yet tested**; §6
   states the falsifiable pair.

## 1. The named unit: the 1-px scanline refutes the displacement

iter 159's falsifiable prediction was *"a 1-px scanline through the blob must show B's edge profile match
A's **shifted**."* Measured over the recorded pair (`/tmp/iter130_A.ppm` reference md5 `d1faf4ce…`,
`/tmp/iter130_B.ppm` native md5 `fea50491…`) with the new `tools/ppm_ab.py --scanline Y,X0,X1`:

| row | best dx | mae at dx=0 | mae at best |
|---|---|---|---|
| 288 | **+0** | 18.40 | 18.40 |
| 292 | **+0** | 24.35 | 24.35 |
| 296 | +7 | 27.94 | 23.73 |
| 300 | +5 | 28.67 | 28.60 |
| **303** (the named row) | **+0** | 28.38 → *identity is the minimum* | 28.38 |
| 308 | −1 | 19.44 | 18.89 |
| 312 | −12 | 22.31 | **11.78** |
| 316 | −7 | 19.60 | **11.07** |
| 320 | −4 | 9.65 | 7.80 |

On `y = 303` — the row the displaced-peak claim was read off — the reference has a **narrow peak at x = 19
(luma 156)** and the native a **broad plateau** (118 at x = 0 decaying to ~80, a small bump at x = 31–33, then
both arms fall to near-black by x = 34). The best 1-D shift is `dx = 0, mse 28.917, gain 0.000`; the vertical
sweep is `dy = 0` (mad 25.32); the 2-D sweep over `0,280,48,324` is `dx = 0, dy = 0, mad 21.044`.

The repo tool's whole-rect `--shift 6` confirms identity is the minimum on **both** regions:

| region | identity mae | best offset | gain | tool verdict |
|---|---|---|---|---|
| viewmodel rect `0,280,48,324` | **20.110** | (+0,+0) | 0.000 | `[identity is the minimum -> no integer displacement explains it]` |
| world upper `0,0,240,280` | **4.734** | (+0,+0) | 0.000 | same |

**What the row table does say** is subtler and is the honest replacement for "16 px displaced": the *upper*
rows of the rect are at identity, the *lower* rows (312–320) genuinely prefer a leftward shift with a real
gain (22.31 → 11.78). That is a **shape difference that grows with row**, not a rigid translation — so a
single `dx` fitted over the whole rect reports 0 (`gain 0.000`) while individual rows disagree. The 5×5 box
mean iter 159 used launders that into one "peak" and reports a displacement.

**Retired:** "the native peak is 16.7 px from the reference peak." It is not; the peaks are structurally
different (narrow vs plateau), and identity is the global minimum on both axes.

## 2. The error mass, partitioned by the bad-pixel map

`mae` is a *mean over the frame*, so a per-region `mae` cannot rank regions by contribution — a low `mae` over
a large area can out-mass a high `mae` over a small one. Total absolute error is **1,741,670** over 96,000 px
(frame `mae 6.0475`). Non-overlapping partition, cut along the boundaries the bad-pixel map actually shows
(`x = 96` is where the bad% column falls from ~20 % to **0.0 %**; `y = 40`/`y = 280` are the band edges):

| region | px | mae | abs err | **share of frame error** |
|---|---|---|---|---|
| stripe `x<96, y 40..280` | 23,040 | 8.01 | 557,367 | **32.0 %** |
| interior `x>=96, y 40..280` | 33,600 | ~0.84 | 136,637 | **7.8 %** |
| top band `y<40` | 9,600 | 8.50 | 260,416 | **15.0 %** |
| bottom band `y>=280` | 28,800 | 9.11 | 787,250 | **45.2 %** |

The `viewmodel rect (0,280,48,324)` is 127,418 = **16.2 % of the bottom band** and **7.3 % of the frame**.

So both earlier framings were wrong in opposite directions: iter 154's "residual confined to the viewmodel"
understates it 13× (7.3 %), and a naive "the world carries 86.8 %" overstates it because the "world" rect
`0,0,240,280` *contains* the stripe and the top band. **The residual is edge bands plus the bottom HUD/weapon
band; 7.8 % of the frame is a near-perfect interior.**

### 2.1 The interior already passes

| region | n | fully identical | max_delta | bad>10 | mae |
|---|---|---|---|---|---|
| interior `x>=96, y 60..280` | 31,680 | **64.0 %** | 18 | **0.49 %** | **0.839** |
| big interior `x>=96, y 60..340` | 40,320 | 50.7 % | 36 | 4.30 % | 1.836 |
| stripe `x<96, y 60..280` | 21,120 | 5.0 % | 98 | 41.06 % | 8.010 |
| top band `y<60` | 14,400 | 0.5 % | 48 | 42.12 % | 8.500 |
| bottom band `y>=280` | 28,800 | 0.8 % | 92 | 39.60 % | 9.112 |

By the project's own threshold (`mae <= 1` = correct within rounding, `mae <= 2` = imperceptible), **the
interior is already at PASS**. The whole-frame `mae 6.0475` is the bands.

By the interior's own luma: `luma 80..119` is **99.8 % fully identical, mae 0.01**; `luma 40..79` is 59.4 %
identical / `mae 1.12`. So the bright (fog/sky) interior is essentially perfect and the mid-dark interior
(the ground/foliage mix) is within 1.12.

## 3. The stripe is different content, not shifted, not blurred

Three independent readings on the same pixels:

* **Not displaced:** 2-D shift over the stripe is identity (`mad 8.12` at (−30..30)², **best (+0,+0)**).
* **Not a gain/offset of the same content:** a per-region affine fit gives `B = 0.562·A + 26.89` in the
  stripe vs `B = 0.911·A + 6.62` in the interior. The stripe is **contrast-compressed** nearly 2× as hard —
  the signature of extra semi-transparent layers blended over the same background, which pulls values toward
  the mean without moving them.
* **Structurally different, not resampled:** luminance correlation A↔B is **0.2196** in the stripe vs
  **0.9722** in the interior. If this were a sampler/filter difference the stripe would *correlate*, just
  softer. It does not.

### 3.1 The interior has no detail loss (the "blur signature" was the stripe)

`--by-grad` on the **interior only**:

| \|grad A\| | n | sdB/sdA | resid B−A | resid sd |
|---|---|---|---|---|
| 0–0 | 11,203 | 0.975 | +0.02 | 0.28 |
| 1–1 | 7,934 | 0.976 | +0.09 | 0.92 |
| 2–3 | 7,258 | 1.018 | +0.12 | 2.07 |
| 4–7 | 3,984 | 0.949 | −0.15 | 3.55 |
| 8–15 | 947 | 0.934 | −0.15 | 4.03 |
| 16–+ | 210 | 1.050 | −0.08 | 1.66 |

`sdB/sdA` is **0.93–1.05 across every bucket** — flat, no gradient-proportional loss. (The frame-wide
`--by-grad` that reported 0.80–0.93 was measuring a rect that spanned the stripe.) Inside the interior the
native arm's high-frequency content matches the reference's.

### 3.2 Where the residual sits: alpha-tested foliage

Overlaying the bad-pixel mask (max channel `|d| > 10`) on the reference frame, the magenta residual traces
**plant silhouettes** — the fog/sky and the open ground are clean, and the residual concentrates on the
vegetation. Quantified by the edge-bias test (`bad %` per `|grad A|` bucket):

| \|grad A\| | stripe bad % | interior bad % |
|---|---|---|
| 0–3 | 29.8 | **0.0** |
| 4–7 | 32.0 | 1.2 |
| 8–11 | 38.5 | 6.3 |
| 12–15 | 47.7 | 5.6 |
| 16–19 | 52.9 | — |
| 20–23 | 53.3 | — |

The stripe is bad **even at low gradient (29.8 %)** — so it is not purely a silhouette-edge effect; the whole
foliage *body* differs, consistent with semi-transparent fragments being deposited over it.

## 4. The concrete divergence the signature points at

The 3DS native planner has a **boolean** alpha test with a hardcoded reference of **0**:

* [port/src/tgfx_c3d.c:1580](../../../port/src/tgfx_c3d.c#L1580) — `p->at_ref = (m->key.flags & TGFX_MF_ALPHA_MASK) ? 1 : (p->at_en || p->zero_cov);` (a 0/1 flag, not a threshold)
* [port/src/tgfx_c3d.c:1950](../../../port/src/tgfx_c3d.c#L1950) — `if (p->at_ref) C3D_AlphaTest(true, GPU_GREATER, 0);` → **discards only `alpha == 0`**
* [port/src/tgfx_c3d.c:1555](../../../port/src/tgfx_c3d.c#L1555) — the `TGFX_RM_TEX_EDGE` / `..._NODEPTH` cases set `at_en = 1`, so this *is* the foliage path

The 3DS Fast3D reference arm uses a **raised threshold** on the same draws:

* [port/fast3d/gfx_citro3d.cpp:2431](../../../port/fast3d/gfx_citro3d.cpp#L2431) — `cmd->alphaRef = prg->cc.opt_texture_edge ? 0xC0 : 0x08;`
* [port/fast3d/gfx_citro3d.cpp:2647](../../../port/fast3d/gfx_citro3d.cpp#L2647) — `atEn = true; atFunc = GPU_GREATER; atRef = cmd->alphaRef;`
* [port/fast3d/gfx_citro3d.cpp:2673](../../../port/fast3d/gfx_citro3d.cpp#L2673) — `C3D_AlphaTest(atEn, atFunc, atRef);`
* `opt_texture_edge` comes from `(rdp.other_mode_l & CVG_X_ALPHA) == CVG_X_ALPHA` at [port/fast3d/gfx_pc.cpp:1975](../../../port/fast3d/gfx_pc.cpp#L1975)
* the `0xC0` raise is the project's documented HW-confirmed foliage anti-rim fix (top-level `CLAUDE.md`, "3DS FOLIAGE BLUE RIM")

**The PC leg has this rule and passes parity**, which is why the PC A/B never showed it:

* [port/src/tgfx_gl.c:497](../../../port/src/tgfx_gl.c#L497) — `if (u_edge == 1) { if (c.a > u_edgeref) c.a = 1.0; else discard; }`
* [port/src/tgfx_gl.c:118](../../../port/src/tgfx_gl.c#L118) — `s_r = (v && v[0]) ? (float) atof(v) : 0.19f;`
* the `0.19` matches Fast3D/GL's own rule at [port/fast3d/gfx_opengl.cpp:539](../../../port/fast3d/gfx_opengl.cpp#L539) — `if (texel.a > 0.19) texel.a = 1.0; else discard;`

**Mechanistic match to every measurement above.** With `at_ref = 0` the native arm keeps every foliage
fragment with `alpha > 0` — including the whole semi-transparent leaf body (alpha 0.1–0.75) that the reference
discards at `0xC0`. Those fragments blend `SRC_ALPHA / 1-SRC_ALPHA` over the background, which:

* differs at *low* gradient too (29.8 % bad in the stripe's flattest bucket) — matches §3.2;
* **compresses local contrast** (`B = 0.562·A + 26.89`) — matches §3;
* destroys A↔B correlation (`0.2196`) without moving content (identity shift is the minimum) — matches §3;
* leaves the fog/sky interior untouched (99.8 % identical at luma 80–119) — matches §2.1.

**Honest status:** this is a strong mechanistic match, **not a proof** — it has not been tested. The
divergence is real and read from the code; whether it accounts for the whole stripe is the next boot pair.

## 5. Rules this iteration re-confirms

* **A named falsifiable prediction must be run as stated.** iter 159 named "48 probes at `y = 303`"; running
  exactly that row *refutes* iter 159's own conclusion. Naming a prediction and then not running it (or
  running a neighbouring row) is how a wrong causal story survives a turn.
* **A box mean is not a measurement of position.** A 5×5 mean silently averages a row-varying shape
  difference into one "peak". Measure the profile (`--scanline`), not a filtered summary of it.
* **`mae` ranks nothing.** It is a mean over the frame, so a large low-`mae` area out-masses a small high-`mae`
  one and vice versa. Rank by **absolute-error share over a partition cut on the observed boundaries**, and
  report the `mae` per region beside it — the two answer different questions.
* **A rect is not a mask, again.** The "interior" boundary (`x = 96`) was found from the bad-pixel column
  where bad % falls to 0.0 %, not chosen. Any statistic over `0,0,240,280` mixes the stripe and the top band
  into "the world" and mis-ranks it.
* **A negative result must be reported with its denominator.** "The interior is 64 % bit-identical" is only
  meaningful next to the stripe's 5.0 % and the interior mae 0.839 next to the frame's 6.0475.

## 6. What this changes, and the next unit

* **Retired:** "a ~16 px displacement explains the highlights" (scanline, §1).
* **Retired:** "the frame-wide residual is gradient-proportional detail loss / blur" (§3.1: interior
  `sdB/sdA` 0.93–1.05).
* **Retired:** "the residual is confined to the viewmodel" (7.3 % of error mass, §2) *and* "the world carries
  86.8 %" (that rect contains the stripe; the interior is 7.8 %).
* **Leading, with a concrete mechanism:** the native texedge alpha test discards at `0` where the reference
  discards at `0xC0`, so the native arm blends in the semi-transparent leaf body the reference cuts away.
* **NEXT (one unit, one boot pair, falsifiable):** give the 3DS native plan a **numeric** texedge alpha
  threshold and set it to `0xC0` on the `TGFX_RM_TEX_EDGE` / `TGFX_RM_FOG_SHADE_A_TEX_EDGE` /
  `TGFX_RM_TEX_EDGE_NODEPTH` modes (the plan currently carries `at_ref` as a 0/1 flag at
  `port/src/tgfx_c3d.c:1580`), then re-run arms A (`native 0`) / B (`native s1,s2,s3,s4,s5,s7`).
  **Prediction:** stripe `mae` falls sharply and the interior moves < 0.05; if the stripe is unchanged, the
  mechanism is refuted and the residual is a shading/texcoord difference inside the foliage combiner instead
  — a clean binary.

## Correction (same iteration, second unit) — §4's mechanism is REFUTED, and §2's table had two `mae` values transposed

**§4's leading mechanism is dead.** The numeric texedge cutoff it predicted was implemented and measured on the
device pair of this iteration's second unit ([the texedge finding](3ds6-the-texedge-cutoff-is-not-the-stripe-and-its-population-is-three-draws.md)):
the lever is live (arm B md5 `fea50491… → 9a9100fa…`) but only **72 of 96 000 px** move — all at capture row ≤ 50,
i.e. the top band — while the stripe stays at `mae 8.06`. The reason is a **population**: the new `natatc` census
reads `f=300 cut=3 zc=1 mask=0 off=28 of 32 native draws`, so **3 of 32** native draws carry the texedge cutoff.
A rule covering 72 px cannot own a 23 040-px residual. The code-level divergence §4 identified was real and is now
fixed (it is the HW foliage anti-rim rule, so the native path needs it regardless); the *mechanistic* claim about
the stripe is retracted.

**§2's partition table** quoted, for two of its four rows, the `mae` of a **different rect**: the stripe row
(`y 40..280`, n = 23 040) printed 8.01, which is the `y 60..280` row's value (n = 21 120), and the top-band row
(`y<40`, n = 9 600) printed 8.50, which is the `y<60` row's value (n = 14 400). Measured over the rects as written:
**8.06** and **9.04**. The error shares derived from those rows move by <1 %, so every conclusion in §2 stands —
but a number must name the rect it was measured over. §2.1's own table is correct as printed.

**Also**: the top band (sky) differs by `mae 9.04` / `eq 0.3 %` although the sky seam is **unmasked**, i.e. the sky
is drawn by the same Fast3D code in both arms. That is not a shading rule of the native path; see that unit's
finding §5 for the three candidate mechanisms (shared `C3D_Tex` sampling state first).
