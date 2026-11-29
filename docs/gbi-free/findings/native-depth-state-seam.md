---
title: "Depth state is published from the interpreter, not inferred from the render-mode id — the native path had been leaving Fast3D's depth func bound"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# Depth state must come from the interpreter, not from the render-mode id

## Finding

The native S2 draw derived its depth state from `TGfxRender` (the section's numeric render-mode id):
`apply_render_state()` (`port/src/tgfx_gl.c:845`) turned depth test on and depth write on for the
`*_OPA_*` family and left the **depth function untouched**. That is not equivalent to what the
reference does, for two independent reasons:

1. **Fast3D never reads depth out of the render-mode id at all.** It reads it out of the *state*:
   `depth_test = (geometry_mode & G_ZBUFFER || other_mode_l & G_ZS_PRIM) && cycle is 1 or 2`,
   `depth_update = other_mode_l & Z_UPD`, `depth_compare = other_mode_l & Z_CMP`
   (`port/fast3d/gfx_pc.cpp:1817-1821`, now factored into `gfx_compute_depth_state`). The
   `G_ZBUFFER` bit is **not expressible in the render id**: Turok clears it wholesale for the
   2D/sky/UI passes (`scene.c:3982`, `fx.c:1296`, `pause.c:1628`), so a render-id-only backend can
   program depth where the reference programs none.
2. **`ZMODE` selects the GL depth *function*** (`port/fast3d/gfx_opengl.cpp:796-817`):
   `ZMODE_INTER` and `ZMODE_DEC` (and `ZMODE_OPA/XLU` when depth comes from prim) use `GL_LEQUAL`;
   plain `OPA`/`XLU` use `GL_LESS`; `ZMODE_DEC` also enables `GL_POLYGON_OFFSET_FILL` at `(-2,-2)`.
   `ZMODE` has no render-id counterpart, so the native path ran every draw with **whatever depth
   func the interpreter happened to leave bound** — shared-GPU-state leakage of exactly the class
   PD-revision 1 exists for, but on the depth side.

The draw that made this visible: warp 0's worst staged record is `rm=9` =
`G_RM_FOG_SHADE_A__G_RM_RA_ZB_OPA_INTER2` (`src/PR/tengine/geometry.h:209`), whose cycle-2 word is
`RM_RA_ZB_OPA_INTER(2)` (`lib/ultralib/include/PR/gbi.h:724`) = `ZMODE_INTER` ⇒ `GL_LEQUAL`.

**Fix:** publish the interpreter's own decision at the S2 marker and apply it per DRAW. One
implementation (`gfx_compute_depth_state`, `port/fast3d/gfx_pc.cpp`) now feeds *both* the
interpreter's `set_depth_mode` call site and `tgfx_set_depth_state(...)`; `port/src/tgfx_gl.c`
`apply_depth_state()` is a verbatim copy of the reference's `set_depth_mode` and runs inside
`tgfx_draw_mesh_mvp` **after** `tgfx_bind_material` (per-draw, not per-bind: the bind de-dups on the
material key, so a bind-time apply would leave a de-duped draw with the previous draw's depth func —
the same hazard as the texture rebind and the TEX_EDGE uniform). `TGfxZMode` mirrors the N64
`ZMODE_* >> 10` values so the published value is the interpreter's, not our interpretation.

## Evidence

* `port/fast3d/gfx_pc.cpp` — `gfx_compute_depth_state()` (one implementation, used twice),
  `case G_NOOP` marker: `tgfx_set_depth_state(dt, du, dc, dsp, zm >> 10)`.
* `port/src/tgfx_gl.c:585-655` — `tgfx_set_depth_state` + `apply_depth_state` (verbatim
  `gfx_opengl.cpp:789-820`), called at `:1422` (before the ID-pass override, so the diagnostic pass
  still forces its own painter's ordering).
* `port/src/tgfx_c3d.c:179` — record-only stub (the native C3D draw does not exist:
  `tgfx_native_draw_supported()` = 0), so the 3DS path is untouched.
* **A/B** (`tools/golden_ab.sh --mask s1,s2 --only w0,w2000`, EGL, frame 120):
  **w0 `mae 4.81 → 4.46`, `max_delta 103 → 87`**; w2000 `mae 3.63` (unchanged). The
  improvement lands on the one scene whose worst mesh is the `ZMODE_INTER` ground plane; w2000's
  residual is the sky band (S6), which no depth-func change can move.
* Getting a *valid* pre-change number cost a full harness cycle: `--no-build` reused
  `/tmp/turok_golden_build/turok`, which the script itself warned was older than the sources, and
  reported the pre-change numbers (5.47/4.80, i.e. iter 22's tree). The honest baseline is iter
  30's recorded 4.81/3.63 on the current tree.

## Applies to

* Seams **S2 / S4 / S7 / S6** in this migration and any Fast3D→native port: depth is *state*,
  published per draw, never derivable from a render-mode id. The same three flags also describe the
  sky (`G_ZBUFFER` clear) and the shadow decals (`ZMODE_DEC` + polygon offset), which is why this
  seam is a prerequisite for S6/S7 rather than a polish item.
* The *shape* of the fix (publish the interpreter's expression, factor it into ONE helper shared
  with the reference's own use site) is the pattern this branch already uses for fog, the
  `G_FOG`/blend-derived fog bits and the cycle type; PD reaches the same conclusion by owning the
  whole state in `PdMaterial` (`../perfect_dark/port/include/pdgfx.h:100`) rather than by
  re-deriving it. Both are valid; ours keeps the interpreter as the single source of truth, which
  is what keeps the A/B meaningful until Phase 5.
* Cross-project corroboration for "a native object must leave the state its display list left":
  `30-architecture/patterns/a-native-object-must-leave-the-state-its-display-list-left.md` — here
  we go one step further and *take* the state the display list set, instead of leaving ours behind.

## Implications

* Remaining depth-adjacent gaps, in order: the `Z_ZS_PRIM` primitive-depth *source* (published but
  not yet acted on — no Turok draw uses it, so it stays a documented hole), the CFB-alpha term of
  the `INTER2` blend family (`rm=9`'s N64 blend is `FORCE_BL | (A_IN, 1MA)` while every `OPA_*`
  maps to "no blend, alpha = 1"), and then S6 sky (the only place the depth A/B still disagrees).
* Do not re-litigate "the band is a depth bug": the ground's depth is already exact (see
  `depth-buffer-ab-instrument-and-ground-depth-refutation.md`). What changed here is the *function*
  used to compare, not the values the ground lands on — which is why the effect is small and
  confined to overlapping/interpenetrating surfaces.
