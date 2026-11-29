---
title: "S10 (HUD/2D) — the seam is a screen-space staged quad, and the 2-texture HUD combine collapses to a CPU precombine"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, s10, hud, 2d, ordering]
---
# S10 (HUD/2D) — the seam is a screen-space staged quad, and the 2-texture HUD combine collapses to a CPU precombine

## Finding

Two independent facts make S10 much smaller than it looks, and one hazard decides its shape.

1. **Ordering forces the marker transport.** The HAL is called from the *display-list build*
   phase, and Fast3D has not drawn anything yet at that moment (it batches up to 255 triangles and
   flushes at `MAX_BUFFERED`, `port/fast3d/gfx_pc.cpp:2159`). A direct `tgfx_2d_quad()` from
   `onscrn.c` would therefore paint the HUD **before** the whole world. That is the same inversion
   the S2 seam already had to fix (see `adversarial-draw-order-inversion.md`) — so a HUD draw must
   be staged in the frame-local list and replayed at its own `gDPNoOpTag` marker, exactly like
   S6/S8/S11. No new transport is needed; the only new thing is a prim kind whose replay does
   **not** multiply by the interpreter's live MVP.

2. **A 2D texrect has no matrix in the DL at all.** `gSPTextureRectangle` is turned into
   screen-space vertices by the interpreter itself (`gfx_dp_texture_rectangle`,
   `port/fast3d/gfx_pc.cpp:2788-2817`: `ulx/uly/lrx/lry` are U10.2 screen coords and the four
   `loaded_vertices` are built directly from them), so there is no MVP to inherit. Hence
   `TGFX_PRIM_QUADS_NDC` (appended to `TGfxPrim`, `port/include/turok_gfx.h:496`): 4 NDC verts = one
   `GL_TRIANGLE_STRIP` quad, identity MVP, no culling, depth/blend taken from the material's
   `TGFX_RM_*_2D` render id. Landed in `port/src/tgfx_gl.c` (`tgfx_draw_dyn_mvp`); the 3DS consumer
   is already a stub (`port/src/tgfx_c3d.c:355`), so the kind is inert there until C3D's dyn path
   lands.

3. **The HUD's two-texture combine is a pure RGB/alpha split — no 2-texture TEV stage needed.**
   `COnScreen__Init16BitDraw` (`src/PR/tengine/onscrn.c:2982-2997`) sets
   `G_CC_16RGBA_4A__G_CC_PASS2` with `gDPSetEnvColor(255,255,255,opacity)`. The macro
   (`src/PR/tengine/geometry.h:97-99`) is cycle0 `(TEXEL0-0)*ENV+0` and cycle1 `(TEXEL1-0)*ENV+0`,
   i.e.

   * **RGB = the RGBA16 image tile, unchanged** (ENV.rgb = 255),
   * **A = the 4bpp `I` opacity tile × `opacity/255`** (ENV.a = the draw's `opacity`).

   So the native path can **precombine on the CPU** into one `TGFX_TF_RGBA32` texture
   (image RGB, alpha = `opac * opacity / 255`) and draw it with the existing single-texture
   `TGFX_RM_PASS_XLU_SURF_2D` preset. That removes any need for a second texture unit, a new
   combiner preset, or a `tgfx_gl`/`tgfx_c3d` shader change — the exact reason this is a good
   first S10 slice. It must be cached by content hash (both source buffers + dims + `opacity`),
   because the HUD re-draws the same blocks every frame (see the iter-58 note: the reference
   re-uploads the same `32x42` overlays each frame).

## Evidence

- Ordering: `port/fast3d/gfx_pc.cpp:2159` (batch ceiling) and the S2 fix + write-up
  `docs/gbi-free/findings/adversarial-draw-order-inversion.md`; the marker tag is
  `TGFX_NATIVE_TAG_MASK` (`port/include/turok_gfx.h:403`) and the replay site is
  `port/fast3d/gfx_pc.cpp:3210`.
- Screen-space verts with no MVP: `port/fast3d/gfx_pc.cpp:2788-2817`.
- Combine + ENV: `src/PR/tengine/onscrn.c:2982-2997`, `src/PR/tengine/geometry.h:97-99`.
- HUD geometry (block walk, image then opacity at `+w*h*2`, 4bpp `I` tile 1):
  `COnScreen__Draw16BitGraphic` `src/PR/tengine/onscrn.c:3198-3236` and
  `COnScreen__Draw16BitTexture` `:2982` (tile sizes, texrect with `xstep=1<<10`).
- Sibling consumer `COnScreen__Draw16BitScaledGraphic` (`:3238-3270`) uses the same blocks with a
  scale on the texrect steps — the same staged quad, rect × scale.
- Prior art for the prim kind: our own S11 (`TGFX_PRIM_LINES` → screen-space expansion in the
  backend, `docs/gbi-free/findings/s11-automap-line-seam.md`). PD does the same in its own
  immediate/HUD path (`../perfect_dark/port/include/pdgfx_imm.h`, `pdgfx_hud.h`).

## Applies to

S10 in its entirety (HUD graphics, text (`COnScreen__Write*Text` is `gSPTextureRectangle` over the
font tiles too), pause/options menus) and S14 (title/attract, which falls out of S4+S10). Any
GBI-removal port whose 2D layer is `gSPTextureRectangle` + a `(TEXEL0-0)*ENV` / `(TEXEL1-0)*ENV`
pair: the same "precombine into one RGBA texture, stage a screen-space quad" reduction applies.
Vault cross-refs: `30-architecture/patterns/gbi-interpreter-native-gpu-migration-seams.md` (Seam 1
marker transport, Seam 3 compile-from-resolved-state — this is Seam 3 applied to 2D: the resolved
state is image × opacity, not two TLUTs).

## Implications

- Next turn's task is mechanical: a `conScreenNative16Bit()` helper in `onscrn.c` that (a) walks
  the same block loop, (b) builds/looks up the precombined texture, (c) stages 4 NDC verts with a
  `TGFX_RM_PASS_XLU_SURF_2D` material via `tgfx_native_stage_dyn(..., TGFX_PRIM_QUADS_NDC)`, and
  (d) emits `gDPNoOpTag(TGFX_NATIVE_TAG_MASK | idx)` right after — one marker per block, so the
  strict 1..N replay assertion in `port/src/tgfx_common.c` holds.
- `onscrn.c` must remember the `opacity` argument of the last `COnScreen__Init16BitDraw` (a
  file-scope static; it is DL state, not passed to the draw call). Getting it wrong scales the whole
  HUD's alpha uniformly, which is easy to see in the `--only pause` A/B.
- Do NOT bypass the marker and call `tgfx_2d_quad()` directly from the build phase; that is the
  already-paid-for draw-order inversion.
