# 3DS-3d — the four uniforms, and a pixel proof that reads like arithmetic

**Iteration 123. Spec step 3DS-3d** (the per-draw uniforms `tgfx_draw_mesh_mvp` had to stop omitting before the
3DS world arm can be switched on). Everything below is 3DS-only code (`port/src/tgfx_c3d.c`); the PC leg already
publishes these values (`port/src/tgfx_gl.c`), so this step is a transcription plus one decision the PC leg never
had to make.

## What was uploaded, and from where

`tgfx_c3d_apply_native_draw` now builds and uploads all four uniform groups the PICA program
(`port/fast3d/shaders/tgfx_native.v.pica`) declares — at REPLAY time, from values FROZEN at record time:

| uniform | 3DS source | PC source it mirrors |
|---|---|---|
| `uvx[0].xy` tex scale | `mat.tex_scale_s/t` × the texture's padded correction `us/vs` | `upload_uv_uniforms` |
| `uvx[0].zw` half-texel bias | `0.5/pw`, `0.5/ph` | `uv_bias_for` |
| `uvx[1]` quantizer | `(q_s, q_t, tex_scale_s/q_s·us, tex_scale_t/q_t·vs)`, ON only when **both** q are non-zero | the `mask & 4` path |
| `uvx[2].xy` + `tgv[0..1]` texgen | `0.25·tex_scale·65536·us` and the live lookat axes | `texgen` reflect path |
| `lights[0]`, `lights[1+i]`, `lights[5+i]` | ambient, then 4 (dir coeff, colour) pairs | `tgfx_native_set_lights` |
| `fogv` + `fog_en` | `plan.fog_mul/off`, `fog_en = (plan.fog == 1)` | the `G_FOG` shade-alpha path |

Two details are load-bearing and were derived, not guessed:

* the bias lane is `0.5/pw` **because** `us = w/pw`, so `0.5/w · us == 0.5/pw` — the same half-texel in padded
  texture space, and no second correction term;
* `0.25 · 65536` in the texgen constant is not a magic scale — the interpreter's reflect UVs are already in
  65536ths and the `0.25` is the `(dot+1)/4` normalisation, so the PICA shader must be given the product
  pre-multiplied (it has no second constant to spend).

`tgfx_native_set_lights` / `tgfx_native_set_lookat` were write-only stubs on this backend; they now store the
coefficients RAW and the colours as `0..255` (the program's own `dot(n/127, coeff)` form), and a draw's light set
is snapshotted into the plan-shaped entry at record time for the same reason the material is: replay happens in
another pass, so reading live state there would use whichever section was recorded last.

## The fog decision 3DS-3d had to make: two modes, not one

The appended fog stage lerps toward the fog colour by a factor, and the PICA TEV has exactly one interpolated
per-vertex channel available for that factor: the shade colour (`PRIMARY`). That is safe **only** when the draw's
output alpha does not depend on the shade. So the plan chooses per material:

* **mode 1** — factor rides `PRIMARY.a`; `fog_en = 1`, the shader overwrites the shade alpha with the factor.
  Correct for opaque draws and for alpha-from-texture draws. (`port/src/tgfx_c3d.c:1857`)
* **mode 2** — the factor rides the **fog stage's own constant alpha**; `fog_en = 0`, so the vertex's shade alpha
  is left intact for the material that needs it (foliage `texel.a · shade.a`, the shade-alpha blends).
  A TEV constant is per DRAW, so the backend reduces the draw's own vertices to one byte at record time:
  `c3d_nat_fog_alpha` projects ≤32 sampled vertices with the MONO transform and averages
  `c3d_fog_factor(z/w) · 255`. (`port/src/tgfx_c3d.c:1723`)

The mono transform (not the pass's eye transform) is deliberate: the factor is shared by both eyes' replays, and
z/w differs between eyes only by the shear. This is the same approximation a per-draw constant imposes anyway,
named instead of hidden.

**Also fixed: the fog stage's constant was folding `C3D_S_CENV`.** The appended stage mixed toward the ENV colour,
not the fog colour — wrong for every fogged draw in the game, and invisible on any frame where ENV happened to be
white. The plan now carries its own operand rank `C3D_S_FOG` (`port/src/tgfx_c3d.c:923`, `:1097`, `:1262`) and
freezes `fog_rgba`/`fog_mul`/`fog_off` with it.

## The measurement: two arms, one frame, one arithmetic prediction

`turok.cfg nativedrawprobe 4` (`c3d_probe_fog_queue`, `port/src/tgfx_c3d.c:2220`) draws through the **real**
world path (`tgfx_mesh_create → tgfx_draw_mesh_mvp → replayRange → apply_native_draw → draw`) twice:

| arm | material | prediction |
|---|---|---|
| A | `TGFX_CC_PRIMITIVE` + fog; prim rgb(0,0,0), **env rgb(255,0,0)** | mix(black, white, 128/255) = **(128,128,128)** |
| B | `TGFX_CC_SHADE` + fog (alpha uses the shade ⇒ mode 2); cn red | mix(red, white, 128/255) = **(255,128,128)** |

fog colour is white with `fm = 0, fo = 128`, so `factor = clamp(0·z/w + 128) = 128` on every vertex and the
result is independent of the depth derivation — this probe tests the UNIFORM PATH only. ENV is **red**, not
white, on purpose: with white ENV a stage still folding `C3D_S_CENV` would have passed.

Measured (`tools/ralph_emu_check.sh --secs 45 --shot`, top-screen band 424×256 at the window offset, counted
with PIL):

```
108,544 px counted (= 109,312 top-screen px − the 768 px window/edge-scale remainder)
  (128,128,128)  80,594   ← arm A, exact
  (255,128,128)  26,838   ← arm B, exact  (the quarter the half-scale mp puts it in)
  8 border colours   1,112   every one of them g=b=128 exactly
```

So: **every covered pixel has green = blue = 128, exactly `255·128/255`, and the red is either 0 or 255 depending
on which combiner drew it.** A fog factor of 0 would have been black, 255 would have been white, and a constant
still read from ENV would have been (128,0,0). The three failure classes this probe exists for are each one
number away from the pass, and the pass is 74.25 % / 24.73 % of the panel.

Arm B's quarter is produced by passing a half-scale `mp` rather than a smaller mesh, because `TGfxVtxN64`
positions are integers and `±0.5` is not expressible in one — the mesh is the same `±1` quad (which covers the
whole panel, as the 3DS-3c probe already measured).

## What is still not done (and why the capability bit stays 0)

* **The scissored viewport.** `tgfx_draw_mesh_mvp` still passes the full-panel default
  (`port/src/tgfx_c3d.c:1902`), so a letterboxed cinematic or an inset pass would draw full-panel. That is 3DS-3e.
* **`tgfx_native_draw_supported()` is still 0** (`port/src/tgfx_c3d.c:1669`). Not because this arm cannot draw a
  lit, fogged, textured world section — it now can — but because that single query also gates the sky (S6),
  particles (S8/S9), the 2-D HUD (S10) and the automap (S11) in the game, and none of those transports exist on
  this backend. Flipping it would *erase* those four rather than migrate them. The flip belongs to a per-path
  capability query, which is the next step.
* Mode 2's factor is per DRAW (flat across the surface). That is the accepted trade for the shade-alpha draws, and
  it is why mode 1 exists for the other 90 %.

## Build / verification

* 3DS: green (`make -f Makefile.3ds`), emu `BOOT_OK` on probe 4, and probe 3 (`rgb(64,128,255)`, 108,544 px)
  still passes afterwards with the cfg restored to `nativedrawprobe 3`.
* PC: unchanged by construction — `port/src/tgfx_c3d.c` is not in the PC build (`tools/build_port.sh`), and no
  shared header changed.
* Artifact: `/tmp/fogprobe4.png` (the run above).
