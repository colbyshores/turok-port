---
title: "P3/S8: the `particles` scene never exercised S8 — the owner of its pixels is the M101 torch mesh, the seam ABLATION is the ownership instrument, and `pflame` (warp6000 f64) is the first scene where a billboard owns pixels"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p3, s8, seam-ablation, frame-gated-probe, vacuous-oracle, retraction]
---
# P3/S8: the `particles` scene never exercised S8

## 0. Summary

`particles` (`TUROK_WARP=0 TUROK_FAKEINPUT=5`, frame 200) has been the S8 oracle since iter 75. It is
**not one**, and the reason is measurable rather than arguable:

- The S8 billboards in it are **all behind the world** at their own pixels (census below), so they paint
  nothing in *either* arm.
- The pixels the scene *does* move are owned by the **M101 torch prop** — a world mesh with an additive
  pass — which is why its `bad_pct` fell 0.5804 % → 0.0000 % over iters ~80–93 (an S2/M101 fix), not an S8 one.
- **Seam ablation is the ownership instrument**: `TUROK_NATIVE=all` vs `TUROK_NATIVE=<all minus s8>` on the
  same binary. It needs **no code**, is immune to the full-A/B's dominant-population problem, and gives one
  number — "does this seam own any pixel in this scene?" `particles`: **0 px**. `pflame` (new): **73 px**.
- `pflame` (`TUROK_WARP=6000`, frame 64) is the first scene in the table where a billboard provably owns
  pixels; added to `SCENES`, A/B `--mask all` = **`mae 0.05`, `bad_pct 0.0010 %`, `max_delta 41.88`** → PASS,
  with a real 73-px residual inside the billboard left open as the P3 lead.

## 1. The census needed an instrument repair first — and that repair is the reusable part

`TUROK_NATIVE_DYNLOG` printed at most **41 lines per run** (`s_n++ > 40`), i.e. the first 41 dynamic draws of
the whole process. Any question of the form *"what does the CAPTURE frame stage?"* was unanswerable from it —
the log's population was frames 0–3. This is the iter-87 defect class again (a probe whose population cannot
reach the state being asserted about), so the fix is a frame gate, not a bigger cap:

- `TUROK_NATIVE_DYNFRAME=<n>` → log **only** frame n, uncapped;
- `TUROK_NATIVE_DYNFRAME=<n>-` → log frame n **and every later frame** (a whole sweep in one run);
- each line now carries `f=<frame>` so a sweep is attributable;
- unset keeps the first-40 behaviour for the per-draw debugging use.

## 2. Census: every on-screen particle at the old oracle warps is 450–3000 units away

`TUROK_NATIVE=all TUROK_NATIVE_DYNLOG=1 TUROK_NATIVE_DYNFRAME=60-`, aggregated over on-screen boxes
(`cc=29`/`cc=30` = the particle combiners; `cc=29` = `G_CC_ROB_PSEUDOCOLOR_PRIMALPHA`, `rm=13` =
`G_RM_ZB_CLD_SURF`):

| scene | on-screen particle draws | closest `wmin` | its `zw` |
|---|---|---|---|
| `particles` (warp 0, fire) | 2697 over f60+ | 2328 | 0.99913 |
| warp 0, patrol | 112 | 1938 | 0.99850 |
| warp 2000 | 645 | — | none under 900 |
| warp 3000 | 2227 | 695 | 0.99108 |
| warp 5000 | 298 | 1500 | 0.99727 |
| warp **6000** | 2380 | **458** | **0.98348** |
| warp 1000/4000/7000 | 0 | — | — |

Two consequences:

1. At warp 0 the particles sit at `zw 0.9994`, and the pixel under them is owned by world/mesh depth
   `0.9919..0.9927` (measured with `TUROK_GBI_WATCH=320,141` and `=320,116`) — the billboard is **behind** it
   and `ZMODE_INTER`(`LEQUAL`) rejects it in both arms. The scene cannot falsify S8 no matter the frame.
2. `zw` alone is not ownership either: warp 3000 has a billboard 3e-4 **in front** of a 5-tri translucent world
   surface at (227,57) and still produces no pixel change in the reference (`[gbiwatch]` printed no
   particle-batch row at all) — i.e. an invisible texel at that uv is indistinguishable from a rejection by
   pixel watch alone.

## 3. What actually owns `particles`' pixels: M101, the torch

`TUROK_NATIVE_WATCH=320,116 TUROK_NATIVE_WATCH_FRAME=200` (native) vs `TUROK_GBI_WATCH=320,116` (reference),
same binary, same frame:

| arm | row | covering triangle | result |
|---|---|---|---|
| reference | `#2 flush tris=8 … t2[z=419.880179678 z24=2749452752 ndc=(-0.0325,0.5371)(-0.0123,0.4511)(0.0099,0.5515)]` | one of 8 | `-> (93,77,45,255)` |
| native | `#2 M101 … cover M101 t7 … z=419.880179678 z24=2749452752 ndc=(-0.0325,0.5371)(-0.0123,0.4511)(0.0099,0.5515)` | **identical geometry and depth** | final `(93,77,45,255)` |

`mat cc=d000d00001088000 rm=c8112478 prim=e3f517ff tex=3fdf5279 32x32` — an additive self-illuminated
**mesh**, exactly the "M101 is the torch and the native arm omits an additive pass" thread of iter 79. The
`cc=29` particle rows (`#4..#25`) print the *pixel's* depth readback (`z=0.99x`), never a painted result.
So the scene's movement was an M101/S2 fix, and S8 has been credited for it by proximity [retracted].

## 4. The ablation that settles ownership — and its numbers

Mask tokens are OR-only, so "all minus s8" is spelled out:
`TUROK_NATIVE=s1,s2,s3,s4,s5,s6,s7,s9,s10,s11,s12,s13,s14`. Same binary, same scene, same frame, direct
`convert -depth 8` + `compare`:

| scene | differing px | MAE | PAE | reading |
|---|---|---|---|---|
| `particles` f200 | **0** | 0 | 0 | S8 draws are pixel-identical to the GBI particle draws *because they paint nothing here* |
| warp 6000 f64 | **73** (all inside the billboard, bbox 347..371 × 230..244) | 4.3e-6 | 41.88 | **S8 owns pixels** → the seam is falsifiable here |

A caveat that keeps this honest: an ablation can only show a seam *matters* in a scene; a 0 result means
"not falsifiable here", never "correct". It is a **vacuity test**, which is exactly the check the old oracle
never had.

## 5. New oracle scene `pflame`

`pflame|64|90|TUROK_WARP=6000` added to `tools/golden_capture.sh` (`SCENES`), with the reasoning recorded in
the table itself. Measured on the current tree (`--mask all`, 640×480, same binary):

| scene | mae | bad_pct (>10/255) | max_delta | diff_pct | verdict |
|---|---|---|---|---|---|
| particles | 1.13 | 0.0000 % | 18.29 | 59.2887 % | PASS (but S8-silent) |
| **pflame** | **0.05** | **0.0010 %** | **41.88** | 11.4505 % | PASS |

Delta histogram of the ablation residual inside the billboard: 50 px >1, 44 >2, 31 >5, **16 >10, 4 >20,
3 >40** (max 41.88). Values are dark (30–60) and scattered through the sprite body, not an edge ring, so the
candidate explanations are the particle's hand-built material rather than the sampler:
(a) the per-particle ENV staging (`env = m_BlackColor` for `CI4_IA`, `env = 255` otherwise,
`src/PR/tengine/particle.c:3015-3022`) vs the combiner's real ENV operand; (b) `tex_q_s/t` + mirror wrap
combining differently from the interpreter's UV path. Sampler levers are already refuted for the mesh path
(iter 92) and are the wrong family for a 16-px scattered residual anyway.

## 6. Method rules added

1. **A seam's oracle scene must be chosen by ablation, not by eye.** `TUROK_NATIVE=all` vs `all-minus-<seam>`
   is one number on one binary with no new code; run it before spending any turn on a seam's residual.
2. **`zw` (or an on-screen bbox) is not ownership.** A billboard can be nominally in front of the world and
   still paint nothing (alpha-0 texel at that uv), and a probe's projected box can be a couple of pixels while
   the *scene's* visible content belongs to a different seam entirely.
3. **A probe with a fixed per-run line cap answers questions about the first N draws, not about the frame you
   name.** Gate probes by frame (`f=` in the line), and make the gate able to express a range.
