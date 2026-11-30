# 3DS-7c — the screen-space quad is a RECORD-TIME fan and a MONO replay

**Iteration 284, 2026-11-30. Box: 3DS-7c (S10 HUD/text/menus).**

## The box's premise was stale, and the stale part was load-bearing

The box names `tgfx_2d_quad` / `tgfx_2d_fill` as the missing C3D surface. A grep of the game tree says
those two HAL entry points have **no game caller at all** (the only references are GL's
`tgfx_fullscreen_tint` and a demo at `tgfx_gl.c:2976`). Turok's on-screen pass does not draw immediately:
`onscrn.c` builds 4-vertex screen-space quads with `tgfx_native_stage_dyn(v, 4, &mat,
TGFX_PRIM_QUADS_NDC)` so they replay **at their DL marker**, in stream order, and the interpreter's own
`gDPScisTextureRectangle` twin is what they must agree with.

So the missing transport was `TGFX_PRIM_QUADS_NDC` inside `tgfx_draw_dyn_mvp`, which until this change
refused every prim but `TGFX_PRIM_TRIS`. (The older line numbers in the box/header — `:4744/:4748/:4738/
:2416/:2420` — are stale; the C3D stubs now sit at `:5327+` and `tgfx_native_seam_supported` at `:2559`.)

## The four decisions, and why each is forced

1. **Fan at RECORD time, not replay.** The C3D replay issues `GPU_TRIANGLES` for every native cmd, so a
   4-vertex quad must become a 6-vertex list. Doing it in `tgfx_draw_dyn_mvp` (record time) keeps the
   replay a single code path (`apply_native_draw` + `DrawArrays`) — no second renderer — and uses the
   interpreter's OWN decomposition (`(ul,ll,ur) + (ll,lr,ur)`, `gfx_pc.cpp gfx_dp_texture_rectangle`) so
   the two arms cannot disagree about the diagonal. Vertex order is the HAL's documented `ul, ll, ur, lr`.

2. **`NATF_2D` ⇒ `sMonoTf`, not `eyeTf`.** This is the *same* rule the Fast3D arm already implements
   (`cmd->is2d` → `sMonoTf` at `gfx_citro3d.cpp:3344`), and it is the reason the flag exists at all: a 2-D
   draw has no parallax, so shearing it by the eye separation is exactly the "menu highlighter pulled apart
   in stereo" defect that the `g_proj_is_2d` classifier was written for. On a mono frame the two transforms
   are equal, which is why this is invisible in every A/B row above — it is a correctness fix for the
   stereo path only.

3. **`NATF_2D` ⇒ zero uv bias.** A 3-D draw keeps the half-texel centre bias (its texcoords are
   continuous); a texrect samples the texel *corner* — `gfx_dp_texture_rectangle` builds its verts straight
   from the U10.2 values with no `+0.5`, and the GL arm zeroes its `uvBias` for the same draw class
   (`tgfx_gl.c:2785`). Threaded as a one-shot `tgfx_c3d_native_draw_2d(1)` setter that the apply **clears
   itself** at the end, rather than a fourth parameter, because every probe caller of the shared signature
   would otherwise have to state a 2-D-ness it does not have — and a leaked flag would silently bias the
   next world draw.

4. **`tgfx_hud_ndc` must mirror the texrect build, not the naive `x/160-1`.** The old C3D stub skipped two
   terms the reference applies: the interpreter's X aspect adjustment (`gfx_pc.cpp:1458-1461`, skipped for
   render-to-texture) and the widescreen 2-D pillarbox. On the 3DS top panel (400×240 ⇒ aspect 1.667 >
   1.3334) the pillarbox is *always* active, so the stub would have drawn the whole HUD ~25 % too wide.
   `tgfx_native_set_aspect` is now a real store feeding it (it was a documented no-op with "no consumer").

**A fifth thing fell out of the gate flip:** enabling `TGFX_SEAM_S10` makes the HUD's two-tile glyph
combiner (`G_CC_MULTIBIT_ALPHA` → `TGFX_CC_MULTIBIT_ALPHA_PASS2` + `TGFX_MF_TEX1`) a real C3D consumer, and
this backend had only ever bound unit 0 — the plan builder's own comment records that a `C3D_S_TEX1`
selector resolves to `GPU_TEXTURE1` "until 3DS-4 grows a second tile upload", and the native vertex stage
already writes `outtc1`. The missing half was one register write, so `C3D_TexBind(1, …)` (with the same
per-draw wrap re-assert unit 0 gets, for the same shared-texture-object reason) landed in the same change,
as the header's STEP-3 constraint demands. A material without `TEX1` never reads `GPU_TEXTURE1`, so a
stale unit-1 binding cannot substitute a texture — which is exactly the trap the iter-129 rule exists for.

## What is measured, and what is deliberately left open

- PC release build green; 3DS build green; `ralph_emu_check.sh --shot` → **BOOT_OK**.
- Native arm `boot.log`: `[tgfx3ds] native dyn QUEUED nv=6 mat=100..107 cc=35 2d` — eight staged 2-D cmds
  reached the queue with a resolved plan, and **no** `native dyn: NO PLAN`, `QUEUE REJECTED`,
  `prim=… not implemented` lines. So the glyph plan builds, the fan is right-sized, and the transport
  draws.
- Two A/B rows (`warp 0`, f64 and f300): `mae 9.0181 / bad 37.98 %` and `mae 8.8212 / bad 37.77 %`, both
  arms `BOOT_OK`. **These are not a 2-D parity verdict.** Measured rather than assumed: at both frames
  *neither* arm has HUD pixels (`min(rgb) > 150` count: A=1, B=0), so the diff has nothing HUD-shaped to
  attribute, and the numbers sit in the standing 3DS-6 material residual's range.
- Therefore the box's visual acceptance (HUD + pause menu on the device arm against the PC text target) is
  **carried to 3DS-7f**, whose scene set must include a frame with the HUD up and a menu frame. The pause
  menu additionally needs input the headless harness cannot inject, so that half needs a device run by the
  user or a scripted-input path.

## Reusable rules

1. **A screen-space quad on a record/replay backend fans at RECORD time** into the interpreter's own two
   triangles, so replay stays one path — and take the decomposition from the reference, not from your head.
2. **"2-D" is two independent facts**: which projection/transform applies (mono, not the eye), and which
   texcoord convention applies (corner, not centre). Both come from the *same* draw class; deriving one and
   forgetting the other gives a HUD that is either stereo-sheared or half a texel off.
3. **A 2-D HUD mapping is not `pixel → NDC`; it is `pixel → NDC → aspect-adjust → pillarbox`.** Skipping
   the last two is invisible on a 4:3 PC window and ~25 % wrong on a 5:3 panel — i.e. the emulator arm is
   exactly where the wrong version looks plausible.
4. **Flipping a capability gate makes dormant second-unit state load-bearing.** Before declaring a seam
   native, ask which HAL features its material class reads that this backend has never bound.
