# `map` residual: the SHADE channel is refuted twice (lit flag, then shade gain); the UV quantizer is now net-positive and is the default

- status: **active** (iter 72) — two **refutations** and one **landed default change**. The `map` gate
  moved a little (`mae 0.92 → 0.90`, `bad_pct 0.9775 % → 0.9753 %`, `diff_pct 50.69 → 46.57`) and is
  *still* FAIL, but the tree is now **more faithful** (Fast3D always quantizes UV; we no longer ship a
  default that did not).
- date: 2026-12-01 (iter 72)
- seams: S1/S2 (mesh + material), the native sampler/UV path in `port/src/tgfx_gl.c`
- continues (iter 71) ← `p1-map-residual-is-lit-cutout-foliage-not-an-affine-shift.md`
- patterns: vault `30-architecture/patterns/a-negative-result-must-name-where-it-did-not-look.md`
  (a refutation is only usable if the surviving candidate set shrinks — §4 does that);
  `30-architecture/patterns/a-residual-is-unstructured-only-until-joined-to-a-tag.md` (§2 re-runs the
  join at a finer key and changes the reading). §5 is a *default-drift* observation with no pattern note
  yet: bit 4 of `TUROK_NATIVE_QUANT` was switched off by a measurement taken **before** the iter-55
  tile-shift fix; once the function it gated changed, the old verdict had to be re-measured (it inverted).

**Scene.** `map` — `TUROK_WARP=0 TUROK_FAKEINPUT=10`, capture frame 200, `640x480`, EGL, arm
`TUROK_NATIVE=s1,s2`, reference `TUROK_NATIVE=0`. Binary `/tmp/turok_ralph/turok`.
Baseline reproduced first: `mae 0.92 bad_pct 0.9775 max_delta 102.00 diff_pct 50.6868` — identical to
iter 71's numbers, so the arm is the same measurement.

---

## 1. The join re-run at a finer key: the residual is *not* one asset

Iter 71 joined interior `bad` pixels to the smallest census box and got a class histogram whose top
entry was `cc=13 rm=6` (`G_CC_ROB_LIGHTED_TEXTURE` / `TEX_EDGE`, a lit alpha-tested world cutout) at
51 % of the *interior* share. This turn re-ran the same join over the **whole** `bad` population (6526
px at `>10/255`, not just the interior 3746) with the **texture handle** added to the key
(`TUROK_NATIVE_MESHLOG=-1 TUROK_NATIVE_MESHLOG_FRAME=200` → 385 rows, parsed, NDC box → pixel box,
smallest-containing-box owner, 6526/6526 pixels joined):

| (cc, rm, tex) | px | | (cc, rm) | px |
|---|---|---|---|---|
| 6, 8, **50** | 1415 | | **13, 6** | 3121 |
| 13, 6, 58 | 797 | | 6, 8 | 1415 |
| 13, 6, 69 | 602 | | 12, 9 | 1005 |
| 13, 9, 67 | 561 | | 13, 9 | 764 |
| 13, 6, 66 | 504 | | 19, 9 | 182 |
| 12, 9, 1 | 463 | | 13, 10 | 38 |
| 13, 6, 62 | 442 | | | |
| 13, 6, 68 | 291 | | | |
| 13, 6, 63 | 238 | | | |

**29 distinct texture owners.** The `(13,6)` class is spread across six different textures (58, 69, 66,
62, 68, 63) — so "one misdecoded / one stale texture" is dead on the *class* as well as on the pixel
(iter 68 had already retracted it for a single pixel). Whatever is wrong with `(13,6)` is a property of
how the **class** is shaded or sampled, not of any one asset. (The single largest `(cc,rm,tex)` cell,
`(6,8,50)` at 1415 px, is *unlit* — its combiner has no `SHADE`, `geometry.h:124-126` — which already
argues the residual is not purely a lighting term.)

## 2. Refutation #1 — the LIGHTING bit: forcing it either way is worse

`G_CC_ROB_LIGHTED_TEXTURE`'s colour is exactly `TEXEL0 * SHADE` (`src/PR/tengine/geometry.h:128-130`),
and the fog term of this arm is already measured to match (`p1-fog-term-matches-and-the-prop-parity-
pixel-is-retracted.md`). Two independent sources decide whether that `SHADE` is a *lit* shade:

- reference: the LIVE `rsp.geometry_mode & G_LIGHTING` bit at the vertex load
  (`port/fast3d/gfx_pc.cpp:1587`);
- native: the section's `TGFX_MF_LIGHTING` flag, captured at **stage** time and consumed as a uniform
  (`port/src/tgfx_gl.c:1198`).

Two sources for one bit is a drift risk, so this turn added a lever to force it
(`TUROK_NATIVE_LITOVERRIDE=0|1`, `port/src/tgfx_gl.c:100-107`):

| arm | mae | bad_pct | reading |
|---|---|---|---|
| shipped (per-material flag) | **0.92** | **0.9775 %** | baseline |
| `LITOVERRIDE=1` (everything lit) | 11.87 | 18.3229 % | unlit material shaded as if lit = catastrophic |
| `LITOVERRIDE=0` (nothing lit) | 1.58 | 2.8327 % | lit material loses its shade = much worse |

Both constants are worse than the per-material flag, and *neither* is close: the flag mapping is
broadly correct, so "the reference had `G_LIGHTING` off for this draw and we lit it" cannot be the
residual. What this does **not** test is the *value* of the shade — hence §3.

## 3. Refutation #2 — the shade *value*: a flat gain is not the missing term

Iter 71's interior means are `ref (70.8, 79.3, 70.6)` vs `native (55.3, 66.8, 52.5)`, a ratio that
looks like a flat ≈0.78 multiplier — i.e. exactly what a wrong-but-constant shade would produce. New
lever `TUROK_NATIVE_SHADEGAIN=<f>` multiplies the computed lit shade before the combiner
(`port/src/tgfx_gl.c:90-98`, applied at `:273`):

| shade gain | mae | bad_pct |
|---|---|---|
| **1.00** (shipped) | **0.92** | **0.9775 %** |
| 1.15 | 1.01 | 0.9782 % |
| 1.28 (= 1/0.78) | 1.09 | 1.0234 % |

Monotone in the wrong direction: if the class were uniformly ~22 % dark, `1.28` would have moved `mae`
*down*, not up by 18 %. So the class-mean *ratio* is not a multiplicative shade error — the darkening
is per-pixel structured (mip/texel/coverage), and the mean ratio was a coincidence of the mixture.
**Net: the SHADE channel is out, on both the ON/OFF axis and the value axis.** That is a real
narrowing — the iter-71 class histogram is still right about *where* the pixels are, wrong about *why*.

## 4. What survives, and the one thing that moved

Surviving candidates for `(13,6)` + `(6,8)` + `(12,9)`: the **texel sample** — texcoord addressing
(the per-vertex UV quantizer), mip/LOD choice, or the alpha-test edge rule. One is measurable with an
existing lever, and it improved every scene:

`TUROK_NATIVE_QUANT` bit 4 = the per-vertex UV quantizer (Fast3D's `U = (tc*factor)>>16` then
`/(32*width)`, `port/fast3d/gfx_pc.cpp:1585-1586`).

| scene | `QUANT=0` (old default) | `QUANT=4` (UV quant ON) |
|---|---|---|
| map | mae 0.92 / bad 0.9775 % / diff 50.69 | **mae 0.90 / bad 0.9753 % / diff 46.57** |
| sun (mask s6) | mae 0.06 / max_delta 2.46 | **mae 0.05 / max_delta 1.86** |
| w0 | mae 1.23 / bad 0.1898 % | **mae 1.21 / bad 0.1895 %** |
| w8000 | mae 1.14 / bad 0.0010 % | mae 1.14 / bad 0.0010 % (unchanged) |

The *reason* bit 4 was off is the interesting part: it was turned off when the quantized path was
measured **worse** than off on the S6 sky (4.00 → 7.65) — at a time when `tex_q`/`tex_scale` did not
mirror the RDP tile **shift** (`s6-sky-residual-is-not-fog.md`). The iter-55 shift fix put the shift
into `tex_scale`, which made the quantizer the *faithful* function; the old measurement had simply
outlived its premise. **Landed: bit 4 is ON by default** (`port/src/tgfx_gl.c:63-75`; bits 1/2 stay off
for their own measured reasons, comment at `:240-246`).

Honest scope of the win: `map` improves by 0.02 mae and 0.02 pp of coverage — it does **not** close the
gate (`bad_pct` must fall from 0.9753 % to ≤0.5 %, i.e. the residual must roughly halve). What landed
is correctness of the default, not the fix.

## 5. Next probe (named, not started)

The measured axis left is the **texel sample of `(13,6)`**, and the instrument that can see it on both
arms is the per-draw material publish already in place: the reference publishes
`g_gbiflush_cm` (`port/fast3d/gfx_pc.cpp:512`, the packed 4-cycle combiner word) rather than a
`G_CC_*` id, so a **class-scoped two-arm ablation** is still not expressible (this is the same reason
iter 71 named `TUROK_NATIVE_SKIPCLASS` and could not use it: handles are creation-order dependent
across arms, and the reference has no class id to skip *by*). The buildable version is to decode
`g_gbiflush_cm` back into a `G_CC_*` id by matching it against the game's own 35-row table
(`src/PR/tengine/geometry.c:623`, `g_turok_cc_selectors`) — then both arms speak one class vocabulary
and the ablation is a same-pixel A/A.
