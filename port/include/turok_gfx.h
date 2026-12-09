/*
 * turok_gfx.h — the GBI-free renderer HAL (as-built spec: docs/GBI_FREE_SPEC.md).
 *
 * Backend-agnostic, plain C, NO N64 types in the API (except the explicit n64mtx
 * helpers, which take the raw N64 Mtx as void*). One implementation file per backend:
 *   port/src/tgfx_gl.c   OpenGL   (PC, GFX=sdl2|egl|osmesa)
 *   port/src/tgfx_c3d.c  Citro3D  (3DS)
 * Both coexist with Fast3D during migration: Fast3D keeps handling everything not yet
 * migrated, and TUROK_NATIVE (g_turok_native) gates each seam independently.
 *
 * Sep 2025 — skeleton landing (Phase 1, SPEC §4 Phase 1 step 1). The API is frozen;
 * the backends start functional on GL and skeletal on C3D, to be filled as S1/S2 land.
 *
 * ★ TYPE DISCIPLINE: this header is included by the game (libultra u32 = unsigned int)
 * AND by both backends. It uses ONLY plain stdint types so it can never clash with
 * either world's typedefs. Do NOT include PR/ultratypes.h or <3ds.h> here.
 */
#ifndef TUROK_GFX_H
#define TUROK_GFX_H

#include "turok_statetrace.h"

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* =====================================================================================
 * Runtime migration switch (spec §2 rule: one row at a time, Fast3D still the fallback).
 * Set from the TUROK_NATIVE env / turok.cfg "native" key. Bit i == seam S(i+1).
 * ===================================================================================*/
enum {
    TGFX_SEAM_S1  = 1u << 0,   /* world + model mesh build (CGeometry__Decompress)   */
    TGFX_SEAM_S2  = 1u << 1,   /* section material + draw (DrawSection/SetCombineMode)*/
    TGFX_SEAM_S3  = 1u << 2,   /* node transforms (romstruc draw)                    */
    TGFX_SEAM_S4  = 1u << 3,   /* frame setup (SetupDraw/cfb/zbuffer)                */
    TGFX_SEAM_S5  = 1u << 4,   /* scene orchestration (CScene__Draw)                 */
    TGFX_SEAM_S6  = 1u << 5,   /* sky                                                */
    TGFX_SEAM_S7  = 1u << 6,   /* shadows                                            */
    TGFX_SEAM_S8  = 1u << 7,   /* particles                                          */
    TGFX_SEAM_S9  = 1u << 8,   /* fx / swooshes / water                              */
    TGFX_SEAM_S10 = 1u << 9,   /* HUD / text / menus                                 */
    TGFX_SEAM_S11 = 1u << 10,  /* automap lines                                      */
    TGFX_SEAM_S12 = 1u << 11,  /* sun / lens flare                                   */
    TGFX_SEAM_S13 = 1u << 12,  /* screen tint / RT effects                           */
    TGFX_SEAM_S14 = 1u << 13,  /* title / attract                                    */
    TGFX_SEAM_ALL = 0x7fffffffu
};

extern uint32_t g_turok_native;              /* the live seam mask; 0 = Fast3D only */
/* Every seam that CONSUMES a native texture handle. `CTextureLoader__LoadTexture` decodes +
 * publishes `g_turok_native_tex` under this mask — NOT under S2 alone. The S6 sky (and the
 * future S8/S9/S10 consumers) bind the same handle, so gating the publish on S2 made an
 * s6-only arm draw its native sky with TGFX_NULL (= a black, untextured fan over the whole
 * sky band: the iter-36 "the native sky over-paints" measurement). One predicate, so a new
 * consumer cannot silently inherit an empty texture. */
#define TGFX_SEAM_TEXTURE_USERS (TGFX_SEAM_S2 | TGFX_SEAM_S6 | TGFX_SEAM_S8 | TGFX_SEAM_S9 | TGFX_SEAM_S10)
void     tgfx_native_init(void);             /* parse TUROK_NATIVE once (idempotent) */
void     tgfx_native_set(uint32_t mask);     /* programmatic set (tests / cfg plumbing) */
void     tgfx_native_announce(void);         /* publish the LIVE mask (stderr / device boot.log) */
int      tgfx_native_seam(uint32_t seam);    /* 1 when seam is enabled */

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
 * No per-frame combiner translation.
 *
 * ★ 1:1 WITH THE GAME'S MODE IDS (S2). The authoritative lists are the numeric
 * `#define`s in src/PR/tengine/geometry.h ("Valid combine modes" 0..34, "valid
 * render modes" 0..26), which are ALSO the switch case labels in
 * CGeometry__SetCombineMode / CGeometry__SetRenderMode. These enum values are
 * declared in the SAME order and are asserted equal in geometry.c
 * (`_Static_assert((int)TGFX_CC_... == G_CC_..._...)`), so
 * `turok_material_from_section()` can copy `current_combine_mode` /
 * `current_render_mode` straight in with no parallel decision tree and zero
 * drift risk. Do NOT reorder these without reordering geometry.h. */
typedef enum {
    /* world geometry */
    TGFX_CC_SELFILLUM_PSEUDO_SHADEALPHA_PASS2 = 0,
    TGFX_CC_SELFILLUM_PSEUDO_SHADEALPHA_FX_TOTRANSPARENT,
    TGFX_CC_SELFILLUM_PSEUDO_PASS2,
    TGFX_CC_SELFILLUM_PSEUDO_SHADEALPHA_LIT,
    TGFX_CC_SELFILLUM_PSEUDO_LIT,
    TGFX_CC_TRILERP_DECALRGB,
    TGFX_CC_SELFILLUM_TEXTURE_PASS2,
    TGFX_CC_SELFILLUM_TEXTURE_FX_TOTRANSPARENT,
    TGFX_CC_SELFILLUM_TEXTURE_FX_TOCOLOR,
    TGFX_CC_SELFILLUM_TEXTURE_FX_GLARE,
    TGFX_CC_SELFILLUM_TEXTURE_FX_FROMCOLOR_TOTRANSPARENT,
    TGFX_CC_SELFILLUM_TEXTURE_FX_TOCOLORANDTRANSPARENT,
    TGFX_CC_TRILERP_MODULATERGB,
    TGFX_CC_LIGHTED_TEXTURE_NONE,
    TGFX_CC_LIGHTED_TEXTURE_FX_TOTRANSPARENT,
    TGFX_CC_LIGHTED_TEXTURE_FX_TOCOLOR,
    TGFX_CC_LIGHTED_TEXTURE_FX_FROMCOLOR_TOTRANSPARENT,
    TGFX_CC_LIGHTED_TEXTURE_FX_TOCOLORANDTRANSPARENT,
    TGFX_CC_SELFILLUM_SOLID_PASS2,
    TGFX_CC_LIGHTED_SOLID_NONE,
    TGFX_CC_LIGHTED_SOLID_FX_TOTRANSPARENT,
    TGFX_CC_LIGHTED_SOLID_FX_TOCOLOR,
    TGFX_CC_SELFILLUM_SOLID_FX_GLARE,
    TGFX_CC_LIGHTED_SOLID_FX_FROMCOLOR_TOTRANSPARENT,
    /* on-screen */
    TGFX_CC_DECALRGBA_PRIMALPHA,
    TGFX_CC_PRIMITIVE,
    TGFX_CC_MULTIBIT_ALPHA_PASS2,
    TGFX_CC_16RGBA_4A_PASS2,
    /* fx */
    TGFX_CC_SHADE,
    /* particle */
    TGFX_CC_PSEUDOCOLOR_PRIMALPHA,
    TGFX_CC_QUACK_PRIM,
    TGFX_CC_QUACK_ENV,
    /* scene */
    TGFX_CC_PSEUDOCOLOR_SHADEALPHA,
    TGFX_CC_MODULATERGB,
    /* romstruc */
    TGFX_CC_BLACK_PRIMALPHA_PASS2,
    /* S10 (HUD 16-bit blocks): the staged quad's precombine puts the block's 4bpp I opacity in the
     * RGBA32 texel ALPHA, so the combiner's alpha row must be `TEXEL0.a` — G_CC_MODULATERGB's alpha
     * row is `0,0,0,SHADE` (it IS G_CC_MODULATEI, lib/ultralib/include/PR/gbi.h:480-485), i.e. A =
     * shade alpha = 1.0 for the white-shaded 2-D verts, which drew every HUD block fully OPAQUE. */
    TGFX_CC_MODULATERGBA,
    TGFX_CC_COUNT
} TGfxCombine;

/* 1:1 with geometry.h "valid render modes" (0..26). AA vs RA ("Better") collapse at
 * draw time: neither PICA200 nor our GL path does N64 coverage AA (spec §3). */
typedef enum {
    TGFX_RM_PASS_XLU_SURF = 0,             /* pass + AA_ZB_XLU_SURF2       */
    TGFX_RM_FOG_SHADE_A_XLU_SURF,          /* fog+shade + AA_ZB_XLU_SURF2  */
    TGFX_RM_PASS_ZB_XLU_SURF,              /* pass + ZB_XLU_SURF2          */
    TGFX_RM_PASS_ZB_CLD_SURF,              /* pass + ZB_CLD_SURF2          */
    TGFX_RM_FOG_SHADE_A_XLU_DECAL,         /* + AA_ZB_XLU_DECAL2           */
    TGFX_RM_FOG_SHADE_A_XLU_SURF_ZUPD,     /* + XLU_SURF with Z_UPD        */
    TGFX_RM_FOG_SHADE_A_TEX_EDGE,          /* alpha-test masked cutout     */
    TGFX_RM_FOG_SHADE_A_OPA_DECAL,
    TGFX_RM_FOG_SHADE_A_OPA_INTER_AA,
    TGFX_RM_FOG_SHADE_A_OPA_INTER_RA,
    TGFX_RM_FOG_SHADE_A_OPA_SURF_AA,
    TGFX_RM_FOG_SHADE_A_OPA_SURF_RA,
    /* scene */
    TGFX_RM_XLU_INTER,
    TGFX_RM_ZB_CLD_SURF,
    /* fx */
    TGFX_RM_XLU_SURF,
    /* particle */
    TGFX_RM_ZB_XLU_DECAL,
    TGFX_RM_PCL_SURF_BLEND,
    TGFX_RM_TEX_EDGE,
    TGFX_RM_TEX_EDGE_NODEPTH,
    TGFX_RM_CLD_SURF,
    /* tengine */
    TGFX_RM_NOOP,
    TGFX_RM_XLU_SURF_NODEPTH,
    TGFX_RM_VISCVG,
    /* romstruc */
    TGFX_RM_FOG_SHADE_A_ZB_CLD_SURF,
    TGFX_RM_FOG_SHADE_A_ZB_XLU_DECAL,
    /* on-screen */
    TGFX_RM_PASS_XLU_SURF_2D,
    TGFX_RM_PASS_CLD_SURF_2D,
    /* S11 (3DS-7d): the automap's line quads. The reference's TEX_EDGE rule is
     * `alpha > 0.19 -> alpha = 1.0, else discard` (tgfx_gl.c:501), i.e. the surviving fragments are
     * OPAQUE — the vertex alpha is coverage, never a blend factor. This preset says exactly that
     * (cutout at 0.19, blend OFF, depth off), which is what lets the PICA arm reproduce it: its
     * texedge cutout is the HW-confirmed 0xC0 foliage rule (tgfx_c3d.c:1768) and it cannot also
     * force alpha to 1, so reusing TEX_EDGE_NODEPTH there would erase every dim map region. */
    TGFX_RM_TEX_EDGE_OPAQUE_NODEPTH,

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
    /* ★ RESERVED — nothing sets or consumes these two (audit 2026-11-29: `grep TGFX_MF_DEPTH_*` finds
     * zero setters in tengine/ and zero consumers in either backend). Depth test/write travel through
     * `tgfx_set_depth_state(test, update, compare, src_prim, zmode)`, which both backends DO implement,
     * so an implementer who wires these bits will see them never turn on. Kept only so the bit numbering
     * of the rest of the key is stable; do not build depth behaviour on them. */
    TGFX_MF_DEPTH_TEST = 1u << 8,  TGFX_MF_DEPTH_WRITE = 1u << 9,
    /* MATERIAL_MASK: DrawSection also emits `gDPSetBlendColor(...,1)` + `gDPSetAlphaCompare(G_AC_THRESHOLD)`,
     * i.e. a second, INDEPENDENT persistent other_mode_l bit (G_MDSFT_ALPHACOMPARE) that Fast3D decodes as
     * `alpha_threshold` and applies as `if (texel.a < 8.0/256.0) discard;` on the COMBINER OUTPUT
     * (port/fast3d/gfx_opengl.cpp:541). It is not expressible as a render mode, so it rides the key. */
    TGFX_MF_ALPHA_MASK = 1u << 10,
    /* POINT SAMPLING (G_TF_POINT): the reference selects the sampler filter PER DRAW from
     * `rdp.other_mode_h & (3<<G_MDSFT_TEXTFILT)` — `linear_filter = (...) != G_TF_POINT`
     * (port/fast3d/gfx_pc.cpp:2033-2039) — so a Turok 2-D draw (COnScreen__Init16BitDraw emits
     * G_TF_POINT) is NEAREST on the GBI path while the native path sampled every texture bilinear
     * with a mip chain. ★ MEASURED INERT at the HUD's 2x magnification (iter 82): with the UV bias
     * already zeroed for TGFX_PRIM_QUADS_NDC, nearest and bilinear produce BYTE-IDENTICAL frames,
     * because every sample lands exactly on a texel centre. The lever stays for the paths that are
     * not a 1:1/2:1 magnified rect. */
    TGFX_MF_TEX_POINT  = 1u << 11,
    /* ★ TEXTURE LOD ENABLE (the `map` residual). The reference's per-draw mip flag is
     * `rdp.tex_lod = (rdp.other_mode_h & G_TL_LOD) != 0` (port/fast3d/gfx_pc.cpp:3200), which selects
     * `min_filters[current_filter_mode][mipmaps ? MIPMAP_LINEAR : 0]` — i.e. GL_LINEAR (level 0) when
     * LOD is OFF, GL_LINEAR_MIPMAP_LINEAR when ON (gfx_opengl.cpp:774-789). Turok turns LOD ON only
     * for MM16RGBA sections (geometry.c:1103, `gDPSetTextureLOD(G_TL_LOD)`) and OFF otherwise — the
     * startup DLL seeds `G_TL_TILE` (dlists.c:47) and every MM16RGBA section restores it (geometry.c:1522).
     * The native key had no LOD field, so it ALWAYS sampled the mip chain; the mismatch is a level-0
     * vs mip-level disagreement on every minified, alpha-tested cutout. Set this for a NON-MM16RGBA
     * draw so the backend collapses the min filter to GL_LINEAR (level 0, bilinear) — the measured
     * exact twin of MIPMAP_DISABLED (findings/s1s2-map-residual-is-the-mip-path.md). */
    TGFX_MF_NO_MIP     = 1u << 12,
    /* ★ SECOND TEXTURE UNIT (S10 glyph path, iter 103). The RDP has TWO texture tiles per draw and
     * `G_CC_MULTIBIT_ALPHA` (onscrn.c's font combine) reads BOTH: rgb from `TEXEL1` (the `FontRamp`)
     * and alpha from `TEXEL0.a` (the glyph). A single-texture CPU precombine cannot reproduce that
     * exactly, because the reference samples the two I4 tiles SEPARATELY and multiplies the bilinear
     * results (`bilinear(ramp) * bilinear(cov)`) while a precombine can only evaluate
     * `bilinear(ramp * cov)`, which differs wherever the sample straddles two texels
     * (findings/s10-glyph-residual-is-the-precombine-not-the-placement.md). With this bit set the
     * material's `tex1` is bound to unit 1 and the shader's `TEXEL1` is a real sample instead of
     * the `texel1 = texel0` approximation, so the combiner evaluates the reference's own two
     * interpolations. Both tiles are sampled with the SAME uv (they always are: the RDP texrect
     * drives both tiles from one s/t), so no second uv attribute or scale is needed.
     * ★ STEP-3 CONSTRAINT (spec §3): a preset that a backend cannot express must still be modelled
     * there in the same change. `tgfx_c3d.c`'s native-dynamic transport is a stub
     * (`tgfx_native_draw_supported()` returns 0, `tgfx_draw_dyn_mvp` draws nothing), so nothing
     * staging this flag can reach the 3DS today; when the C3D dyn path lands it must bind `tex1` to
     * `GPU_TEXUNIT1` and widen its TEV combiner mapping for `TGFX_CC_MULTIBIT_ALPHA_PASS2` (the id
     * this flag exists to serve) in the same change that fills that stub. */
    TGFX_MF_TEX1       = 1u << 13,
};

typedef struct {
    TGfxMaterialKey key;
    TGfxTex  tex;
    /* Second texture unit (`TGFX_MF_TEX1`): `TEXEL1` for the two-tile combiners. Sampled with the
     * same uv/scale/quantizer as `tex` (the RDP texrect drives both tiles from one s/t), so it only
     * needs its own binding + hash-registry entry. TGFX_NULL when unused. */
    TGfxTex  tex1;
    uint8_t  prim[4], env[4];     /* gDPSetPrimColor / gDPSetEnvColor equivalents */
    uint8_t  prim_lod;            /* m_Effect, for TRILERP */
    float    tex_scale_s, tex_scale_t;   /* from multU/multV and texture dims */
    /* PER-VERTEX UV QUANTIZATION (finding texture-set-parity-and-residual-quantization.md).
     * Fast3D does not sample the RSP texcoord directly: it truncates it to INTEGER texel-ish
     * units first — `U = (v->tc[0] * texture_scaling_factor.s) >> 16` (gfx_pc.cpp:1524) — and
     * OUR raw s,t ARE that texcoord, with tex_scale = (factor/65536)/32/width. So the exact
     * reference sample is `floor(s * q) / (32*width)` with `q = factor/65536`; the float path
     * `s * tex_scale` differs by up to 1/32 texel. `tex_q* == 0` means "no quantizer". */
    float    tex_q_s, tex_q_t;           /* multU/multV / 65536 = Fast3D's integer UV quantizer */
} TGfxMaterial;

/* ---------- frame ---------- */
void tgfx_init(void);
void tgfx_shutdown(void);
void tgfx_begin_frame(void);
void tgfx_end_frame(void);                 /* submit + present */
void tgfx_set_viewport(int x, int y, int w, int h);
void tgfx_set_scissor(int x, int y, int w, int h);
void tgfx_clear(int color, int depth, const uint8_t rgba[4]);
/* ★ S4 — the MID-FRAME depth reset (`CEngineApp__ClearZBuffer`), NOT the same seam as the frame
 * clear below even though both are fills into the z-buffer. Turok draws the first-person weapon on
 * top of the world by resetting the z-buffer between the world and the weapon, so this clear has to
 * execute at ITS POSITION IN THE STREAM — i.e. at the DL-build phase it can only by RECORDED, and
 * the executor runs when the interpreter reaches the marker the record emitted.
 *   tgfx_clear_depth_rect   — build phase: STORE the rect (the game's 320x240 space).
 *   tgfx_native_stage_depth_clear — build phase: push the staged clear op, returns its marker index
 *                              (0 = failed); the caller emits the usual TGFX_NATIVE_TAG marker.
 *   tgfx_clear_depth_apply  — executor: a REAL depth clear to far (glClear / the C3D depth-far
 *                              quad), never a full-screen quad on GL (vault
 *                              30-architecture/patterns/quad-emulated-clear-inherits-the-raster-
 *                              pipeline.md). Inert unless tgfx_frame_owned().
 * Faithfulness note: the interpreter's own handling of this fill is `clear_framebuffer(false,true)`
 * (gfx_pc.cpp gfx_dp_fill_rectangle), i.e. a FULL-target depth clear, not the rect — so the
 * executor does the same and the two arms agree by construction. */
void tgfx_clear_depth_rect(int x0, int y0, int x1, int y1);   /* CEngineApp__ClearZBuffer: STORE */
uint32_t tgfx_native_stage_depth_clear(void);                 /* -> marker index+1, 0 = failed */
void tgfx_clear_depth_apply(void);                            /* executor (replayed at the marker) */

/* ---------- S4 frame clear intent (see findings/s4-frame-clear-intent.md) ----------
 * `CEngineApp__ClearBuffers` does not call a clear API: it emits RDP fill-rect opcodes into the
 * display list (`gDPSetColorImage` -> z-buffer, fill to max, then a fog-colour fill of the
 * visible band, black outside it when letterboxed). Fast3D executes them, so on the GBI path
 * the clear is just more display list work.
 *
 * ★ The ORDERING fact that makes a naive `tgfx_clear()` at frame start wrong: Turok builds the
 * whole frame's display list during `CEngineApp__BuildDispList` and only THEN submits it
 * (`turokGfxRun` -> `gfx_run`), while the port's frame is opened by `gfx_start_frame()` at the
 * END of the previous present. So at `tgfx_begin_frame()` time this frame's fog colour is not
 * known yet. The clear intent is therefore RECORDED at build time and applied by whoever owns
 * the frame, in stream order.
 *
 * `tgfx_frame_owned()` is the ownership switch. Its default is the compile-time DL gate: 0 while
 * Fast3D owns the frame (a `TUROK_GBI_DL=1` build, i.e. the fill rects are still in the display list),
 * 1 when they are compiled out (`TUROK_GBI_DL=0`) and the native path MUST clear instead. Keeping the
 * two facts on one switch is deliberate — a build cannot compile the clear away and still believe
 * Fast3D performs it. `TUROK_NATIVE_FRAMEOWN` overrides for instrumentation only (with the rects still
 * emitted BOTH clears run, and the rects win, being later in the stream).
 *
 * The band decomposition lives in ONE place (`tgfx_frame_clear_bands`, tgfx_common.c) and is
 * validated without a GPU by `TUROK_NATIVE_FRAMETEST=1`. Coordinates are the game's own
 * 320x240 display space (SCREEN_WD/SCREEN_HT) because that is the space the fill rects use;
 * `tgfx_frame_clear_apply()` takes the real target size and scales, exactly like Fast3D's
 * RATIO_X/RATIO_Y conversion of those same rects. */
#define TGFX_SCREEN_WD 320            /* SCREEN_WD: the space the game's fill rects use */
#define TGFX_SCREEN_HT 240            /* SCREEN_HT */
typedef struct {
    uint32_t fill5551;            /* GPACK_RGBA5551(fogR,fogG,fogB,1) as the game packed it */
    int      depth;               /* 1 = also clear the z-buffer to G_MAXFBZ */
    int      lb_top, lb_bottom;   /* fog band [top,bottom); top==0 && bottom==240 => full screen */
} TGfxFrameClear;

typedef struct { int x0, y0, x1, y1; uint32_t fill5551; } TGfxClearBand;   /* y1 exclusive */

void tgfx_set_frame_clear(const TGfxFrameClear *c);   /* build phase: STORE the intent */
int  tgfx_frame_owned(void);                          /* 1 = the native path owns clear + present */
int  tgfx_frame_clear_read(TGfxFrameClear *out);       /* 0 if no intent was recorded this frame */
/* Decompose the intent into <=3 non-overlapping, gap-free bands (black letterbox + fog band).
 * Returns the band count (0 = full-screen fog band only, i.e. nothing to draw). */
int  tgfx_frame_clear_bands(const TGfxFrameClear *c, TGfxClearBand *out, int max);
/* Executor: a REAL clear op (glClear / C3D clear), NOT a full-screen quad — a quad would inherit
 * whatever alpha test / TEV / cull the previous draw left bound (vault pattern
 * 30-architecture/patterns/quad-emulated-clear-inherits-the-raster-pipeline.md). Inert unless
 * tgfx_frame_owned(). */
void tgfx_frame_clear_apply(int target_w, int target_h);
void tgfx_set_eye(int eye);                /* 3DS stereo; no-op on PC mono */

/* ---------- transforms (CPU stack, top uploaded per draw) ---------- */
void tgfx_set_projection(const float m[16]);
/* Decode an N64 fixed-point Mtx (the split integer/fraction layout produced by CMtxF__ToMtx)
 * into the same float[16] layout as tgfx_set_projection, so a game-fed projection matches
 * Fast3D's own decode (and therefore MP = modelview * projection) bit-for-bit. S3/S4 seam. */
void tgfx_set_projection_n64mtx(const void *mtx);
void tgfx_load_matrix(const float m[16]);
void tgfx_mul_matrix(const float m[16]);
void tgfx_push_matrix(void);
void tgfx_pop_matrix(void);
/* Helper for existing N64 Mtx (s15.16) values produced by the game: */
void tgfx_load_n64mtx(const void *mtx);
void tgfx_mul_n64mtx(const void *mtx);

/* ---------- the native path's own display-list state (fed BY THE WALK) ----------
 * ★ These are fed by the DISPLAY-LIST WALK, not by a call-site mirror in the game's code, for two
 * MEASURED reasons:
 *   1. `gSPMatrix` is a MOVEWORD that carries the matrix's ADDRESS, and the RSP copies the
 *      matrix's bytes out of that address WHEN THE LIST IS WALKED. The game rebuilds its matrices
 *      every frame, so an emit-time copy can be a frame stale.
 *   2. The game's display lists are NESTED: a section's own display list carries its `gSPMatrix`
 *      commands, and a call-site mirror never sees them — measured, a build-time mirror diverged
 *      from the interpreter on 62% of the draws.
 *
 * So the native path keeps its own copy of the RSP's modelview stack, light records and lookat
 * axes, fed by the same walk at the same moment, and the native draw uses ITS state instead of
 * the interpreter's. That is what makes the native renderer independent of the GBI interpreter.
 *
 * `turok_native_walk_matrix` takes the ALREADY-DECODED matrix (the walker's float[4][4] flattened
 * to out[i*4+j] == M[i][j]) so the decode is not duplicated. */
void turok_native_walk_matrix(int flags, const float m[16]);
void turok_native_walk_matrix_n64(int flags, const void *mtx);  /* decode + feed, DL=0 build sites */
void turok_native_walk_lights1(const void *lights1);            /* gSPSetLights1 feed, DL=0 */
void turok_native_walk_lookat_pair(const void *la);             /* gSPLookAt feed, DL=0 */
void turok_native_walk_pop(void);
/* The light count (the RSP's NUMLIGHT word — it COUNTS the ambient) and the light records (the
 * RSP's MOVEMEM, which carries the record's address and is copied at walk time). */
void turok_native_walk_num_lights(int n);
void turok_native_walk_light(int index, const void *data);
void turok_native_walk_lookat(int index, const void *data);
/* Publish the light state for the draw that is about to happen: the interpreter's own layout and
 * its own coefficient expression, applied to the native modelview stack. */
void turok_native_publish_lights(void);
/* Mode feeds for the funnel mirrors the migrated draw sites inherit: `render_mode` keeps the
 * exact last render-mode word, `geometry_mode` maintains the G_FOG/G_ZBUFFER mirrors. The
 * explicit per-draw state is supplied by each site from its OWN ops; these feeds no longer
 * publish backend state. Values are the RSP's (see gbi.h), restated locally in tgfx_common.c
 * so this header stays free of N64 headers. */
void turok_native_walk_geometry_mode(uint32_t clear, uint32_t set);
void turok_native_walk_render_mode(uint32_t combined);   /* c0|c1 of gDPSetRenderMode */
/* The interpreter cleared its coefficient cache at this point; the native path's cache must be
 * cleared at the same points (gfx_pc.cpp's gfx_sp_vertex and the S2 marker). */
void turok_native_lit_cache_cleared(void);
/* WHAT THE DRAW IS ACTUALLY DRAWN WITH — the backend's own published state (the fog colour, the
 * two combiner facts, the cycle type, the depth state, the X-aspect triple). The native path's
 * state oracle reports this, because a draw is submitted against the BACKEND's state, not against
 * the interpreter's live values. */
void tgfx_get_published_state(TGfxStateSnapshot *snap);

/* ---------- the N64 Mtx decode, SHARED ----------
 * The N64 `Mtx` is a fixed-point matrix whose FIRST 8 words are the integer portion and whose
 * LAST 8 are the fraction portion, two 16-bit elements per word (high half = left element, low
 * half = right). Decoding it is not a detail: the RSP copies the DECODED bytes at walk time, so
 * the decode is part of the transform contract.
 *
 * ★ It lives HERE, in the shared TU, and the backends use it — because three copies of a decode
 * is three chances to drift, and a drift in the decode is a silent transform error (the vault's
 * `a-deletable-emit-needs-a-published-state-half-not-just-a-reader` discipline: one state
 * source, exported).
 *
 * `out[i*4+j]` is the element at row i, column j — the interpreter's `float[4][4]` layout,
 * flattened. */
void turok_n64mtx_to_float(const void *mtx, float out[16]);

/* ---------- lighting / fog ---------- */
typedef struct { int8_t dir[3]; uint8_t col[3]; } TGfxLight;
void tgfx_set_lights(const TGfxLight *l, int n, const uint8_t ambient[3]);  /* n <= 7 */
void tgfx_set_fog(const uint8_t rgba[4], int16_t fm, int16_t fo);  /* gSPFogPosition-equivalent mult/offset */
/* The interpreter's live `G_FOG` geometry-mode bit (the gate Fast3D applies to every vertex's fog
 * factor). Published at the S2 marker: the native path must fog exactly the draws the interpreter
 * fogs, and the section's material flag alone is not sufficient (Turok clears G_FOG for 2D/UI). */
void tgfx_set_geom_fog(int on);
/* The interpreter's live BLEND-derived fog bit (gfx_pc.cpp:1845 `use_fog`): fog is folded into the
 * fragment colour only when the draw's other_mode_l sends cycle-0 P from FOG (`G_BL_CLR_FOG`) or its
 * blend alpha from FOG (`G_BL_A_FOG`). Turok's `G_RM_PASS__...` render modes do NEITHER, so Fast3D
 * runs those draws unfogged even though G_FOG is set and the section material says "fog me" (the
 * `PASS` family exists so the texel is written untouched); the `G_RM_FOG_SHADE_A__...` family does.
 * Published at the S2 marker from the interpreter's OWN expression so the two can never drift. */
void tgfx_set_draw_fog(int on);
/* GBI-free combiner fidelity: the draw's CYCLE TYPE (1 = G_CYC_2CYCLE, 0 = 1-cycle). Fast3D emits the
 * cycle-2 combiner only for 2-cycle draws; Turok's world is 1-cycle (dlists.c:42). Published per draw
 * from the interpreter's live other_mode_h at the S2 marker. */
void tgfx_set_cycle_2cyc(int on);
/* ---- GBI-free combiner fidelity: the draw's DEPTH state, published from the interpreter ----
 * Fast3D does not take depth test/compare/write from the render-mode id at all — it reads them out of
 * `other_mode_l`/`geometry_mode` per draw (`gfx_pc.cpp:1818-1822`): `test = (G_ZBUFFER || Z_ZS_PRIM)
 * && (cycle is 1 or 2)`, `update = Z_UPD`, `compare = Z_CMP`, and `zmode = other_mode_l & ZMODE_DEC`
 * which selects the GL DEPTH FUNC (`gfx_opengl.cpp:796-817`: INTER/OPA-with-prim-depth/DEC =>
 * GL_LEQUAL, plain OPA/XLU => GL_LESS, DEC additionally enables polygon offset -2,-2). Two of those
 * are not expressible at all in the render-mode id we mirror (the `G_ZBUFFER` bit and ZMODE), so a
 * render-id-only backend silently disagrees with the reference: at warp 0 the worst staged draw is
 * `rm=9` = `G_RM_FOG_SHADE_A__G_RM_RA_ZB_OPA_INTER2`, whose ZMODE_INTER requires LEQUAL while the
 * native path left whatever depth func the interpreter last set. Publish the interpreter's OWN
 * expression at the S2 marker (one implementation, `gfx_compute_depth_state`) so the paths cannot
 * drift — the same mechanism the fog/cycle seams use. */
typedef enum { TGFX_ZMODE_OPA = 0, TGFX_ZMODE_INTER = 1, TGFX_ZMODE_XLU = 2, TGFX_ZMODE_DEC = 3 } TGfxZMode;
void tgfx_set_depth_state(int test, int update, int compare, int src_prim, TGfxZMode zmode);

/* ---------- textures ---------- */
typedef enum { TGFX_TF_RGBA16, TGFX_TF_RGBA32, TGFX_TF_IA8, TGFX_TF_IA16, TGFX_TF_I8 } TGfxTexFmt;
TGfxTex tgfx_tex_create(int w, int h, TGfxTexFmt fmt, const void *texels, uint64_t content_hash);
TGfxTex tgfx_tex_lookup(uint64_t content_hash);    /* survives cart-cache relocation */
int     tgfx_tex_alive(TGfxTex h);                 /* handle still resolves to a GPU image */
#ifdef PLATFORM_3DS
int     tgfx_tex_retry_throttled(uint64_t content_hash);   /* a create of this content just failed transiently: skip the decode */
#endif
void    tgfx_tex_release(TGfxTex t);
/* Residency class request for the next tgfx_tex_create (it reads and clears this). Set it to 1 only
 * when the caller passes the texels on EVERY use and re-creates whenever tgfx_tex_alive is false: the
 * texture is then `evictable` — the backend may drop its GPU image under memory pressure and the next
 * create re-uploads it into the same handle. Any create without it (a caller that keeps the handle)
 * makes the texture `pinned` for the rest of its life. */
extern int g_tgfx_tex_evictable;

/* ---------- static meshes ---------- */
TGfxMesh tgfx_mesh_create(const TGfxVtxN64 *v, int nv, const uint16_t *idx, int ni, uint64_t content_hash);
TGfxMesh tgfx_mesh_lookup(uint64_t content_hash);
void     tgfx_mesh_release(TGfxMesh m);
/* Morph nodes rewrite their destination section's Vtx array in place every frame
 * (CGeometry__Morph). Re-upload the live array and refresh the object-space AABB so the
 * near-clip path sees the current pose. `nv` must equal the count the mesh was created with. */
void     tgfx_mesh_update_verts(TGfxMesh m, const TGfxVtxN64 *v, int nv);
void     tgfx_bind_material(const TGfxMaterial *m);   /* dedups against last bound key */
void     tgfx_draw_mesh(TGfxMesh m);

/* ---------- PD-revision 4: resource ownership (cart-cache eviction) ----------
 * Turok STREAMS geometry/texture blocks through a small cart cache that re-decompresses a block
 * at a NEW address by design (cart.c CCartCache__Alloc -> DiscardCacheEntry -> DeleteCacheEntry),
 * so every native VBO/texture built from a block is dead the moment that block is dropped. With
 * no release the GPU tables grow for the whole session (a level transition re-creates every
 * section mesh); on 3DS those are linearAlloc (FCRAM) allocations, so the same leak is fatal
 * rather than merely wasteful. PD hit this class twice and both halves of its cure transfer:
 *   - pdgfxMaterialFree had ZERO call sites while "every recompile leaked its whole material set
 *     on the MAIN heap, which freeMinKB (the LINEAR heap) cannot see"
 *     (../perfect_dark/port/include/pdgfx.h:487-493) - a release API nobody calls is not a fix;
 *   - the timing rule is "free at frame reset (NEVER pdgfxMeshFree mid-frame)"
 *     (../perfect_dark/port/fast3d/gfx_pc.cpp:8324) - a mesh freed mid-frame can still be
 *     referenced by the queued replay / the second stereo eye.
 *
 * Shape here: a block's creates are tagged with the owning cache entry (tgfx_owner_begin/end);
 * when the entry leaves the cart cache, tgfx_owner_release() moves the tagged handles to a
 * pending list that tgfx_native_end_frame() drains AFTER the frame's replay. Handles are
 * REFCOUNTED because content-hash dedup means one mesh/texture can be created for (and owned by)
 * several blocks - releasing one owner only drops a reference, and the object dies with the last
 * one. A release that races a re-create of the same content is therefore balanced, not fatal.
 *
 * ★ The reference count is per OWNER, not per create call: a texture is re-selected every time
 * the loader's bitmap/palette state changes, so the same (owner, handle) pair is re-adopted many
 * times per frame (24/frame measured at warp 0). tgfx_owner_adopt() therefore reports "new for
 * this owner" and the backend only bumps refs on a 1 - otherwise the count (and the ledger) grow
 * without bound and nothing is ever freed.
 */
#define TGFX_RES_MESH 1
#define TGFX_RES_TEX  2
void tgfx_owner_begin(const void *owner);   /* tag subsequent create calls with `owner` */
void tgfx_owner_end(void);
void tgfx_owner_release(const void *owner); /* the owner's block left the cart cache */
int  tgfx_owner_adopt(int kind, uint32_t handle);  /* 1 = first time this owner holds it */
int  tgfx_owner_adopt_as(const void *owner, int kind, uint32_t handle);  /* adopt under an explicit owner, restoring the current one */
int  tgfx_owner_selftest(void);   /* TUROK_NATIVE_OWNERTEST=1: falsifiable ownership contract */
void tgfx_resource_stats(int *mesh_live, int *tex_live);  /* live handles (leak probe) */

/* ---------- Fast3D ⇄ native shared-GPU-state invalidation (PD-revision 1) ----------
 * The native backend keeps a shadow of the GPU state it last programmed (material key +
 * program) so it can skip redundant binds. But Fast3D and the native path share one GPU
 * context: whenever the OTHER side programs depth / blend / alpha / program / texture, the
 * shadow is stale and the next native draw renders with the other backend's state.
 * PD solved this with pdgfxMatCacheInvalidate()/pdgfxNotePipelineLost() (../perfect_dark
 * port/include/pdgfx.h:506/515); these are the faithful port:
 *   tgfx_mat_invalidate()     — drop "the material I last bound is still on the context".
 *   tgfx_note_pipeline_lost() — drop the above AND "my shader program is still bound"
 *                               (call where the interpreter binds its own program/attrs).
 * Both are unconditional symbols on every backend, so a call site never has to be gated in
 * step with the definition (perfect_dark §43.8). A missing call is a wrong pixel; a spare
 * one merely costs a re-bind. */
void     tgfx_mat_invalidate(void);
/* SHADOW CONTRACT (3DS native arm). c3d_mat_apply() dedups PICA writes against a shadow;
 * a path that programs PICA directly MUST invalidate the matching slice, or the next native
 * draw dedup-skips a write it needs (this was the gray-world bug). Choose the NARROWEST drop:
 * re-issuing an unchanged C3D_SetTexEnv is the documented PICA opaque-alpha quirk the TEV
 * dedup exists to avoid.
 *   tgfx_mat_invalidate_depth() - depth compare/write-mask + map only (mid-frame viewmodel
 *                                 clear); leaves the TEV stage shadow untouched.
 *   tgfx_mat_invalidate_cull()  - cull only (setupPipeline's per-frame C3D_CullFace(NONE));
 *                                 no-op at default cull, matters under `natcull` (from master 4501be4). */
void     tgfx_mat_invalidate_depth(void);
void     tgfx_c3d_texbind_invalidate(void);   /* drop the unit-0 texture-bind dedup shadow */
void     tgfx_c3d_program_bind_native(void);  /* select the native program only if it is not already selected */
void     tgfx_c3d_program_note_compat(void);  /* the compatibility program was selected by the replay/backend */
int      tgfx_c3d_program_is_native(void);    /* current program ownership, for replay transitions */
/* Cull-only drop for a per-frame direct C3D_CullFace (setupPipeline). Forces the next native draw to
 * re-emit cull without touching the TEV/depth/blend shadows. */
void     tgfx_mat_invalidate_cull(void);
void     tgfx_mat_invalidate_alpha(void);   /* alpha test only: a direct C3D_AlphaTest (depth-clear quad) */
void     tgfx_note_pipeline_lost(void);

/* ---------- native draw transport (S2) ----------
 * Turok builds the whole frame's display list BEFORE Fast3D interprets it, and the frame's
 * colour+depth clear happens INSIDE the interpreter's first gfx_run (gfx_pc.cpp) — so a
 * native draw issued from CGeometry__DrawSection (build phase) is WIPED by that clear, and
 * one issued after gfx_run lands on top of the HUD. Fix: DrawSection STAGES the draw and
 * emits a gDPNoOpTag marker in the section's display-list slot; when Fast3D walks the marker
 * it calls tgfx_native_replay() with the marker index; the replay draws with the MP captured
 * for that record at STAGE time, so the native draw executes in exact DL order with the
 * correct transform — no dependence on the game-fed matrix mirror. The staged list is per-frame; tgfx_native_end_frame() clears it AFTER the
 * frame is submitted/replayed (both stereo eyes on 3DS) — PD failure-catalogue #7 / §41.2.
 * Do NOT move that rewind to start-of-frame: once the C3D stereo replay reads the list
 * twice during end_frame, resetting before the replay completes frees slots still in use.
 * Backends that cannot draw natively return 0 from tgfx_native_draw_supported() so the
 * caller keeps the Fast3D gSPDisplayList. Consumers that own a seam should prefer
 * tgfx_native_seam_supported(seam): a backend can have one transport and not another. */
#define TGFX_NATIVE_TAG_MASK 0x74520000u    /* high 16 bits of the G_NOOP word1; low 16 = index+1 */
int      tgfx_native_draw_supported(void);  /* 1 if this backend can render a staged world draw */
/* ★ Per-PATH capability (3DS-3e). `tgfx_native_draw_supported()` answers "can this backend draw the
 * staged WORLD section" — on the PC/GL backend every seam shares one GL transport, so the answer is
 * unconditionally 1. On Citro3D the transports are separate: the world/shadow mesh path is complete
 * (3DS-1..3d) while the 2-D (`tgfx_2d_quad`), dynamic (`tgfx_draw_dyn_mvp`) and automap-line paths are
 * still stubs. A single global bit therefore cannot express the truth, and flipping it to 1 would
 * ERASE the sky/HUD/particles/map instead of migrating them. Each consumer asks about its OWN seam. */
int      tgfx_native_seam_supported(uint32_t seam); /* 1 if the transport for THIS seam exists here */

/* ★ GBI-free 3DS-3b — the 3DS native-draw QUEUE flag word (shared constant: the recorder lives in
 * port/fast3d/gfx_citro3d.cpp and the backend half in port/src/tgfx_c3d.c).
 * bit0 = this queued draw is the 3DS-3 probe: flat-fill TEV (stage0 REPLACE(CONSTANT), stages 1..5
 * pass-through) + no depth/blend/alpha. Once 3DS-3c records the material's C3dMatPlan per cmd the flag
 * goes away — a real draw carries its material, not a probe tag. */
#define TGFX3DS_NATF_PROBE_REPLACE 0x1u
/* ★ GBI-free 3DS-4 — the same probe, TEXTURED: stage0 REPLACE(TEXTURE0) instead of REPLACE(CONSTANT),
 * so a rasterized sample of a known 8x8 quadrant image is what answers "did the decode + PICA tile
 * order + channel order land right". Only the GPU can answer that; the CPU-side round-trip self-test
 * (tgfx_c3d_tex_selftest) proves the permutation is a bijection but not that PICA agrees with it. */
#define TGFX3DS_NATF_PROBE_TEXTURE 0x2u
/* ★ GBI-free 3DS-3c — a REAL draw, not a probe: the cmd carries an index into the backend's per-frame
 * retained-material table (`tgfx_c3d_apply_native_draw`), so TEV/blend/depth/cull/alpha and the folded
 * PRIM/ENV constant come from the material's own plan. The probe flags above stay for the device
 * instruments that answer narrower questions; this one is the world path. */
#define TGFX3DS_NATF_WORLD 0x4u
/* ★ GBI-free 3DS-6 probe mode 6 — a WORLD draw whose PLAN is applied in full but whose TEV chain is then
 * replaced by a flat REPLACE(CONSTANT) (see tgfx_c3d_flat_tev). Mode 5 proved the world's vertices /
 * transform / viewport / queue reach the rasterizer under a probe state that also disabled the plan's
 * depth/blend/alpha; mode 6 keeps the plan's state + uniforms and changes only the TEV chain, which is
 * the one split mode 5 could not make. Always OR-ed with TGFX3DS_NATF_WORLD. */
#define TGFX3DS_NATF_PROBE_PLANFLAT 0x8u
/* ★ GBI-free 3DS-6 probe mode 7 — mode 6 with ONE state variable changed: the plan's CULL FACE is
 * relaxed to GPU_CULL_NONE after the plan is applied (depth/blend/alpha stay the plan's own). The native
 * mesh keeps the game's own index winding and the PC/GL arm culls with it successfully, but PICA's
 * screen-space winding is not GL's (the port rotates the panel in the vertex transform and PICA's
 * framebuffer y runs the other way), so "cull this triangle set" is the one state the native arm has never
 * exercised on real silicon — the 3DS-6 TEMP (`cull = GPU_CULL_NONE`) masked it for every capture so far.
 * Mode 7 separates "cull removes the world" from "the plan's uniform path removes it" in one boot. */
#define TGFX3DS_NATF_PROBE_NOCULL 0x10u
/* ★ GBI-free 3DS-6 probe mode 8 — mode 7 plus the plan's DEPTH TEST relaxed. With the cull face already
 * eliminated by mode 7, this is the last fixed-function state that can reject a fragment a flat TEV would
 * paint: PICA's compare is GEQUAL here and the native vertex stage remaps clip z into PICA's [-w,0] range,
 * so a depth buffer cleared to FAR rejects every native fragment before the TEV runs. */
#define TGFX3DS_NATF_PROBE_NODEPTH 0x20u
/* ★ GBI-free 3DS-7c — a SCREEN-SPACE 2-D draw (S10 HUD/text/menus, S13 tint). The vertices are already
 * in clip/NDC space (the game's own `tgfx_hud_ndc`, or -1..1 for a tint), so the replay must NOT apply the
 * frame's EYE transform: a 2-D draw has no parallax, and shearing it for the second eye is exactly the
 * "menu highlighter pulled apart in stereo" bug the Fast3D arm avoids with `cmd->is2d` (gfx_pc.cpp marker
 * → gfx_citro3d.cpp:3344 `sMonoTf`). The flag also tells the material apply to use the texrect's own
 * conventions — no half-texel centre bias (gfx_pc.cpp gfx_dp_texture_rectangle builds a rect's verts with
 * no `+0.5`; tgfx_gl.c:2785 zeroes its uvBias for the same reason). */
#define TGFX3DS_NATF_2D 0x40u
/* 3DS-6 mode 6's TEV-only override, called by the replay after the world plan has been applied. */
void     tgfx_c3d_flat_tev(uint32_t abgr);
/* 3DS-6 mode 7's single-variable override: drop the plan's cull face, keep everything else. */
void     tgfx_c3d_relax_cull(void);
/* 3DS-6 mode 8's: drop the plan's depth test, keep everything else. */
void     tgfx_c3d_relax_depth(void);
/* ★ 3DS-6 mode 11 — depth test ENABLED with compare ALWAYS: separates "the compare rejects" from
 * "enabling the test is itself the eraser". See the comment above the implementation. */
void     tgfx_c3d_depth_always(void);
/* ★ 3DS-6 mode 12 — the compare-fix counterfactual: shipped plan, write mask correct, compare back to
 * GEQUAL. Separates "the inverted compare was fatal too" from "the mask was the whole story". */
void     tgfx_c3d_depth_gequal(void);
/* ★ 3DS-6 mode 10 — the TEXEL-VISIBILITY split. Mode 9 (in stream order, real plan, flat red TEV,
 * cull+depth relaxed) painted the world's own silhouette, which says the plan's STATE and its UNIFORM
 * path are intact and leaves the plan's TEV arithmetic as the eraser — but "erased" and "painted a
 * colour the backdrop already holds" are still indistinguishable from the frame alone. This override
 * replaces the resolved chain with ONE term the eye can read: stage 0 = REPLACE(TEXTURE0), stages 1-5
 * pass-through. Everything the plan programmed stays (blend, depth, cull, the texture bind, the UV
 * uniforms), so the capture answers the next question directly: a textured world means the texel and
 * the texcoord path reach the fragment and the defect is in the combiner arithmetic above them; a FLAT
 * world means unit 0 / the UV path is the surface (unbound sampler, zero scale, one texel). The plan's
 * alpha TEST is dropped for the probe only: the question is whether the texel arrives, not whether the
 * plan's cutout would keep it. */
void     tgfx_c3d_tex0_tev(void);
void     tgfx_native_end_frame(void);       /* rewind the staging list + drain deferred frees
                                             * AFTER both eyes replay (PD-revision 4); also
                                             * drops the recorded frame-clear intent (S4) */
/* ★ Explicit per-draw state (T1): the fog/combiner/depth/aspect values a staged draw owns.
 * Filled by the call site and carried in the record, so a staged draw does not depend on any
 * mutable global walk copy. Every draw staging entry point requires it. */
typedef struct {
    uint8_t  fog[4];
    int16_t  fmul, foff;
    uint8_t  gf, df, cy2;
    uint8_t  dt, du, dc, dsp, zm;
    float    ao, asc, arat;
    int      afb;
} TGfxDrawState;

/* Frame-owned explicit state (T2 option A): tengine initialises it with the frame's initial RSP
 * state and updates it wherever it drives the frame's fog / cycle type / depth source. Migrated
 * draw sites start from this base and override only the fields their own ops set, so they never
 * read inherited walk state. `tgfx_drawstate_apply_rendermode` decodes one gDPSetRenderMode
 * word (c0|c1) into the blend-alpha-fog / Z-update / Z-compare / Z-mode fields, mirroring the
 * interpreter's SETOTHERMODE_L + gfx_compute_depth_state. */
void tgfx_drawstate_frame_init(void);   /* identity + G_ZBUFFER + 1-cycle (rspinit_dl)          */
void tgfx_drawstate_frame_fog(uint8_t r, uint8_t g, uint8_t b, int gf);
void tgfx_drawstate_frame_fog_position(int min, int max);   /* gSPFogPosition arithmetic */
void tgfx_drawstate_frame_cycle(uint32_t cyc);         /* G_CYC_* pre-shifted word            */
void tgfx_drawstate_frame_depth_source(int prim);      /* gDPSetDepthSource                   */
const TGfxDrawState *tgfx_drawstate_get_frame(void);
/* The exact word of the most recent render-mode emit, tracked globally in
 * turok_native_walk_render_mode. A draw site that inherits its render mode (emitted by
 * another TU or earlier in its own) decodes df/du/dc/zm from this instead of re-reading
 * inherited state — valid only while NO render-mode emit runs between the emit it needs and
 * its stage. */
uint32_t tgfx_drawstate_last_rendermode(void);
/* Funnel mirrors of the geometry-mode bits (G_FOG / G_ZBUFFER), maintained inside
 * turok_native_walk_geometry_mode. A draw site that inherits its geometry state reads these
 * instead of re-reading inherited state — same no-intervening-emit rule as the render-mode mirror. */
int tgfx_drawstate_last_geomfog(void);
int tgfx_drawstate_last_zbuf(void);
void tgfx_drawstate_apply_rendermode(TGfxDrawState *s, uint32_t word);

/* Explicit-state entry points: the record is filled from the caller's `st` and never reads
 * inherited state. */
uint32_t tgfx_native_stage_state(TGfxMesh m, const TGfxMaterial *mat, const TGfxDrawState *st);
/* WORLD-RETAIN (geometry.c): read back a staged mesh draw; handle identity checks; check-mode helpers. */
uint32_t tgfx_native_staged_count(void);
int      tgfx_native_staged_get(uint32_t idx1, TGfxMesh *m, TGfxMaterial *mat);   /* 0: not a mesh draw */
uint32_t tgfx_native_geom_mode(void);
uint64_t tgfx_mesh_hash(TGfxMesh m);    /* content hash while the handle is live, else 0 */
uint64_t tgfx_tex_hash(TGfxTex t);
uint64_t tgfx_native_stagehash_since(uint32_t from);   /* host only */
void     tgfx_native_staged_rewind(uint32_t n);        /* host only */
uint32_t tgfx_native_stage_dyn_state(const TGfxVtxDyn *v, int nv, const TGfxMaterial *mat,
                                     int prim, const TGfxDrawState *st);
uint32_t tgfx_native_stage_tint_state(const uint8_t rgba[4], const TGfxDrawState *st);
/* TUROK_NATIVE_ONLYMESH="a,b" filter: returns 0 (-> fall back to the GBI path for this section)
 * for meshes not listed, so a single mesh's native draw can be A/B-ed against the interpreter's
 * rendering of the SAME mesh with the rest of the frame held identical. 1 = selected/unset. */
int tgfx_native_mesh_selected(TGfxMesh m);
void     tgfx_native_replay(uint32_t idx, const float *mp);       /* called by the interpreter */
void     tgfx_native_replay_all(void);   /* DL=0 finale: replay the staged list in order, no walk */
void     tgfx_native_frame_open(void);   /* DL=0 PC frame-open (tgfx_frame.c; gfx_pc replacement) */

/* GBI-free S2 — per-draw light + fog state handed to the backend by the interpreter at
 * replay time. Fast3D computes the light coefficients once per frame (its `current_lights`
 * + `current_lights_coeffs`); passing them through means the native path shades with the
 * EXACT numbers Fast3D would (so a native-lit draw matches the golden oracle), instead of
 * re-deriving the N64 normal-matrix transform here. `n` includes the ambient light (last);
 * directional lights are 0..n-2; `dir_coeffs` is (n)*3 floats (already normalized in
 * Fast3D's object/eye space), `cols` is n*3 bytes, ambient = cols[(n-1)*3..]. */
void     tgfx_native_set_lights(int n, const float *dir_coeffs, const unsigned char *cols);

/* GBI-free S2 — TEXGEN (MATERIAL_REFLECT_MAP, geometry.c:688): the interpreter's live LOOKAT
 * coefficients, published at the same marker as the lights. Fast3D turns a section's normal into
 * (s,t) by dotting the RAW int8 normal against `current_lookat_coeffs[axis]` (already transformed
 * by the live modelview and normalized - gfx_pc.cpp calculate_normal_dir + :1560-1578), then
 * `(dot/127 + 1) / 4`, then scales by `texture_scaling_factor` - which is exactly the material's
 * `tex_scale` (the reflect-map override in geometry.c:646-651 bakes `1<<(6+shift)`). So the native
 * vertex stage needs nothing but these two vectors: `uv = (dot(n,L)/127 + 1) * 0.25 * tex_scale`.
 * `enabled` is the interpreter's own `rsp.lookat_enabled`; when 0 the backend must fall back to the
 * mesh's stored texcoords (the only case today is before the first G_MOVEMEM lookat). */
void     tgfx_native_set_lookat(int enabled, const float coeffs[2][3]);

/* GBI-free P1 depth parity — the interpreter's own X aspect adjustment.
 * Fast3D applies `x = (aspect_ofs*w + x) * aspect_scale / aspect_ratio` to EVERY vertex it
 * transforms (gfx_pc.cpp gfx_adjust_x_for_aspect_ratio) AFTER the MVP and BEFORE the vertex is
 * stored/clipped. The native CPU pre-projection must evaluate the SAME expression on the SAME
 * numbers, or its vertex lands ~1 ULP from the reference's — and a depth TIE between two draws
 * (the `map` residual: D-1 vs mesh 101 at z/w = 0.995425) then resolves differently on the two
 * paths, which no combiner/blend/cull work can reach (findings/p1-depth-parity-preprojection).
 * Published per marker from the live rsp state; the defaults (0,1,1,0) are the exact identity.
 * `fb_active` mirrors `fbActive`, which SKIPS the adjustment entirely (a render-to-texture pass). */
void     tgfx_native_set_aspect(float ofs, float scale, float ratio, int fb_active);

/* ---------- PD-revision 3: native near-clip ----------
 * PICA200 has no `GL_DEPTH_CLAMP`, and it clips x/y BEFORE the eye plane, so a triangle with
 * a vertex behind the camera dies whole (a hole) instead of being cut — the interpreter avoids
 * this with its own Sutherland-Hodgman near-clip (§29 in gfx_pc.cpp, ../perfect_dark
 * docs/gbi_removal/44_kill_the_gbi_log.md §44.97 measures the same loss on PD's native path).
 * Our native path submits a whole SECTION mesh with no CPU transform, so it needs the same cut.
 *
 * The clip plane is the interpreter's own: `d = z + w*(1+TGFX_NEAR_GB) >= 0` (Turok's F3DEX 1.x
 * clip space is N64/guPerspective, lib/ultralib/src/gu/perspective.c: m[2][3] = -1 => w = -z_view,
 * i.e. z = -w at near and z = +w at far in the GL/PICA clip volume; this predicate is the
 * eye-plane guard-band the 3DS §29 code has shipped on), so a clipped native draw is cut where
 * Fast3D cuts it. `tgfx_clip_near_tri` is pure and backend-agnostic (kept in tgfx_common.c so both backends
 * and the self-test share one implementation). */
#define TGFX_NEAR_GB 1e-4f     /* same guard band as gfx_pc.cpp §29 */
typedef struct { float x, y, z, w; } TGfxClipPos;
/* Returns the number of output vertices (3 or 4) and fills out[]; 0 = entirely behind (drop).
 * Does NOT interpolate u/v — callers that need attributes lerp with the same t (see PD
 * pdgfx_c3d.cpp's near-clip pool: position-only clipping is enough for a CPU clip of a retained
 * mesh because the PICA re-fetches attributes interpolated from the ORIGINAL vertices). */
int  tgfx_clip_near_tri(const TGfxClipPos in[3], TGfxClipPos out[4]);
/* Fan a clipped polygon into a TRIANGLE LIST: writes 0-based indices into the polygon and
 * returns how many (3 for a triangle, 6 for a quad) — ALWAYS a multiple of 3, so the caller can
 * append the listed vertices to a flat vertex list and submit it as GL_TRIANGLES / C3D_TRI.
 * ★ A 4-vertex clip result is a QUAD and MUST be fanned into two triangles (0,1,2)+(0,2,3).
 * Appending the 4 vertices and letting a triangle-list draw read them drops half the quad AND
 * shifts every FOLLOWING triangle's vertex alignment by one, so the rest of the mesh rasterises
 * as garbage from the first straddling triangle onward — i.e. this is not a cosmetic seam. */
int  tgfx_clip_fan_indices(int np, int idx[6]);
/* Would this mesh be safe on a clipper with no near plane? Tests the mesh's object-space AABB
 * (8 corners) through `mp` (modelview*projection, i.e. what the draw would submit):
 *   0 = fully in front of the near plane  → safe to submit as-is
 *   1 = straddles                         → must be near-clipped (or left on Fast3D)
 *   2 = fully behind                      → invisible; drop without touching the GPU
 * AABB-based, so 1 is CONSERVATIVE (the mesh may straddle with no straddling triangle). */
int  tgfx_mesh_near_state(TGfxMesh m, const float *mp);
enum { TGFX_NEAR_IN = 0, TGFX_NEAR_STRADDLE = 1, TGFX_NEAR_BEHIND = 2 };

/* GBI-free S2 — combine-mode selector table (built in geometry.c from the game's own
 * G_CC_* macros via the SAME token-paste gDPSetCombineMode uses, so it can never drift).
 * 16 bytes/row, 1:1 with TGfxCombine (== current_combine_mode): the 4 rgb selectors
 * (G_CCMUX_*) + 4 alpha selectors (G_ACMUX_*) of cycle 0, then cycle 1. */
extern const unsigned char g_turok_cc_selectors[TGFX_CC_COUNT][16];
void     tgfx_draw_mesh_mvp(TGfxMesh m, const TGfxMaterial *mat, const float *mp);

/* ★ S6/S8 — the DYNAMIC staging entry point. A world-space triangle fan that changes
 * every frame (Turok's sky fan, and later particles/fx) cannot ride a content-hashed static
 * mesh, so it is staged as COPIES of float vertices in a per-frame pool and replayed at its
 * NOOP marker with the MP captured at STAGE time — the same ordering + transform contract as S2
 * (a draw issued from the DL BUILD phase has no live MVP at replay; see tgfx_native_stage_state).
 * Positions are WORLD space (the sky's modelview is the identity `mtx_identity`), colours are
 * the per-vertex shade (TGfxVtxDyn.rgba == N64 vtx cn), and `prim` is a TGfxPrim. */
/* Backend half of the above (called from tgfx_native_replay). */
void     tgfx_draw_dyn_mvp(const TGfxVtxDyn *v, int nv, const TGfxMaterial *mat,
                           const float *mp, int prim);

/* ---------- dynamic geometry (particles, fx, HUD) ---------- */
/* TGFX_PRIM_LINES (S11): an EVEN-length list of independent SEGMENTS (v[0]-v[1], v[2]-v[3], …),
 * positions in the same space as the other dynamic prims. The backend expands each segment into a
 * screen-space quad, mirroring the interpreter's own gspL3DEX expansion (gfx_sp_line3d) so the
 * native automap matches the GBI reference — see tgfx_draw_dyn_mvp. */
typedef enum { TGFX_PRIM_TRIS, TGFX_PRIM_STRIP, TGFX_PRIM_QUADS, TGFX_PRIM_LINES,
               /* S10: vertices are ALREADY SCREEN-SPACE (clip/NDC, z ignored), 4 per quad = one
                * TRIANGLE_STRIP quad. The marker/replay transport still applies (order), but the
                * replay must NOT multiply by the live MVP -- a 2D texrect has no matrix in the DL
                * at all (Fast3D's gfx_dp_texture_rectangle builds its own verts in screen space).
                * See findings/s10-hud-2d-seam-design.md. */
               TGFX_PRIM_QUADS_NDC } TGfxPrim;
TGfxVtxDyn *tgfx_dyn_alloc(int nv);               /* per-frame ring, per-eye safe */
void        tgfx_dyn_draw(const TGfxVtxDyn *v, int nv, int prim /* TGfxPrim */);
void        tgfx_draw_lines(const TGfxVtxDyn *v, int nv, float width_px);

/* ---------- 2D ---------- */
/* S10: an N64 on-screen PIXEL (not U10.2) -> device NDC, mirroring the interpreter's texrect
 * vertex build (gfx_pc.cpp:2801-2816): x/320-1, 1-y/240, then the X aspect adjustment and the
 * widescreen 2-D pillarbox. Used by the staged TGFX_PRIM_QUADS_NDC consumer (COnScreen__Draw16Bit*
 * in onscrn.c) so a native 2-D draw lands exactly where its gSPTextureRectangle twin does. */
void tgfx_hud_ndc(float px, float py, float *ox, float *oy);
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
int    tgfx_occlusion_visible(float sx, float sy, float depth);   /* sun flare, see spec 4.7 */

/* ---------- diagnostics ---------- */
const char *tgfx_backend_name(void);

#ifdef __cplusplus
}
#endif

#endif /* TUROK_GFX_H */
