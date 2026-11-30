---
title: "P5 geometry.c (file 8): the combine-mode EMIT is gateable because the native marker never reads the interpreter's combine word"
type: finding
status: active
created: 2026-12-03
updated: 2026-12-03
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# P5 `geometry.c`: the combine-mode emit is gateable; the render-mode and geometry-mode emits are not

## Finding

`src/PR/tengine/geometry.c` is the first P5 file that is neither "pure emit" nor "authority only": it is
split by WHAT THE NATIVE MARKER READS. The marker handler
(`port/fast3d/gfx_pc.cpp:3428-3518`) publishes exactly seven facts from the interpreter's live state to
the native draw — the light set + lookat axes (`tgfx_native_set_lights` / `tgfx_native_set_lookat`), the
fog colour + `mul`/`offset` (`tgfx_set_fog`), `geometry_mode & G_FOG` (`tgfx_set_geom_fog`), two
`other_mode_l` bits — the cycle-0 P source / blend-alpha source (`tgfx_set_draw_fog`) — the cycle type
from `other_mode_h` (`tgfx_set_cycle_2cyc`), the depth state derived from `geometry_mode` + ZMODE
(`gfx_compute_depth_state` → `tgfx_set_depth_state`), and the aspect operands. **An emit is gateable iff
it writes none of those.** That test, applied to this file:

1. **`CGeometry__SetCombineMode` (`geometry.c:185`) — GATED.** Its 35 `gDPSetCombineMode` emits are now
   one `turokEmitCombineMode` macro (`geometry.c:185-196`) that compiles to nothing under
   `TUROK_GBI_DL=0`. The DECISION above it (`current_combine_mode = mode`, `geometry.c:202`) stays: it is
   what `turokMaterialFromSection` (`geometry.c:640-660`) reads to build the native material, so copying
   it is not optional. `gDPSetCombineMode` writes `rdp.combine_mode`, which the marker never publishes.
2. **`CGeometry__SetRenderMode` (`geometry.c:390`) — NOT gated.** Its `gDPSetRenderMode` writes
   `other_mode_l`/`other_mode_h`, i.e. three of the seven published facts (draw_fog, cycle, depth).
   Gating it would change the NATIVE frame, not just the GBI one.
3. **`DrawSection`'s `gSPClearGeometryMode`/`gSPSetGeometryMode` (`geometry.c:1465-1519`) — NOT gated.**
   `G_FOG` is read live (`tgfx_set_geom_fog`) and `G_ZBUFFER` feeds the depth publish; the section's
   material flag is not the whole story (scene.c/fx.c/pause.c clear the bit wholesale for 2D passes).
4. **`DrawSection`'s section draw (`geometry.c:1533/1541-1544`) — already conditional** (the S2 marker vs
   the `gSPDisplayList`), and `DrawShadow`'s state+DL emit (`geometry.c:1704-1745`, S7) plus
   `Decompress`'s vertex/triangle builder (`geometry.c:2430-2564`) are the remaining slice — the latter
   IS the "Decompress DL build" the P5 box names, i.e. the last step, not a per-file sweep.

**The gate macro must expand straight to `gDPSetCombineLERP`, not through `gDPSetCombineMode`.** A
combine half is a COMMA LIST of eight mux tokens (`lib/ultralib/include/PR/gbi.h:535` for `G_CC_PASS2`;
`src/PR/tengine/defs.h:137` for `G_CC_ROB_BLACK_PRIMALPHA`), and the 17-argument `gDPSetCombineLERP` is
reached only because `gDPSetCombineMode(pkt,a,b)` is a pure forwarder (`lib/ultralib/include/PR/gbi.h:3107`). An extra macro layer
that forwards through `gDPSetCombineMode` collapses each 8-token half into ONE argument (measured:
`macro "gDPSetCombineMode" passed 17 arguments, but takes just 3`; wrapping the halves in parentheses
instead gives the mirror-image `gDPSetCombineLERP ... requires 17 arguments, but only 3 given`).

## Evidence

- `src/PR/tengine/geometry.c:162-196` — the gate macro + the reason, `:202` the decision that stays,
  `:203-385` the 35 converted sites.
- `port/fast3d/gfx_pc.cpp:3428-3518` — the marker handler; the seven published facts listed above are the
  complete read set (`grep tgfx_set_ tgfx_native_set_` inside it).
- **Neutrality (the gate must not move the NATIVE arm), whole-tree `w0` frame 120, `GFX=egl` 640x480,
  `TUROK_NATIVE=all`:** gate 1 vs gate 0 = `compare -metric MAE` **0 (0/65535)** — pixel-identical.
- **Positive control #1 (the gate deleted LIVE emission, not dead code):** the same two binaries at
  `TUROK_NATIVE=0` = MAE **8376.49/65535 = 32.6/255**.
- **Positive control #2 (the native arm is the live one):** gate 1, `TUROK_NATIVE=0` vs `TUROK_NATIVE=all`
  = MAE **232.70/65535 = 0.91/255**, i.e. the known `w0` native residual — so the 0 above is a real
  comparison of two live arms, not two dead ones.
- **Code really leaves the TU:** PC `geometry.o` 158,720 → 155,844 B (−2,876); ARM
  (`arm-none-eabi-gcc -O2`, Makefile.3ds flags) 23,380 → 21,916 B (−1,464). Both gate values compile on
  both targets.
- Default is still `TUROK_GBI_DL=1` (`port/include/turok_port.h:54-56`), so this commit is a byte-level
  no-op for every ship/A/B build; it only changes the gate-0 build.

## Applies to

Phase 5 (`P5 cleanup`) here; and to any Fast3D/GBI-removal port doing file-by-file emits removal:
(a) **derive the gateable set from the marker handler's read set, not from the macro kind** — "state
emit" is too coarse a category; the same file mixes an emit that no native path reads (combine) with two
that three publishers depend on (render mode, geometry mode); (b) a macro wrapper over a GBI emit must
preserve the *arity trick* that the N64 macros rely on (comma-list halves), or the emit stops compiling in
a way that reads like the reverse error; (c) measure neutrality on the NATIVE arm and keep a positive
control on the GBI arm in the same run, otherwise "MAE 0" cannot be distinguished from "both arms are
dead".

## Implications

- The remaining real P5 draw work is now: `onscrn.c` (S10 leaves), `tengine.c` (S4 frame fills + S13
  tint — needs `tgfx_frame_clear_apply` to become the frame owner first), `geometry.c`'s `DrawShadow`
  state + `Decompress` builder, and `pause.c`'s bar (no transport). `camera.c`, `mantis.c`,
  `romstruc.c` (all `gSPMatrix`/`gSPSetLights1`) and `loadsave.c` (its only draw is commented out) are
  authority-only / empty.
- `TUROK_GBI_DL=0` is now a working *measurement instrument* for "does this file still matter to the GBI
  arm", because a gated file's removal is provably visible there (32.6/255 on `w0`) while invisible on the
  native arm.
