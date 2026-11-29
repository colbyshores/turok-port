---
title: "3DS-6 — the S7 shadow decal is retired, and the edge band has no draw owner (it is the whole frame's outer shell)"
type: finding
status: accepted
created: 2026-11-29
updated: 2026-11-29
source: session
iteration: 134
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, instrumentation]
---

# 3DS-6 — the band has no owner, so it cannot be a material's realization

**Box NOT ticked.** The residual is unchanged: `warp 2000`, frame 300, native `s1,s2,s3,s4,s5,s7` vs the
Fast3D reference is `mae 6.0475 / bad_pct 27.3927 % / 98 max_delta`, and this iteration's capture is
`cmp`-identical to iter 132's `iter132_B.ppm`. What changed is the residual's *class*: iter 132/133 read it as
"one directional edge band over an exact interior", which implies an owning draw. It has no owning draw, and the
interior is not exact.

> Heading numbering: the ledger numbers the commit; this is the iteration after `46c2698` ("iter 132"). PROGRESS
> carries it as "Iter 134" because iter 133's heading already exists. The finding's `iteration:` field follows the
> ledger convention the loop reports with.

---

## 1. Candidate 3 from iter 133 retired with an arm

Iter 133's §5 named three live candidates for the residual; the third was *"a draw that exists in one arm only —
e.g. the `S7` shadow decal, the other consumer of `tgfx_draw_mesh_mvp`"*. Measured: the device arm with the mask
`native s1,s2,s3,s4,s5` (S7 removed) is **bit-identical** to `native s1,s2,s3,s4,s5,s7`:

```
$ cmp /tmp/iter134_nos7.ppm /tmp/iter132_B.ppm   -> identical
mae 6.0475   bad_pct 27.3927 %   max_delta 98      (both arms, same binary)
```

So the shadow decal contributes no pixel at frame 300 in this scene. It is retired as a *cause* and stays as a
*latent* seam (it will matter the frame the game draws a shadow; nothing about this measurement says its
realization is right, only that it is not this residual).

## 2. The band's draws are measured, and there are too many of them

`tgfx_draw_mesh_mvp` already projects every vertex with the compose the shader runs (`c3d_census_draw`, the
3DS-6 clip census). It now also returns the draw's NDC bbox and whether the draw reaches the outer band
`|ny| >= 0.72` (= `1 - 2*32/240`, the inner edge of the measured band, applied to both poles because the
capture's rotation does not say which panel edge is which):

```
[tgfx3ds] bandc f=300 band=27 of 60 native draws (|ny|>=0.72)
[tgfx3ds] bandd #0 mat=1 cc=12 nst=3 fog=1 blend=0 6/7 at=0/0 dep=1/1 ny=0.90..4.54 ...
[tgfx3ds] bandd #2 mat=3 cc=13 nst=3 fog=1 blend=1 6/7 at=1/1 dep=1/1 ny=0.99..1.64 ...
[tgfx3ds] bandd #6 mat=8 cc=12 nst=3 fog=1 blend=0 6/7 at=0/0 dep=1/1 ny=-4.55..0.92 ...
```

**26–45 of 60 world draws per frame reach the band** (mean ≈ 29 over 12 samples), spanning **both** combiner
classes in the frame (`cc=12` and `cc=13`), **both** blend states (`blend=0` and `blend=1`), **both** alpha-test
states (`at=0/0` and `at=1/1`), and both depth-written classes. There is no small set of owners and no single
material signature to blame: whatever makes the band brighter is shared by the frame's whole draw population, so
it is **not** a material/plan realization defect. That kills the entire "which draw owns the band → fix its TEV
plan" programme the last three iterations were implicitly pointed at.

The instrument is behaviour-neutral: the capture taken with it armed is `cmp`-identical to iter 132's.

## 3. The interior was never exact — the cell grid hid it

Iter 132's `--cells` grid said "interior 0–3". That is the *cell mean*. Per pixel, in the region where the cell
means agree to 0.2 luma, the two arms are strongly decorrelated:

| region (capture coords) | mae | sd(A) | sd(B) | per-pixel corr |
|---|---|---|---|---|
| `x 100..200` (interior, cell means agree) | 5.31 | 7.1 | 7.1 | **0.37–0.48** |
| `x 0..32` (the band) | 10.86 | 18.8 | 16.6 | **0.73–0.84** |

Two different failure modes, and the table separates them:

* **Interior:** means and standard deviations match, per-pixel correlation is *low*. Per-pixel differences are
  the same magnitude as the signal but average out over a cell — the signature of a **sampling/dither/precision**
  difference (a different texel or a different rounding on every pixel), not of a wrong surface or a wrong
  formula. Any cell-mean metric is blind to it; `mae` counts it, which is why `mae 6.05` exists at all.
* **The band:** correlation is *high* (0.73–0.84) and the local gradient energy is **half** the reference's
  (7.5 → 3.2), i.e. the native arm renders the same structure **blurred and ~11 % brighter**. A blur-plus-lift
  is a *magnification-regime* signature — and the band is the bottom 32 rows of the panel, the nearest
  (maximally magnified) ground in the view.

**Error budget:** the band is 13.3 % of the frame but carries **23.9 %** of the total absolute error (`mae 10.86`
inside, `mae 5.31` outside), and its error is not uniform along the width (capture-y quarters: 8.62 / 9.30 /
12.79 / 12.71) — stronger on one horizontal half, which is where the near ground fills the frame.

## 4. What this retires and what it hands over

**Retired:** (a) the shadow decal as the band's owner; (b) "one draw's TEV plan realizes the band differently" —
half the frame's draws reach the band across every material class; (c) the premise that the interior is exact,
hence every metric derived from cell means.

**Handed over — one falsifiable hypothesis, plus the instrument to test it:** the band is the max-magnification
near field, and the native arm is *blurred and lifted* there. The magnification regime is exactly where a
texel-footprint difference shows and nowhere else, so the next arm is a **near-field sampling** question, not a
material one: the native path samples level 0 with `GPU_LINEAR` min/mag for every draw (`tgfx_c3d.c`, the
`C3D_TexSetFilter(&t.tex, GPU_LINEAR, GPU_LINEAR)` at create time) while the Fast3D arm derives its filters per
draw from the RDP tile (`gfx_citro3d.cpp`'s per-cmd filter snapshot). `TGFX_MF_TEX_POINT` is published only by
the HUD path (`onscrn.c:3675`) so it cannot explain a world draw — but `TGFX_MF_NO_MIP` **is** published by the
world builder (`geometry.c:905`) and is likewise unconsumed on this backend, and a min-filter difference is the
one sampling lever still unmodelled. The measurement that separates them is the same shape as `natcull`: consume
the flag at plan time, tally `[tgfx3ds] natmip mip=0/1 of N`, and A/B the band-restricted mae.

**Metric note (fourth iteration running):** `bad_pct` on this pair is 27.39 % under `max-channel |Δ|>10`
(21.24 / 51.23 / 14.27 % under the other three definitions of `tools/ppm_ab.py`). `mae` remains the verdict
metric and reproduces to four decimals. **New, from §3: report the band-restricted mae beside the total** —
`10.86` in / `5.31` out is the decomposition that tells a sampling fix (band drops) from a precision fix
(interior drops).

## 5. Files

* `port/src/tgfx_c3d.c` — `c3d_census_draw` now returns the draw's NDC bbox and a band flag (`C3D_BAND_NY`),
  `s_cen.band` tally, the `[tgfx3ds] bandc`/`bandd` lines (all `debug 1`, all per-report-window like the wrap and
  cull tallies). No draw decision changed — the capture is bit-identical to iter 132's.
* `turok.cfg` (device, not tracked): `native s1,s2,s3,s4,s5,s7`, `capture_frame 300`, `natcull 0`.
* Artifacts: `/tmp/iter134_nos7.ppm` (S7 retired), `/tmp/iter134_band.ppm` (instrumented, == iter132_B),
  `/tmp/iter130_A.ppm` (reference, reused and re-verified by `mae 6.0475`).

## 6. Patterns applied (vault citations)

* `30-architecture/patterns/the-draw-that-owns-the-differing-pixels-is-not-the-draw-that-makes-the-difference.md`
  — the reason §2 is a *count* and not an attribution. The pattern's own antidote ("remove it and look") is what
  §1 ran for S7; its warning (a pixel owner is a footprint, not a cause) is why "27 of 60 draws reach the band"
  retires the owner programme instead of starting it.
* `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`
  — applied as a *qualification* in §1: the S7 arm being bit-identical proves S7 is not **this** residual; it does
  not prove S7's realization is correct, so S7 stays a latent seam.
* `30-architecture/patterns/before-planning-a-measurement-check-the-run-reaches-it.md`
  — both new lines self-report their population (`bandc … of 60`, `bandd #n …`), so an arm that fires on nothing
  cannot be read as an arm that was never armed; the interval (26–45 over 12 samples) is printed rather than one
  sample being quoted as the number.
* `10-projects/turok/findings/p1-map-residual-sampler-levers-were-create-time-and-the-minified-alpha-is-the-difference.md`
  — the create-time-lever class: the next lever (`TGFX_MF_NO_MIP`) must be resolved at **plan** time and
  re-asserted before the bind, exactly like the wrap rule in iter 130, or it dies on the content-hash shared
  `C3D_Tex` object.
