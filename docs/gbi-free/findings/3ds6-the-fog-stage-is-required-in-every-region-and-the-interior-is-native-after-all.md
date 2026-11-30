---
title: "3DS-6 — the fog stage is load-bearing in all four named regions, and the interior is native content after all"
type: finding
status: active
created: 2026-12-01
updated: 2026-12-01
source: ralph
iteration: 162
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, fog, metric, tooling]
---

# 3DS-6 iter 162 — the four-region fog ablation, and what it re-reads

**Box NOT ticked** (`mae 6.0475` unchanged — nothing in the renderer changed this iteration). The unit is
iter 161 §7's named NEXT: score the **existing** `nativefog 0` ablation on the **four named regions** instead of
the whole frame and the weapon band, and decide the placement question from that. It was scored offline on the
pair that iteration already captured, then **re-booted once on the current tree** to retire the build confound,
and it changes the reading of two earlier statements rather than the residual itself.

## 1. Method (and why no new boot was needed first)

* Arm A (reference) = `/tmp/iter161_A.ppm`, md5 `d1faf4ce…` — the frame-locked `native 0` reference every 3DS-6
  number since iter 130 rests on.
* Arm B (default) = `/tmp/iter161_B.ppm`, md5 `9a9100fa…`, `native s1,s2,s3,s4,s5,s7`, `warp 2000`,
  `capture_frame 300`.
* Arm B′ (fog ablated) = `/tmp/iter139_fog0.ppm` (iter 139 §3, md5 `14d8e80a…`) — the same build minus the fog
  stage, i.e. `nativefog 0`.
* **The confound was checked, not assumed.** 21 iterations of renderer work sit between iter 139 and today, so
  the offline pair could have been stale. One `tools/ralph_emu_check.sh --no-build --secs 70
  --capture-out /tmp/iter162_fog0.ppm` boot on the current `build_3ds/turok.3dsx` with `nativefog 0` in the
  guest cfg reproduced iter 139's capture to **`mae 14.1942 → 14.1958`** and to the hundredth on all four
  regions (§2, third column). Guest cfg restored afterwards; the only working-tree change this iteration is
  `tools/ppm_ab.py` (§5).

## 2. The measurement

`tools/ppm_ab.py <A> <B> --partition` (the new flag, §5). Half-open rects in capture pixels, 240×400 panel.

| region | n | `mae` A↔B (fog on) | `mae` A↔B′ (fog **off**) | Δ | `mae` B↔B′ (the fog's own share) |
|---|---|---|---|---|---|
| stripe `0,40,96,280` | 23 040 | **8.06** | **9.31** | +15.5 % | 6.05 |
| interior `96,40,240,280` | 34 560 | **1.32** | **13.31** | **+908 %** | 12.98 |
| top band `0,0,240,40` | 9 600 | **9.04** | **15.99** | +76.9 % | 10.57 |
| bottom band `0,280,240,400` | 28 800 | **9.11** | **18.57** | +103.9 % | 11.96 |
| whole frame | 96 000 | 6.0475 | 14.1958 | +134.7 % | 10.77 |

Reproduction of §1's boot: stripe 9.31 / interior 13.31 / top band **15.99** vs 15.98 / bottom 18.57 — the
fresh boot and the 21-iteration-old capture agree to 0.01 `mae` on every region, so the ablation is a
reproducible property of the arm, not of a build.

**Every region gets worse with the stage removed.** The fog stage is therefore **load-bearing on all four**, and
iter 161 §7's contradictory pair ("presence hurts" vs "magnitude wants to grow") does not survive the partition:
the *presence* measurement was over the **left column** `0,0,39,400` (iter 139 §3's weapon band), which the
four-region partition does not isolate, and that same iteration's whole-frame number already said the stage's
presence helps (6.05 → 14.19). One rect agreeing with the opposite sign is a rect-specific effect; three regions
and the frame agree the stage is required.

## 3. What it re-reads — the two corrections are the finding

**(a) The stage is required ⇒ the placement question is closed as "not indicated".** Iter 161 §7 said: if the
stripe's `mae` falls with the stage removed, run `nativefogpre` (fog on the TEXEL, before the combiner) to test
*placement*. The stripe's `mae` **rises** (8.06 → 9.31), so `nativefogpre` is not indicated by this arm and was
not spent. Recorded, so a later iteration does not re-derive the condition and skip the measurement.

**(b) ★ The interior is native content — iter 161's derived limit is wrong on its own premise, again.**
Iter 161 §2 concluded, from the native arm recording only 8 Fast3D cmds beside 32 native draws, that *"the
interior's `mae 1.32` is content the two arms render with the **same code**, not a quality statement about the
native path."* The ablation refutes that directly: **ablating the fog stage changes the interior by `mae 12.98`,
and 45.3 % of its pixels are not bit-identical between the two native arms** (eq 54.7 %). The fog stage exists
only on native draws, so ≥45.3 % of the interior's pixels are **native-drawn**. The interior's near-exactness is
not "it isn't ours"; it is **the native path being near-exact over that population**.

That is a materially better fact than the one it replaces, because it turns the residual into a **depth/fog
weighted** quantity measured from artifacts already in `/tmp`:

* where the fog stage dominates the pixel (interior: fog share 12.98 over a native share of 45 %), the residual
  is **1.32**;
* where it does not (stripe 6.05 share / 8.06 residual; bottom band 11.96 / 9.11; top band 10.57 / 9.04), the
  residual is **≈ the unfogged-colour error**.

This composes with iter 138 (§5) rather than repeating it: the band's residual is a **one-signed DC lift** and
the interior's is **zero-mean** (edge/rounding), and the new third axis explains *which population* each of
those two shapes belongs to.

## 4. Retirements and non-claims

* **Retired:** "the fog stage's *presence* is what damages the world draws" — the arm that said so was one
  rect; the partition and the frame disagree with it.
* **Retired:** iter 161 §2's "the interior is content both arms render with the same code" (see §3b).
* **NOT claimed:** that the fog stage is *correct* because removing it hurts. Any term the two arms share will
  damage B when ablated. The ablation buys a **population/population-coverage** statement (§3b), never a
  mechanism statement. This is the same rule iter 161 applied to the fog gate, applied to its own ablation.
* **Not claimed:** that `nativefogpre` is wrong — it is merely **untested**, because the condition that would
  have justified spending the boot did not occur.

## 5. Durable artifact — `tools/ppm_ab.py --partition`

Iters 134–161 stated every 3DS-6 residual in four hand-typed rects, and iters 129/130/132 each quoted a metric
that could not be reproduced because its definition never reached the tree. The partition now lives in the tool,
as **fractions** of the frame (so it means the same thing on any capture size) and prints a `name` column:

```
tools/ppm_ab.py /tmp/iter161_A.ppm /tmp/iter161_B.ppm --partition
```

At 240×400 it yields exactly the prose rects (`0,40,96,280` / `96,40,240,280` / `0,0,240,40` /
`0,280,240,400`); its region `mae`s reproduce the hand-typed run to the digit (8.06 / 1.32 / 9.04 / 9.11), and
`--json` carries `name` beside `rect`. `--partition` composes with `--region` (explicit rects keep a `-` name).

## 6. Next unit (named, offline, zero boots)

The fog-share column in §2 is the first **measured** weight for the residual, and both native arms already exist
in `/tmp` (B = fog on, B′ = fog off), so it can be turned into a per-pixel curve with no boot: bucket the
reference-comparison residual by `|B − B′|` (the fog's own per-pixel contribution) and print `mae` and signed
mean per bucket, i.e. the same shape as `--by-luma`/`--by-grad` with the fog share as the conditioning axis. If
the residual collapses to ≈0 in the top fog-share bucket and carries everything in the bottom one, the residual
is **the unfogged combiner output** on the native draws and the search moves to the TEV chain's unlit color for
the near-field class; if it does not collapse, the "depth weighted" reading of §3b is wrong and the interior's
native population is exact for a reason still unnamed. Then: the two `nativemip`-style *sampling* arms are both
retired, the plan's TEV is not, and `cc=12/13` stage-by-stage precision is the one programme never opened.
