---
title: "3DS-6 — the frame's two heavy-fog bands are NOT one mechanism: the bottom band is a pure 1.5× fog-amount deficit (reference's w<0 rule), the top band is not fog at all"
type: finding
status: active
created: 2026-12-03
updated: 2026-12-03
source: ralph
iteration: 164
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, fog, owner-lattice, metric, tooling]
---

# 3DS-6 iter 164 — the named NEXT answered, and the answer splits the twin bands apart

**Box NOT ticked** (`mae 6.0475`, no renderer change). The unit is iter 163 §5's named NEXT: *what makes
the same fog share exact in the interior and 4× worse at the frame's vertical extremes?* Run the existing
owner lattice restricted to the two heavy-fog populations. Doing so required one small tool addition
(scoped owner tables), then produced a **cross-tabulation**, a **region-resolved fog-scale sweep**, the
**projection with its nulls per region**, and finally a **signed `k`** that names the mechanism — all at
zero boot cost (all three captures and the owner map are already on disk).

★ The headline is a *split*: the two bands the previous three iterations treated as one population are two
different mechanisms. The bottom band is the fog **amount** (reference 1.54× native) and the top band is
**not fog** at all.

## 1. Artifacts — no C/C++ changed, no boot spent

| role | file | md5 | arm |
|---|---|---|---|
| A | `/tmp/iter161_A.ppm` | `d1faf4ce…` | `native 0` (reference) |
| B | `/tmp/iter161_B.ppm` | `9a9100fa…` | `native s1,s2,s3,s4,s5,s7` (shipped default) |
| C | `/tmp/iter162_fog0.ppm` | `4db069ea…` | the same as B with `nativefog 0` |
| owner lattice | `/tmp/iter157_own.pgm` | `24x40` | `native 0x5f`, `f=300`, `probes=595/960 mats=32` |
| ownmat table | `/tmp/iter159_B.log` | — | the `ownmat <id> cc= … fl= … nst= … fog= … tex= …` lines |

`git status --porcelain` for this iteration lists **no C/C++ file, no Makefile and no `port/` source**: the only
tracked non-docs modification is `tools/ppm_ab.py` (plus this iteration's docs). The renderer, both Makefiles
and every compiled source are untouched, so `build_3ds/turok.3dsx` and the PC tree are the same artifacts the
numbers came from. `port/` source is byte-identical between iter 157 (the owner map's build) and iter 163
(`git log -- port/` shows only docs commits), so the iter-157 owner map is valid for the iter-161 B arm; its
`probes=595/960 mats=32` at `f=300` matches iter 159/161's arm-B logs exactly.

Identity numbers reproduce before any new measurement is believed: `6.0475 / 27.3875 %` (A↔B) and the
per-region table below is bit-for-bit iter 162's.

## 2. The tool addition — scoped owner tables

`--owner`/`--owner-loser`/`--owner-rgb` accumulated over the whole lattice. The named NEXT needs
**(region × fog-share)** scoping, so `tools/ppm_ab.py` gains three switches, threaded through the shared
lattice loop (`owner_cell_in_scope`, applied to every `--owner*` analysis):

* `--owner-rect X0,Y0,X1,Y1` — keep only lattice cells whose **capture-space centre** is inside the rect.
* `--owner-cond C.ppm` + `--owner-share N` — keep only cells whose centre's `|B − C|` mean-channel luma
  (the same definition `--by-cond` buckets) is at least `N`.

Together they ask exactly iter 163 §5's question: *same fog-share band, different screen position — are the
owners the same materials?*

```
tools/ppm_ab.py /tmp/iter161_A.ppm /tmp/iter161_B.ppm --owner /tmp/iter157_own.pgm \
  --owner-cond /tmp/iter162_fog0.ppm --owner-share 16 --owner-log /tmp/iter159_B.log \
  --owner-rect 0,280,240,400         # → the bottom band's heavy-fog owners
```

## 3. The answer to iter 163 §5 — the owners DIFFER, but overdraw is not the cause

Per-material residual over the owner lattice, cells with fog share ≥ 16 only, one collapsible table per
region (`mae`, `sdB/sdA`, signed `B−A`, then the material's `cc`/`fl` from the `ownmat` table):

| region | owner mats (cells, `mae`) | descriptor |
|---|---|---|
| **interior** (96,40→240,280) | **15** (47, **1.66**), **6** (45, 4.29), 9 (12, 1.38), 5 (8, 1.27), 17 (2, 1.06), 16 (3, 1.00), 4 (1, 5.67) | 15/6 = `cc12 fl5 tex5 32x32 mip1` |
| **top band** (0,0→240,40) | **4** (7, **12.14**), **2** (4, 11.47), **6** (11, 8.24) | 4 = `cc13 fl00001401 tex3 64x64 **mip0**`; 2 = `tex1` |
| **bottom band** (0,280→240,400) | **10** (39, **12.49**), **8** (7, 10.92), 22 (19, 5.89), 16 (2, 3.13), 23 (7, 3.09) | 10/22/23 = `tex5 32x32 mip1`; 8 = `tex1` |
| stripe (0,40→96,280) | 2 (6, 5.11), 8 (15, 2.98) | |

**★ The owners are different draws.** The interior's heavy fog is essentially all mats **15 and 6** (`mae`
1.66 / 4.29). The bottom band's heavy fog is **mats 10/8/22/23 — none of which appear in the interior's
heavy-fog population** — and mat 10 alone is `mae 12.49`. The top band's is **mats 4/2/6**.

**★ But `--owner-loser`'s "over" group is not required**, i.e. the split is not overdraw: the bottom
band's `mat 8` cells are `loser=0` (a single surface, nothing stacked behind) and still `mae` 16–18, and the
top band's `mat 2`/`mat 6` cells are `loser=0` at 11–15. (The `mat 10` cells *are* `loser=11` — overdraw —
but the residual is already present on the single-surface cells, so coverage cannot be the whole story.)

**★ And the material KEY is identical across the split** — mat 10 (bottom) and mat 15 (interior) are both
`cc=12 fl=00000005 nst=3 fog=1 tex=5`, with byte-identical UV transform (`uv=0.000061,0.000122
q=0.0625,0.1250 dim=32x32`). Only the draw *id* differs (different geometry sections of one key). So by the
NEXT's own rule — *same material ⇒ it is the per-vertex fog factor varying across that material's triangles,
move to the vertex stage* — the search moves to the vertex stage. §5 then proves that.

## 4. Region-resolved fog scale — the interior is exactly 1.00, both bands want more (but see §6)

`--sweep-scale C.ppm --region …` predicts the whole `B(s) = B + (s−1)(B − C)` family per region:

| region | `s = 1.00` | optimum `s` | `mae` gain |
|---|---|---|---|
| interior | 1.3180 | **1.00** | 0 (already exact) |
| top band | 9.0421 | 1.30 | 9.04 → 8.42 |
| bottom band | 9.1117 | 1.25 | 9.11 → 8.32 |
| stripe | 8.0638 | 0.85 | 8.06 → 7.98 |

iter 163 §3's whole-frame optimum (`s = 1.05`, worth 0.65 %) is revealed to be the **collision** of a
*perfect* interior (1.00), a stripe that wants 0.85, and two bands that want ~1.25–1.30. The interior's
"exactness" is genuine, not an averaging artifact: at `s = 1.00` the sweep is flat and its `mae` is unchanged.

★ A caution the next section immediately earns: the two bands having *similar* optima (1.25 vs 1.30) invited
the reading "both bands are a fog-magnitude deficit". §6 refutes that for the top band.

## 5. The projection, per region — only the BOTTOM band's residual is the fog direction

`--project C.ppm --region …` (per-pixel free `k`, with its mandated nulls), share ≥ 8 population:

| region | real reached | null reached | **excess** | verdict |
|---|---|---|---|---|
| bottom band | 87.1 % | 78.0 % | **+9.0 pp** | residual **lies on the fog axis** |
| top band | 76.9 % | 75.1 % | **+1.7 pp** | ≈ null — **not** fog |
| interior | 69.0 % | 73.6 % | **−4.6 pp** | worse than null — **not** fog (and tiny: 2.71) |

So the bottom band's heavy-fog residual is the fog term, but the top band's — at a *comparable* `s` optimum —
is **not**. The top band is a base/texture difference (its owners are `mat 4`, the only share≥16 owner with
`mip=0` and a 64×64 texture, plus `mat 2`/`6` at `tex1`); the top-band reading is a **separate unit**, not a
fog-magnitude one. Note also the interior's residual is *anti*-aligned with the fog direction, i.e. it is
noise-level at 2.71 and not the fog at all.

## 6. The signed `k` — the bottom band is a PURE fog-AMOUNT deficit, reference ≈ 1.54× native

The projection is sign-free (`k` free, the fit is on `|·|`). A **signed** per-cell `k` fixes the direction
*and* tests whether the difference is amount or colour:

```
per bottom-band share≥16 cell:  k_c = <A−B, B−C>_c / <B−C, B−C>_c   per channel c
B = T(1−f_B) + F f_B (native)   A = T(1−f_A) + F f_A (reference)   C = T  (C is the nativefog 0 arm)
⇒  A−B = (f_A−f_B)(F−T),  B−C = f_B (F−T)  ⇒  k = f_A/f_B − 1
```

40 deep-bottom (cy ≥ 340) share≥16 cells: **`k = +0.538`** (min +0.216, max +0.928), and the **per-channel
spread is 0.056 on average** (max 0.224) — a single number per cell across R/G/B. A channel-consistent
positive `k` means:

* **`f_A ≈ 1.54 · f_B`** — the reference's fog factor is ~1.54× the native's in the bottom band, i.e. the
  native arm is **under-fogged**, exactly the `s > 1` direction §4 found. (Consistent with §4's region
  optimum 1.25 and the *per-cell* optima that span 1.20–1.85, mean 1.53, sd 0.16 — the deficit varies
  triangle to triangle, which is why one global `s` only bought 0.79 of `mae`.)
* the small per-channel spread says it is a **pure fog AMOUNT** difference, not a combiner/texture colour
  error. The bottom band's `sdB/sdA < 1` (0.76, 0.43) is the same fact as a contrast loss: B is lerped less
  toward the fog constant.

## 7. The mechanism — the reference force-fogs BEHIND-CAMERA vertices; the native shader has no such rule

The two arms compute the fog factor with the *same* formula — `clamp(z/w · mul + off, 0, 255)/255`, ridden on
`PRIMARY.a` — and the depth-remap compensation `fogv = (2·fm, fm+fo)` is algebraically exact
([`port/src/tgfx_c3d.c:2229`](../../../port/src/tgfx_c3d.c) folds `z'=(z−w)/2` into the mvp; the shader
un-remaps it at [`port/fast3d/shaders/tgfx_native.v.pica:215-235`](../../../port/fast3d/shaders/tgfx_native.v.pica)).
So the only remaining difference is *what happens at the vertices*, and the reference has one rule the native
shader lacks:

```c
// port/fast3d/gfx_pc.cpp:1751-1760  (the Fast3D reference)
float winv = 1.0f / w;
if (winv < 0.0f) {
    winv = std::numeric_limits<int16_t>::max();   // ★ w < 0 (behind the camera) → winv = 32767
}
float fog_z = z * winv * rsp.fog_mul + rsp.fog_offset;   // → saturates to 0 or 255
d->fog = clampf(fog_z, 0.f, 255.f);
```

A vertex **behind the camera** (`w < 0`) is forced to a saturated fog factor (0 or 255 depending on the sign
of `z·mul`) in arm A; the native vertex shader instead computes `rcp(w)` on the negative `w` and lands on
whatever the clamped `z/w` gives — an *under*-fogged value. The near ground plane at the **bottom of the
frame** is exactly where the visible triangles have one or more vertices behind the camera (the ground
continues past your feet), so the near-plane-crossing fragments interpolate between a reference-saturated
vertex and a native-under-fogged one. That predicts, and matches, every observation:

* **interior** — all vertices in front (`w > 0`), the rule never fires ⇒ `k ≈ 0`, `s = 1.00`, residual
  tiny (2.5) and not fog-aligned (−4.6 pp). ✓
* **bottom band** — behind-camera vertices common ⇒ the reference pulls the factor up, native under-fogs
  ⇒ `k = +0.54` (f_A ≈ 1.54 f_B), channel-consistent, per-triangle variable (1.20–1.85). ✓
* **top band** — distant geometry, **no** near-plane crossing ⇒ the rule never fires ⇒ the top-band residual
  is **not** fog-aligned (+1.7 pp), whatever its `s` sweep says. ✓

**Ruled out as the mechanism (so it is not over-claimed):**

* **the near-clip split** — [`gfx_pc.cpp:1844-1904`](../../../port/fast3d/gfx_pc.cpp) Sutherland-Hodgman-splits
  straddling triangles and interpolates `fog` at the inserted vertex (line 1808), but subdividing a triangle
  and interpolating a per-vertex attribute is **interpolation-invariant**, so the split does not change the
  fog field. Only the `winv<0` substitution (which changes the *inserted vertex's value at the source*) does.
* **precision** — the PICA vertex shader is f32 and the reference stores `uint8`; the native clamps to
  `[0,255]` then `·1/255` too. No f24 collapse, no quantisation gap.
* **sign of the remap** — checked: `z' = (z−w)/2`, `w' = w`, `fogv = (2fm, fm+fo)` recovers `fm·z/w + fo`
  exactly ([`tgfx_c3d.c:3132`](../../../port/src/tgfx_c3d.c) does the inverse `z = 2z' + w` in the CPU probe).

## 8. Retirements, non-claims, and the named next unit

**Retired:**
* *"the frame's two heavy-fog bands are one mechanism."* Refuted: bottom +9.0 pp fog-aligned, top +1.7 pp
  (≈ null), interior −4.6 pp. Same `s`-sweep optimum, different mechanism.
* *"the band residual needs overdraw."* Refuted: `mat 8` (bottom) and `mat 2`/`6` (top) are `loser=0`
  single-surface cells carrying `mae` 10–18.
* *"the band split is a material-key difference."* The key is byte-identical (mat 10 vs mat 15: `cc12 fl5
  tex5`, same UV); only the draw id differs.
* *"iter 163 §3's 0.65 % scalar ceiling means the fog lever is dead."* Sharpened: the *frame* optimum is a
  collision of interior 1.00 / stripe 0.85 / bands 1.25–1.30, but the bottom band is a genuine **1.54×
  amount deficit** (`k`), so the fog is not merely globally mis-scaled — it is mis-computed at the vertices.

**NOT claimed:** that `winv<0 → 32767` is *proven* to be the whole bottom-band residual — it is the only
code-level asymmetry, and every number is consistent with it, but no boot has tested it (this iteration spent
no boot). Also NOT claimed: any mechanism for the **top band** beyond "not fog, base/texture, owners
`mat 4` (64×64, `mip=0`) / `mat 2` / `mat 6`" — that is the separate top-band unit.

**NEXT (named, one unit, one boot):** reproduce the reference's `winv<0 → 32767` rule in the native path —
either a conditional in the vertex shader's `fog_en` block (`r0.w < 0 ⇒ factor = clamp(z·32767·mul + off)`)
or an equivalent per-vertex CPU pass feeding the same lane — then **one boot + capture** and confirm the
bottom band's signed `k` collapses toward 0 (`f_A/f_B → 1`) and its `s` optimum returns to 1.00, while the
interior is unchanged. Predicted if correct: bottom-band `mae` 9.11 → ~<3 and the frame `mae` 6.0475
→ lower. If the shader conditional is deemed too risky for one unit, the safe first step is the **CPU
per-vertex factor** (compute the reference expression on the retained VBO's transformed vertices) which is
byte-for-byte the reference formula and needs no PICA ISA work.

## 9. Durable artifacts

* `tools/ppm_ab.py --owner-rect X0,Y0,X1,Y1` — restrict the owner lattice to a region (cell-centre test).
* `tools/ppm_ab.py --owner-cond C.ppm --owner-share N` — restrict the owner lattice to cells whose ablated
  `|B−C|` share clears `N`; composes with `--owner-rect`. Both flow through `owner_cell_in_scope`, so the
  filters are shared by `--owner`/`--owner-loser`/`--owner-rgb`.

Reproduce §3–§6 with no boots:

```
# the per-region owner cross-tab (§3)
for r in 0,0,240,40 96,40,240,280 0,280,240,400; do
  tools/ppm_ab.py /tmp/iter161_A.ppm /tmp/iter161_B.ppm --owner /tmp/iter157_own.pgm \
    --owner-cond /tmp/iter162_fog0.ppm --owner-share 16 --owner-log /tmp/iter159_B.log --owner-rect $r
done
# the region-resolved fog scale (§4) and the projection with nulls (§5)
tools/ppm_ab.py A.ppm B.ppm --sweep-scale C.ppm   --region 0,280,240,400
tools/ppm_ab.py A.ppm B.ppm --project     C.ppm   --region 0,280,240,400
```
