# The `map` residual is a **mixture**, and its largest slice is the lit alpha-tested cutout class (`cc=13 rm=6`)

- status: **active** (iter 71) — a **measurement** finding. It does **not** move the `map` gate
  (`mae 0.925`, `bad_pct 0.9775 %`, `max_delta 102` on the arm below). It (a) replaces "unexplained ~1 % of the
  frame" with a **class-attributed** statement, (b) refutes the two models that eight iterations of pixel work
  kept implicitly assuming (a single scale error, and a filtering difference), and (c) names the next probe as a
  *class-scoped* one instead of another pixel.
- date: 2026-12-01 (iter 71)
- seams: S1 (`CGeometry__Decompress` mesh), S2 (`turokMaterialFromSection` → `TGfxMaterial.key.combine/render`),
  S7 (staged blob shadow), the native sampler in `port/src/tgfx_gl.c:795-843`
- continues (iter 70) ← `p1-fog-term-matches-and-the-prop-parity-pixel-is-retracted.md`
- patterns: vault `30-architecture/patterns/a-residual-is-unstructured-only-until-joined-to-a-tag.md` (the method
  used here: join the residual to an axis we already print, instead of inventing a probe);
  `30-architecture/patterns/the-draw-that-owns-the-differing-pixels-is-not-the-draw-that-makes-the-difference.md`
  (the caveat that constrains what §3 is allowed to conclude);
  `30-architecture/patterns/frame-painting-diagnostics-are-data-know-your-instruments-pixels.md`

**Scene.** `map` — `TUROK_WARP=0 TUROK_FAKEINPUT=10`, frame 240 capture / `TUROK_CAPTURE_FRAME=200`, 640×480,
arm = `TUROK_NATIVE=s1,s2`, reference = `TUROK_NATIVE=0`. Binary `/tmp/turok_ralph/turok` (no source newer).

---

## 1. The residual's *shape* (one capture, no new instrument)

`bad` = `max_channel |native − ref| > 10/255` = **6529 px** (2.125 % of the frame — the tool's `bad_pct` of
0.9775 % counts the same population at a *different* threshold: `tools/golden_ab.sh:187` passes `-fuzz "10%"`
to `compare -metric AE`, and on a Q16 ImageMagick a percentage fuzz is a fraction of the **quantum range**, i.e.
≈ 25.5/255, not 10/255. Recomputed at `> 26/255`: 2886 px = 0.9395 % vs the tool's 3002 px = 0.9775 % (the
remainder is the metric's boundary handling). **So the gate's `bad_pct` is ~2.5× looser than its own comment
("differing by more than 10/255") states** — worth recording, and not something to silently "fix": tightening the
fuzz to match the comment would move `map` *further* from passing (2.13 % vs 0.5 %), which is a threshold decision
for the acceptance box, not an instrument bug to patch mid-investigation. Read the two numbers as one measurement
at two thresholds, never as two measurements.)

| property | value | baseline for comparison |
|---|---|---|
| signed mean Δ (native − ref) on `bad` | (−15.4, −12.8, −16.6) | — |
| darker / brighter split | **5018 / 1507** | — |
| `bad` px with ref luminance gradient > 20 | **42.6 %** | 7.0 % of all px → `bad` is **6× edge-enriched** |
| interior `bad` (grad ≤ 20) / edge `bad` | 3746 / 2783 | — |
| interior means | ref (70.8, 79.3, 70.6) vs nat (55.3, 66.8, 52.5) | — |
| connected components | **1666** (935 single-px, 511 2–4 px, 207 5–20 px, 33 > 20 px) | — |

Two things follow immediately and they are the load-bearing results of this turn:

1. **The residual is not one artifact and not one scale error.** Both candidate single-cause models fit badly on
   the same pixels: `native = k·ref` and `native = a·ref + b` were fitted over the `bad` set —
   `a = 0.466`, `b = 23.2`, **rms 16.3** against a mean |Δ| of ~15. A model whose residual is as large as the
   effect it explains is not a fit. The 1666-component distribution (935 of them a *single pixel*) is the same
   statement spatially: a large fraction of the residual is texel/coverage-scale noise sprinkled over the frame,
   and a small number of blobs carry the rest.
2. **The blobs are a class, not a mystery.** 33 components are > 20 px and they are visibly *whole objects*
   (the largest, 702 px at `(284..310, 423..473)`, is a lit rock/terrain wedge; a run of 12-px-wide components at
   `x≈315..326` repeating every ~40 px in `y` is one tall object's bright bands). So the answerable question was
   never "which pixel" but "which *material class*".

## 2. Joining the residual to the axis we already print

Turok's own per-draw census was already available on the native arm
(`TUROK_NATIVE_MESHLOG=-1 TUROK_NATIVE_MESHLOG_FRAME=200` → 385 rows, each with `cc`/`rm`/`tex`/`prim`/`env` and
the projected NDC box). Joining each interior `bad` pixel to the **smallest-area census box that contains it**
gives a class histogram — no new instrument, no ablation:

| owner class (`cc`, `rm`) | px | what it is |
|---|---|---|
| **13, 6** | **1909** | `TGFX_CC_LIGHTED_TEXTURE_NONE` + `TGFX_RM_FOG_SHADE_A_TEX_EDGE` — **lit, alpha-tested world cutout** (foliage / vines / fences) |
| 6, 8 | 815 | `TGFX_CC_SELFILLUM_TEXTURE_PASS2` + `TGFX_RM_FOG_SHADE_A_OPA_INTER_AA` — unlit opaque world texture |
| 12, 9 | 487 | `TGFX_CC_TRILERP_MODULATERGB` + `TGFX_RM_FOG_SHADE_A_OPA_INTER_RA` — 2-cycle detail-texture terrain |
| 13, 9 | 381 | lit texture, RA path |
| 19, 9 | 119 | `TGFX_CC_LIGHTED_SOLID_*` solid |
| 13, 10 | 35 | lit texture |

(`cc`/`rm` are directly comparable across arms — `port/include/turok_gfx.h` `_Static_assert`s them equal to the
`G_CC_*`/`G_RM_*` numbers, so the native enum index *is* the GBI constant.)

**Half of the interior darkening (1909 / 3746 px, 51 %) lands on one class: lit alpha-tested cutouts.** That is a
statement a fix can be aimed at; "~1 % of the frame" is not.

**What this is allowed to conclude (the constraint).** Smallest-containing-box ownership is a *heuristic*, and the
vault pattern is explicit that the draw owning a pixel is not necessarily the draw making the difference — three
overlapping world boxes can contain one pixel, and the one with the smallest projected area need not be the
frontmost. So §2 says "the residual's darkening is concentrated in the class whose draws cover these pixels", not
"draw N is wrong".

## 3. The instrument I tried first does not work here (recorded so it is not retried)

`TUROK_NATIVE_IDBUF=1` (paint each draw's handle into the colour, `port/src/tgfx_gl.c:1562-1575`) is the
*authoritative* owner map and would remove the heuristic above. On this frame it is **unusable**: the id colour is
`(handle&0xff, handle>>8, 160)/255` and then goes through the normal fragment path, so the **fog mix rewrites B**
— my "background" test (`B ≈ 160`) classified **89 % of the frame as unattributed**, and the survivors were
handles (2165, 4432, 10086) that do not exist in a 385-row census. A diagnostic that paints its code through the
shader is only an owner map if the shader is bypassed after the id write; it is not (this is the pixel variant of
`frame-painting-diagnostics-are-data-know-your-instruments-pixels.md`).

## 4. Refuted: the sampler's filter policy

`port/src/tgfx_gl.c:795-843` documents an OPEN — the per-draw `TEXTFILT` bit (`G_TF_POINT`) is not modelled, so
every native draw is bilinear while the GBI arm honours point sampling — and ships `TUROK_NATIVE_MAGFILTER=nearest`
to measure it. Measured on this scene against the same reference:

| arm | mae | px > 10/255 | max |
|---|---|---|---|
| native (bilinear, current) | **0.925** | 6529 (2.125 %) | 102 |
| native + `MAGFILTER=nearest` | 2.652 | **17099 (5.566 %)** | 102 |

Point sampling makes it **2.7× worse**, so bilinear is the *correct* policy here and the missing `TEXTFILT` bit is
**not** this residual. It stays an OPEN for fidelity elsewhere (a genuinely point-sampled magnified surface), but it
is struck from the `map` suspect list — and the lever is monotone in the right direction, so it was a real
measurement rather than a dead switch (contrast iter 69's `TUROK_TGFX_FOGSCALE`, which is a step at 1.0).

## 5. Where this leaves `map` (honest)

- `mae` has been ≤ 1.0 on this scene for many iterations; only `bad_pct` fails (0.9775 % vs 0.5 %), and it is now
  class-attributed to **lit alpha-tested cutouts (51 % of the interior share)** plus a long tail of
  coverage-scale noise (935 single-pixel components).
- A cutout class darkening by ~15 LSB on its **interior** (not only its silhouette) is consistent with the two
  things that class alone does: its alpha test discards fragments at a threshold (so a threshold difference moves
  brightness at partially-covered texels), and its texels are authored with transparent neighbours (so sampled RGB
  depends on whether the sampler's mip chain is alpha-weighted). Both are *class-scoped* mechanisms — testing
  either needs an ablation over `TEX_EDGE` draws only, which `TUROK_NATIVE_SKIPMESH`/`ONLYMESH` cannot express
  (they are handle-based, and handles are not comparable across arms — `s7-shadow-seam-breaks-under-native-world.md`
  §45).
- **So the next probe is a `cc/rm`-scoped one**: give the native arm a
  `TUROK_NATIVE_SKIPCLASS="cc=13,rm=6"` lever (skip every draw whose published material key matches), then A/B
  with the *same* class skipped on the reference arm via a flush-time equivalent. If the residual collapses where
  neither arm drew the class, the class is confirmed; if it survives, the darkening belongs to a *larger* box that
  merely contains those pixels (the §2 constraint) and the census must move to a painter's-order walk with depth,
  not an AABB join.

## Lessons (generalizable)

1. **A residual that fits no single model is a mixture — stop looking for the one cause.** Eight iterations probed
   `map` pixel-by-pixel; the decisive step was fitting `native = a·ref + b` to the residual pixels and finding
   rms 16 against a mean effect of 15. That number says "no global affine relationship exists" in one line, and it
   is cheap. Do it *before* the third pixel.
2. **Join the residual to an axis you already print before building a new instrument.** The per-draw census
   (`cc`/`rm`/`tex`/AABB) already existed for a different question; a smallest-containing-box join turned "1 % of
   the frame" into "51 % of it is one named material class" with zero new code. (Vault:
   `a-residual-is-unstructured-only-until-joined-to-a-tag.md`.)
3. **A diagnostic that paints its code through the shader is not an owner map.** `IDBUF`'s ids go through the fog
   mix, so 89 % of the frame lost its label and the surviving labels were nonsense. Owner maps must be written
   *after* all colour math.
4. **A monotone lever refutes with one run; a switch-shaped one refutes nothing.** `MAGFILTER=nearest` moved the
   error 2.7× in the wrong direction — a usable refutation. A lever whose two settings produce identical pixels
   (iter 69) cannot be used as evidence in either direction.
5. **Class attribution, then a class-scoped ablation.** Per-pixel attribution keeps failing on this frame because
   the native path re-stages draws (S7/S10/S11), so mesh boundaries do not align with the interpreter's flushes.
   The unit that survives that misalignment is the *material class*, and the lever that can test it must be
   class-keyed too (`cc`/`rm`), not handle-keyed.
