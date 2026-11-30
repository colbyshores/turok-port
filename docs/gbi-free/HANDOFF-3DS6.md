# HANDOFF — 3DS-6 (3DS device parity): the parked residual

**Status:** PARKED at ledger iteration 211 (2026-11-30T11:43Z). The loop was redirected to the
unbuilt 3DS transports (Phase 3DS-7) on 2026-11-30T13:45Z.
**Written for:** a stronger model that will finish this residual. Everything below is a measurement
that exists in the tree — nothing here is a plan that was never run.
**Rule of use:** this file is the **authority** for 3DS-6. Do not re-derive a retired family; do not
start from the whole-frame `mae` (it is dominated by ~22 lattice probes). If a turn touches 3DS-6,
**update this file in the same turn** — the next model reads it instead of the ledger.

---

## 0. One-paragraph state

The native 3DS arm renders the world. The frame is not yet at parity: the standing A/B row is
**`mae 6.0923`, `bad_pct 27.6052 %`** against a gate of **`mae ≤ 2` and `bad_pct ≤ 0.5 %`**. Almost
all of that number is a small number of lattice probes: **every `cc=12` world material is within
2.1 levels per channel on the mean**, and the interior region is at **`mae 1.32` with 58.7 % of its
pixels bit-identical**. The error that remains is concentrated in a bottom-of-screen **near band**
(the first-person weapon and the near-field world behind it), and the current live hypothesis is
the **shade lane**: the shade arithmetic is provably identical, but the native varying factor
appears **under-modulated in the near band** (native compresses contrast to 0.76 of texture-only
where the reference reaches 0.89). The named next probe (iter 211) is one boot that prints the
factor columns per band owner.

---

## 1. What "done" means (the gate)

From `docs/gbi-free/PROGRESS.md` (3DS-6 box) and `tools/ralph/PROMPT.md` §4 "Verify":

- **Verdict metric: `mae`** (mean absolute error per channel, 0–255) **≤ 2** ("imperceptible";
  ≤ 1 is "correct within rounding").
- **Secondary gate: visible-difference coverage ≤ 0.5 %** — the share of pixels differing by more
  than 10/255. `tools/ppm_ab.py` reports this as `bad_pct`.
- `diff_pct` and `max_delta` are **diagnostics**. `diff_pct` marks a pixel different on any 1-bit
  channel change (a visually identical frame still reports ~50 %); `max_delta` is one worst pixel.
  Do not gate on either.
- **Arm A = `native 0`** (the Fast3D/GBI reference) and **arm B = the native mask** — same 3dsx,
  same frame, same cfg. Frame-locked at `warp 2000`, `capture_frame 300`, top screen 240×400.

## 2. Reproduce a measurement (the instruments)

```bash
# one A/B pair + a stamped row in docs/gbi-free/ab/AB-3DS.md
tools/ralph_3ds_ab.sh --mask s1,s2,s3,s4,s5,s7
tools/ralph_3ds_ab.sh --mask s1,s2,s3,s4,s5,s7 --set nativefog=0 --region 0,280,400,344

# score two PPMs you already have (all switches at tools/ppm_ab.py:1032-1077)
tools/ppm_ab.py A.ppm B.ppm --region 0,280,400,344          # worst region
tools/ppm_ab.py A.ppm B.ppm --partition                     # the four named regions
tools/ppm_ab.py A.ppm B.ppm --by-luma --by-grad
tools/ppm_ab.py A.ppm B.ppm --shift 3                       # displacement
tools/ppm_ab.py A.ppm B.ppm --owner MAP.pgm --owner-log boot.log
tools/ppm_ab.py A.ppm B.ppm --owner-rgb 80,80,64            # per-material, per-channel
tools/ppm_ab.py A.ppm B.ppm --cond-max 1 C.ppm              # population mask (|B-C| <= N)
```

The A/B tool **refuses to report a metric when the two arms are byte-identical** (mask inert ≠
residual zero) and records each arm's md5. **A filename does not identify an arm** — that mistake
cost iterations (see §7).

Device instruments, all `debug 1`-only, all in `port/src/tgfx_c3d.c`:

| what | where |
|---|---|
| per-material owner lattice (`ownermap.pgm`) | `c3d_census_owner` `:3570`, `c3d_owner_dump` `:3629` |
| per-draw shade census (`natshade`) | `c3d_census_shade` `:3203` |
| patch/depth-winner census (`patchc`) | `c3d_census_patch_reset` `:3710` |
| probe modes 1–11 (`nativedrawprobe`) | `:4149` and the probe block `:4546`+ |
| stage ablation (`nativestagepass` 1..6) | `:1860` |
| fog levers (`nativefog`, `nativefogpre`, `nativefogscale`, `nativefogwinv`) | `:2643`, `:2313` |
| mip chain (`nativemip`) | `:759` |

## 3. Where it stands (numbers)

Standing row, `docs/gbi-free/ab/AB-3DS.md` (2026-11-30T10:26Z):

| arm A | arm B | frame | mae | bad_pct |
|---|---|---|---|---|
| `native 0` (`a1541468…`) | `native s1,s2,s3,s4,s5,s7` (`9a9100fa…`) | 300 | **6.0923** | **27.6052 %** |

Region split (A vs B, iter 162, restated at 166):

| region | mae | note |
|---|---|---|
| interior | **1.32** | 58.7 % bit-identical — the world body matches |
| stripe | 8.06 | |
| top band | 9.04 | not fog; `mat 4` is `mip=0` |
| bottom/near band | 9.11 | the residual's mass |

Per-material (`tools/ppm_ab.py --owner-rgb`, iter 154): every `cc=12` world material is ≤ 2.1
levels/channel on the mean (mat 10 `+1.3/+1.1/+1.1` over 2,988 probes; mat 8 `−0.3/−0.7/−0.3` over
8,441). The outliers are the near band's `cc=13` parts:

| mat | mae | signed | sd ratio | reading |
|---|---|---|---|---|
| 29 | 25.59 | −0.84 | 0.93 | keeps mean, loses 7 % detail |
| 30 | 20.99 | **−19.80** | **0.49** | too dark, loses half its detail |
| 31 | 15.48 | **+12.88** | 1.16 | too bright, keeps detail |

## 4. The current reading (iter 211) and what it supersedes

- **Live:** the near band's **shade lane** is the owner of the band's contrast, and specifically the
  **varying factor is under-modulated**: iter 194 measured native band shade compressing contrast to
  **0.76** of texture-only where the reference reaches **0.89**, and forcing shade white overshoots
  the reference (so it is not a scale error). Iter 211 then proved the **arithmetic is identical**
  on every on-panel band draw (`dmax 1`, `ndiff 0`) and that the band's population is **7 unlit
  world draws + 4 lit viewmodel draws** — so iter 194's white-shade ablation moved the *shade
  source* lane, not the lighting. **Conclusion: the inputs to identical arithmetic differ.**
- **Superseded (keep the observations, retract the inferences):** "one frame-wide mechanism";
  "the residual is the TEV chain"; "the band is fog"; "the band is a filter/mip deficit"; "the
  band is a displaced peak"; "the covering set/overdraw explains the opposite signs".
  Iter 155 refuted the covering set, iter 156 the live light set, iter 160 the displacement,
  iter 191 the texture substitution (the three "substituted" world textures were **one source
  decoded at two heights** — the engine's mip pyramid loaded as rows; repairing it collapsed the
  substitution onto the native texture identity **and parity did not move**).
- **Two populations, different shapes:** with the fog lever's untouched population masked
  (`--cond-max 1`, iter 166) the excluded 38 % of the band carries ≈ **10.4** while the masked 62 %
  carries **8.32**. Whole-band and masked `sd` ratios disagree in sign — always state the population
  a number is computed over.

## 5. Retired families — do not re-derive

Each row is a measurement with a finding file under `docs/gbi-free/findings/`.

| iter | retired | finding |
|---|---|---|
| 123–125 | "native world invisible" as a fog/state-shadow effect | `3ds6-native-world-emits-no-visible-fragments.md`, `3ds6-frame-locked-device-capture.md` |
| 126 | geometry/transform (clip census: `zNear 0.0 %`) | `3ds6-depth-remap-and-the-clip-census.md` |
| 127 | the TEV chain as the eraser; end-of-frame probes as state answers | `3ds6-the-tev-chain-is-what-erases-the-world.md` |
| 128 | **the eraser: write mask + inverted depth compare** (fixed) | `3ds6-the-write-mask-and-the-inverted-compare.md`, `3ds6-the-geometry-was-never-the-problem.md` |
| 129–132 | flat fog, unbound second tile, clamp/wrap rule, viewport | `3ds6-the-world-was-behind-a-flat-fog-and-an-unbound-second-tile.md`, `3ds6-the-wrap-rule-landed-and-moved-nothing.md`, `3ds6-the-viewport-was-already-the-full-panel.md` |
| 133 | back-face cull | `3ds6-the-cull-divergence-is-real-and-not-the-residual.md` |
| 134 | the S7 shadow decal | `3ds6-the-edge-band-has-no-draw-owner.md` |
| 135–136, 144 | the mip chain as the band's owner | `3ds6-the-mip-chain-drops-the-interior-and-leaves-the-band.md`, `3ds6-the-mip-chain-is-not-the-bands-owner-and-the-residual-is-a-value-difference.md` |
| 138–139 | per-region photometric lift; displacement | `3ds6-the-residual-is-a-coherent-lift-and-the-near-leg-is-now-consumed.md`, `3ds6-the-scanline-refutes-the-displacement-and-the-error-mass-is-the-world.md` |
| 140, 162–165 | fog **placement**, the uniform fog **scale family**, the behind-camera fog rule | `3ds6-the-fog-placement-is-not-the-residuals-owner.md`, `3ds6-the-fog-scalar-family-is-worth-one-percent-and-the-per-pixel-fit-is-overfit.md`, `3ds6-the-behind-camera-fog-rule-is-real-and-the-band-is-not-fog.md` |
| 141–145 | "the band is a mix to the ambient shade constant"; one owner material | `3ds6-the-viewmodel-residual-is-a-mix-to-the-shade-constant.md`, `3ds6-the-viewmodel-cells-belong-to-near-field-world-draws.md`, `3ds6-the-patch-is-a-coplanar-unlit-pair-and-the-residual-is-fog-shaped.md` |
| 143 | "one TEV stage owns the band" (ablation raises it at every stage) | `3ds6-no-single-stage-owns-the-band-and-unit-1-is-unbound-but-unused.md` |
| 147 | any filter/mip mechanism in the band (owners sample ≤ 1 texel/px) | `3ds6-the-bands-owners-sample-at-most-one-texel-per-pixel.md` |
| 148–149 | the pixel map itself (axes were crossed; corrected) | `3ds6-the-capture-map-had-its-axes-crossed.md`, `3ds6-the-sampled-texel-and-the-flipped-pixel-map.md` |
| 151–152 | the shade lane as the *whole frame's* AC owner | `3ds6-the-frame-residual-is-a-per-material-ac-deficit-and-the-mip-lattice-does-not-own-it.md`, `3ds6-the-shade-lane-is-not-the-ac-owner-and-the-default-arm-stays-byte-identical.md` |
| 155 | **covering set / overdraw** (residual as strong with no second cover) | `3ds6-the-covering-set-is-refuted-and-the-tex-column-was-reading-the-wrong-tile.md` |
| 156 | the live light set (0 of 4 lit draws would change) | `3ds6-the-light-set-is-refuted-and-the-cc13-plan-is-correct.md` |
| 157–159 | "drawn twice"; the 16 px displaced peak | `3ds6-the-double-draw-lead-was-the-untimed-instrument-and-the-frame-band-has-no-mip-chain.md`, `3ds6-the-band-is-one-lit-combiner-and-a-16-px-displaced-peak.md` |
| 160 | texedge alpha cutoff (3 of 32 draws, 72 px) | `3ds6-the-texedge-cutoff-is-not-the-stripe-and-its-population-is-three-draws.md` |
| 161–162 | "arm B has no in-frame reference"; the fog stage as a candidate | `3ds6-the-world-is-the-mask-and-the-fog-gate-agrees.md`, `3ds6-the-fog-stage-is-required-in-every-region-and-the-interior-is-native-after-all.md` |
| 163 | per-pixel fog fit (overfit; family worth < 1 %) | `3ds6-the-fog-scalar-family-is-worth-one-percent-and-the-per-pixel-fit-is-overfit.md` |
| 164 | "the two heavy-fog bands are one mechanism" | `3ds6-the-twin-bands-are-not-twin-mechanisms-the-bottom-is-a-fog-amount-deficit.md` |
| 166 | "the band's untouched population is a sampling-quality difference" | `3ds6-the-untouched-band-population-is-scatter-not-a-filter.md` |
| 188–191 | **texture identity**: the three substituted world textures are one source at two heights; the repair moves parity by ~0 | `3ds6-the-42-row-height-is-the-engine-mip-pyramid-loaded-as-rows.md`, `3ds6-the-reference-upload-height-is-the-tile-height-not-the-span.md`, `3ds6-iter191-the-mip-height-repair-collapses-the-substitution-and-parity-does-not-move.md` |
| 193 | `nativefogscale` as a band instrument (factor clamp-pinned: 4× moves 0 of 16,000 px) | `3ds6-the-fog-factor-is-pinned-and-the-residual-has-three-owners.md` |

## 6. The named next probe (iter 211 → one boot)

Add **`fa`/`fc`** to the `patchc`/owner census for the **seven unlit band owners** — the native
varying factor and the interpreter's factor expression evaluated on the **same `mp`** (both are
already computed by the patch column, so this is a print, not new math). Read whether the native
factor is **saturated at 1.0** where the interpreter's is not. That is the difference between "the
band is painted with its own texture" and "the band is painted with a constant" — and iter 194/211
have already narrowed it to the shade *source* lane.

- **Prediction:** the unlit owners' native factor sits at 1.0 and the reference's does not ⇒ the
  fix is in how the unlit material's shade source is resolved at plan time
  (`c3d_plan_build`, `port/src/tgfx_c3d.c`, the `shade`/`lit` resolution), not in the TEV chain.
- **Falsification:** factors agree ⇒ the residual is downstream of the shade input: re-open the
  vertex attribute packing (`uvx`/colour lanes) for those four lit viewmodel draws, with the
  s16-quantiser branch from iter 166 (`nativeuvbias`, teenths of a texel, never measured).
- **Cost:** one boot (~1–3 min 3DS build + ~1 min emu) — well inside the loop's 20-minute cap.

## 7. Traps that cost iterations

1. **A probe appended at the end of the frame cannot answer a state question.** It loses depth to
   the frame's own already-drawn content (iter 127). Put the probe in stream order.
2. **A filename does not identify an arm.** `/tmp/iter145_A.ppm` was byte-identical to the *native*
   capture. Always carry the mask + overrides + md5 (`docs/gbi-free/ab/AB-3DS.md`).
3. **A byte-identical pair means "the lever was inert", not "residual zero".** The A/B tool exits 8.
4. **A `--by-grad` bucket ratio without a near-exact control is a metric artifact** (iter 166: the
   top bucket's 0.85 reproduces on a bit-identical interior).
5. **A quality difference cannot ADD variance.** Check the sign of the `sd` ratio before naming a
   filter (filters and lerps only reduce variance).
6. **State the population** behind any masked number (`--cond-max`; `population_n` in `--json`).
7. **The emulator is not a hardware oracle.** Anything silicon-decided belongs in `HW_ORACLE.md`,
   not in a verdict (see §8).
8. **Do not weaken the measurement to pass.** Thresholds are derived from the measurement and
   recorded beside the numbers.

## 8. What only hardware can settle (do not spend emulator turns here)

`docs/gbi-free/HW_ORACLE.md` — rows H1–H4 are the device run's checklist for the native arm:

- **H1** alpha==0 fragments on blended draws must be discarded (PICA intermittently renders them
  opaque; the emulator always honours alpha 0).
- **H2** identical register state must not be re-issued per draw (the quirk that freezes hardware).
- **H3** no depth clamp — the weapon stays on top by a mid-frame z-clear; **the native arm has no
  equivalent yet** (H3 is H, open).
- **H4** no anisotropic filtering — mip chain + per-material LOD; 3DS-4 shipped level 0 only.

## 9. What comes after 3DS-6 (the rest of the deliverable)

3DS-6 is the *quality* gate. The native path still cannot *be* the 3DS renderer until the six
transports exist — see **Phase 3DS-7** in `docs/gbi-free/PROGRESS.md`: S6 sky, S8/S9 particles+FX,
S10 HUD/text, S11 automap, S13 tint, then the capability gate. After that: P5 cleanup + acceptance,
`tools/bake_3ds.py` (Phase 5b), and the Phase 6 perf pass. The 3DS-4 mip/FCRAM budget gap is named
open there too.

## 10. Provenance

- Ledger: `docs/gbi-free/LEDGER.md` (iterations 123–211 are the 3DS-6 record).
- Findings: `docs/gbi-free/findings/3ds6-*.md` (46 files) — the vault copies live under
  `10-projects/turok/findings/`.
- A/B history: `docs/gbi-free/ab/AB-3DS.md`.
- Hardware register: `docs/gbi-free/HW_ORACLE.md`.
- Artifacts on this machine (may be wiped): reference `/tmp/iter130_A.ppm`, native
  `/tmp/iter153_fs100.ppm`, owner lattice `/tmp/iter151_own.pgm`, material table
  `/tmp/boot_iter146.log`. **Re-capture with `tools/ralph_3ds_ab.sh` rather than trusting /tmp.**
