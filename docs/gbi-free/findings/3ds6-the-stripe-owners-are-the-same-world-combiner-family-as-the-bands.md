# 3DS-6 — the stripe's owners are the SAME world combiner family as the bands', so the four residual regions are one mechanism, not four

**Status:** 3DS-6 still open (device parity `mae 6.0475`, acceptance not met — this unit changes no rendered
pixel). The unit is iter 174's named NEXT: enumerate the owner draws of the partition's `stripe`
(`x 0..96, y 40..280` in capture px, `mae 8.06` — the largest residual region after the two edge bands),
which no census had ever reached because `bandc`/`bandd` stop at `|NDC view-vertical| >= 0.72`, i.e. only
`capture_x < 33.6` of the stripe's `[0, 96)` width.

## 1. The instrument (debug-only, proven inert)

New stripe owner census in [`port/src/tgfx_c3d.c`](../../port/src/tgfx_c3d.c):

* the rect, in **capture px** — the same space the partition lives in — not in an NDC component, so no axis
  can be crossed the way it was in iters 148/149:
  `C3D_STRIPE_PX0/X1 = 0/96`, `C3D_STRIPE_PY0/PY1 = 40/280` ([`tgfx_c3d.c:3195`](../../port/src/tgfx_c3d.c)),
  matching `tools/ppm_ab.py`'s `--partition` stripe fraction `(0.00, 0.10, 0.40, 0.70)`
  ([`ppm_ab.py:1102`](../../tools/ppm_ab.py)).
* the test is the **same bbox-overlap form `vmrect` uses** (`pxlo <= X1 && pxhi >= X0 && ...`), added beside
  the viewmodel test ([`tgfx_c3d.c:3367-3372`](../../port/src/tgfx_c3d.c)); the return word gains bit 2
  (`| (stripe ? 4 : 0)`).
* one `stripec` population line printed unconditionally beside `vmrect`
  ([`tgfx_c3d.c:4065`](../../port/src/tgfx_c3d.c)) — an empty stripe reads as a measured absence, not a
  missing arm — and up to eight `striped` per-draw owner lines with the same columns as `bandd` plus the
  capture-px bbox ([`tgfx_c3d.c:4305-4330`](../../port/src/tgfx_c3d.c), cap `s_cen_slog`, reset at the frame
  boundary [`tgfx_c3d.c:2740`](../../port/src/tgfx_c3d.c)).

**Inertness, proven by the artifact not asserted:** the frame-locked capture from the census boot is
`md5 9a9100fa63e0bcd313c47465b5ca1a13` = the standing native arm B across every 3DS-6 boot since iter 160
(`iter160_B`, `iter161_B`, `iter170B`, `iter171_B`, `iter172_B`, `iter172_B2` all share that md5). The census
writes boot-log text only.

## 2. Measurement (one device boot, `debug 1`, `native s1,s2,s3,s4,s5,s7`, `warp 2000`, `capture_frame 300`, `BOOT_OK`)

```
[tgfx3ds] stripec f=300 stripe=11 of 32 native draws (capture px x 0..96 y 40..280)
[tgfx3ds] bandc   f=300 band=23 of 32 native draws (|ny|>=0.72)
[tgfx3ds] vmrect  f=300 vm=4 of 32 native draws (capture px x 0..48 y 280..344 of 240x400)
```

The eight logged owners (`striped #0..#7`, the cap; `stripe=11` so three are unlogged):

| # | d | mat | cc  | blend | nst | fog | at    | capture px bbox (x, y)  | ndc bbox (nx, ny)         | verts |
|---|----|-----|-----|-------|-----|-----|-------|--------------------------|---------------------------|-------|
| 0 | 2  | 2   | 12  | 0     | 3   | 1   | 0/0   | 54..92, −347..123        | −0.55..−0.23, 0.39..2.74  | 6     |
| 1 | 4  | 4   | 13  | 1 6/7 | 3   | 1   | 1/192 | 89..193, −233..54        | −0.26..0.61, 0.73..2.16   | 96    |
| 2 | 5  | 5   | 12  | 0     | 3   | 1   | 0/0   | 78..156, 128..158        | −0.35..0.30, 0.21..0.36   | 120   |
| 3 | 6  | 6   | 12  | 0     | 3   | 1   | 0/0   | 92..405, −34..79         | −0.23..2.37, 0.61..1.17   | 144   |
| 4 | 8  | 8   | 12  | 0     | 3   | 1   | 0/0   | 54..92, 17..1109         | −0.55..−0.23, −4.55..0.92 | 54    |
| 5 | 9  | 9   | 12  | 0     | 3   | 1   | 0/0   | 78..174, 245..270        | −0.35..0.45, −0.35..−0.22 | 120   |
| 6 | 16 | 16  | 12  | 0     | 3   | 1   | 0/0   | 92..110, −35..435        | −0.24..−0.09, −1.18..1.18 | 54    |
| 7 | 29 | 29  | 13  | 0     | 3   | 1   | 0/0   | −111..44, 276..393       | −1.93..−0.63, −0.97..−0.38| 240   |

*(The column label printed on this run was `py=`, a cosmetic slip for the px-bbox `[pxlo,pxhi,pylo,pyhi]`;
renamed to `px=` afterwards with no value change — the field order was and is `pxlo..pxhi,pylo..pyhi`.)*

**Every owner is `cc=12` (`G_CC_TRILERP__G_CC_MODULATERGB2`, [geometry.c:243](../../src/PR/tengine/geometry.c))
or `cc=13` (`G_CC_ROB_LIGHTED_TEXTURE__G_CC_FXMODE_NONE`, [geometry.c:248](../../src/PR/tengine/geometry.c)).** Six of the eight are `cc=12` (mats 2,5,6,8,9,16);
two are `cc=13` (mats 4, 29). This is the **same combiner family** as the interior's heavy-fog owners
(mats 15/6, iter 164 §2) and the edge bands' owners (`bandd`, iters 160/164) — the same two decodes.

Rect-scoped per-material residual inside the stripe
(`tools/ppm_ab.py ... --owner ownermap.pgm --owner-rect 0,40,96,280`, reference `/tmp/iter130_A.ppm` = arm A):

| mat | cc | probes | mae   | sdA  | sdB  | sdB/sdA | signed |
|-----|----|--------|-------|------|------|---------|--------|
| 31  | 13 | 1      | 36.44 | 12.9 | 25.0 | 1.94    | +38.27 |
| 8   | 12 | 80     | 6.28  | 5.1  | 4.6  | 0.90    | +0.27  |
| 2   | 12 | 16     | 5.51  | 4.4  | 4.3  | 0.96    | −0.99  |

The stripe's **population** is `cc=12` world draws (mat 8 alone 80 lattice probes; mat 2 another 16) at a
mean-preserving, contrast-losing `sdB/sdA < 1` (0.90/0.96). The single `cc=13` row (mat 31, one lattice cell,
`+38` bright, `sd 1.94×`) sits at the stripe rect's **bottom edge**, adjacent to the viewmodel rect
`x 0..48, y 280..344` (the `vmd` population), i.e. it is the viewmodel's edge bleeding into the probe window,
not a stripe inhabitant.

Whole-stripe region stat ([`ppm_ab.py --region 0,40,96,280`](../../tools/ppm_ab.py)): A mean `52.5/58.9/34.9`,
B mean `56.5/61.9/38.7` (**native +4/+3/+4 brighter**), `sd 10.8 → 10.1` (**contrast lost**), `mae 8.06`,
`bad 41.48 %` — the same "lifted, flattened" shape iters 158/162 measured frame-wide and the bottom band's
owner split named.

## 3. What this settles

* **iter 174 §5's falsifiable branches resolve to the "same family" branch, not the "empty list" branch.**
  The stripe is 3-D world shading under the `cc=12/13` family, identical to the interior and both edge bands.
  So the shading-family refutations (fog amount, filter/mip, uv position, shade value, texel bytes, texture
  event stream — iters 139-171) *do* reach the stripe; there is no "the stripe is the 2-D path / a frame
  clear / a viewport remap" escape, and no region needs its own fix.
* **Consequence for the standing programme.** The residual is **one whole-world shading mechanism**, not four
  regional ones, so a lever must be tried **frame-wide**, on the `cc=12/13` chain — which is where iter 168
  (cycle-1 `SHADE` operand, cc=13 `PRIM.a`/`shade.a`), iter 163 (`cc=12/13` chain-vs-decode field precision),
  and iter 172/173 (fog lane) already pointed. It is **not** a per-region tuning problem: the partition splits
  the same draws into regions whose optics differ only by how much fog/contrast each sees.
* **Retired (scoped to the stripe, the only scale claimed):** "the stripe is a different owner class /
  a non-3-D artifact."

## 4. Method findings

1. **A residual region named in a partition table has no owner until a census is scoped to its exact rect.**
   `bandc`/`bandd`'s `|N_x| >= 0.72` reaches 34 % of the stripe's width and none of its middle; the stripe's
   owners (mats 2/5/6/8/9/16) never appeared in any `bandd` line. Scope the census to the **region rect in
   capture px**, the same space the partition uses — not to an NDC component that only approximates it.
2. **`--owner-loser` is NOT rect-scoped — do not attribute its table to a region.** `owner_loser_split`
   ([`ppm_ab.py:809`](../../tools/ppm_ab.py)) takes no `rect`/`cond`/`share` argument, unlike `owner_stats`
   (which calls `owner_cell_in_scope` at [`ppm_ab.py:774`](../../tools/ppm_ab.py)). The overdraw split it
   printed for this run is therefore frame-wide; its `mat 10` / `mat 31` rows are the whole-frame coplanar /
   viewmodel pairs of iters 157/154, not stripe inhabitants. Recorded so the row is not read as a stripe fact.
3. **A single-probe outlier is a probe-window bleed until proven otherwise.** mat 31's `+38` at 1 lattice cell
   is the viewmodel's edge entering a ±2 px window around a cell whose centre sits at the stripe rect's bottom
   border; its `ndc` in `striped #7` (`nx −1.93..−0.63`) is the viewmodel's place, not the stripe's.
