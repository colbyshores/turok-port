# 3DS-6 — the band's untouched population is per-pixel SCATTER, not a filter (and the control that retires the filter reading)

**Box NOT ticked** (`mae 6.0475` — no renderer change this iteration). The unit is iter 165 §5's named NEXT:
add a population mask to `tools/ppm_ab.py` (`--cond-max N C.ppm`, the mirror of `--by-cond`) and then run the
**existing** `--shift` and `--by-grad` on the population the winv lever does not reach. Both switches ran; the
hypothesis they were aimed at ("fetch/UV/sampling") comes back **refuted in its filter form**, and the reading
that replaces it is stronger because it also explains why every filter lever measured so far was inert.

## 1. The instrument

`--cond-max N C.ppm` keeps only pixels whose ablated-term share `|B − C|` (mean-channel luma — the same
definition `--by-cond` buckets) is `<= N`, and scores everything else in the run over that subset: the frame
`mae`/`bad_pct`/`diff_pct`/`identical`, `--region`/`--partition` tables, `--by-luma`, `--by-grad`, `--shift`,
`--cells`. `build_cond_mask()` (`tools/ppm_ab.py`) is the whole implementation; the population is built once,
before anything is scored, so a run cannot mix populations.

**Neutral when absent, asserted not assumed.** With no `--cond-max` the tool still prints the standing numbers
to the digit: `mae 6.0475`, `bad_pct 27.3875 %`, `max_delta 98`, and the four named regions 8.06 / 1.32 / 9.04 /
9.11 (`--partition`). The mask is the only behaviour that can differ, and `population_n` (`== w*h` when absent)
is printed in `--json` so a masked and an unmasked number can never be confused for one another.

## 2. It reproduces a hand-typed number from the previous iteration

iter 165 §4 quoted the bottom band's *untouched* population as `mae 8.38`, signed `−0.20`, `sdB/sdA 0.978`,
"62 %" — produced by an ad-hoc script that did not reach the tree. `C = /tmp/iter165_B.ppm` (the `nativefogwinv
1` arm) is exactly the lever that defined "untouched", so the mask should reproduce it:

| population | whole-frame keep | band `0,280,240,400` n | A mean RGB | B mean RGB | sd A/B | eq % | `mae` |
|---|---|---|---|---|---|---|---|
| `--cond-max 0` | 55.15 % | 15933 (55.3 %) | 81.1/80.2/64.0 | 80.7/79.8/63.7 | 8.3/8.1 = **0.976** | 1.0 | **8.33** |
| `--cond-max 1` | 63.36 % | 17935 (62.3 %) | 80.8/80.1/63.8 | 80.6/79.9/63.6 | 8.4/8.4 = **1.000** | 1.0 | **8.32** |
| iter 165 prose | ~62 % | — | — | — | **0.978** | — | **8.38** |

Same population, same three decimals within 0.7 %. That is the first time a 3DS-6 population named in prose has
been re-derived from the tree, which is the reason `--cond-max` exists rather than a one-off script.

Two further numbers the mask makes trivially quotable, both needed below:

* the band's whole population is `mae 9.11`; the masked 62 % is 8.32 and `mae` is additive over pixels, so the
  **excluded 38 % carries ≈ 10.4** — the body of the band's error budget is *inside* the fog-inert subset, not
  in the pixels the winv lever touched;
* the masked subset is **1.0 % bit-identical** with `sd A == sd B` and means agreeing to 0.2–0.3 per channel ⇒
  the residual there is a **mean-preserving per-pixel scatter of ±8**, not a photometric shift.

## 3. `--shift`: no displacement, stated with its own scale

`--cond-max 1 … --shift 3` over the band: identity `mae 8.322`, best `(+1,−3)` `mae 8.254`, **gain 0.068** =
0.8 % of the residual, and the top three offsets (`8.254 / 8.259 / 8.262`) are separated by 0.008. A 0.8 % "gain"
whose neighbours are within 0.1 % is what a ±1-pixel edge flip looks like at this population size, not a
registration offset. (Compare iter 159's real one: best `(−6,+10)` at **4.3×** the identity's `mse`.)

## 4. `--by-grad`: the shape is inverted at the low end, and the top bucket needs a control

`sdB/sdA` per reference-gradient bucket, band-only:

| | 0–0 | 1–1 | 2–3 | 4–7 | 8–15 | 16+ |
|---|---|---|---|---|---|---|
| band, **unmasked** (n=28800) | 0.832 | 0.930 | 0.891 | 0.908 | 0.937 | 0.856 |
| band, **masked** `--cond-max 1` (n=17935) | 2.625 (8) | **1.272** | **1.171** | **1.228** | **1.144** | 0.852 |
| interior, **masked** (control, n=34560) | 0.975 | 0.974 | 1.021 | 1.014 | 0.972 | 0.837 (464) |

**The control is what makes this readable, and it was free.** The interior is `mae 1.32` / **58.7 %
bit-identical** — a population the two arms agree on — and it *also* drops to 0.84 in the top bucket. So
`sdB/sdA ≈ 0.84 at |grad| ≥ 16` is a property of the metric (a few hundred pixels where an edge lands a
sub-pixel differently: 464 px in the interior, 4625 in the band), **not** evidence about any mechanism. Any
earlier reading that treated a high-gradient ratio drop as a filter signature was measuring that artefact.

What is left after the control is the **low/mid-gradient** column: interior 0.97–1.02 (flat, as a near-exact
population must be), band **1.14–1.27** — the native arm's pixels vary *more* than the reference's in exactly
the population where the band's residual lives, at equal means.

## 5. Why "more variance" retires the filter family and names sampling POSITION

A filter (bilinear/point/mip, any kernel) and any lerp toward a constant are both **variance-reducing** — they
mix neighbouring or reference values, and mixing cannot add spread. So `sdB > sdA` with `mean B == mean A` and
`1.0 % bit-identical` cannot be produced by a fetch *quality* difference. It is the signature of **per-pixel
independent values**: two samplers reading the *same* texture at *slightly different texel positions*.

That mechanism also explains, in one line, every negative result this programme has accumulated on the band:

* it is **mean-invariant** (averaging a half-texel offset over a surface changes nothing);
* it **scales with magnification** — the band is the frame's max-magnification regime (`tpp ≤ 1`, iter 147's
  measured `0.85, 0.21` texel/px, re-measured 0.61/0.19 in iter 149) where one texel step is a large value
  step, while the interior minifies and averages it away (ratio 0.97–1.02);
* it is **untouched by every filter lever already spent**: mip chain (iters 136/146/158/161 — inert on the band,
  and `mip=0` on the band's owners), wrap/CLAMP (iter 130), per-draw filter selection, and the point-sample
  path (`TGFX_MF_TEX_POINT` is HUD-only);
* and it leaves `sd` *lower* on the band as a whole only because the excluded 38 % (the fog/winv population,
  `mae ≈ 10.4`) carries a genuine contrast loss — the two populations have different shapes, which is why the
  whole-band ratio (0.86–0.94, iter 156's "uniform AC compression") and the masked ratio (>1) disagree in sign.

## 6. Retired / standing

* **Retired:** "the band's untouched population is a **fetch/UV/sampling-quality** difference" — a quality
  difference cannot raise variance. Retirement is scoped to this population (share ≤ 1 against the winv arm),
  which is the only scale at which it was ever claimed.
* **Retired (method):** reading a `--by-grad` top-bucket ratio as a filter signature without a near-exact
  control population beside it.
* **Standing:** iter 164's split (bottom band = fog *amount*, top band = not fog), iter 163's closure of the fog
  scalar family (0.65 % of the error), iter 161's "arm B has no in-frame reference for the 32 native draws",
  iter 157's per-material ranking, iter 151's "23 % of the frame is done".

## 7. NEXT (named, one unit, one boot pair)

The half-texel **centre convention** is the one lane in this family never measured, and iter 134 §5 named it and
moved on: `tgfx_c3d.c`'s texcoord block centres padded UV space with `bias = 0.5/pw` (measured on device in
iter 147 as `bias=0.015625 = 0.5/32`, `us=vs=1.0000`), which is the *same* convention Fast3D→GL applies — but the
two backends apply it at different points in the pipeline (a per-draw uv transform feeding a `s16` attribute vs a
GL uniform + `GL_LINEAR` fetch), so a systematic half-texel difference between them is possible and would be
invisible to every instrument used so far.

Add `turok.cfg nativeuvbias <−1|0|+1>` (in teenths of a texel, folded into the same `uvx` bias the plan already
publishes per material), two arms on the existing frame lock (`warp 2000`, `capture_frame 300`), and score the
**band-restricted** `mae` (9.11) beside the interior's (1.32). Prediction, written before the boot: the band moves
and the interior barely does (magnification-scaling), and the fitted optimum is within ±0.5 texel of `0` if the
conventions already agree — in which case the scatter is the `s16` attribute quantiser (`1/16384` of texture
space, i.e. 1/512 texel at 32×32, which is *below* the half-texel hypothesis and would need a `f32` uv path to
test).

## 8. Build

* **PC and 3DS untouched.** `git status --porcelain` lists exactly one modified file, `tools/ppm_ab.py`
  (host-side only); no C, C++ or Makefile change ⇒ `build_3ds/turok.3dsx` (iter 162 `BOOT_OK`) and the PC tree
  are the artifacts every number above came from.
* Captures (all pre-existing, frame-locked at `warp 2000`, `capture_frame 300`): A `/tmp/iter130_A.ppm`
  `d1faf4ce…` (Fast3D reference), B `/tmp/iter160_B.ppm` = `/tmp/iter161_B.ppm` `9a9100fa…` (native mask),
  C `/tmp/iter165_B.ppm` `6ce5371a…` (`nativefogwinv 1`).

## 9. Reproduce

```bash
A=/tmp/iter130_A.ppm; B=/tmp/iter160_B.ppm; C65=/tmp/iter165_B.ppm
# the standing frame verdict, unmasked (neutrality)
python3 tools/ppm_ab.py $A $B --partition
# the population iter 165 named, and the two switches aimed at it
python3 tools/ppm_ab.py $A $B --cond-max 1 $C65 --region 0,280,240,400 --by-grad --shift 3
# the control that retires the top-bucket reading
python3 tools/ppm_ab.py $A $B --cond-max 1 $C65 --region 96,40,240,280 --by-grad
```
