# A native draw rasterizes in the replay stream — and "zero fragments" was a CLIP-VOLUME units bug, not the state swap

**Iteration:** 115 · **Seam:** 3DS-3 (`C3D_BufInfo` + the draw) · **Verdict:** closed — a known shape is visible
on the top screen, drawn in stream order through the single global attribute state.

## The result, in one line

Recording the native draw as a `DrawCmd` (so `replayRange` issues it, in stream order, against the ONE global
`AttrInfo`/`BufInfo` over the shared streaming VBO) puts it on the **top screen** and at a **derived, pixel-exact
place** — and the reason 3DS-3a measured zero fragments in the same position was not the state-block swap it
suspected: it was a probe drawn 1000 PICA clip units outside the depth clip volume.

## What was built (and why each part is where it is)

`port/fast3d/gfx_citro3d.cpp`
- `DrawCmd.natIdx` (0 = an ordinary Fast3D clip-space draw, else `1+sNatDraws[]`). Recorded during the record
  phase, executed by `replayRange` — **that ordering is the whole point**: `gfx_citro3d` is a record/replay
  backend and `tgfx_draw_mesh_mvp` is called at RECORD time, so a `C3D_*` draw issued there runs before every
  replayed Fast3D command (native world under the sky and HUD).
- `gfx_citro3d_native_queue(verts, nverts, mp, color, flags, vp…)` — appends `nverts` vertices to `sVbo` in the
  backend's own 10-float layout (pos4 + uv2 + rgba4) and records the cmd. **No private VBO, no private BufInfo.**
- `replayRange`'s native branch: `applyViewport(cmd)` → optional probe state → `tgfx_c3d_apply_native(mp)` →
  `C3D_DrawArrays` → `C3D_BindProgram(&sShaderProg)` → `cmdStateInvalidate()`.

`port/src/tgfx_c3d.c`
- `tgfx_c3d_probe_queue()` — builds 9 vertices (a quadrant quad + a triangle) and queues them; armed only by
  `turok.cfg nativedrawprobe 1`.
- `tgfx_c3d_apply_native(mp)` — binds the native program and uploads its vertex uniforms at REPLAY time. It
  touches no global state block.

**Units differ per draw because the program differs:** vertices in a native range carry RAW object-space
attribute values (s16 position, s16 10.5 texcoord, u8 colour as 0..255 floats) because the native vshader is
the stage that knows them (`mvp` / `inv255` / `uvx`). Fast3D ranges of the same buffer carry clip-space
positions for its own program. A draw never mixes the two.

## The three things that were wrong, in the order they were cleared

1. **The probe's z was outside the depth clip volume, so it was clipped before the TEV ran.** With `mp` identity
   the composed mvp is a rotation plus the N64→PICA depth remap, so **PICA's clip volume expressed in OBJECT
   coordinates is `|x|,|y| ≤ w` and `z_obj ∈ [-w, +w]`** (the remap `z' = 0.5(z_obj − w)` maps that exactly onto
   PICA's `[-w, 0]`). The probe used `z_obj = -1000` with `w = 1`: the x/y overshoot is harmless (the guard band
   clips a huge quad down to the viewport — that is how a two-triangle full-screen band works at all), but the z
   overshoot puts every vertex outside the depth clip range and the primitive dies before any TEV stage. `z_obj = 0`
   → `z' = -0.5`. **This is the most reusable line in this note: when a native probe "draws nothing", check the
   clip volume in the units the vertex shader actually receives, not in the units the CPU geometry was authored in.**
   (It also means 3DS-3a's bottom-screen "success" cannot be re-explained by geometry alone — recorded honestly,
   not swept up: the draw was visible there and invisible here, and now the here-case is visible with the same code.)
2. **`C3D_TexEnvColor` is ABGR8 and citro3d's default TEV stage is MODULATE(TEXTURE0, PREVIOUS).** Both were
   already known from 3DS-3a; both keep mattering (the probe forces stages 1..5 to `REPLACE(PREVIOUS)` and fills
   with `0xFFFF00FF` = magenta).
3. **The Fast3D program is installed ONCE per frame (`setupPipeline`), not per draw.** A native cmd must put it
   back (`C3D_BindProgram(&sShaderProg)`) or every later Fast3D draw in the same stream runs the native vertex
   stage. Harmless while the probe is recorded last; load-bearing the moment a native cmd interleaves.

## The object→display mapping, measured (this is what makes placement a derivation again)

The quadrant was authored as `x_obj ∈ [-1,0], y_obj ∈ [-1,0]` and measured at **27,264 px = 213 × 128 of a
427 × 256 window**, i.e. exactly one quarter, in the **lower-left**; the triangle at `x_obj, y_obj ∈ [0.2,0.6]`
measured **2,181 px** in the **upper-right** (`bbox x 427..767, y 282..359`). Two shapes, opposite corners, one run.

Therefore, in display terms (window origin top-left, y down):

```
display_x = 0.5 - 0.5 * out.y        ( +out.y -> LEFT )
display_y = 0.5 - 0.5 * out.x        ( +out.x -> UP )
```

i.e. the 270° panel rotation the compose folds in maps `+x` to up and `+y` to left — the same rotation the
viewport remap applies for the Fast3D route, so the two arms agree on the mapping and disagree only in where the
transform is computed (CPU clip-space for Fast3D, one GPU dp4 for the native path).

★ Note the trap this replaced: the 3DS-3a note derived "x_obj ∈ [-1024,0] must appear as the TOP half" from the
compose **in GL clip terms** and never re-checked it against the rotation. It appeared as the LEFT half. A
derivation that stops at clip space is half a derivation on a rotated panel; the second half is the viewport
remap, and a quadrant (not a half-screen band) is the shape that measures both axes in one run.

## Verification

- 3DS build green (`build_3ds/turok.3dsx`), emu verdict `BOOT_OK` on every arm; boot.log:
  `[tgfx3ds] nativedrawprobe: queued 9 verts as a native DrawCmd (stream order; global AttrInfo/BufInfo;
  no state-block swap)`; frames render (8,059 distinct colours, world intact — the probe's state does not leak).
- Measured magenta: quarter-quad 27,264 px (lower-left) + triangle 2,181 px (upper-right); 0 px in the arms
  before `z_obj` was fixed, and 54,528 px for the intermediate half-screen band (`x_obj ∈ [-1,0]` → left half).
- Unchanged: `tgfx_native_draw_supported()` still returns 0, so the world still renders via Fast3D on 3DS.
  That gate is now blocked on exactly one thing — the material (TEV plan) must be recorded per cmd — not on the
  draw mechanism.

## Consequences for the next unit (3DS-3c)

- `NatDraw` gains the `C3dMatPlan` (3DS-2's planner output) + the texture ids, so `replayRange` applies the
  material at replay time instead of the probe's flat fill. Then `tgfx_draw_mesh_mvp` records instead of drawing,
  `tgfx_native_draw_supported()` can return 1, and 3DS-4 (real textures) becomes the only remaining gap to a
  native world.
- Mesh vertices must be expanded to the float layout when a retained mesh is queued (the native mesh keeps its
  own s16 buffer + index list; the queued path is `DrawArrays`, so either expand at create time or de-index at
  record time and measure which is cheaper on the ARM11).
- `nativedrawprobe` should be retired once the material path exists — a probe at a derived position is a
  scaffolding, and this one has done its job.

**Pattern:** vault `30-architecture/patterns/pica-clip-volume-is-in-object-units-when-the-shader-owns-the-mvp.md` — the clip-volume-in-object-units rule, the quadrant-vs-band measurement rule, and the program-installed-once rule, generalized.
