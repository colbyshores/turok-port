# S7 — the native blob shadow (`CGeometry__DrawShadow`)

**Iteration 40 · branch `experimental/gbi-free` · seam `TGFX_SEAM_S7` · PC vendor GL only.**
Patterns applied: [`30-architecture/patterns/gbi-marker-replay-seam.md`] (marker + live-state publish),
[`30-architecture/patterns/static-mesh-content-hash-staging.md`] (one VBO per constant mesh, content-hashed),
[`30-architecture/patterns/fast3d-state-parity-publish.md`] (publish the interpreter's own expressions
instead of re-deriving them).

## Why this seam is (almost) free

Everything `CGeometry__DrawShadow` draws is a constant:

| piece | source | why constant |
|---|---|---|
| geometry | `shadow_vtxs[4]` (`tengine.c:408`, filled once by `CEngineApp__SetupShadowVtxs`) | a ±1-unit quad in x/z, y=0, `tc` 0..1024, `cn` 255×4 — written once at boot |
| texture | `shadow_texture` (`shadowt.h`) | 16×16 `G_IM_FMT_I` 8b radial falloff, a compile-time array |
| material | `gsDPSetCombineMode(G_CC_ROB_BLACK_PRIMALPHA, G_CC_PASS2)` + `G_RM_FOG_SHADE_A` with `G_RM_ZB_CLD_SURF2` (opaque blob) or `G_RM_ZB_XLU_DECAL2` (decal) | fixed ids 34 / 23 / 24 |
| transform | `gSPMatrix(pmShadow, MODELVIEW|LOAD|NOPUSH)` | the **marker protocol already carries it** (the interpreter's live `MP` at the marker) |

So S7 needs **no dynamic transport** (no `tgfx_native_stage_dyn`, no per-frame vertex build): it reuses the
S1/S2 static-mesh path with one content-hashed VBO + one RGBA32 texture built lazily on first use.

The only structural change is in `dlists.c`: `shadow_dl` / `decal_shadow_dl` are now composed as
`<state half>` + `<geometry half>` (`shadow_state_dl` + `shadow_geom_dl`), so the native path can emit the
STATE half (leaving the interpreter/Fast3D state exactly as the GBI path leaves it) and replace only the
`gsSPVertex`+`gsSP2Triangles` leaf with a `TGFX_NATIVE_TAG` marker. The GBI path emits the same ops in the
same order, one nested display-list level deeper — byte-identical semantics, one source of truth.

## What landed

`src/PR/tengine/geometry.c`
- `turokNativeShadowTex()` — decodes `shadow_texture` I8 → RGBA32 with `dest[0..3] = intensity`, the same
  expansion Fast3D's `import_texture_i8` does (`port/fast3d/gfx_pc.cpp:1090`), because the HAL's `TGFX_TF_I8`
  maps to `GL_R8` (samples as `(r,0,0,1)`) which is wrong for an intensity texture. Matches the S2 path,
  which always publishes RGBA32.
- `turokNativeShadowMesh()` — `TGfxVtxN64` view of `shadow_vtxs` (the port's `Vtx` **is** 16 bytes:
  `ob[3]/flag/tc[2]/cn[4]`, verified with a `sizeof` probe), indices `0,1,2 2,3,0` (the DL's triangle order),
  constant content hash. One-shot `[shadow] handles mesh=… tex=…` print under `TUROK_NATIVE_SHADOWLOG=1`
  so `TUROK_NATIVE_ONLYMESH` / `SKIPMESH` can target it.
- `turokNativeStageShadow(Decal, Alpha)` — material: `combine 34`, `render = 24|23`, `flags =
  TGFX_MF_FOG|CLAMP_S|CLAMP_T`, `prim = 255,255,255,Alpha`, `tex_scale = (0x8000/65536)/32/16` (identical
  normalisation to `turokMaterialFromSection`), `tex_q = 0x8000/65536 = 0.5`.
- `CGeometry__DrawShadow` — under `#ifdef PLATFORM_PORT` + `(g_turok_native & TGFX_SEAM_S7) &&
  tgfx_native_draw_supported()`: emit `shadow_state_dl`, then the marker, then `gSPClipRatio(FRUSTRATIO_5)`
  (part of the geometry half — restoring it is *not* optional, clip ratio is global state), then
  `CGeometry__ResetDrawModes()` + `CTextureLoader__InvalidateTextureCache()` exactly as before. `idx == 0`
  falls through to the untouched GBI `gSPDisplayList`.

`port/src/tgfx_gl.c` — added `TGFX_RM_FOG_SHADE_A_ZB_XLU_DECAL` (24) to the alpha-blend group of
`apply_render_state`. It previously fell through to the opaque default (blend off, depth write on), so a
native decal shadow would have drawn solid black. `RM_ZB_XLU_DECAL` is `Z_CMP|IM_RD|CVG_DST_FULL|FORCE_BL|
ZMODE_DEC` with `(IN, A_IN, MEM, 1MA)` — an alpha blend, no `Z_UPD`; the `ZMODE_DEC` → `GL_LEQUAL` +
`glPolygonOffset(-2,-2)` half comes from `apply_depth_state()` (the interpreter's published depth state).

3DS: inert by construction — `tgfx_native_draw_supported()` returns 0 in `tgfx_c3d.c`, and the marker is
never emitted, so no code path changes there.

## A/B measurements (EGL, `TUROK_TICK_FPS=0 TUROK_FPS=0`, `TUROK_WARP=0`)

Instrument first: `TUROK_NATIVE_SHADOWLOG=1` → **15 shadows/frame** staged natively at w0 (17 @w2000,
7 @w3000, 9 @w6000, 16 @w8000), `gbi=0` — the seam is actually exercised, not silently skipped.

| comparison | frame | diff | max_delta | mae |
|---|---|---|---|---|
| `s1,s2` vs `s1,s2,s7` @640×480 (**S7 isolated**) | 120 | 33 px (0.01 %) | 5 | — |
| `s1,s2` vs `s1,s2,s7` @640×480 | 200 | 0.01 % | 5 | 1.67* |
| `0` vs `s7` @1280×960 (isolated, whole frame on GBI) | 120 | 267 px | 8 | — |
| w6000 `s1,s2` vs `s1,s2,s7` | 200 | 0.00 % | 0 | 0.000 |

\* the `mae` there is over the *differing* pixels only; `diff_pct` is the coverage-AA/dither floor
(iter 17/39) and is not the gate. All numbers are well inside the gate (`max_delta ≤ 16`).

**Where the residual comes from.** At 1280×960 the GBI shadow's own visible contribution is only 54 px
(max 8 LSB) and the native's is 213 px at **exactly 1 LSB**: the blob is nearly invisible on *both* paths,
so the diff is dominated by sub-LSB rounding of the alpha chain, not by a placement or scale error. The
native and GBI quads land on the same pixels (0 % diff at w6000 where the shadows are fully occluded, and
the whole-frame world residual is unchanged at `mae 1.23` from iter 39).

## ★ The one real finding: **fog eats the shadow** (on both paths — not introduced here)

The blob's rgb is **black** (`G_CC_ROB_BLACK_PRIMALPHA` = `0,0,0,0 / TEXEL0,0,PRIMITIVE,0`) and its render
mode folds fog into the colour (`G_RM_FOG_SHADE_A` → `gfx_pc.cpp:1858 use_fog` true). So its colour becomes
`mix(black, fogColour, f)` — i.e. the fogged backdrop — and the 0.59-alpha blend then differs from the ground
by only a few LSB wherever `f` is large. Two shadows 20 m away are effectively invisible.

Measured with a temporary 3-bit diagnostic (`TUROK_SHADOW_DIAG`, removed) at 1280×960, frame 120, footprint
vs the *no-shadow* frame:

| variant | footprint | max_delta |
|---|---|---|
| as shipped (fog on, prim A 150) | 213 px | 1 |
| + prim alpha 255 | 4467 px | 2 |
| rgb = texel instead of black | 4437 px | 2 |
| **fog off** | **11485 px** | **25** |

i.e. only the fog term matters; dropping `TGFX_MF_FOG` makes the blob *pop* (max_delta 25, the authored
contrast) — but it then no longer matches the interpreter at all (11 539 px differ, because the interpreter
*does* fog it). **Decision: keep `TGFX_MF_FOG`.** Seam parity is the contract; "should Turok's blob shadow
wash out under level fog?" is an art question that applies equally to the GBI path and is out of scope here.
If it is ever revisited (e.g. treat the shadow as `Z_CMP`-only decal with the fog stage skipped), it must be
changed for *both* paths and captured as its own scene.

## Reusable bits

- **Double-check the texture format the HAL samples, not just its upload size.** An `I8` asset in a HAL whose
  `TGFX_TF_I8` is `GL_R8` samples `(r,0,0,1)`: an intensity *alpha* texture then has alpha 1 everywhere.
  Decode to RGBA32 replications like `import_texture_i8` (`dest[0..3] = i`) and the combiner behaves.
- **A "matches everywhere except N pixels, all ≤8 LSB" diff needs a second instrument before it is called
  parity.** `ONLYMESH` + `SKIPMESH` (stage/skip one mesh, everything else on the GBI) turns a whole-frame
  number into that one mesh's footprint; the 3-bit diagnostic then attributes the footprint to fog vs rgb vs
  prim alpha in one build. Without that step the first reading (33 px) and the ONLMESH reading (588 px) look
  contradictory and neither says *why*.
- **`Vtx` in this port is 16 bytes** (the stock `force_structure_alignment` member is not present), which is
  what makes `(const TGfxVtxN64 *) vtx_array` legal for a static VBO — same cast the S1 section builder uses.

## Still open (recorded, not blocking the box tick)

- `CGameSimpleInstance__DrawShadow`'s own call site (`romstruc.c:1807`) — it funnels through the same
  `CGeometry__DrawShadow`, so it is covered by construction, but it was not separately exercised (the census
  does not distinguish caller).
- The decal depth bias: `gsSPTextureL(..., z compare range 255, ...)` in `decal_shadow_state_dl` is an
  RSP-side parameter with no GL/TEV equivalent; the *observable* part is `G_ZS_PRIM`/`ZMODE_DEC`, which the
  published depth state already reproduces (`glPolygonOffset(-2,-2)`). If a shadow ever z-fights on PICA
  this is the knob to revisit.
- A scene where the blob is *large and unfogged* (close enemy on a bright floor) would give a much stronger
  parity signal than w0/w6000 provide. Deferred to the P2 acceptance capture rather than invented here.
- The 3DS consumer stays gated on `tgfx_native_draw_supported() == 1`, which is still 0 in `tgfx_c3d.c`
  (P0.2-class, hardware-blocked).
