---
title: "3DS-6 — a fog-FACTOR scale lever is live, the frame residual is a monotone tone compression, and the largest residual in the frame is provably fog-invariant"
type: finding
status: accepted
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 153
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, fog, ablation, tone-curve]
---

# 3DS-6 — the fog magnitude is retired, and the residual is now shaped like a tone curve

**Box state: 3DS-6 still OPEN.** No pixel of the shipped arm moved (`nativefogscale 100`'s capture is
`md5 fea50491…`, identical to iters 130/151's baseline). One lever was added and used twice; the result retires
the last *magnitude* knob in the fog family and, more usefully, splits the frame's residual into two populations
with **measured, opposite** properties.

---

## 1. Why this lever, and why it is a two-line change

`tools/ppm_ab.py --by-luma` on the existing frame pair (`/tmp/iter130_A.ppm` reference vs `/tmp/iter130_B.ppm`
native) gives a residual that is a **monotone decreasing function of the reference's own luma**, with the bulk of
the frame already correct:

| A luma | n | A mean | B mean | resid B−A |
|---|---|---|---|---|
| 0–24 | 642 | 13.32 | 19.02 | **+5.70** |
| 25–49 | 19 752 | 42.62 | 50.80 | **+8.18** |
| 50–74 | 56 539 | 65.11 | 65.75 | +0.64 |
| 75–99 | 18 468 | 79.30 | 75.53 | −3.77 |
| 100–124 | 491 | 107.08 | 82.19 | **−24.89** |
| 125+ | 108 | 136.59 | 92.40 | **−44.19** |

Too bright on dark content, too dark on bright content, and right in the middle (that bucket is 59 % of the
frame). That is the shape of a mix toward a mid-luma constant — i.e. *too much fog* — and 0.44·A + 31.9 fits the
extremes. It is not the shape of a per-stage error (iters 143/152 ablated every stage and every one was worse) and
not the shape of the shade (iter 152's ablations moved everything *up* by a scalar, §3).

The fog family had retired its **channel** (iter 139: `perdraw=0`, `f=0`/`f=255` cases) and its **placement**
(iter 140: both reference-shaped placements are 2-3 luma worse), but never its **magnitude**. The lever is a scale
`nativefogscale <percent>` folded into the uniform the vertex shader already multiplies by:

```
shader   f = fogv[0].x * (z/w_pica) + fogv[0].y      port/fast3d/shaders/tgfx_native.v.pica:224-231
upload   fogv = (2·fm, fm+fo)                        port/src/tgfx_c3d.c:2280  (pre-scaled for the depth remap)
scaled   fogv = (2·s·fm, s·(fm+fo))                  port/src/tgfx_c3d.c:2278-2280
```

Both terms of a linear expression scaled by `s` scales the expression by `s`, so nothing else has to change — not
the shader, not the clamp, not the alpha channel the factor rides. `s = 1.0f` is an exact IEEE identity, which is
why the OFF arm is byte-identical rather than merely close. Key: `port/src/config.c:149` (declare, default `100`),
`:493` (parse, clamped `[0,200]`), `:573` (save). Census: `natfogc … fscale=%d` (`port/src/tgfx_c3d.c:3488`), so
"the arm moved no pixel" cannot be confused with "the arm was never taken".

## 2. The OFF arm — byte-identical, third independent confirmation

```
tools/ralph_emu_check.sh --no-build --capture-out /tmp/iter153_fs100.ppm --secs 250   → VERDICT: BOOT_OK
tools/ppm_ab.py /tmp/iter130_B.ppm /tmp/iter153_fs100.ppm
  mae 0.0000   bad_pct 0.0000 %   max_delta 0   identical yes
md5 fea504910114d035e033bfb5efbd3794  iter130_B.ppm = iter151_B.ppm = iter153_fs100.ppm
```

`natfogc f=300 pervertex=32 perdraw=0 off=0 pre=32 fscale=100 of 32 native draws` — all 32 draws carry the stage.
The three-way md5 match also re-proves the frame-locked capture is reproducible **across a rebuild**, which is
what makes the next table quotable.

## 3. The ON arm — worse, and the two populations separate cleanly

`nativefogscale 85` (one boot, same `warp 2000` / `capture_frame 300` / mask `s1,s2,s3,s4,s5,s7`):

| arm | whole-frame `mae` | `bad_pct` | band `0,280,44,320` `mae` | band mean RGB | band sd A/B |
|---|---|---|---|---|---|
| shipped `fs100` | **6.0475** | 27.39 % | 21.66 | 101.2/70.4/35.6 | 33.6/28.5 |
| `fs85` | **6.9632** | 31.19 % | **21.66** | **101.2/70.4/35.6** | **33.6/28.5** |

Per luma bucket, shipped → `fs85` (Δ = how far the lever reaches):

| A luma | resid `fs100` | resid `fs85` | Δ |
|---|---|---|---|
| 0–24 | +5.70 | +5.70 | **0.00** |
| 25–49 | +8.18 | +8.04 | −0.14 |
| 50–74 | +0.64 | −0.79 | −1.43 |
| 75–99 | −3.77 | −3.66 | +0.11 |
| 100–124 | −24.89 | −24.70 | **+0.19** |
| 125+ | −44.19 | −44.19 | **0.00** |

Three facts, all with numbers:

1. **The lever is live and load-bearing in the mid field.** The two arms differ by `mae 1.4500`, `max_delta 14`
   inside the native frame, and the residual moves most exactly where the frame is mid-tone — where the fog is.
2. **Scaling the factor *down* is the wrong direction.** The mid bucket's residual was `+0.64` and moves to
   `−0.79`; the whole frame's `mae` rises. The shipped factor is, if anything, very slightly *under*-applied in
   the mid field. That retires "too much fog" as the owner — the third and last member of the fog family
   (channel / placement / magnitude) to be retired by measurement.
3. **The largest residual in the frame is provably fog-invariant.** The near band is *bit-identical* between the
   two arms (mean, sd, `eq%` and `mae` agree to the printed precision) and the bright buckets move by 0.19 and
   0.00 luma while a 15 % factor change. For a factor `f` and a mix `mix(texel, fog, f)`, a 0.15·f change moves a
   pixel by `0.15·f·(fog − texel)`; the band's residual is 21.66 luma and it moved **0.00**, so at those pixels
   `f ≲ 1/50` of full scale. The band is near field, the fog factor is ~0 there, and the residual there is
   therefore generated **entirely downstream of the fog stage**.

## 4. What the split means for the next probe

Every material on this frame has the same chain shape (`ownmat`: `nst=3 fog=1` on all 32 rows — two combiner
stages plus the appended fog stage), so "no fog stage" (iter 140 §4's phrasing) is not what makes a draw
fog-invariant: **its factor being ~0 is.** That corrects the wording without changing iter 140's conclusion, and
it sharpens the target:

* **mid-tone population** (65 % of pixels): residual `+0.64`, follows the fog factor ⇒ the remaining error there is
  fog-shaped and *small*;
* **near band / bright tail** (the weapon cells, residual up to −44 luma): residual *cannot* be reached by the fog
  ⇒ it is `texel × shade × constant` on draws whose fog factor is ~0. The texel is faithful (iter 149: `txl` warm
  orange against the reference's `185,142,91`), no stage's neutralisation helps (iter 143), and forcing shade to
  1.0 overshoots from the other side (iter 152: sd ratio 0.85 → 1.18). The remaining un-measured member of that
  product is **the lighting arithmetic itself** — the shader's own `ambient + Σ(n·l)·colour` over int8 normals
  with 4 published directions, `light_en` block at `port/fast3d/shaders/tgfx_native.v.pica:114-176`, fed from
  `lights[0..8]` at `port/src/tgfx_c3d.c:2271-2272`.

## 5. Disposition

* **Added, kept:** `nativefogscale` (default 100, byte-identical frame, `natfogc` population column). It is the
  cleanest *live* linear knob on the frame and is the control arm any future fog claim must move.
* **Retired:** the fog factor's **magnitude** as the frame residual's owner. With it the whole fog family
  (channel, placement, magnitude) is closed by measurement.
* **Corrected:** "the bright cells carry no fog stage" (iter 140 §4) → they carry the stage and a factor of ~0;
  the invariance is *by value*, and the `ownmat` `fog=`/`nst=` columns are the evidence.
* **Live, and now the only un-measured factor on the biggest residual:** the vertex-stage **lighting** on
  fog-free draws. Next probe: print, for the band's owner rows, the shade the *reference formula* computes from
  the same `cn` lane beside the shade the shader computes (`natshade` already has the inputs; it prints only the
  mean), then read the difference against `A(300,22) = 185,142,91`.

## 6. Lesson

A monotone residual-versus-luma curve is not "one stage is wrong" — it is a *mix toward a constant*, and the way
to tell which mix is to scale the mix's only free scalar. Doing that produced a second, larger result for free:
the biggest residual in the frame is **bit-identical** under a 15 % change of the term the previous three
iterations were arguing about, which converts "we think the band is not fogged" into a bound (`f ≲ 1/50`) and
moves the search downstream permanently. And when a lever's OFF value is an exact identity, proving the OFF arm
byte-identical is a `md5` you already had — spend the boot on the ON arm.

**Corollary (instrument).** Print the knob's value on the census line the knob drives. `fscale=100` beside
`pervertex=32 of 32` is what lets a reader distinguish "the arm was inert" from "the arm was never taken", and it
cost one `%d`.
