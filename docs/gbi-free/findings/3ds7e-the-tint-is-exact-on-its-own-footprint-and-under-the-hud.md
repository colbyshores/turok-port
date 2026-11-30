---
title: "3DS-7e (S13): an opaque tint makes the seam measurable on its own footprint, and the replay list proves it sits under the HUD"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, s13, tint, 3ds, ab]
---
# 3DS-7e (S13): an opaque tint makes the seam measurable on its own footprint, and the replay list proves it sits under the HUD

## Finding

S13 (the full-screen fade/damage tint) needed no new GPU transport: it is
`tgfx_native_stage_tint` (`port/src/tgfx_common.c:820`) staging a 4-vertex screen-space quad into
the `TGFX_PRIM_QUADS_NDC` consumer that 3DS-7c built. Landing it = adding `TGFX_SEAM_S13` to
`tgfx_native_seam_supported()` (`port/src/tgfx_c3d.c:2581`) and giving the device arm a way to
PRODUCE the scene (a cfg lever, because `getenv` is NULL on 3DS and the PC golden's
`TUROK_QA_TINT` cannot reach it).

Two measurement decisions made the row a verdict instead of a boot:

1. **Force the tint at alpha 255.** A translucent tint blends over the world, so an A/B `mae`
   would be the parked 3DS-6 world-shading residual with a tint-shaped multiplier. At full
   opacity the tint *replaces* the frame, so the two arms either agree on the fill or they don't.
2. **Split the frame by "is not tint-red".** The only non-tint pixels are the HUD (drawn after
   the tint), so the complement of that set is the tint's own footprint and can be scored
   separately from the HUD's known residual.

Result on device (`tools/ralph_3ds_ab.sh --mask s1,s2,s3,s4,s5,s7,s10,s13 --set
forcetint=255,0,0,255`, `warp 2000`, `capture_frame 300`): whole-frame `mae 0.6928 / bad_pct
1.151 %`; **outside the HUD bbox `mae 0.0000 / bad_pct 0.0` over 93 941 px**; every edge
row/column pixel tint-red in both arms (3840/3840), i.e. the native quad covers the whole panel
rather than the 4:3 rect, matching the interpreter's broadening of a full-screen
`gDPScisFillRectangle` to the full output (`port/fast3d/gfx_pc.cpp` `gfx_dp_fill_rectangle`).

## Evidence

- Landing: `port/src/tgfx_c3d.c:2581` (`case TGFX_SEAM_S13` in `tgfx_native_seam_supported`),
  `port/src/tgfx_common.c:820` (`tgfx_native_stage_tint` — unchanged, it already produced
  `TGFX_CC_PRIMITIVE` + `TGFX_RM_PASS_CLD_SURF_2D`, both rows present in the C3D plan table at
  `port/src/tgfx_c3d.c:1719`).
- The lever: `port/src/config.c` `g_cfg_forcetint` / `g_cfg_forcetint_rgba[4]` parsed as the
  string key `forcetint r,g,b,a` (string-value pre-parse, the same lane as `native`), consumed in
  `src/PR/tengine/tengine.c:1727` beside the env hook it mirrors; alpha 0 = inert, so a default
  cfg cannot move a pixel.
- **Stream position** (the acceptance clause): the arm-B `boot.log` shows, once per frame,
  `[tgfx3ds] native dyn QUEUED nv=6 mat=76 cc=25 2d` (cc=25 = `TGFX_CC_PRIMITIVE`, the 4-vertex
  quad fanned to 6) emitted immediately **before** the HUD glyph batches (`cc=35`), and the
  replay list is `[c3d] replay native idx=2 cmd=3 verts=6 flags=00000004` (flags `0x4` =
  `TGFX3DS_NATF_2D`, the mono 2-D transform) ordered between the world draws (`idx=1 verts=24`)
  and the HUD (`idx=3 verts=48`). An end-of-frame append would have put the tint over the HUD.
- Row appended to `docs/gbi-free/ab/AB-3DS.md` (14:46Z) by the harness, with the narrative section
  under it.

## Applies to

S13 on any interpreter→native port where the effect is a whole-screen primitive fill; and more
generally the A/B methodology: **when a seam's fallback renders the same picture, pixel equality
is a no-regression datapoint and the ATTRIBUTION must come from a population/ordering log** (the
same discipline as 3DS-7c's `native dyn QUEUED` and 3DS-7d's per-scope line counts). Also:
**choose the parameter value that removes the other seams' residual from the measurement** (an
opaque tint here; a forced ortho scene for the map) instead of averaging two residuals together.

## Implications

- 3DS-7 now has five of six transports live (S6, S8/S9, S10, S11, S13); S13's box is closed with a
  device row. The remaining breadth item is 3DS-7f (extend the capability gate, then one A/B row
  per scene with the whole frame from the native path).
- The row's only visible difference is the HUD box (`mae 32.3` over 2 059 px): a concrete,
  localized S10 target for 3DS-7f — a glyph/quad placement or AA residual, not shading.
- `forcetint` is a durable instrument (like `forcemap`): any future tint/fade work can reproduce
  this scene on device with no rebuild.
