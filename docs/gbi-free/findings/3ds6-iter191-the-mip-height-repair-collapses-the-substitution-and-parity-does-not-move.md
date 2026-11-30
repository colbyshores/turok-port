---
title: "3DS-6 iter 191 — the mip-height repair collapses the three-way substitution onto the native texture identity, and the parity metric does not move: the residual is shading, not texture"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 191
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, texture-decode, ablation, contrast-loss]
---

# 3DS-6 — the repaired reference now uploads *exactly* the native arm's textures, and `mae` is unchanged

**Iteration 191. Branch `experimental/gbi-free`. No code change; one device A/B pair, one A/A
determinism boot, and one identity read of the reference's own per-draw census.**
This executes iter 190 §4.1's named unit ("measure the standing A/B pair with the mip-height fix in
place and record the new `mae` + visible-coverage"). The result is a clean, decisive **null**: the fix
removed the last texture-*content* divergence between the two arms — the three-way substitution of
iters 186–188 is **gone** from the reference's census — and the parity number did not move. That
retires the texture line as an explanation of the residual, and it refutes iter 189 §6's inference
that `mae 6.0475` "prices a dimension mismatch, not a shading one."

## §1 What was run (two device boots + one repeat)

`tools/ralph_3ds_ab.sh --mask s1,s2,s3,s4,s5,s7 --secs 45`, the standing arm-B mask and the standing
frame-locked cfg (`warp 2000`, `tick 0`, `fps 0`, `capture_frame 300`, `debug 1`):

- arm A `native 0` → `VERDICT: BOOT_OK`, capture md5 **`a1541468`**
- arm B `native s1,s2,s3,s4,s5,s7` → `VERDICT: BOOT_OK`, capture md5 **`9a9100fa`** (byte-identical
  to the standing arm-B md5 — the fix is A-only, as designed: `PLATFORM_3DS`-gated in the importer).
- a second A-only boot (`ralph_emu_check.sh --no-build`) reproduced **`a1541468`** byte-for-byte, so
  the post-fix reference is deterministic across boots, exactly as the pre-fix reference was.

The new `AB-3DS.md` row: `mae 6.0923`, `bad_pct 27.6052 %`, A `a1541468` / B `9a9100fa`.

## §2 The metric did not move (and the change was not small)

| pair | mae | bad_pct | max_delta |
|---|---|---|---|
| pre-fix A (`d1faf4ce`) vs B | **6.0475** | 27.3875 % | 98 |
| post-fix A (`a1541468`) vs B | **6.0923** | 27.6052 % | 98 |
| pre-fix A vs post-fix A | 5.0415 | 22.2010 % | 51 |

The fix moved **22.2 % of the frame** by up to 51 levels — it is not a cosmetic change — and the
frame's agreement with the native arm moved by **+0.045 `mae`** (0.7 %), i.e. it did not improve.
Both `mae` numbers are single-run measurements on a build the tooling says reproduces to two decimals,
and the post-fix A/A boot above removes "the new A is nondeterministic" as an explanation.

## §3 The substitution is gone — the reference now binds the native identities

The reference's record-time per-draw line (`[gbdraw]`, see
[`port/fast3d/gfx_pc.cpp`](../../../port/fast3d/gfx_pc.cpp)) carries the bound content hash `thb=` and
the decoded texel sums. In the post-fix arm-A boot the three hashes iter 188 recorded as **arm-A-only**
(the 32×42, `n=1344` half of each substituted pair) are absent, and the three it recorded as
**arm-B-only** are present with *identical sums*:

| hash (iter 188 owner) | iter 188 dims / n | occ. in post-fix **arm A** boot | sums seen |
|---|---|---|---|
| `4bd95f5e` (A-only) | 32×42 / 1344 | **0** | — |
| `10b9d23f` (A-only) | 32×42 / 1344 | **0** | — |
| `ad1756b0` (A-only) | 32×42 / 1344 | **0** | — |
| `28c215a8` (B-only) | 32×32 / 1024 | 915 | 50995, 61605, 39254, 261120 |
| `fb38e716` (B-only) | 32×32 / 1024 | 610 | 35497, 35001, 31013, 261120 |
| `446630dd` (B-only) | 32×32 / 1024 | 1220 | 88251, 86278, 70936, 261120 |

The sums are byte-for-byte the arm-B values in iter 188's table. The 23 mip-lane imports are
`size=2746 tline=64 th=32 siz=2` — the load span is still 2746 B (the pyramid), and the uploaded
height is now the tile's 32.

**So after the repair the two arms upload the *same* textures with the *same* texel counts and the
same channel sums.** Every remaining difference at the pixel level is produced *downstream* of the
texture: sampling coordinates, filtering, combiner/TEV, fog.

## §4 The residual's shape, measured (whole frame, post-fix pair)

- **`--by-grad`** (`sdB/sdA`, reference-gradient buckets 0→16+): `0.930, 0.939, 0.938, 0.941, 0.908,
  0.811` — the deficit grows with the reference's own local gradient (the *filter/sampling*-shaped
  signature per `tools/ppm_ab.py`'s own docstring).
- **`--by-luma`** (residual `B−A` by the reference's luma): `+8.44, +8.43, +0.62, −3.63, −24.59,
  −44.19` at bucket means `14.5, 42.4, 64.9, 79.2, 107.2, 136.6`. The sign flips through a pivot near
  luma ≈ 65 and grows in magnitude both ways — an **AC/contrast transform**, not an additive lift
  (an additive constant would be flat in luma). Frame luma sd `A 14.57 / B 12.94`.
- **`--cells 6`**: most cells ≤ ±2.6, with a **left-edge column at +7.9/+8.2/+7.9/+8.2** and two
  bottom cells at **+10.5/+10.1** — the band is a minority of the frame; the bulk is the diffuse
  contrast change.

As a control on the fix itself, `pre-fix A vs post-fix A` `--by-grad` is `0.999, 0.999, 1.036, 1.064,
1.011, 0.902` — **AC-neutral**. The repair re-sampled texture content; it did not lose contrast. So
the contrast deficit is a property of the native arm relative to the reference, not something the
repair introduced.

## §5 Verdict for 3DS-6

- **The texture line is closed.** Iter 186's "three-way substitution" and iter 188's "texel-count
  divergence" were correct measurements of a difference that *existed*; iter 190's repair removed it;
  and §2 shows removing it changes the verdict metric by 0.7 %. **A residual that survives the
  equalization of its own suspected cause is not owned by that cause.**
- **Iter 189 §6 is refuted by its own repair.** "Until then `mae 6.0475` prices a dimension mismatch,
  not a shading one" — the dimension was repaired, `mae` is 6.0923, so it was already pricing a
  shading difference. (Retraction discipline: the *observation* — a 32×42 upload — stands and the
  repair was worth making for faithfulness; the *inference* that it explained the verdict number does
  not.)
- **The residual's owner is the render stage, and it is the iter 139 mechanism.** A sign-flipping,
  luma-dependent residual plus `sdB/sdA < 1` is a blend/lerp toward a constant lost on the native side
  (`findings/3ds6-the-residual-is-a-contrast-loss-in-the-viewmodel-band.md`), on a frame whose texture
  sources are now identical. 3DS-6 is **not** ticked: the box is the parity verdict and the residual
  is still 27.6 % `bad_pct`.
- **A caveat on vocabulary:** iter 144 retired the "mip-chain / sampling-filter" family for the
  **viewmodel band** by showing its ratio there was *flat*. This measurement is the **whole frame**
  and its ratio *falls* with gradient, which per the same docstring is the sampling/filter signature.
  The two are not in conflict (different regions); any next step must state its region, because the
  shape differs between them. On the viewmodel band specifically, this pair's ratio also falls
  (`0.911…0.837`), which re-opens the filter question **for that band** on a same-texture pair — an
  observation to carry forward, not a claim.

## §6 NEXT (one unit, named)

The texture source is now held constant between the arms, which is the control the shading question
needed. Compute the **texel→pixel map** for the three now-shared contents: for one on-panel draw,
capture each arm's UV at a set of screen pixels (`[gbdraw]` already carries `tex`/`thb`; the native
side records its UVs under `natuv`-class instrumentation) and compare **what texel each arm reads**
at identical screen positions. That separates the two remaining candidates on a constant texture:

1. **sampling coordinates** (UV scale/bias, `v/height` divisor, wrapping) — a texel-offset map;
2. **combiner/TEV or fog** — identical texel reads, different output.

Either outcome is decisive for the next repair, and neither requires a 3DS rebuild beyond the existing
`debug 1` instrument.

## §7 Reusable lessons

1. **The cheapest way to kill a suspected cause is to *equalize* it and re-measure.** Iter 189/190
   spent two iterations reasoning that a 32×42 upload explained the residual; the ablation took one
   A/B pair and returned +0.045. Do the ablation before building the story — and when the repair is
   itself the ablation, say so in the report, because it is a free natural experiment.
2. **A repaired oracle is a different oracle.** Post-fix A is a *different* reference (`a1541468` vs
   `d1faf4ce`), and the pre-fix pair's `mae` is no longer the number this build produces. Record both
   and never compare a new arm-B capture against an old arm-A capture.
3. **Keep a per-draw content hash in the census.** `thb=` + channel sums is what turns "the substitution
   is gone" from a claim into a counted fact (`0` occurrences of one triple, `915/610/1220` of the
   other). An instrument that prints identity makes equalization verifiable in one boot.
4. **State the region with the ratio.** `sdB/sdA` is flat on the viewmodel band (iter 144) and falls on
   the whole frame (here) *for the same pair*; a shape claim without its region is not a measurement.
