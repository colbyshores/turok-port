---
title: "S2: the fx_mode prim/env colours must be captured at the EMIT sites, not re-derived from the section"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, s2, material, fx_mode]
---
# S2 — `fx_mode` prim/env are DISPLAY-LIST side effects, so capture them where they are emitted

## Finding

`CGeometry__DrawSection` does not only pick a combine/render mode per section: on the `fx_mode`
path it also **overrides the prim/env colours it emits**. `turokMaterialFromSection()` built the
native `TGfxMaterial` from the *cart's* `CGameSection.m_Color` / `m_BlackColor` unconditionally, so
every natively staged special-effect draw (an enemy **melting**, **freezing**, **regenerating**,
**glaring**, or a portal device dimming) mixed toward the section's default env colour instead of
the effect's. The combine ids were already right (they carry the `G_CC_FXMODE_*` variant,
`geometry.h:48-80`, and the S2 selector table realizes them exactly) — the **colours** were wrong,
which is the entire visible content of the effect.

Fixed by capturing the section's actual prim/env **at the emit sites** into two file-scope byte
arrays (`s_turokSecPrim` / `s_turokSecEnv`, `src/PR/tengine/geometry.c:48-95`) that
`turokMaterialFromSection` then publishes. One writer, so the native material cannot drift from
the display list — the S2 "one decision tree" property is preserved rather than traded for a
duplicated branch tree.

## Evidence

The colours are display-list side effects with **three** distinct override rules, which is why
re-deriving them in the material builder would have been drift-prone:

| where | rule |
|---|---|
| `geometry.c:1076`, `:1127`, `:1194` (textured self-illum / lighted / untextured) | `gDPSetEnvColor(fx_color[0..3])` — ENV *is* the "to colour" |
| `geometry.c:1100`, `:1151`, `:1218` (`FXMODE_TOCOLORANDTRANSPARENT` only) | `gDPSetPrimColor(m_Color[0..2], fx_color[4])` — the PRIM **alpha** is the fx fade |
| `geometry.c:1024` (pseudocolor) | env alpha = `(fx_mode == FXMODE_NONE) ? m_Color[3] : fx_color[3]` |

`fx_mode`/`fx_color` are set per object in `CGameObjectInstance__PreDraw` (`romstruc.c:8969`
melt, `:9100` freeze, `:9160` regenerate-appearance, `:9212` glare, `:9237` portal) and reset per
frame by `CGeometry__ResetDrawModes` (`geometry.c:72-73`), so the capture must be per **section**
(hence `TUROK_SEC_RESET(pGameSect)` at `geometry.c:997`, seeded from `m_Color`/`m_BlackColor` +
`m_Color[3]` for env alpha — exactly the pre-fix defaults, so a branch that emits nothing keeps the
old behaviour).

### Measured (the falsification, not an assertion)

A live fx_mode scene **cannot be scripted headlessly**: 200-frame runs at warps
0/2000/3000/6000/8000 stage **zero** fx sections (`TUROK_NATIVE_FXLOG=1`, new census in
`turokMaterialFromSection`) — no enemy melts/freezes/regenerates in view. So a QA lever
`TUROK_FXFORCE=<FXMODE_*>` forces one fx mode on every section **for both arms** of a comparison
(it changes the SCENE, never one renderer), plus `TUROK_NATIVE_FXOLD=1` which restores the pre-fix
derivation so the fix's contribution is measured inside one binary.

`--mask s1,s2`, EGL 640x480, warp 0, frame 120, ref = `TUROK_NATIVE=0`, 8-bit units:

| FXFORCE | native (fixed) mae / pae | native + `FXOLD` (pre-fix) mae / pae |
|---|---|---|
| 1 `TOTRANSPARENT` | **1.73** / 96 | 3.78 / 95 |
| 3 `TOCOLOR` | **0.10** / 99 | 17.52 / 224 |
| 4 `FROMCOLOR_TOTRANSPARENT` | **1.67** / 84 | 54.92 / 228 |
| 6 `TOCOLORANDTRANSPARENT` | **0.88** / 99 | 25.52 / 255 |
| 7 `GLARE` | **0.58** / 100 | 18.37 / 209 |

Every fx mode now sits at the same ~1-2 `mae` as the non-fx world baseline (iter 39: `w0 mae 1.23`)
instead of 3–55. The constant `pae ≈ 84-100` is scene-inherent (it appears in every arm).

**The default path is untouched:** `TUROK_NATIVE=0` at w0/frame 120 is `AE = 0` vs
`docs/gbi-free/golden/w0.png` (pixel-identical).

## Applies to

- **S2** (section material + draw) — this is the prim/env half of `TGfxMaterialKey`'s payload.
- **P2 acceptance** (`fx_mode` glare / to-color / to-transparent) and any later capture of enemy
  melt / freeze / regeneration / portal dissolves.
- Transferable to any Fast3D→native port: **a per-draw colour the interpreter receives as a
  display-list COMMAND (prim/env/fog/blend/fill) is not derivable from the material id** — capture
  it at the emit site, or the native path silently drops every "the game changed the colour for
  this draw" effect. The same rule the project already applies to *state* (depth/ZMODE published
  from the interpreter, iter 31) applies to *colours*.
- Related: `docs/gbi-free/findings/material-mapper-mode-ids.md` (mode ids are a direct copy —
  that part genuinely cannot drift), `findings/native-draw-seam.md` (the staging/marker protocol).

## Implications

1. `TGfxMaterial` now carries the emitted prim/env, so the GL shader's `u_prim`/`u_env` are the
   same bytes Fast3D sees. This also removes the last known per-draw **colour** divergence in S2 —
   the remaining `mae` is sampling/coverage detail (iter 39's half-texel fix is already in).
2. **The Citro3D native draw must consume `mat.prim`/`mat.env` into its TEV stage constants** the
   same way; nothing 3DS-side changes today (`tgfx_native_draw_supported()==0` still keeps the
   world on Fast3D), but a C3D draw that re-reads the section colours would re-inherit this bug.
3. `TUROK_FXFORCE` is a keepable instrument: it is the only way to get an fx-mode frame headlessly
   until a scripted enemy-death capture exists, and the scripted capture is what P2's wording asks
   for — that gap is still open.
