---
title: "3DS-6 — the viewmodel rect has ONE lit combiner as its owner, and the 'crushed highlight' is a ~16 px displaced peak plus ~13 % amplitude"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 159
confidence: medium
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, probe-lattice, displacement, metric]
---

# 3DS-6 — the rect's owner is one lit combiner; the highlight deficit is a displaced peak

**Box NOT ticked.** Device parity is still `mae 6.0475` / `bad_pct 27.3927 %`. This iteration is
**measurement-only**: it changes no render behaviour, and the device pair came back with **byte-identical md5s**
to the recorded baseline (`A=d1faf4ce…`, `B=fea50491…`), which is the proof of that claim rather than a promise.

It contributes three things:

1. An **offline** decomposition of iter 158's already-captured pair (zero boots) that replaces "the highlights are
   crushed" with a sharper statement: the native arm's peak is **16.7 px away** from the reference's and is
   **12.7 % lower**. Misregistration dominates the mean-over-bright-cells statistic.
2. The **probe lattice** instrument (24 probes over the rect, one boot pair) and what it settles: the whole rect —
   both arms' blobs — is covered by **three materials, ONE combiner, all lit**. The "a different material owns that
   pixel" reading is dead.
3. Two honest **negative** results about the instrument itself: a plane-gradient fit cannot see a 6–10 px
   displacement at an 8×12 px lattice (R² = 0.25), and `pred` is structurally uninformative for a `lit=1` owner.
   The NEXT step is therefore named to be a *denser* sampler, not more probes of this kind.

## 1. Offline first: the same pair, measured before any device time

`/tmp/iter130_A.ppm` (reference, `native 0`) and `/tmp/iter130_B.ppm` (native) already existed, so the band's
structure was derived from them with **no boot spent**. Rect `0,280,48,320` (the sub-rectangle iter 158 named):

| measured | value |
|---|---|
| bright population (A luma ≥ 120) | **181 px**, x 12..43, y 280..310 |
| A bright mean RGB | (171.1, 126.9, 78.7) |
| B bright mean RGB | (119.8, 81.2, 39.4) |
| **A − B over those px** | **(+51.3, +45.7, +39.3)** ⇒ tint (1.000, 0.891, 0.766) — a warm near-neutral lobe |
| A − B over the rest of the rect | (−5.1, −4.2, −3.6) — the native is slightly *brighter* there |
| residual by A's own luma | −16.9 (20–39), −12.5 (40–59), −11.4 (60–79), −3.7 (80–99), **+19.7 (100–119), +39.2 (120–139), +59.9 (140–159)** |
| local high-pass at A's bright cells | A **+2.24**, B **+0.15**; \|hp\| A 2.6 vs B 1.34; in the rest of the rect \|hp\| is **4.02 both** |
| 15×15 patch match, A patch at (20,303) | best **(−6, +10) mse 418.7** vs **identity 1797.0** (4.3×); top-6 cluster (−5,+9)…(−7,+10) |
| centre block (120,200) | **mse 0.0** — bit-identical, so there is no global shift/scale |

The luma-bucket column has a **cross-over at A ≈ 90**: below it the native is brighter, above it darker. That is
a ceiling, not a gain and not a mix-to-a-constant (a mix would lift the dark end and pull the bright end *toward*
the constant, monotonic in one direction; this reverses sign).

### 1.1 The number that reframes it

A 5×5 box mean (noise-free peak) over the rect:

| | value | at |
|---|---|---|
| A (reference) | **137.6** | (20, 303) |
| B (native) | **120.1** | (4, 314) |
| cross-read: B at A's peak | **75.8** | (20, 303) |

So both statements are true and they are not the same statement:

* **Displacement.** The native peak sits **16.7 px** from the reference peak (Δx = −16, Δy = +11), consistent with
  the patch match's (−6,+10) and with the ASCII dump's two blobs (A at x≈14–22, y≈300–312; B at x≈0–16, y≈313–320).
  At the reference's own peak the native has only 75.8 — a mid-dark value — which is why "mean over A's bright
  cells" reads as a 51-luma deficit.
* **Amplitude.** After removing the registration, the peak itself is **12.7 % lower** (137.6 → 120.1). A real but
  much smaller effect than the bright-cell mean implied.

"Highlights are crushed" was therefore two effects stacked, and the larger one is a **~16 px registration
difference in a single shading path** (see §3), not a lost highlight.

## 2. The instrument: a 24-probe lattice over the rect

`C3D_PATCH_*` in [port/src/tgfx_c3d.c](../../../port/src/tgfx_c3d.c) now describes a **6×4 lattice** instead of one
centre point (`C3D_PATCH_NX/NY/NP`, probes at x 4..44 step 8, y 284..320 step 12 — placed on both blobs). Each
`patchp` boot-log line carries its probe's **capture** coordinate (`at=`), the covering draw (nearest z first),
and the columns iter 158 asked for: `cc`, `lit`, `sh`, `txs` (sampled texel byte-sum), `cv1`/`cv2`
(`c3d_stage_const`, the folded stage-1/2 constants), `bl=on/src/dst`, `nst`, `unsup`.

**Order matters and is a rule, not a detail:** the loop is *triangle-then-probe* with a per-triangle NDC bbox
prune, not *probe-then-triangle*. A ~10⁴-triangle frame at 24 probes would otherwise transform every vertex 24×;
pruning keeps the census at the vertex loop's cost — the same shape `c3d_census_owner` already uses.

`tools/ppm_ab.py --patch-log FILE` joins the lines to both captures and prints, per covering entry, A and B at the
probe pixel plus `|pred−A|` / `|pred−B|`. That split is the two-branch attribution:

* `|pred−B| ≪ |pred−A|` ⇒ the CPU model reproduces the **native** arm ⇒ the deficit is in the model's *inputs*;
* `|pred−A| ≪ |pred−B|` ⇒ the model reproduces the **reference** ⇒ the GPU is not executing that model there
  (state / TEV / blend — a backend bug).

## 3. The boot: what the lattice settles

One pair, `tools/ralph_3ds_ab.sh --no-build` (A = `native 0`, B = `native s1,s2,s3,s4,s5,s7`), both arms
`BOOT_OK`, `warp 2000`, `capture_frame 300`, `VERDICT: AB_OK`, cfg restored.

```
[tgfx3ds] patchc f=300 entries=36 rect=0,280,48,324
```

**36 covering entries over 20 of the 24 probes.** The four uncovered probes are `p=17 (44,308)`, `p=21 (28,320)`,
`p=22 (36,320)`, `p=23 (44,320)` — the lattice's bottom-right is *outside the silhouette*, so a rect is not a
proxy for "the model" and the offline population (A's bright pixels) is the only reliable mask.

Every one of the 36 entries reports:

| column | value over all 36 entries |
|---|---|
| materials | **{29, 30, 31}** |
| combiner | **13** (one value) |
| `lit` | **1** (every entry) |

That is the ownership answer, and it is a *negative* for the covering-set family: the band is **not** "a different
material is drawing over it" and not "an overdraw set". One combiner, three parts of one model, one shading path.
The residual is inside that path — transform, texcoord, or shade.

Winner rows (`i=0`, the nearest z — the draw the PICA's LESS test keeps):

| | value |
|---|---|
| mean \|pred−A\| | **30.6** |
| mean \|pred−B\| | **38.4** |
| mean residual (B−A) | **+0.58** (sd 22.73) |
| signs | 11 positive / 9 negative |
| mean A luma / B luma | 76.4 / 77.3 |

**The mean residual over the lattice is +0.58 with the two arms' mean luma within 0.9 of each other.** So inside
this rect the residual has *no signed mean at all* — it is entirely local (sd 22.7). An intensity lift would show
a signed mean (iter 134's dark-mass lift measured +5.65/+10.13); a displacement shows zero mean and high local
variance. This is consistent with §1's displacement and inconsistent with "a lift reaches the rect".

## 4. Two negative results about the instrument (recorded so they are not re-run)

1. **`pred` is structurally uninformative for a `lit=1` owner.** `30.6` vs `38.4` — neither small — says nothing,
   because a lit draw's shade is computed in the vertex shader and the census's `cn` lane is then the *vertex
   colour*, not the shade. `tools/ppm_ab.py` **refused to emit a verdict** for exactly this reason: both summary
   groups printed `no unlit winner probes`. Absence reported as absence, not as zero. Before `pred` can adjudicate
   here, the census must carry the shader's lit shade (or the draw must be compared only on unlit populations).
2. **A 24-probe lattice cannot measure the displacement.** Regressing the winner residuals on a ±3 px plane fit of
   A's luma gradient gives an implied shift of **(−3.08, +1.34)** at **R² = 0.254** (variance 517.2 → 385.8). The
   probe spacing is 8×12 px and the feature is ≥ 6 px, so the lattice **aliases** against the blob — visible
   directly in the column: at x=20 the residual alternates +1.0 (y 284), −36.0 (296), −12.0 (308), −10.7 (320).
   More probes of this kind would not help; the sampling interval is the problem, not the count.

## 5. What this changes, and the next unit

* **Retired:** "the highlight population is crushed ⇒ an intensity/tonemap difference in the band." Reframed as
  **registration (−16,+11) plus a 12.7 % peak-amplitude loss**, both inside one lit combiner.
* **Retired:** "two materials fight over the band" (as a covering-set hypothesis). No. One combiner, `cc=13`.
* **Survives and is now leading:** a ~6–16 px **transform difference on the viewmodel path**, whose amplitude
  consequence is small. The falsifiable prediction: a 1-px scanline through the blob must show B's edge profile
  match A's **shifted**, with the peak amplitude within ~13 %.
* **NEXT (named, one unit, one boot pair):** replace the lattice with a **1-px scanline** — 48 probes at
  y = 303, x = 0..47 (the offline patch centre's row) — so that `ppm_ab.py` reads a contiguous A vs B slice of the
  same three materials and the edge offset is measured, not inferred. Same census, same cost class (bbox-pruned),
  one boot pair. Do **not** add a second lattice dimension before this is done.

## 6. Rules this iteration re-confirms

* A measurement-only change must prove inertness by **md5 on the device pair**, not by inspection. Both arms
  reproduced the baseline md5s exactly, so `mae 6.0475` after the change is the same number, not a coincidence.
* **A rect is not a mask.** 4 of 24 probes had no covering draw: any statistic defined over the rectangle
  (`--region`, `--by-luma`) mixes in background pixels, and the honest population is the one derived from a
  capture (A's bright set), not from the geometry of the rectangle.
* **Sample interval is a measurement property.** A displacement finer than the probe spacing is invisible to a
  gradient fit no matter how many probes are placed (R² = 0.25 here). Choose the interval from the effect size
  (6–16 px ⇒ 1 px scan), not from the budget.
* **An instrument that cannot decide must say so.** `--patch-log` printed no verdict for `lit=1` owners; the
  alternative — averaging an uninformative `pred` — would have produced a confident wrong branch.
