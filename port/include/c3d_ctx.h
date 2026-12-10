/* c3d_ctx.h -- the native encoder's view of the vendored citro3d's context (plan item 37 DIRECT-CMD).
 *
 * A native draw writes its own PICA command words (port/src/tgfx_c3d.c, tgfx_c3d_native_draw_arrays).
 * citro3d stays the one record of GPU state: the encoder reads what citro3d's setters stored and
 * clears the dirty bits it has served, exactly as C3Di_UpdateContext would, so a later citro3d draw
 * finds its context as if citro3d had emitted those words itself.
 *
 * C3D_Context is private to the library (lib/citro3d/source/internal.h) and the library is built
 * with the toolchain's short enums while the game is built with -fno-short-enums, so the game cannot
 * include that header: the struct would be laid out differently. port/src/c3d_ctx_3ds.c is compiled
 * with the library's flags (Makefile.3ds) and exports addresses instead. It also asserts every
 * C3DCTX_F_* value below against the library's C3DiF_* at compile time.
 *
 * This depends on the vendored version exactly like the eye-list replay does
 * (lib/citro3d/PROVENANCE.md, "What depends on this exact version"). */
#ifndef C3D_CTX_H
#define C3D_CTX_H

#include <stddef.h>
#include <3ds.h>
#include <c3d/texture.h>    /* C3D_Tex, C3D_TexEnv: not <citro3d.h>, which refuses the library's own build flags */
#include <c3d/texenv.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bits of C3D_Context.flags (internal.h C3DiF_*). */
enum {
    C3DCTX_F_ACTIVE    = 1u << 0,
    C3DCTX_F_DRAWUSED  = 1u << 1,   /* a draw was emitted since the last flush: C3Di_SplitFrame and a
                                       render-target switch flush the framebuffer caches when it is set */
    C3DCTX_F_EFFECT    = 1u << 4,   /* the fixed fragment state: depth map and test, cull, alpha test, blend */
    C3DCTX_F_VIEWPORT  = 1u << 6,
    C3DCTX_F_SCISSOR   = 1u << 7,
    C3DCTX_F_TEXSTATUS = 1u << 14,  /* GPUREG_TEXUNIT_CONFIG and the unit-0 shadow word */
    C3DCTX_F_FOGLUT    = 1u << 17,  /* a fog table is queued; written only while the fog unit is on */
    C3DCTX_F_TEX0      = 1u << 23,  /* texture unit n: C3DCTX_F_TEX0 << n */
    C3DCTX_F_TEXALL    = 7u << 23,
    C3DCTX_F_TEXENV0   = 1u << 26,  /* combiner stage n: C3DCTX_F_TEXENV0 << n */
    C3DCTX_F_TEXENVALL = 0x3Fu << 26,
};

/* Parameter words of C3Di_EffectBind's fourteen packets, in its order (c3d_ctx_effect_params). */
enum { C3DCTX_FX_PARAMS = 18 };

typedef struct {
    u32               *flags;            /* C3D_Context.flags */
    const u32         *viewport;         /* [5]: GPUREG_VIEWPORT_WIDTH .. +3, then GPUREG_VIEWPORT_XY */
    const u32         *scissor;          /* [3]: GPUREG_SCISSORTEST_MODE .. +2 */
    u32               *texConfig;        /* GPUREG_TEXUNIT_CONFIG as citro3d holds it */
    const u32         *texShadow;        /* GPUREG_TEXUNIT0_SHADOW */
    C3D_Tex *const    *tex;              /* [3]: the bound textures */
    const C3D_TexEnv  *texEnv;           /* [6]: the combiner stages */
    const u32         *texEnvBuf;        /* low 3 bits: the fog / gas unit's mode */
    const u16         *fixedAttribDirty;
    void *const       *lightEnv;         /* non-NULL: a light environment is bound */
} C3dCtx;

extern const C3dCtx g_c3d_ctx;

/* The values C3Di_EffectBind (lib/citro3d/source/effect.c) writes from citro3d's effect record, one
 * per register in its packet order. The record holds enum and bool fields, so it is read on the
 * library's side of the enum-size boundary. */
void c3d_ctx_effect_params(u32 out[C3DCTX_FX_PARAMS]);

/* The two public structs the encoder reads on the game's side of that boundary must be laid out as
 * the library lays them out. Both files that include this header check it, one per enum size. */
_Static_assert(sizeof(C3D_Tex) == 24 && offsetof(C3D_Tex, dim) == 8 && offsetof(C3D_Tex, param) == 12 &&
               offsetof(C3D_Tex, border) == 16 && offsetof(C3D_Tex, lodParam) == 20, "C3D_Tex layout");
_Static_assert(sizeof(C3D_TexEnv) == 20, "C3D_TexEnv is the five words of a combiner stage");

#ifdef __cplusplus
}
#endif

#endif /* C3D_CTX_H */
