# Native fog on PICA is a TEV stage with TWO factor channels — and it fits in 3 of 6 stages

Iteration 113, cross-cutting box "Fog". Branch `experimental/gbi-free`.

## The box's premise was wrong, and the tree already knew

The box asked to "derive PICA `C3D_FogLut` from N64 fm/fo". `docs/3DS_FOG_INVESTIGATION.md`
measured that the PICA FogLut's index is the f24 `1/w` and that it *bands at distance / drops on
far geometry* — the reason the Fast3D route in this port stopped using it and fogs in the TEV
instead (`port/fast3d/gfx_citro3d.cpp`, the `perVertexFog`/`perDrawFog` split). The native path
must not reintroduce the failure the sibling route paid to remove, so the native fog is an
**appended TEV `GPU_INTERPOLATE` stage**: `out = lerp(PREVIOUS, fogColour, factor)` with an f32
factor computed from the RAW `G_MOVEMEM` values.

## What was actually missing (and is now measured)

On the PICA the per-vertex channel is a single value, `GPU_PRIMARY_COLOR` (= the shade), and all
three texture units are spoken for by this game (unit 2 is the combiner's literal source, see
`port/fast3d/gfx_citro3d.cpp:547` `sWhiteTex`). So the factor has exactly **two** legal carriers
and which one is legal is decided per material:

| material | factor channel | why |
|---|---|---|
| output alpha is independent of the shade | `PRIMARY.a` (op `SRC_ALPHA`) — smooth, free | the shade alpha is unused |
| alpha depends on the shade (`texel.a*shade.a` foliage/decal) | `CONSTANT.a` (op `SRC_ALPHA`) — flat per draw | `PRIMARY.a` is already the material's alpha |

That rule is the same one the Fast3D route here follows, and it is the scarce-resource answer the
3DS-2 note (`findings/3ds2-tev-plan-fits-6-stages-but-14-combines-collide-on-one-constant.md`)
left open: it had 4 stages free but no measurement of what fog would cost.

## The measurement (device, `debug 1`, Mandarine, boot.log)

```
[tgfx3ds] fog plan: fogged=72 maxstages=3 over_budget=0 perdraw=16 pervertex=56 \
  factor(zw=0)=0.000 factor(zw=0.5)=0.392 factor(zw=1e9)=1.000
```

- `fogged=72` = 36 combines × 2 cycle types, every one of them planable.
- `maxstages=3` (worst case, from a 2-stage combiner) — **3 of 6 free stages still unused**, so no
  fogclamp-style fallback is needed for any combiner Turok has. This is the number 3DS-2 predicted
  ("the 4 free stages are the fog's headroom") now stated rather than assumed.
- `perdraw=16 / pervertex=56` — the shade-alpha class is the minority (22 %), so the flat-fog
  compromise touches a minority of fogged draws, not the whole world.
- The three factor values are the check that the recorded fm/fo reach the same expression the
  reference bakes: `fm=400, fo=-100` gives `clamp(zw*400-100,0,255)/255` = 0.000 / 0.392 / 1.000 at
  `zw` = 0 / 0.5 / 1e9. Falsifiable: a sign or unit error anywhere shows up in those three numbers.

## What is implemented (all `PLATFORM_3DS`, `port/src/tgfx_c3d.c`)

- `tgfx_set_fog` / `tgfx_set_geom_fog` / `tgfx_set_draw_fog` (`:312`, `:321`, `:325`) were `(void)`-
  stubs; they now record colour + fm/fo + the interpreter's two live fog bits.
- `c3d_fog_factor` (`:329`): the clamp, one copy, shared by the per-draw path and the selftest.
- `c3d_sel_alpha_uses_shade` (`:675`) + `c3d_plan_fog` (`:690`): append the stage, choose the channel,
  and force `perdraw` when the alpha pipe references `G_ACMUX_SHADE`.
- `c3d_mat_wants_fog` (`:868`): a fog-shade combiner with fog DISABLED by the interpreter must render
  unfogged (both the material key bit and the live bits are consulted — the Fast3D route's rule).
- The dedup signature already covers the appended stage, so a run of same-material fogged draws
  still re-uploads nothing (`gfx_citro3d.cpp`'s redundant-write quirk).

## Still open, and what it needs

- The native DRAW (3DS-3) must upload the fog constant per draw, and the per-DRAW factor needs the
  mesh's clip-space z range — i.e. it is computed from the same `mvp` pass 3DS-3 already has to do,
  not from a separate CPU transform.
- Nothing above renders fog yet: `tgfx_native_draw_supported()` is still 0, so the world remains on
  Fast3D and the PC/native A/B does not apply until 3DS-3 lands the draw.
