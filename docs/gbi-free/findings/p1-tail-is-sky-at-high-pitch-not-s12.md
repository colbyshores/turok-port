---
title: "The last P1 scene above the gate is the S6 sky when the camera looks UP, not S12/sun"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# The last P1 scene above the gate is the S6 sky when the camera looks UP, not S12/sun

## Finding
`PROGRESS.md`'s P1 acceptance box has carried "the only remaining P1 scene above the `mae<=2` gate is
`sun` (S12, Phase 5)" since iter 50. **That attribution is stale in two ways**, and both were measured
this turn on the current tree (`--mask s1,s2,s3,s5,s6,s7`, EGL 640x480, frame 60-120):

1. **The `sun` scene is no longer `mae 35.39`.** A fresh A/B of the `sun` golden scene gives
   `mae 4.00 / max_delta 93`. (The 35.39 number predates the half-texel UV fix (iter 39), the S6
   texture publish (iter 37) and the S7 VBO fix (iter 50).)
2. **The `sun` path (S12) is NOT the residual — the SKY is.** The `sun` scene's env is
   `TUROK_QA_SUN=1 TUROK_QA_PITCH=1.0`, i.e. two changes at once. Splitting them:
   * `TUROK_QA_SUN=1`, pitch 0 → native vs GBI `mae 1.21` (**at parity**; the lens-flare/sun-disc
     path is fine on both arms and S12 is not what fails).
   * `TUROK_QA_PITCH=1.0`, no sun → `mae 4.00` (**the whole failure**).
   * Mask bisect at pitch 1.0: `s1` = 0, `s1,s2` = mae 0.47, `+s3` = 0.47, `+s5` = 0.47,
     **`+s6` = 4.00**, `+s7` = 4.00 → the error is **entirely S6 (the native sky fan)**; every other
     world seam is at parity under the same camera.

So the P1 tail is "the native sky when it fills the frame", a Phase-2/S6 item, not a Phase-5/S12 item.

## Evidence
`tools/golden_ab.sh` (same binary, both arms) and direct captures with the scene env overridden:

| scene env | ref arm | native arm (`s1,s2,s3,s5,s6,s7`) | mae |
|---|---|---|---|
| `TUROK_QA_SUN=1` (pitch 0) | `TUROK_NATIVE=0` | native | **1.21** |
| `TUROK_QA_PITCH=1.0` (no sun) | `TUROK_NATIVE=0` | native | **4.00** |
| `TUROK_QA_PITCH=0.5` | `TUROK_NATIVE=0` | native | **0.80** |

Signed block map of the pitch-1.0 pair (`sun-native` minus `sun-ref`, 40x40 blocks) shows the error is
**not** speckle and **not** a flat tint: it is a smooth vertical gradient, horizontally centred and
decaying to zero below the horizon —
`y0..40 mean -5.75 (abs 13.5)`, `y80..120 +2.62`, `y120..160 **+6.56** (abs 10.1)`, `y200..240 +1.22`,
`y280..320 -0.80`, `y320+ ≈0`. That is the signature of a *per-vertex quantity on a very large
triangle* (two sky levels stacked: `TOP_OPAC 200` / `BOTTOM_OPAC 127`, `src/PR/tengine/scene.c:4308-4309`),
not of texture-fetch noise. At pitch 0.5 (sky a thinner band, less magnification) the same seam costs
only `mae 0.80`, which is why the earlier sky work measured `w2000 mae 0.77` and looked finished.

Negative results (each a real run, so the next turn does not repeat them):
* `TUROK_NATIVE_UVBIAS=0` → **6.46** (worse). The half-texel centre offset is helping the sky too.
* `TUROK_NATIVE_QUANT=7` (integer shade / u8 fog / 1-32-texel UV truncation) → **7.65** (worse), as at
  iter 33. Quantisation is not the residual here either.
* `--mask s6` alone (sky native, world still GBI) → **7.25**, i.e. *worse than the full native arm*.
  This arm is **not a valid parity arm** for the sky: the sky is `Z_CMP`-tested against a world the
  other arm drew with different depth semantics, so mixing the seams changes the depth winner rather
  than isolating the sky. Judge S6 only inside the full world mask (the same "a seam measured alone is
  not a seam measured in the mask" rule as iter 44's S7 result).

## Applies to
S6 (sky) directly; the P1 acceptance gate and the P1/S12 ordering. **Any** GBI-removal port whose sky
is a screen-filling fan of two stacked levels with per-vertex opacity: the parity of that draw is
invisible until the camera looks up, and a golden set that only samples horizon-ish views (our
`w0/w2000/w6000/w8000`) cannot see it. Add a "look up" scene per sky level, not per sun.

## Implications
1. **Retract the `sun` = S12 lead in the P1 box** (`PROGRESS.md` iter-51 note): S12 is not measurable as
   broken until the sky is fixed, and the sun-disc path is already at `mae 1.21`.
2. **Next instrument for the sky** (all the levers already exist): the sky's combine on this format is
   `G_CC_ROB_PSEUDOCOLOR_SHADEALPHA` (`cc=32`, `src/PR/tengine/scene.c:4024`), whose alpha is
   `SHADE.a * TEXEL0.a` — so the two quantities to compare between the arms are (a) the **decoded
   alpha range of the sky texture** (`TUROK_NATIVE_DYNLOG=1` already prints `tex=.. texA=lo..hi` for the
   staged dynamic draw; the GBI side needs the same lo..hi on its upload, an easy addition to
   `TUROK_GBI_TEXCEN` at `port/fast3d/gfx_opengl.cpp:747-751`) and (b) the **CI4_IA decode** itself
   (`TEXTURE_FORMAT_CI4_IA` takes the `WhiteColor` ENV path and its own combine, so it is the one sky
   format whose texture *and* env path differ from the CI4_RGBA/CI8_RGBA cases).
3. Do not read the pitch-1.0 number as "the sky is 4 mae wrong everywhere": it is 17 % of pixels above
   an 8-level delta, all inside the sky, with the signed error changing sign across the two levels —
   which is what a wrong alpha/colour blend formula (rather than a wrong sample) looks like.

## Extended (iter 51, same tree, later in the day)
The numbers above are a mid-turn snapshot (mask `s1,s2,s3,s5,s6,s7`). The full **all-seam** sweep and the
machine attribution that follows from it are recorded in
[all-seam-parity-baseline-and-residual-localisation.md](all-seam-parity-baseline-and-residual-localisation.md):
`TUROK_NATIVE=all` gives w0 1.23 / w2000 1.65 / w6000 0.67 / w8000 1.50 / pause 0.84 / map 1.74 / sun 2.86 /
tint 0.45 / fx6000 0.51, `--mask s6 --only sun` = 2.41 (so this note's "the sun scene is the S6 sky" claim is
confirmed one-seam-at-a-time), and `--mask s11 --only map` = 0.82 with `max_delta 184` from a single dropped
line pixel. Nothing here is retracted; only the sweep breadth is superseded.
