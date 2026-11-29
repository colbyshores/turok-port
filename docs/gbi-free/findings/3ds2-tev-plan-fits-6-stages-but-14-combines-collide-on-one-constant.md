# 3DS-2 — the TEV plan fits 6 stages, but 14 of 72 Turok combiners collide on PICA's single per-stage constant

**Seam:** 3DS-2 (`C3D_TexEnv` + blend/depth from the material key). **Files:**
`port/src/tgfx_c3d.c` (the whole seam), `port/fast3d/gfx_cc.h` (read, deliberately not included).

## What the seam had to do

On the PC leg the material key's combiner id is evaluated by a GL fragment shader built
from the game's own 16 raw selectors (`g_turok_cc_selectors[combine][16]`, built in
`src/PR/tengine/geometry.c:641` by the same token-paste `gDPSetCombineMode` uses).
On PICA there is no shader for the combiner: the combiner **is** the six fixed-function
TEV stages. So 3DS-2 is a translation, not new behaviour — and the reference implementation
already exists in this tree as Fast3D's 3DS route
(`port/fast3d/gfx_citro3d.cpp:683` `buildTevChain`, `:614` `buildStage`). The native path
plans one TEV stage per N64 cycle and chains them through `GPU_PREVIOUS`, exactly like that
code does, so a divergence between the two 3DS arms is a bug in one of them, not a design
difference.

## The design decision that made it measurable before a draw exists

The native draw lands at 3DS-3. Rather than write `tgfx_bind_material` as a pile of
`C3D_*` calls that cannot be observed until then, the seam **plans** into a plain struct
(`C3dMatPlan`: up to 6 `C3dTevStage` plus blend/depth/cull/alpha-test), and
`tgfx_c3d_mat_selftest()` walks **every** `TGfxCombine` × both cycle types through the
planner at `tgfx_init` with no GPU touched. That turns "does the 3DS leg have the TEV budget
for Turok's combiners?" from an assumption into a boot line.

Device measurement (Mandarine, `turok.cfg debug 1`, `build_3ds/turok.3dsx`):

```
[tgfx3ds] tev plan: combines=36 (x2 cycle types) maxstages=2 over_budget=0 const_collide=14 need_literal=51
```

Read it as four separate claims:

1. **`maxstages=2`, `over_budget=0`.** No Turok combiner needs more than one TEV stage per
   N64 cycle, so the worst case is 2 of PICA's 6 stages. The remaining 4 stages are free —
   which is the number that matters for the **fog** path, because the 3DS fog is implemented
   as an *appended* TEV INTERPOLATE stage (CLAUDE.md §"3DS DISTANCE-FOG BANDING"), and the
   Fast3D route's `fogclamp` exists precisely because busier combiners eat that headroom.
   The native path will not need a fogclamp-style fallback for any combiner the game has.
2. **`const_collide=14` of 72 planner runs.** PICA gives **one constant register per stage**
   (per pipe pair). Turok's combiners routinely name two per-draw constants in one cycle —
   `(PRIM−ENV)·TEXEL0+ENV` is `G_CC_ROB_SELFILLUM_PSEUDO`, used by a large share of the world.
   That is inexpressible in a single stage. The plan **records** the collision
   (`C3dTevStage.const_collide`) and applies first-wins — which is not a new compromise:
   it is exactly the Fast3D route's own `recConst` rule (`gfx_citro3d.cpp:621`, "first wins
   (rare; not seen in BK)"). bk never had it; Turok does, 14 times. Naming it means 3DS-6's
   parity measurement has a *predicted* residual to check rather than an unexplained one.
3. **`need_literal=51`.** Literal `0`/`1` (`G_CCMUX_0`=31, `G_CCMUX_1`=6, `G_ACMUX_0`=7) can
   ride the stage constant, or — the trick this tree's own Fast3D route already uses — a
   permanently-bound all-white 8×8 texture on PICA unit 2 with a `ONE_MINUS` operand
   (`port/fast3d/gfx_citro3d.cpp:547` `sWhiteTex`, uploaded at `port/fast3d/gfx_citro3d.cpp:3011`,
   and chosen in `tevSrc` at `port/fast3d/gfx_citro3d.cpp:569`). The shape reference for the
   material/TEV layer as a whole is Perfect Dark's material builder
   (`../perfect_dark/port/src/pdgfx_c3d.cpp:1909` `pdgfxMaterialCreate`). At 3DS-2
   there is no texture upload yet (that is 3DS-4), so the plan records the requirement and
   leaves the choice to 3DS-4. This number is the reason to prefer the white-texture route
   there: it keeps the constant register free for the folded PRIM/ENV, which is the scarce
   resource measured above.
4. **36 combines, not "however many the game uses".** The count is exhaustive by construction
   (`TGFX_CC_COUNT`), so 3DS-6 cannot be surprised by a combiner that was never planned.

## Blend / depth: mirrored, not re-derived

`c3d_plan_build`'s render-mode switch is a 1:1 mirror of the GL backend's ground truth
`apply_render_state` (`port/src/tgfx_gl.c:1228`), so the two arms cannot disagree about which
render modes blend, which write depth, which cull and which cut out on alpha. Two inputs are
deliberately *not* taken from the render id:

- **depth test/write** come from `tgfx_set_depth_state()` — the interpreter's live decision —
  because `TGFX_MF_DEPTH_TEST`/`TGFX_MF_DEPTH_WRITE` have **no setter anywhere** (the reserved-bit
  note in `port/include/turok_gfx.h:196-205`). Building depth behaviour on those bits would have
  produced a seam that never turns on. `tgfx_set_depth_state` and `tgfx_set_cycle_2cyc` were
  stubs in this file; both now record, because both are inputs to the plan.
- **cull** is a real `C3D_CullFace(GPU_CULL_BACK_CCW)` here, where the Fast3D route sets
  `GPU_CULL_NONE` and culls on the CPU (`gfx_citro3d.cpp:2967`). The native path has no CPU cull
  stage, so the GPU must do it — the same *decision* as the PC arm (`TGFX_MF_CULL_BACK`, measured
  at `tgfx_gl.c:2388`), different mechanism.

## The dedup is not an optimisation here — it is the bug class

`c3d_mat_apply` shadows the last applied TEV stage chain, blend, depth, cull and alpha-test, and
skips identical register writes. That is CLAUDE.md's **"BILLBOARD/PARTICLE OPACITY BUG = PICA200
redundant per-draw register-write quirk"**: re-issuing the *same* `C3D_*` writes on every draw
intermittently renders `alpha==0` fragments opaque on real silicon, invisible on Mandarine. The
native path submits long runs of same-material draws (it is a whole section per draw), so it is
more exposed to that quirk than the Fast3D route, not less. Writing the dedup at birth is cheaper
than rediscovering the artifact on hardware. `tgfx_mat_invalidate()` (and `tgfx_note_pipeline_lost`)
drop the shadow when anything else touches C3D.

## What this seam does NOT claim

`tgfx_native_draw_supported()` is still 0, so nothing on the 3DS is drawn natively and this turn
provably cannot change a single pixel on either arm (the whole file is `#if PLATFORM_3DS`, and the
PC GL path is untouched). The plan is *correct by mirroring* and *measured by the planner*; it
becomes *correct by pixels* at 3DS-6, against Fast3D on the same device — and the predicted
residual is those 14 constant collisions.
