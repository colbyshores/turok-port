---
title: "Localizing the S2 residual by block maps: where the remaining parity error actually is, and the per-draw-probe trap that fakes it"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: medium
project: turok
tags: [finding, gbi-free, parity, harness]
---
# Localizing the S2 residual by block maps: where the remaining parity error actually is, and the per-draw-probe trap that fakes it

## Finding

**Measure the residual as a MAP, not a scalar, before choosing the next seam.** The A/B number
(`mae`) is a whole-frame average and hides that the remaining S2 error is *not* uniform: at `w0`
it is one broad, almost-uniformly-brighter patch; at `w2000` it is the *opposite* sign (darker)
in a horizontal band. Two surfaces, two different defects — and neither is the fog, the texture
filter, nor the wide untextured "lit solid" family that the previous two iterations were aimed at.

**★ The trap that made every per-draw probe in this turn meaningless for the first 10 minutes:**
a per-draw probe MUST carry the A/B scene's own env. `tools/golden_ab.sh` reads
`w0|120|200|TUROK_WARP=0`, so `w0` = `TUROK_WARP=0 TUROK_MAX_FRAMES=200 TUROK_CAPTURE_FRAME=120`.
I ran probes with `TUROK_MAX_FRAMES=160` and **no `TUROK_WARP`** — the binary then boots the
legal/attract path (a *different* scene, ~21 staged draws/frame instead of the level's full set)
and every probe came back `mae ≈ 53` against the stored golden, i.e. "the world is missing",
which reads exactly like a rendering regression. Restoring the scene env reproduced the golden
`mae=5.20` bit-for-bit on both arms.

## Evidence

Measured on the current tree, `GFX=egl`, 640x480, both arms from the SAME binary
(`tools/golden_ab.sh --mask s1,s2 --only w0,w2000 --no-build`):

```
w0     diff_pct=86.8366  max_delta=103  mae=5.20
w2000  diff_pct=94.3470  max_delta=55   mae=4.83
```

Signed difference (`ref - native`, positive = native darker), 8x6 block grid of 80x80 px blocks:

| scene | worst blocks | signed Δ |
|---|---|---|
| w0 | r4c2 (x160-240,y320-400), r4c3, r3c3, r4c4 | -12.3, -8.4, -4.8, -4.2 (native **brighter**) |
| w2000 | r4c2..r4c6 (x160-480, y320-400) | -13.4, -15.8, -16.5, -4.4 (native **brighter**) |
| w0 | left cliff column x0-160, all rows | mae 7.2-13.5 but signed only -1..-2 |

The two error populations are different in kind:

1. **The w0 left cliff is not a tint error.** Region stats there: ref `mean=76.17 sd=23.3`,
   native `mean=76.68 sd=26.9` — the means agree to 0.5 LSB, only the *contrast* differs, and a
   sub-image search puts the best alignment at `(21,19)` for an expected `(20,20)` (≈1 px, inside
   AA). That is texture-detail/minification, not material state.
2. **The hot region (x≈160-280, y≈330-390) is a broad uniform tint.** A 16x16 px dump of
   `ref-native` there is `-16..-42` everywhere with no edge structure — the native path renders
   that whole area ~30 levels brighter, and bluer (`#434E53` vs ref `#2D3521`, i.e. toward the fog
   colour `72,88,120`), which is what pointed at fog in the first place.

**The fog hypothesis is REFUTED by a controlled A/B.** Re-running both arms with a `fog 0`
config: the region's `mae` went **up** (9.98 → 10.73), and the native region mean stayed
`+6.2` brighter than the reference (49.06 vs 42.84). Killing fog on both paths does not close
the gap, so the residual is not the fog factor.

**Not the wide untextured "lit solid" family.** `TUROK_NATIVE_SKIPMESH` on the four biggest staged
draws (`mesh=9` 87 tris `cc=19 rm=1 fl=0x7 tex=0`; `mesh=1`/`mesh=2` 54/44 tris `cc=19 rm=10`;
`mesh=8` 40 tris `cc=13 rm=10`) moved the whole-frame `mae` by ≤0.02 (5.196 → 5.215 / 5.198 /
5.211 / 5.196) and left the hot region's `mae` *identical* at 9.9821 — those draws do not cover
it. (`mesh=7` does move it: skipping it takes the frame from 5.20 to 13.61 — but that is a HOLE
appearing, i.e. evidence of coverage, not of culpability. Do not read a skip-probe's sign as
"this draw is wrong".)

## Applies to

Phase 1 / the P1 "combiner fidelity" item, and any GBI-removal ralph that uses per-draw
isolation probes (`SKIPMESH`/`ONLYMESH`/`RANGE`-style) or block-map inspection:
* **Scene-env parity is a precondition for a per-draw probe.** A probe run that differs from the
  A/B run in ANY scene var (`TUROK_WARP`, `TUROK_MAX_FRAMES`, `TUROK_CAPTURE_FRAME`, HUD) measures
  a different scene. Check the probe reproduces the baseline scalar (`mae 5.20` at w0) before
  believing any per-draw number derived from it.
* **A skip-probe can only prove COVERAGE.** It always leaves a hole, so "mae got worse" is the
  expected result for any draw with area; it says nothing about the draw's correctness. An
  isolator must *substitute* the other path, not delete the draw.
* **A residual can have several populations with opposite signs.** Signed block maps separate
  "too bright toward the fog colour" (a state/alpha defect) from "same mean, wrong contrast" (a
  sampling/LOD defect). Do not average them into one `mae` and then pick one hypothesis.

## Implications

* The next S2 sub-step should be a **non-destructive per-draw isolator**: stage the native draw
  for ONE mesh and let every other section keep its real `gSPDisplayList` (that is what
  `tgfx_native_stage` already does on a `tgfx_native_mesh_selected()` miss), and verify the
  instrument by checking that its "select nothing" case reproduces the pure-GBI frame exactly
  (`mae = 0` against `TUROK_NATIVE=0`) instead of assuming it.
* Work the **w0 hot region as a state/alpha defect** (it is uniformly tinted toward the fog
  colour, `-16..-42` over a block, fog-independent) and the **w0 left cliff as a texture-detail
  defect** (mean parity, contrast mismatch) — they are separate items, and the previous framing
  ("the sky band is the next seam") was reading an older residual that iter 22's mipmap fix already
  moved.
* `TUROK_NATIVE_BOXLOG`'s NDC rect is not yet trustworthy as a *screen* rect: its `y` never goes
  negative over a 640x480 frame whose world fills it, and `mesh=7`'s logged box (13% x 18% of the
  frame) cannot explain a `mae` swing that large when it is skipped. Fix the box→pixel mapping
  (or emit clip-space `w` alongside) before using BOXLOG to attribute a screen region to a mesh.
