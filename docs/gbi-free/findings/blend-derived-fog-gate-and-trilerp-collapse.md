---
title: "Two fog rules, not one — and Fast3D's TEXEL1 is usually TEXEL0"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# Two fog rules, not one — and Fast3D's TEXEL1 is usually TEXEL0

## Finding

**(1) Fog is gated twice, and only one gate was mirrored.** The interpreter decides *whether a fog
factor exists* from the geometry mode (`rsp.geometry_mode & G_FOG`) and, **independently**, *whether that
factor is mixed into the fragment colour* from the draw's blend mode:

```c
// port/fast3d/gfx_pc.cpp:1845
const bool use_fog = ((rdp.other_mode_l >> 30) == G_BL_CLR_FOG) || ((rdp.other_mode_l >> 26) == G_BL_A_FOG);
```

Turok's `G_RM_PASS__…` render modes satisfy **neither** term (`G_RM_PASS` sends cycle-0 P from
`CLR_MEM`/`1MA` — the family exists precisely so the texel is written untouched), whereas the
`G_RM_FOG_SHADE_A__…` family does. So a `PASS` draw is **unfogged** in Fast3D even with `G_FOG` set and a
section material that carries `TGFX_MF_FOG`.

**(2) Fast3D's TEXEL1 sampler is, for the common Turok case, the SAME texture as TEXEL0.** The second
sampler's tile is `rdp.first_tile_index + gfx_lod_tile_offset(1)` and

```c
// port/fast3d/gfx_pc.cpp:1666
static inline int gfx_lod_tile_offset(const int i) {
    if (gfx_detail_textures_enabled)            // = true
        return ((rdp.tex_lod && !rdp.tex_detail) ? 0 : i);
    return (rdp.tex_lod ? rdp.tex_detail : i);
}
```

so with `G_TL_LOD` set (MM16RGBA) and `tex_detail == 0` (`TEXTURE_EFFECT_NONE` → `G_TD_CLAMP`), the offset is
**0 for both samplers**. `G_CC_TRILERP = (TEXEL1 − TEXEL0) * LOD_FRACTION + TEXEL0` therefore collapses to
`TEXEL0`. Only `TEXTURE_EFFECT_SHARPEN` (`G_TD_SHARPEN`) and `DETAIL_X2/X4` (`G_TD_DETAIL`) make the offset
non-zero, and then it is tile `i` (level-1/level-2 mips), not a detail map.

## Evidence

- `port/fast3d/gfx_pc.cpp:1845` — `use_fog` from `other_mode_l`, the only place fog is folded into colour
  (`:537-541` emits `texel = mix(texel.rgb, vFog.rgb, vFog.a)` under `cc_features.opt_fog`, which is set from
  that same expression at `:1859-1861`).
- `src/PR/tengine/geometry.c` `CGeometry__SetRenderMode` — the `G_RM_PASS__G_RM_AA_ZB_XLU_SURF2`,
  `G_RM_PASS__G_RM_ZB_XLU_SURF2`, `G_RM_PASS__G_RM_ZB_CLD_SURF2` rows are real, per-frame `PASS` draws.
- `port/fast3d/gfx_pc.cpp:1666,1903` — `gfx_lod_tile_offset`; `port/fast3d/gfx_pc.cpp:274`
  `gfx_detail_textures_enabled = true`.
- `src/PR/tengine/dlists.c:61-90` (`mip_map_dl`) — `gsDPSetTile(..., tmem=256, tile=1, maskt=4, ...)` puts the
  **authored level-1 mip of the same bitmap** in tile 1, i.e. TEXEL1 *is* a mip level, never a separate image.
- `src/PR/tengine/textload.c:509-566` — `TEXTURE_FORMAT_MM16RGBA` → `gDPSetTextureLOD(G_TL_LOD)` +
  `gSPTexture(..., maxLevel 5, G_TX_RENDERTILE, G_ON)`; `m_Effect` is exactly the `tex_detail` the
  interpreter reads (Turok already carries it as `TGfxMaterial.prim_lod`).
- A/B (`tools/golden_ab.sh --mask s1,s2 --bin`, fresh EGL 640×480, frame 120): w0 `mae 4.81`,
  `max_delta 103 → 87`; w2000 `mae 3.63` — the new gate is **neutral** on these scenes.

## Applies to

- Seam **S2** (`TGfxMaterialKey`), Phase 1 "combiner fidelity", any Fast3D-derived port.
- Item (1) generalises to every port whose materials carry a "fog me" flag: a material flag is **not** the
  interpreter's fog decision. Mirror the interpreter's `other_mode_l` derivation (publish it at the native
  marker, do not re-derive from an enum) — same shape as the `G_FOG` geometry-mode gate.
- Item (2) is specific to any port with a native renderer for `G_CC_TRILERP` / MM16RGBA assets: **check
  `gfx_lod_tile_offset` before assuming the reference is trilinear.** Where it collapses, "level-0 only"
  is *correct*, and a native `textureLod(…,1.0)` will diverge from the A/B oracle while being more faithful
  to the N64 — a case where the oracle and the hardware disagree and the oracle wins until it is fixed.

## Implications

- Landed `tgfx_set_draw_fog()` (`port/include/turok_gfx.h`, `port/src/tgfx_gl.c` `s_draw_fog`, no-op in
  `port/src/tgfx_c3d.c`), published from `port/fast3d/gfx_pc.cpp:3155` with the interpreter's own
  expression, and gated into `int fog = m->key.flags & TGFX_MF_FOG && s_geom_fog && s_draw_fog`. Because the
  flag is not in `TGfxMaterialKey`, the setter must drop `s_bound_valid` (same de-dup hazard as `G_FOG`).
- **Do not build native TEXEL1/TRILERP** unless a capture shows the sharpness difference is visible. If it
  ever is, the faithful gate is `m_Effect != TEXTURE_EFFECT_NONE`, and the sampler must be
  `textureLod(u_tex, uv, 1.0)` over the already-generated mip chain (`port/src/tgfx_gl.c` `tgfx_tex_create`),
  plus `LOD_FRACTION = 0.7 + 0.3·min(w/1024,1)` per Fast3D's own rough model
  (`port/fast3d/gfx_pc.cpp:2129-2141`) — not a trilinear filter.
