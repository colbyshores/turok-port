---
title: "S13: the fullscreen tint is one PRIMITIVE fill, and it needed no new transport"
project: turok
branch: experimental/gbi-free
date: 2026-11-29
status: finding
confidence: high
tags: [gbi-free, s13, tint, fullscreen, staging, marker-replay, parity, acceptance]
related:
  - "[s10-solid-2d-fills-staged-and-the-text-parity-was-vacuous](s10-solid-2d-fills-staged-and-the-text-parity-was-vacuous.md)"
  - "[s11-automap-line-seam](s11-automap-line-seam.md)"
  - "[s12-native-z-read-is-a-region-graph-ray](s12-native-z-read-is-a-region-graph-ray.md)"
patterns:
  - "30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md"
  - "30-architecture/patterns/enumerate-every-consumer-before-claiming-a-return-value-is-inert.md"
---

# The seam was smaller than its name

`PROGRESS.md` billed S13 as "screen effects (`CEngineApp__RenderTint`, blur/scope RT paths):
`tgfx_fullscreen_tint`, `tgfx_rt_*`". Two of those three nouns are misleading, and the first thing
this iteration did was measure how much of it actually exists:

* `CEngineApp__RenderTint` (`src/PR/tengine/tengine.c:2007`) is **one draw**: a
  `gDPScisFillRectangle(0, 0, SCREEN_WD, SCREEN_HT)` of the PRIM colour, emitted under
  `G_RM_CLD_SURF__G_RM_CLD_SURF2` and `G_CC_PRIMITIVE__G_CC_PRIMITIVE`. Its callers are the warp
  fade, the underwater/colour flash, the sun glare and the QA hook — every "screen effect" in the
  game funnels through this one four-line function.
* **There is no blur and no scope render target.** `tgfx_rt_create` / `tgfx_rt_bind` /
  `tgfx_rt_texture` have **zero callers** in `src/PR/tengine/` (`grep tgfx_rt_` → only the HAL
  header and the two backend skeletons). [enumerate-every-consumer-before-claiming-a-return-value-is-inert]
  Turok never renders to a texture; the N64 had no such path either. So `tgfx_rt_*` stays an
  unimplemented skeleton *by measurement, not by debt* — there is nothing to port it for. Writing
  it now would be inventing a consumer.

That left the tint, which is one fullscreen quad.

# Why no new transport was needed

The pieces landed in earlier seams and fit exactly:

| the tint needs | already existed from |
|---|---|
| screen-space verts under an identity MVP | `TGFX_PRIM_QUADS_NDC` (S10's HUD quads) |
| `rgb = PRIM`, `a = PRIM.a` | `TGFX_CC_PRIMITIVE` (a 1:1 entry in the game's own combiner table) |
| SRC_ALPHA / 1-SRC_ALPHA with depth off | `TGFX_RM_PASS_CLD_SURF_2D` (S10's 2-D pass pair) |
| replay at its position in the display list | the `G_NOOP` marker seam (S2/S6/S8/S10/S11) |

The new code is `tgfx_native_stage_tint()` in `port/src/tgfx_common.c` (build one 4-vertex
`QUADS_NDC` record, ~25 lines including the comment) plus eight lines at the top of
`CEngineApp__RenderTint` that stage it and emit the marker, falling through to the GBI draw when the
`TGFX_SEAM_S13` bit is clear or the stage pool is full. It lives in `tgfx_common.c` — not in
`tgfx_gl.c` — because the record is backend-neutral: the C3D backend replays the same record
through the same `tgfx_draw_dyn_mvp`, so Phase 3DS inherits the tint for free.

# Two decisions that are not obvious

**Full viewport, not the 4:3 pillarbox.** Every other 2-D native draw goes through `tgfx_hud_ndc`,
which applies the widescreen pillarbox so a HUD block lands where its `gSPTextureRectangle` twin
does. The tint must **not**: the interpreter *broadens a full-screen fill to the whole output*
(`gfx_dp_fill_rectangle`, the same broaden that CLAUDE.md credits for "the fade covers the WHOLE
widescreen, not just the central 4:3"). So the reference tint covers the letterbox area, and the
native quad spans NDC `-1..1` to match. Using `tgfx_hud_ndc` here would have left un-tinted bars on
a widescreen frame — a bug that only shows at a non-4:3 output size, which is exactly the kind of
thing a 320×240-only capture set never catches.

**Staged, not immediate.** `port/src/tgfx_gl.c` already had a `tgfx_fullscreen_tint()` that painted
straight to GL. It is unusable here for the reason `tgfx_native_stage` exists at all: `RenderTint`
runs during the **DL build** phase, mid-frame, so an immediate draw would paint *under* the world it
is supposed to fade. The tint therefore rides the marker and replays at its DL position — after the
world, and still before the HUD that `DrawGAME` emits next.

# Measurement

Both arms, same binary, `tools/golden_ab.sh`:

* `--mask s13 --only tint`: **mae 0.00, max_delta 0.00, diff_pct 0.0000 %** — the native tint is
  **byte-identical** to the interpreter's fill, not merely within gate.
* `--mask all` (full suite, `docs/gbi-free/ab/AB-REPORT.md`): **16/16 PASS**, worst `mae` 1.14,
  `bad_pct ≤ 0.0010 %` everywhere. The `tint` scene reads `0.44 / 0.0000 %` in the full-mask run —
  its residual there belongs to the other seams native in that frame, because with `s13` alone the
  same frame is exact.

## The instrument check that makes that "0.00" trustworthy

A perfect score from a seam that might silently be falling through to the GBI draw is not evidence.
A byte-identical pair falsifies nothing until the arms are shown to render differently
[30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently],
so the path witness comes first: `TUROK_NATIVE_DYNLOG=1` on the `tint` scene shows the record the
replay is actually given:

```
[dyn] f=1 nv=4 tex=0 0x0 ... cc=25 rm=26 fl=00000000 env=255,255,255,255 ... blend=1 opaque=0
```

`cc=25` is `TGFX_CC_PRIMITIVE` and `rm=26` is `TGFX_RM_PASS_CLD_SURF_2D` — the *only* consumer of
that pair in the tree. So the native path drew it; the `0.00` is a real match, not a missing draw.
(The scene emits **two** tint fills per frame — the sun-glare pass and the `TUROK_QA_TINT` hook —
both through `RenderTint`, hence two records.)

# What S13 costs the 3DS phase

Nothing. The tint record is staged by shared code and replayed by whatever backend implements
`tgfx_draw_dyn_mvp`; the game-side stage call sits inside the existing `#ifdef PLATFORM_PORT` gate
that 3DS shares, and `g_turok_native` is 0 on 3DS (no env vars), so the build is unchanged and the
device still takes the Fast3D fill until the C3D record/replay lands.

# Rule for the next seam

> **Read the seam's call graph before sizing it.** "Screen effects (tint, blur, render targets)"
> turned out to be *one* fill, and two thirds of the checklist item were phantom APIs with no
> callers. The measurement that establishes this is a `grep` for the HAL symbols' consumers — do it
> first, and if a `tgfx_rt_*` has no caller, say so in the finding and leave the skeleton empty
> rather than building an unused backend path.
