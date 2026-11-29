---
title: "[RETRACTED] P3 gets a particle scene that owns pixels; its residual is a 5-ghost lens-flare chain missing from the native arm"
type: finding
status: superseded
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p3, s8, s10, s12]
---
# [RETRACTED — see the banner] P3 gets a particle scene that owns pixels; its residual is a 5-ghost lens-flare chain missing from the native arm

## ⚠️ RETRACTED (iter 76) — read this first

The attribution below ("the residual is the lens-flare ghost chain, i.e. S10/S12") is **wrong** and was
retired by the count this note itself asked for. See
[`p3-the-blobs-are-s8-particles-depth-compared-where-the-reference-does-not.md`](p3-the-blobs-are-s8-particles-depth-compared-where-the-reference-does-not.md):
the new `TUROK_GBI_TEXRECT` census shows frame 200 emitting **8 texture rectangles in both arms,
byte-identical, all point-filtered with `envA=255`** — zero bilerp / zero `envA=24`, i.e.
`COnScreen__DrawLensFlare` drew nothing in either arm. The five blobs are the **S8 particle
billboards**, which the native arm *submits* and then loses to a depth **compare** the reference does
not perform. Everything below from "The scene" and "The measurement" (the scene row and the metrics)
still stands; only the localisation is retracted.


## Finding

P3 acceptance could not be measured because **the golden scene set contained no particle that owns a
pixel** — `s8-particle-dynamic-draw-seam.md` says so itself ("the golden scenes' particles own no visible
pixels", every staged quad at `zw = 0.99989..0.99990` against the far plane). This turn added the missing
oracle scene and measured it.

**The scene.** `particles|200|240|TUROK_WARP=0 TUROK_FAKEINPUT=5` appended to the `SCENES` table in
`tools/golden_capture.sh` (one table, read by both `golden_capture.sh` and `golden_ab.sh`). Forward+fire at
the fire pit walks the player far enough that the staged particles are **in frustum**, not at the far plane:
`TUROK_NATIVE_DYNLOG=1` on that run reports `zw=(0.948263..0.960731)` where the old scenes reported
`0.99989`. So the scene does what S8's finding asked for — a capture where a particle provably owns pixels.

**The measurement** (`tools/golden_ab.sh --no-build --mask all --only particles`, EGL 640x480, frame 200):

| metric | value | gate |
|---|---|---|
| `mae` | **1.48** | ≤ 2.0 PASS |
| `bad_pct` (>10/255) | **0.5804 %** | ≤ 0.5 % **FAIL** |
| `max_delta` | 120 | diagnostic |
| `diff_pct` | 60.80 % | diagnostic |

So P3 does **not** pass, but the mae is inside the gate and the coverage excess is small (1783 px of
307200). The next question is what those pixels are, and the answer is not S8.

**Localisation (the whole failing population, measured).** Masking the >10/255 differences and taking
8-connected components (`compare -fuzz 10% -compose src` → `-connected-components 8`, area ≥ 25) returns
**five blobs and nothing else of consequence**:

| bbox | centre | area |
|---|---|---|
| `20x35+309+39` | (320.2, 51.1) | 206 |
| `20x33+309+105` | (320.2, 116.2) | 210 |
| `19x31+310+171` | (320.0, 181.3) | 204 |
| `19x31+310+236` | (320.1, 245.6) | 210 |
| `19x31+310+299` | (320.2, 309.2) | 202 |

**1032 of the 1783 differing pixels (58 %) are these five ~20x31 blobs**, all on the vertical centre line
(`x = 309..329`, centres at `x ≈ 320`), evenly spaced in y with a **~65.7 px period** (39, 105, 171, 236,
299). An even N-element chain along the screen-centre axis is the signature of the game's own lens-flare
*ghost* chain, which is authored as exactly that: `float lens[] = {16,16,24,32,16,32,48}` — seven ghost
sizes (`src/PR/tengine/onscrn.c:1311`), drawn one per step along the line from the flare source through the
screen centre by `COnScreen__DrawLensFlare` (`src/PR/tengine/onscrn.c:1300`), five of which fall on screen
here.

**The ghosts are ABSENT in the native arm, not overdrawn.** At every blob centre the native pixel is the
*same* value `(61,49,28)` while the reference varies warmly `(98,82,49) (93,77,45) (94,78,45) (93,77,44)
(91,75,42)`; native at `(320,70)` — just above the first blob — is also `(61,49,28)`. Between blobs the arms
agree exactly (`(320,150)` = `(21,23,13)` in both; `(340,51)`/`(305,51)` = `(16,19,12)`/`(17,21,11)` in
both). So the native frame simply lacks five additive-ish quads, each ghost drawn at `alpha[] = 24` of 255
(`src/PR/tengine/onscrn.c:1312`, loop `:1370`, `MAXLENS 7` at `:1321`).

**What produces them, and why it is not S8.** The chain is emitted by `COnScreen__DrawParticleLensFlares`
(`src/PR/tengine/onscrn.c:1218`), called once per frame from the onscreen builder
(`src/PR/tengine/onscrn.c:1188`). Per particle it admits the flare on **purely geometric gates** —
`CBoundsRect__IsOverlappingBounds` (`:1248`) then `CViewVolume__IsOverlappingBounds` (`:1250`) — and then
calls `COnScreen__DrawLensFlare` (`:1253`). There is **no depth read and no engine-side state** in that
path, so both arms iterate the same particle list with the same positions and must issue the same quads.
That is what makes the absence a renderer-side question, and it is a **2D onscreen (`COnScreen__*`) draw**,
i.e. S10/S12 territory — not the S8 particle billboard, whose seam is untouched by this residual.

## Evidence

- Scene row added: `tools/golden_capture.sh`, `SCENES` table, `particles|200|240|TUROK_WARP=0 TUROK_FAKEINPUT=5`.
- In-frustum proof: `TUROK_NATIVE=all TUROK_FAKEINPUT=5 TUROK_NATIVE_DYNLOG=1 TUROK_MAX_FRAMES=260`, sample
  lines `nv=6 tex=27 64x64 ... cc=29 rm=13 ... depth=1,0,1,0,2 blend=1 opaque=0 ... zw=(0.948597..0.948601)`
  — `cc=29` is `G_CC_ROB_PSEUDOCOLOR_PRIMALPHA`, `rm=13` is `G_RM_ZB_CLD_SURF`, i.e. these are the S8
  particles, and `zw ≈ 0.95` means they are nowhere near the far plane.
- A/B and metrics: `tools/golden_ab.sh --no-build --bin /tmp/turok_ralph/turok --out /tmp/ab_part --mask all
  --only particles --keep` → `mae=1.48 bad_pct=0.5804 max_delta=120.00 diff_pct=60.7992 -> FAIL`.
- Component analysis on the kept pair (`/tmp/ab_part/png/particles-{ref,native,diff}.png`) as tabulated above.
- Source read for the producer: `src/PR/tengine/onscrn.c:1188` (call site), `:1218` (definition), `:1247`
  and `:1249` (bounds/view-volume gates), `:1253` (flare draw), `:1300` (definition), `:1311` (`lens[]`).

## Retracted / not claimed

- **Not** an S8 particle-staging defect, and not evidence that S8's seam is wrong: the residual is a draw
  the particle *causes*, produced by a different seam.
- **No attribution** of the mechanism by which the native arm loses the quads. The honest next step is
  evidence, not theory: count whether `COnScreen__DrawLensFlare`'s texrects are submitted at all under
  `TUROK_NATIVE=all` (a watch on the flare's `gDPSetTextureFilter(BILERP)` + `alpha[]=24` tag, or a
  `gfx_dp_texture_rectangle` counter delta between arms), because both branches of the logic that would
  explain it — "the quads are never built" vs "the quads are built and dropped" — are distinguishable by a
  count and not by argument. The earlier `map` lesson applies unchanged: a single-seam ablation is not a
  valid attribution, so do not report `--mask s8` vs `all` as a cause.
- The remaining 42 % of the failing population (751 px, all sub-25-px components) is the ordinary
  world-shading residual every scene carries (~0.19 % on `w0`), not this scene's news.

## Applies to

P3 (this measurement), S10 (the next consumer: `COnScreen__*` 2D draws), S12 (the flare's sun variant is
already commented out at `src/PR/tengine/onscrn.c:1191`, so only the particle variant is live). Cross-project
patterns applied: `30-architecture/patterns/build-invariant-guards-must-be-proven-non-vacuous.md` — a parity
gate is only as good as its scene set, and a seam whose subject owns no pixels in any scene is unmeasured,
not verified (the S8 note's own `mae 0.00` was that vacuity); and
`30-architecture/patterns/same-backend-dual-interpreter-oracle.md` — both arms are the same binary and the
same GPU path, so a residual here is a *submission* difference, not a rasterizer difference.
