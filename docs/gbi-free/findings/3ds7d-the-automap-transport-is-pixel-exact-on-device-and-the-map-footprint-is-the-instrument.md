---
title: "3DS-7d — the automap's line transport is pixel-exact on the device arm, and the map footprint is the instrument that proves it"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, s11, automap, 3ds, ab]
---
# 3DS-7d — the automap's line transport is pixel-exact on the device arm, and the map footprint is the instrument that proves it

## Finding

S11 (automap / `gspL3DEX` lines) now has a native Citro3D transport and it agrees with the GBI
reference **exactly** where the map draws: on the 498 pixels the automap covers in the captured
frame, the two arms are byte-identical (`mae 0.0`, `max_delta 0`). The whole-frame `mae 8.8030`
on that A/B row is entirely the standing 3DS-6 **world-shading** residual (`mae 8.849` off the
map footprint), not the map.

Two things had to be true for that verdict, and both are measured rather than assumed:

1. **The scene actually contains the map.** The headless harness injects no HID, so the map was
   raised by a `turok.cfg forcemap 1` instrument (`tmove.c CTMove__UpdateMap`, which holds
   `MapToggle`, never touches the render) and its pixel footprint was obtained by diffing two
   boots of the **same** native arm, `forcemap 1` vs `forcemap 0`: **498 px changed**, bbox
   `193 x 122` at **2.12 % bbox fill** — the thin-line signature the automap should have, not a
   full-screen overlay and not zero.
2. **Both matrix scopes are drawn.** `DoDrawMap` stages one `LINES` batch per matrix scope
   (`mMap` = region edges + player/enemy markers at `map.c:1007`; `mIdent` = compass at
   `map.c:1054`). The device `boot.log` shows a **pair per frame** with different segment counts
   (`segs=2` [player marker alone] + `segs=6` [compass], later `segs=17` once regions were
   revealed + `segs=6`), i.e. the second scope is not a dropped half-transport.

## Evidence

- `tools/ralph_3ds_ab.sh --mask s1,s2,s3,s4,s5,s7,s10,s11 --set forcemap=1 --set capture_frame=300
  --set warp=0 --set debug=1 --secs 70`: arm A `BOOT_OK`, arm B `BOOT_OK`, captures differ
  (`A=9adaf3f1…`, `B=1d1e8150…`), `mae 8.8030`, `bad_pct 37.7052 %`. Row recorded in
  `docs/gbi-free/ab/AB-3DS.md` (14:38Z).
- Map footprint: `B.ppm` (native, `forcemap 1`) vs `B_nomap.ppm` (native, `forcemap 0`), same
  3dsx, same frame 300: `sum(|d|)>8` on 498 of 96 000 px, bbox `(5,139)-(197,260)`, fill 2.12 %.
- Parity on that footprint: `mae(A,B)=0.0`, `max_delta=0` over the 498 px; off-footprint
  `mae=8.849`. So S11 contributes **zero** to the row's `mae`.
- Boot log (`sdmc:/3ds/turok/boot.log`, `debug 1`): `[tgfx3ds] native lines QUEUED segs=2 …` /
  `segs=6 …` alternating, 16 lines captured, no `NO PLAN` / `QUEUE REJECTED` / `not implemented`.
- Transport: `port/src/tgfx_c3d.c` `c3d_expand_lines` (the interpreter's own
  `gfx_sp_line3d` formula: projected endpoints, screen-pixel perpendicular, the interpreter's
  `(0,1,2)+(1,3,2)` fan) → `c3d_dyn_submit` with the MONO transform (`TGFX3DS_NATF_2D`), i.e.
  the same screen-space submit S10 uses. `tgfx_draw_lines` (the HAL immediate entry) now uses the
  same expansion.
- Render preset: `map.c MapNativeFlush` asks for `TGFX_RM_TEX_EDGE_OPAQUE_NODEPTH`
  (`port/include/turok_gfx.h`), realized in BOTH backends in the same change —
  `tgfx_gl.c apply_render_state` (cutout + no blend), `tgfx_c3d.c c3d_plan_build` (cutout at
  `0.19*255 = 48` = `at_ref 0x30`, blend off). The PICA arm's `TEX_EDGE_NODEPTH` is the
  HW-confirmed `0xC0` foliage rule and would DISCARD the map's dim regions (map.c authors opacity
  down to 75), which is why the new preset exists instead of reusing it.

## Applies to

- Seam S11 / Phase 3DS-7d; the device A/B methodology for every remaining 3DS-7 transport.
- Any GBI-removal port whose reference draw is `gSPLine3D` under an ortho projection (maps,
  HUD line overlays, debug wireframes): the line width, the perpendicular axis and the triangulation
  must be the interpreter's own, and the expanded quad must be submitted as a **screen-space**
  (mono-transform) draw, not as world geometry.
- Generalizes to the metric: a seam that covers a small part of the frame cannot be judged by a
  whole-frame `mae` when another residual (here world shading) is active — measure it on its own
  footprint. Promoted as a pattern note (see below).

## Implications

- The box's acceptance ("a device A/B row with both matrix scopes drawn") is met with evidence,
  not just a boot. What is NOT claimed: S11 parity **for every map state** (enemy markers and a
  fully-revealed large level were not on screen in this capture); the standing 3DS-6 world residual
  remains the whole-frame number and is not S11's.
- 3DS-7e (S13 tint) is the next transport; it rides `QUADS_NDC`, already landed, and its acceptance
  must likewise isolate the tint's own footprint (a full-screen tint can be measured directly,
  but its **stream position** must be checked, the iter-127 trap).
- The `forcemap` instrument is a **scene** lever, not a renderer one: both arms run with it, so it
  cannot bias the diff. Keep it for any future map-related A/B.
