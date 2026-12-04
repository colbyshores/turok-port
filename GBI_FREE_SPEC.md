# Turok 1: GBI-Free Native Renderer (Feasibility + Handoff Spec)

Status: proposal, ready for execution
Scope: Turok: Dinosaur Hunter, PC (OpenGL) + 3DS (Citro3D). Pattern reused for Turok 2 later.
Drop location: `docs/GBI_FREE_RENDERER_SPEC.md`

---

## 0. Premise corrections (read before anything else)

The prompt this spec replaces had several wrong assumptions. Agents must work from these facts:

| Assumed | Actual (verified in repo) |
|---|---|
| Decompiled codebase | **Original leaked Iguana C source** (`src/PR/tengine/`, ~137K LOC). Nothing is byte-matched; we can change anything. |
| Libultraship, F3DEX2 | **Banjo-derived Fast3D** (`port/fast3d/gfx_pc.cpp`, `gfx_citro3d.cpp`), microcode **F3DEX 1.x NoN** (`gspF3DEX_NoN`), plus `gspL3DEX` for lines. |
| `gDisplayListHead` | Turok threads `Gfx **ppDLP` through every draw function. That parameter is the seam. |
| Geometry is GBI data | **No.** ROM sections store a native **polystream** (packed 5-bit index triples, `CART_SECTION_usPStream`) plus a `Vtx` array (`CART_SECTION_usVertices`). `CGeometry__Decompress` (geometry.c ~1150) **synthesizes** the `G_VTX`/`G_TRI` display list at load time into section block 1, and `CGeometry__DrawSection` submits it with `gSPDisplayList`. |
| Actors need bone/skin upload | Models are **rigid node hierarchies**: one `gSPMatrix` per node (romstruc.c ~1726, ~2433+), then `CGeometry__DrawPart`. No cross-matrix vertex stitching was seen; verify with the opcode census in Phase 0. |
| TurokEX renders via a native path we can lift | `svkaiser/TurokEX` (kex2) renders from its **own offline-converted format** (`tools/KPFGen/src/models.c` parses the same polystream + vertex chunks into `.kmesh`). It is a **format and semantics reference** (material flags, polystream decode, portals in `viewPortals.cpp`, lens flares), not code to drop in. |

---

## 1. Feasibility verdict

**Feasible, and easier than Perfect Dark.** Reasons:

1. **The world/actor seam already exists in native form.** We do not need to parse GBI back into meshes. We stop `CGeometry__Decompress` from emitting Gfx and have it emit index/vertex buffers from the polystream directly (KPFGen proves the decode).
2. **Material state is a closed set.** `CGeometry__SetCombineMode` (~17 cases) and `CGeometry__SetRenderMode` (~18 cases) are explicit enums driven by `CGameSection.m_dwMatFlags`, texture format, `fx_mode`, `Inter`, `Better`. That maps to a fixed preset table, which is exactly what PICA200 TEV wants.
3. **Rigid nodes** mean "bone upload" is just a per-draw model matrix.
4. **Total GBI surface is small:** ~470 `gSP*/gDP*` call sites across ~15 files, concentrated in `geometry.c` (103), `onscrn.c` (91), `tengine.c` (73), `map.c` (37), `scene.c` (33), `particle.c` (28).
5. Fast3D can stay as a **fallback backend** during migration, so every step is shippable and diffable against PC ground truth.

**Where the risk actually is (the long tail, not the core):**

- `CSun__ReadZDepth` (sun.c): reads the Z-buffer for lens-flare occlusion. Needs a native replacement (see 4.7).
- Full-screen effects: `CEngineApp__RenderTint`, blur/scope render-target-from-texture paths, `CEngineApp__ClearZBuffer` partial clears.
- N64 fog semantics vs PICA200 fog (see existing `docs/3DS_FOG_INVESTIGATION.md`).
- Vertex lighting + `G_TEXTURE_GEN` reflection maps move from Fast3D's CPU transform into a PICA vertex shader.

**Primary target is Old 3DS.** Every phase's acceptance criteria are judged on O3DS hardware (via the netload harness), with PC as the correctness oracle. New 3DS is a free win, not the bar.

**Why this codebase and not a graft onto kex2.** kex2 is a from-scratch C++ reimplementation: SDL2, shader-based OpenGL, game logic rewritten in AngelScript, assets from KPFGen offline conversion. Grafting onto it means porting a whole engine plus a script VM to a 268 MHz ARM11 and rewriting its renderer for Citro3D anyway, while giving up the authentic Iguana game logic this repo already has running. Its culling also doesn't transfer: `TraversePortalView` is never called from the frame (portals are an unfinished stub), and the live path is a KD-tree plus frustum test plus **GPU occlusion queries, which PICA200 does not have**. The original engine already does grid-section plus per-instance view-volume culling (`CScene__DrawEnvironment`, scene.c ~3590). So kex2 is used here as a **reference** (polystream and material decode, lens flares, fog, the offline-bake idea), not as a base.

**Old 3DS caveat (be honest about this).** `docs/3DS_PERFORMANCE.md` targets **New 3DS** and still describes a saturated core 0. Removing the interpreter removes the DL walk *and* Fast3D's per-vertex CPU MVP (the GPU vertex shader takes it), which is the single biggest CPU cut available. But Old 3DS (268 MHz, no spare app core) also pays game-sim cost (`DoAI`/`Advance`, region queries) and Turok draws the whole visible level with no portal culling. Expect: **PC and New 3DS confidently; Old 3DS plausible only with draw-distance/LOD reduction.** Gate the Old 3DS commitment on the Phase 0 PROF capture with rendering stubbed out (measures game-sim alone).

> **Reader note:** the feasibility case is judged on Old 3DS hardware, with PC used only to check correctness, and §1 added a section on why not to graft onto kex2. Hand that section to anyone who asks the same question.

---

## 2. Seam inventory (exact cut points)

Each row is one migration unit. Order = recommended execution order (biggest perf win first, effects last).

| # | Subsystem | Functions (file) | Current GBI use | Native replacement |
|---|---|---|---|---|
| S1 | World + model mesh build | `CGeometry__Decompress` (geometry.c) | Synthesizes `G_VTX`/`G_TRI1/2` DL into section block 1 | Build `TGfxMesh` (VBO/IBO) once at decompress; store handle in section; cache by content hash (ties into perf item T2) |
| S2 | Section material + draw | `CGeometry__DrawSection`, `SetCombineMode`, `SetRenderMode`, `ResetDrawModes` (geometry.c); `CTextureLoader__LoadTexture` (textload.c) | Per section: texture load, prim/env color, combiner, render mode, geometry mode, `gSPDisplayList` | Compute `TGfxMaterialKey` from the same decision tree, `tgfx_bind_material`, `tgfx_draw_mesh` |
| S3 | Node transforms | `CGameObjectInstance__Draw*`, `PreDraw`/`PostDraw`, simple instance draw (romstruc.c), `CGeometry__DrawPart` | `gSPMatrix` LOAD/MUL/PUSH, `gSPPopMatrix` | `tgfx_push/pop/load/mul_matrix` on a CPU-side stack; current top is uploaded as a uniform per draw |
| S4 | Frame setup | `CEngineApp__SetupDraw`, `ClearBuffers`, `ClearZBuffer`, `BuildDispList`, `CreateGraphicsTask`, `InitDisplayLists`, `SetupSegments` (tengine.c); `cfb.c`, `zbuffer.c` | Viewport, scissor, projection, clears, segment table, task submit | `tgfx_begin_frame`, `tgfx_set_viewport/scissor/projection`, `tgfx_clear`, `tgfx_end_frame`. Segments become unnecessary once S1-S2 land |
| S5 | Scene orchestration | `CScene__Draw`, `DrawEnvironment`, `DrawInstances`, `DrawTransparentInstances`, `DrawSelf`, `PreDrawSelf` (scene.c); `CSimplePool__Draw` | Pass ordering, some state | Keep ordering; call HAL. Opaque/transparent split becomes explicit passes |
| S6 | Sky | `CScene__DrawSky` (scene.c) | 14 sites | Preset `SKY` material, depth-test off |
| S7 | Shadows | `CGeometry__DrawShadow` (geometry.c), `CGameSimpleInstance__DrawShadow` (romstruc.c) | Decal blend + alpha | Preset `SHADOW_DECAL` (depth bias) |
| S8 | Particles | `CParticle__Draw`, `CParticleSystem__Draw` (particle.c), `CScene__DrawParticles` | Per-frame built quads | `tgfx_dyn_*` transient vertex ring buffer, batched per texture/preset |
| S9 | FX / swooshes / water | `CFxSystem__Draw`, `CFxSystem__DrawSwoosh` (fx.c) | Dynamic strips, alpha | Same dynamic path as S8 |
| S10 | HUD / text / menus | `COnScreen__Init16BitDraw`, `InitTextureDraw`, `InitBoxDraw`, `InitFontDraw`, `PrepareNintendoFont`, `PrepareSmallFont`, `WriteSmallText`, `DrawBarGraphic`, `DrawWeaponSelectItem`, `InitWeaponSelectDraw` (onscrn.c); `gfx16bit.c`; `CPause__InitPolygon`, `CPause__DrawBar` (pause.c); `options.c` | Texrects, fills, 16-bit blits | 2D sprite batcher: `tgfx_2d_quad`, `tgfx_2d_fill`, ortho pass |
| S11 | Automap | `CEngineApp__DrawMap`, `DoDrawMap` (map.c) | `gspL3DEX` lines | `tgfx_draw_lines` (3DS: thin quads, PICA has no line primitive) |
| S12 | Sun / lens flare | `CSun__ReadZDepth` (sun.c), `COnScreen__DrawSun`, `COnScreen__DrawLensFlare` (onscrn.c) | Z-buffer readback | See 4.7 |
| S13 | Screen effects | `CEngineApp__RenderTint` (tengine.c), blur/scope RT paths | Full-screen fill, RT-from-tex | `tgfx_fullscreen_tint`; `tgfx_rt_*` for the RT paths |
| S14 | Title / attract | `CEngineApp__DrawTITLE`, `DrawGAME` (tengine.c), `attract.c`, `frontend.c` | Mixed | Falls out of S4 + S10 |

Rule: an agent migrates **one row at a time**, behind a runtime switch (`TUROK_NATIVE=<mask>`), with Fast3D still handling everything not yet migrated.

---

## 3. HAL interface (`port/include/turok_gfx.h`)

Plain C, backend-agnostic, no N64 types in the API. One implementation file per backend: `port/src/tgfx_gl.c`, `port/src/tgfx_c3d.c`.

```c
#ifndef TUROK_GFX_H
#define TUROK_GFX_H
#include <stdint.h>
#include <stddef.h>

/* ---------- handles ---------- */
typedef uint32_t TGfxMesh;     /* static VBO+IBO, built once per section */
typedef uint32_t TGfxTex;      /* uploaded texture (bitmap+palette resolved) */
typedef uint32_t TGfxRT;       /* render target */
#define TGFX_NULL 0u

/* ---------- vertex formats ---------- */
/* Native N64 Vtx layout after ORDERBYTES, consumed directly by both backends.
 * PICA200 reads s16 position/texcoord and u8 color/normal without conversion. */
typedef struct {
    int16_t  x, y, z;
    uint16_t flag;      /* unused, keeps 16-byte stride */
    int16_t  s, t;      /* 10.5 fixed, scaled in shader by material texscale */
    union { uint8_t rgba[4]; int8_t nrm[3]; } cn;   /* color OR normal, per material LIT flag */
} TGfxVtxN64;           /* 16 bytes */

typedef struct {         /* dynamic path: particles, fx, HUD */
    float    x, y, z;
    float    u, v;
    uint8_t  rgba[4];
} TGfxVtxDyn;            /* 24 bytes */

/* ---------- material presets ----------
 * One entry per (combine, render mode) pair that CGeometry__SetCombineMode /
 * SetRenderMode can produce, plus 2D/effect presets. Each backend owns a static
 * table mapping a preset to its full state block:
 *   GL : shader variant + blend + depth func/mask + alpha test
 *   C3D: C3D_TexEnv stages + C3D_AlphaBlend + C3D_DepthTest + C3D_AlphaTest
 * No per-frame combiner translation. */
typedef enum {
    TGFX_CC_SELFILLUM_PSEUDO_SHADEALPHA,
    TGFX_CC_SELFILLUM_PSEUDO_SHADEALPHA_FX_TOTRANSPARENT,
    TGFX_CC_SELFILLUM_PSEUDO,
    TGFX_CC_SELFILLUM_PSEUDO_SHADEALPHA_LIT,
    TGFX_CC_SELFILLUM_PSEUDO_LIT,
    TGFX_CC_TRILERP_DECALRGB,
    TGFX_CC_TRILERP_MODULATERGB,
    TGFX_CC_SELFILLUM_TEXTURE,
    TGFX_CC_SELFILLUM_TEXTURE_FX_TOTRANSPARENT,
    TGFX_CC_SELFILLUM_TEXTURE_FX_TOCOLOR,
    TGFX_CC_SELFILLUM_TEXTURE_FX_GLARE,
    TGFX_CC_SELFILLUM_TEXTURE_FX_FROMCOLOR_TOTRANSPARENT,
    TGFX_CC_SELFILLUM_TEXTURE_FX_TOCOLORANDTRANSPARENT,
    /* ... remaining SetCombineMode cases, 1:1, filled in Phase 1 ... */
    TGFX_CC_COUNT
} TGfxCombine;

typedef enum {
    TGFX_RM_OPA_SURF, TGFX_RM_OPA_INTER, TGFX_RM_OPA_DECAL,
    TGFX_RM_XLU_SURF, TGFX_RM_XLU_INTER, TGFX_RM_TEX_EDGE,   /* alpha-test masked */
    TGFX_RM_SKY, TGFX_RM_SHADOW_DECAL,
    TGFX_RM_2D_OPA, TGFX_RM_2D_XLU, TGFX_RM_2D_ADD,
    /* AA vs RA ("Better") collapse to the same entry: no coverage AA on either target */
    TGFX_RM_COUNT
} TGfxRender;

typedef struct {
    uint16_t combine;     /* TGfxCombine */
    uint16_t render;      /* TGfxRender  */
    uint32_t flags;       /* TGFX_MF_* below */
} TGfxMaterialKey;        /* hashable, compared for state dedup */

enum {
    TGFX_MF_FOG        = 1u << 0,
    TGFX_MF_LIGHTING   = 1u << 1,   /* cn is a normal */
    TGFX_MF_CULL_BACK  = 1u << 2,
    TGFX_MF_TEXGEN     = 1u << 3,   /* reflection map */
    TGFX_MF_CLAMP_S    = 1u << 4, TGFX_MF_CLAMP_T  = 1u << 5,
    TGFX_MF_MIRROR_S   = 1u << 6, TGFX_MF_MIRROR_T = 1u << 7,
    TGFX_MF_DEPTH_TEST = 1u << 8,  TGFX_MF_DEPTH_WRITE = 1u << 9,
};

typedef struct {
    TGfxMaterialKey key;
    TGfxTex  tex;
    uint8_t  prim[4], env[4];     /* gDPSetPrimColor / gDPSetEnvColor equivalents */
    uint8_t  prim_lod;            /* m_Effect, for TRILERP */
    float    tex_scale_s, tex_scale_t;   /* from multU/multV and texture dims */
} TGfxMaterial;

/* ---------- frame ---------- */
void tgfx_init(void);
void tgfx_shutdown(void);
void tgfx_begin_frame(void);
void tgfx_end_frame(void);                 /* submit + present */
void tgfx_set_viewport(int x, int y, int w, int h);
void tgfx_set_scissor(int x, int y, int w, int h);
void tgfx_clear(int color, int depth, const uint8_t rgba[4]);
void tgfx_clear_depth_rect(int x0, int y0, int x1, int y1);   /* CEngineApp__ClearZBuffer */
void tgfx_set_eye(int eye);                /* 3DS stereo; no-op on PC mono */

/* ---------- transforms (CPU stack, top uploaded per draw) ---------- */
void tgfx_set_projection(const float m[16]);
void tgfx_load_matrix(const float m[16]);
void tgfx_mul_matrix(const float m[16]);
void tgfx_push_matrix(void);
void tgfx_pop_matrix(void);
/* Helper for existing N64 Mtx (s15.16) values produced by the game: */
void tgfx_load_n64mtx(const void *mtx);
void tgfx_mul_n64mtx(const void *mtx);

/* ---------- lighting / fog ---------- */
typedef struct { int8_t dir[3]; uint8_t col[3]; } TGfxLight;
void tgfx_set_lights(const TGfxLight *l, int n, const uint8_t ambient[3]);  /* n <= 7 */
void tgfx_set_fog(const uint8_t rgba[4], int16_t fm, int16_t fo);           /* gSPFogPosition-equivalent multiplier/offset */

/* ---------- textures ---------- */
typedef enum { TGFX_TF_RGBA16, TGFX_TF_RGBA32, TGFX_TF_IA8, TGFX_TF_IA16, TGFX_TF_I8 } TGfxTexFmt;
TGfxTex tgfx_tex_create(int w, int h, TGfxTexFmt fmt, const void *texels, uint64_t content_hash);
TGfxTex tgfx_tex_lookup(uint64_t content_hash);    /* survives cart-cache relocation */
void    tgfx_tex_release(TGfxTex t);

/* ---------- static meshes ---------- */
TGfxMesh tgfx_mesh_create(const TGfxVtxN64 *v, int nv, const uint16_t *idx, int ni, uint64_t content_hash);
TGfxMesh tgfx_mesh_lookup(uint64_t content_hash);
void     tgfx_mesh_release(TGfxMesh m);
void     tgfx_bind_material(const TGfxMaterial *m);   /* dedups against last bound key */
void     tgfx_draw_mesh(TGfxMesh m);

/* ---------- dynamic geometry (particles, fx, HUD) ---------- */
TGfxVtxDyn *tgfx_dyn_alloc(int nv);               /* per-frame ring, per-eye safe */
void        tgfx_dyn_draw(const TGfxVtxDyn *v, int nv, int prim /* TRIS / STRIP */);
void        tgfx_draw_lines(const TGfxVtxDyn *v, int nv, float width_px);

/* ---------- 2D ---------- */
void tgfx_2d_begin(int w, int h);                  /* ortho, depth off */
void tgfx_2d_quad(TGfxTex t, float x, float y, float w, float h,
                  float u0, float v0, float u1, float v1, const uint8_t rgba[4], TGfxRender rm);
void tgfx_2d_fill(float x, float y, float w, float h, const uint8_t rgba[4], TGfxRender rm);
void tgfx_2d_end(void);
void tgfx_fullscreen_tint(const uint8_t rgba[4]);  /* CEngineApp__RenderTint */

/* ---------- render targets / queries ---------- */
TGfxRT tgfx_rt_create(int w, int h);
void   tgfx_rt_bind(TGfxRT rt);                    /* TGFX_NULL = backbuffer */
TGfxTex tgfx_rt_texture(TGfxRT rt);
int    tgfx_occlusion_visible(float sx, float sy, float depth);   /* sun flare, see 4.7 */

#endif
```

### Backend mapping notes

| HAL concept | OpenGL (PC) | Citro3D (3DS) |
|---|---|---|
| `TGfxVtxN64` | `glVertexAttribPointer` GL_SHORT / GL_UNSIGNED_BYTE normalized | `AttrInfo_AddLoader` `GPU_SHORT` x3, `GPU_SHORT` x2, `GPU_UNSIGNED_BYTE`/`GPU_BYTE` x4, one `C3D_BufInfo` per mesh in linear memory |
| Transform | Vertex shader, MVP uniform | PICA `.v.pica` shader, MVP in float uniforms; replaces Fast3D CPU MVP |
| Lighting / texgen | Vertex shader | Vertex shader (7 dir lights + ambient fits easily in PICA uniform space) |
| `TGfxCombine` | Small shader-variant set, selected by enum | Pre-built `C3D_TexEnv` stage arrays (static table, applied with dedup) |
| `TGfxRender` | blend/depth/alpha-test state | `C3D_AlphaBlend`, `C3D_DepthTest`, `C3D_AlphaTest` |
| Fog | Fragment fog from VS-computed factor | Port the N64 fm/fo linear ramp into `C3D_FogLut`; reconcile with `docs/3DS_FOG_INVESTIGATION.md` |
| Lines | `GL_LINES` | Expanded to thin quads (no line primitive) |
| Stereo | n/a | Draw list recorded once, replayed per eye with eye offset in projection (keep existing stereo spec) |
| State dedup | Compare `TGfxMaterialKey` + tex | Same; this subsumes perf item Q1 |

---

## 4. Migration plan

### Phase 0: Measure and census (no behavior change)
1. **Opcode census tool** (`tools/section_census.py`): for every geometry section in the ROM, decode polystream + vertices, and also run the original `Decompress` DL synthesis on PC and histogram emitted opcodes. Acceptance: only `G_VTX`, `G_TRI1`, `G_TRI2`, `G_ENDDL` (plus any found cases listed explicitly). Any `G_MTX` inside a section is a blocker to flag.
2. **PROF on device** (perf item M1) twice: normal, and with `TUROK_NATIVE` render stubbed to no-op. Second number is the Old 3DS floor for game-sim.
3. **Golden captures**: PC headless GL frames at warps 0/2000/6000/8000 plus a HUD, pause, map, sun-flare, and tint scene. These are the parity oracle for every later phase.

### Phase 1: HAL skeleton + world meshes (S1, S2, S4 partial)
1. Land `turok_gfx.h`, `tgfx_gl.c`, `tgfx_c3d.c`. Both backends coexist with Fast3D (same GL context / same C3D frame).
2. In `CGeometry__Decompress`, under `TUROK_NATIVE & S1`, decode polystream into a `uint16_t` index list + byteswapped `TGfxVtxN64` array, call `tgfx_mesh_create` with a content hash. Keep building the Gfx DL too until Phase 5 so fallback stays live.
3. Write `turok_material_from_section()` that mirrors `DrawSection`'s decision tree exactly and outputs `TGfxMaterial`. Fill the full `TGfxCombine`/`TGfxRender` enums from every `SetCombineMode`/`SetRenderMode` case.
4. `DrawSection` under the switch: `tgfx_bind_material` + `tgfx_draw_mesh` instead of the Gfx emits.
Acceptance: world-only parity vs golden captures (per-pixel diff threshold agreed in Phase 0); 3DS interp time for world drops measurably in PROF.

### Phase 2: Actors and scene passes (S3, S5, S6, S7)
Replace `gSPMatrix`/`gSPPopMatrix` in romstruc.c draw paths with the HAL stack. Port sky and shadows. Make the opaque/transparent pass split explicit in `CScene__Draw`.
Acceptance: full 3D scene parity with HUD still on Fast3D; `fx_mode` effects (glare, to-color, to-transparent) verified on a scripted enemy-death capture.

### Phase 3: Dynamic geometry (S8, S9)
Particles, fx, swooshes, water onto `tgfx_dyn_*`, batched by material key.
Acceptance: particle capture parity, including the existing `docs/3DS_PARTICLE_OPACITY_TODO.md` cases.

### Phase 4: 2D and map (S10, S11, S14)
HUD, fonts, pause, options, weapon select, automap lines.
Acceptance: menu/HUD/map golden parity; text pixel-exact on PC.

### Phase 5: Effects long tail, then delete Fast3D from the game path (S12, S13)
Sun occlusion, tint, RT effects, partial Z clears. Then remove `Gfx **ppDLP` emits and the Decompress DL build. Fast3D stays in the tree only as an explicit debug/reference backend behind `TUROK_GBI_DL=1`; PC and 3DS default to native-only.
Acceptance: all golden captures pass with `TUROK_NATIVE=all`; Fast3D not linked into the 3DS release build.

### Phase 5b: Offline bake (Old 3DS lever, borrowed from KPFGen)
Once Phase 1's runtime polystream decode is proven against golden captures, move it offline: a host tool (`tools/bake_3ds.py`, modeled on KPFGen's `models.c`/`textures.c` walk) writes per-section vertex/index blobs and pre-swizzled `RGBA5551`/`RGB565` textures into romfs, keyed by the same content hash the runtime uses. At runtime on 3DS, `CGeometry__Decompress` and texture loading become a lookup plus `linearAlloc` copy: no RNC decompress, no polystream decode, no texture conversion, no relocation re-decode. That cuts O3DS CPU on area entry and FCRAM pressure. PC keeps the runtime path as the oracle; the bake has to match it byte for byte.

### Phase 6: Perf pass
Only after everything renders: texture formats (T1), content-keyed caches (T2 is already designed in), render thread on core 2 (B1, New 3DS), draw-distance/LOD controls for Old 3DS, tighter culling on top of the existing grid/view-volume test (CPU-only; kex2's occlusion queries have no PICA equivalent, and its portal code is unfinished).

### 4.7 Sun Z-read replacement
`CSun__ReadZDepth` samples depth at the sun's screen position. Options, in preference order:
1. CPU ray from camera toward sun against collision/region geometry (already resident for gameplay). Deterministic, no GPU sync, identical on both targets.
2. Previous-frame depth readback at one pixel (PC trivial; 3DS needs care to avoid a GPU stall, so read one frame late).
Check kex2 `lensFlares.cpp` for how TurokEX solved it before choosing.

---

## 5. Agent task template (REA + Ghidra MCP)

Paste per seam row. Fill the bracketed fields.

```
TASK: Migrate seam [S#: name] to turok_gfx.h.

CONTEXT (read first, do not skip):
- CLAUDE.md (harness gotchas in section 11; build via tools/build_port.sh; own TUROK_OUT dir)
- docs/GBI_FREE_RENDERER_SPEC.md sections 0, 2, 3, and the phase for this seam
- Source is the ORIGINAL Iguana C (src/PR/tengine), F3DEX 1.x NoN, Fast3D interpreter. Not a decomp, not Libultraship, not F3DEX2.

TARGET FUNCTIONS: [list from spec table]

STEP 1, Inventory (output a table, no code yet):
For every gSP*/gDP* call in the target functions: line, macro, arguments, the game-state
condition that selects it, and the HAL call that replaces it. Flag anything with no HAL mapping.

STEP 2, Cross-reference (answer each, cite file:line or Ghidra address):
a) TurokEX (/path/to/TurokEX): how does kex2 or KPFGen interpret the same data or effect?
   Look in kex2/turok/renderer/* and tools/KPFGen/src/*. Note any semantic difference.
b) Ghidra Turok.exe (1997 PC): ONLY if (a) and the source disagree or are ambiguous.
   Find the PC equivalent of [function] (search strings / xrefs near [hint]). Report what
   state it sets. This is a tie-breaker, not the primary reference.

STEP 3, Implement:
- Wrap the native path in `if (g_turok_native & TGFX_SEAM_[S#])`; keep the Gfx path in the else.
- No N64 types in HAL calls except the explicit n64mtx helpers.
- If a new preset is needed, add it to BOTH tgfx_gl.c and tgfx_c3d.c tables in the same change.
- Do not touch shared gfx_pc.cpp / gfx_citro3d.cpp unless the spec says so.

STEP 4, Verify (all required, attach evidence):
- PC build passes; golden captures for [scenes] diff under threshold with seam ON vs OFF.
- 3DS build passes; Mandarine screenshot of [scene] with seam ON.
- PROF line before/after if the seam is in the per-frame hot path.

STEP 5, Report:
- Diff summary, unmapped cases, any spec section that turned out wrong (propose the edit).
Stop and report instead of guessing if Step 2 sources conflict and Ghidra does not resolve it.
```

---

## 6. Turok 2 reuse

Keep `turok_gfx.h` engine-agnostic (it already is: no Turok types). For Turok 2, repeat Phase 0's census first. The Iguana engine lineage suggests a similar section/polystream design, but confirm that before assuming Phase 1 transfers; if Turok 2 ships GBI as raw asset data instead, Phase 1 becomes a load-time DL-to-mesh lifter (walk once, cache, never at runtime), which is still far cheaper than per-frame interpretation.

---

## 7. Risks

| Risk | Likelihood | Mitigation |
|---|---|---|
| Section DLs contain opcodes beyond VTX/TRI | Low | Phase 0 census before Phase 1 |
| Fog look diverges on 3DS | Medium | Derive LUT from N64 fm/fo; prior investigation doc |
| `fx_mode` leak behavior (see `CGeometry__ResetDrawModes` port note) reappears | Medium | Material is computed per draw from explicit inputs; no persistent combiner cache to desync |
| Old 3DS still CPU-bound after migration | Medium-High | Phase 0 game-sim-only PROF; LOD/draw distance; G1-G4 game-CPU items |
| Two renderers coexisting in one frame on 3DS fight over C3D state | Medium | HAL backend restores C3D state it changes on handoff; remove once Phase 5 lands |


REFERENCE: Perfect Dark GBI-removal work at ../perfect_dark.
Reuse from PD: Citro3D backend pieces (vertex shader, TEV preset mechanism, state dedup,
texture upload/swizzle, linear memory, fog LUT, stereo replay) and the parity/profiling workflow.
If PD has a HAL header, diff it against turok_gfx.h and propose a merged interface.
Do NOT port: any GBI display-list-to-mesh lifting (Turok builds meshes from the native
polystream in CGeometry__Decompress, see spec section 0), PD room/portal culling, or PD's
combiner preset entries (derive Turok's from SetCombineMode/SetRenderMode).
Output first: a table of PD components with reuse / adapt / skip and one line of reasoning each.
Do not write code until that table is reviewed.
