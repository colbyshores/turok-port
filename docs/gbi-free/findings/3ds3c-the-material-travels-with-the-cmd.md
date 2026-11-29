# 3DS-3c — the material has to travel WITH the cmd, and the fog unit is not yours

**Iteration 122. 3DS-only.** Closes the transport half of 3DS-3c: a native world draw now records its
material and replays it, in stream order, instead of drawing at record time with whatever state the last
`tgfx_bind_material` left behind.

## The measurement that says it works

`turok.cfg nativedrawprobe 3` runs the real world path end to end —
`tgfx_mesh_create` → `tgfx_draw_mesh_mvp` (de-index into the shared streaming VBO, retain the plan,
QUEUE) → `replayRange` → `tgfx_c3d_apply_native_draw` (plan + folded constant + per-eye uniforms) →
`C3D_DrawArrays` — with a material whose output is derivable: `TGFX_CC_PRIMITIVE` is `REPLACE(PRIM)`, so
every covered pixel must equal the prim colour exactly.

```
turok.cfg: nativedrawprobe 3        prim (64,128,255,255), full-panel quad
tools/ralph_emu_check.sh --secs 40 --shot /tmp/x.png
top screen 427x256 = 109,312 px  →  exact rgb(64,128,255) = 108,544 px
```

The 768-px remainder is the emulator window's frame plus the edge blend of a 400x240 framebuffer
scaled into a 427x256 window. `--no-build` runs with the diagnostic logging stripped give the same count,
so the number is the build, not the instrument.

## Three defects the probe found, and the state model it forced

### 1. The Fast3D normalisation mirror zeroed the wrong slot (a silent black)

`c3d_plan_build` mirrors `gfx_pc.cpp:677-686`: `(a-b)*c + d` with `a == b` **or** `c == 0` reduces to
`d`, so `a`, `b`, `c` are zeroed — and `d` is KEPT. The mirror also zeroed slot 3, turning the reduction
into `REPLACE(0)`.

`a == b` is not an edge case: `G_CC_PRIMITIVE`, `G_CC_SHADE`, `G_CC_DECALRGBA`… all write `a = b = 0`.
So **every** plan the planner built ended in black. It has been latent since 3DS-2 because nothing drew
through the planner until this probe; the probe reported it as a number instead of a picture:

```
[tgfx3ds] native apply: … cval=00000000 rc=8 ac=8 …     ← rc/ac == C3D_S_CZERO for a PRIMITIVE material
                        cval=FFFF8040 rc=5 ac=5 …       ← after the fix (rc == C3D_S_CPRIM)
```

Lesson that generalises: **a port that mirrors a formula from the other arm must mirror its
SIMPLIFICATION too, exactly** — the Fast3D arm's normalisation is part of the combiner's semantics, not a
local optimisation, and half-copying it produces a plausible plan that is wrong everywhere.

### 2. The stages past the plan's last one are not "unused"

PICA always evaluates all six TEV stages; the chain's end is whatever the last issued stage leaves. A
1-stage plan that writes only stage 0 therefore depends on stages 1..5 already being pass-through. After
every Fast3D draw they are not (that arm issues its own chain). The native apply now explicitly writes
`REPLACE(PREVIOUS)` on both pipes for stages `[nstages..5)`, re-issued only when its shadow says the GPU
may hold something else — the same neutralisation `nativeProbeState` uses, for the same measured reason.

Honest: this changed no pixel on its own (the probe's 1-stage plan was already pass-through by luck of a
fresh `C3D_TexEnvInit`). It is kept because the plan is the authority for its own draw, and the
`tgfx_c3d_hw_selftest` still reports `dedup_rewrites=0` on a repeated apply.

### 3. ★ THE HARDWARE FOG UNIT IS GLOBAL STATE A NATIVE DRAW MUST DISOWN

This is the one that cost the most runs, and it explains a symptom that had been written down as solved:
**the 3DS-3 flat probe and the 3DS-4 textured probe had both gone missing in a foggy level.**

`C3D_FogGasMode(GPU_FOG, …)` is armed by the last Fast3D draw that used the f24 FogLut (the `fogclamp`
fallback, `gfx_citro3d.cpp:2671`). Nothing disarms it for a native draw, and the fragment unit applies it
**by depth** to whatever is drawn next. A full-panel quad at `z_obj = 0` is mid-depth, in a level whose
fog is dense, so it came out the level's fog colour:

```
quad asked for rgb(64,128,255)   rendered (80,80,64) = warp 2000's fog colour, uniformly, 108,571 px
```

Three probes, one cause. The fix is in `replayRange`'s native branch, in one place for every native
draw: disable the FogLut unit and mark the Fast3D fog shadow dirty so the next Fast3D fogged draw re-arms
it rather than assuming it is still on. The native arm does fog in the TEV stage (3DS-3d), never in the
FogLut — so "not mine, switch it off" is the correct rule, not a probe hack.

Verification that it is the rule and not a workaround: **the 3DS-4 textured probe came back with it** —
all four quadrants present again, 13,832 px each of magenta / yellow / cyan / white.

Generalised: **on PICA, fixed-function state that a sibling render path sets per-draw is effectively
global.** When a second path starts drawing into the same frame, enumerate what the first path leaves
armed (fog unit, FogLut binding, cull, alpha test, depth mask, viewport, scissor, TEV chain tail) and make
the new path either own each one or explicitly clear it. The command stream is the ordering authority;
the register file is not.

### 4. Two dedup shadows describe one register file

The Fast3D arm dedups on `sStValid`/`sTevPrg` (write-frequency, the PICA opaque-alpha silicon hazard);
the native arm dedups on `s_st`/`s_applied_nstages`/`s_applied_env`. Both describe the SAME registers, so
whichever arm writes must drop the other's shadow. `applyCmdState` now calls `tgfx_mat_invalidate()`
(one store), and the native path already calls `cmdStateInvalidate()` after every native cmd.

Honest: the A/B was **identical** (108,544 px either way), because the probe's material never shares a
stage signature with the world's last draw, so the per-stage `sig` compare rewrites anyway. It is kept on
the state model — the interleaving that breaks is native-A / Fast3D-B / native-A, where the stale
`signature == wanted` while the GPU holds B. A cheap future assertion: drive exactly that sequence in
`tgfx_c3d_hw_selftest` and require a re-write.

## What is built

- `port/src/tgfx_c3d.c` — `MAX_NAT_MATS 256`; `C3dNatMat {C3dMatPlan plan; TGfxMaterial mat;}` retained
  per frame (`tgfx_c3d_native_frame_reset()`); `c3d_native_stage_mat()` freezes a plan at RECORD time from
  the live interpreter state (`s_cycle_2cyc`, `s_dp_*`, `c3d_mat_wants_fog`) and copies the material (the
  caller's struct is stack-scoped, and the folded constant must be the one THIS draw staged with);
  `tgfx_c3d_apply_native_draw(matIdx, mp, tfm)` applies it at REPLAY time; `tgfx_draw_mesh_mvp` records
  (de-indexes `TGfxVtxN64` into the 10-float VBO layout) instead of drawing; the direct-draw entry
  `c3d_native_draw_mesh` is deleted, so the backend has exactly ONE native draw path.
- `port/fast3d/gfx_citro3d.cpp` — `NatDraw.matIdx` (opaque to the backend), `TGFX3DS_NATF_WORLD`, the
  replay branch, the fog disown, the cross-arm shadow invalidation.
- `port/include/turok_gfx.h` — `TGFX3DS_NATF_WORLD 0x4`.
- Probe mode 3 in `tgfx_c3d_probe_queue`.

Still named open before `tgfx_native_draw_supported()` can return 1 (3DS-3d): the per-draw uv scale/bias
and quantizer, texgen (reflect-map) axes, the LIGHT set (`tgfx_native_set_lights` is still a stub), the
fog uniforms, and the scissored viewport (cinematic letterbox). A lit or fogged section drawn natively
today would come out unlit/unfogged — which is exactly why the world still takes the interpreter.

Build: 3DS green, PC green (this file and `gfx_citro3d.cpp` are `PLATFORM_3DS`-only; the header change is
an additive `#define`). Emu verdict BOOT_OK on every arm (probe 0 / 1 / 2 / 3).
