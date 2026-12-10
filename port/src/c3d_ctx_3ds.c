/* c3d_ctx_3ds.c -- addresses inside the vendored citro3d's private context, for the native encoder
 * (port/include/c3d_ctx.h, plan item 37 DIRECT-CMD).
 *
 * Compiled with the LIBRARY's flags, not the game's (Makefile.3ds, the rule beside the library's):
 * C3D_Context holds enum fields and the library uses the toolchain's short enums, so only a
 * translation unit built that way sees the struct as the library lays it out. Nothing here emits a
 * GPU command or changes citro3d state. */
#if defined(__3DS__)

#include "internal.h"       /* lib/citro3d/source: C3D_Context, C3DiF_* */
#include "c3d_ctx.h"

extern C3D_Context __C3D_Context;   /* lib/citro3d/source/base.c */

_Static_assert(C3DCTX_F_ACTIVE == C3DiF_Active && C3DCTX_F_DRAWUSED == C3DiF_DrawUsed &&
               C3DCTX_F_EFFECT == C3DiF_Effect && C3DCTX_F_VIEWPORT == C3DiF_Viewport &&
               C3DCTX_F_SCISSOR == C3DiF_Scissor && C3DCTX_F_TEXSTATUS == C3DiF_TexStatus &&
               C3DCTX_F_FOGLUT == C3DiF_FogLut && C3DCTX_F_TEX0 == C3DiF_Tex(0) &&
               C3DCTX_F_TEXALL == C3DiF_TexAll && C3DCTX_F_TEXENV0 == C3DiF_TexEnv(0) &&
               C3DCTX_F_TEXENVALL == C3DiF_TexEnvAll,
               "c3d_ctx.h flag values follow lib/citro3d/source/internal.h");

const C3dCtx g_c3d_ctx = {
    .flags            = &__C3D_Context.flags,
    .viewport         = __C3D_Context.viewport,
    .scissor          = __C3D_Context.scissor,
    .texConfig        = &__C3D_Context.texConfig,
    .texShadow        = &__C3D_Context.texShadow,
    .tex              = __C3D_Context.tex,
    .texEnv           = __C3D_Context.texEnv,
    .texEnvBuf        = &__C3D_Context.texEnvBuf,
    .fixedAttribDirty = &__C3D_Context.fixedAttribDirty,
    .lightEnv         = (void *const *) &__C3D_Context.lightEnv,
};

/* One value per register C3Di_EffectBind writes, in its order (lib/citro3d/source/effect.c):
 *   [0] GPUREG_DEPTHMAP_ENABLE   [1] GPUREG_FACECULLING_CONFIG   [2..3] GPUREG_DEPTHMAP_SCALE, _OFFSET
 *   [4..7] GPUREG_FRAGOP_ALPHA_TEST, STENCIL_TEST, STENCIL_OP, DEPTH_COLOR_MASK
 *   [8] GPUREG_GAS_DELTAZ_DEPTH   [9] GPUREG_BLEND_COLOR   [10] GPUREG_BLEND_FUNC   [11] GPUREG_LOGIC_OP
 *   [12] GPUREG_COLOR_OPERATION   [13] GPUREG_FRAGOP_SHADOW
 *   [14] GPUREG_EARLYDEPTH_TEST1  [15] GPUREG_EARLYDEPTH_TEST2  [16] GPUREG_EARLYDEPTH_FUNC
 *   [17] GPUREG_EARLYDEPTH_DATA */
void c3d_ctx_effect_params(u32 out[C3DCTX_FX_PARAMS])
{
    const C3D_Effect *e = &__C3D_Context.effect;
    out[0]  = e->zBuffer ? 1 : 0;
    out[1]  = e->cullMode & 0x3;
    out[2]  = e->zScale;
    out[3]  = e->zOffset;
    out[4]  = e->alphaTest;
    out[5]  = e->stencilMode;
    out[6]  = e->stencilOp;
    out[7]  = e->depthTest;
    out[8]  = (u32) GPU_MAKEGASDEPTHFUNC((e->depthTest >> 4) & 7) << 24;
    out[9]  = e->blendClr;
    out[10] = e->alphaBlend;
    out[11] = e->clrLogicOp;
    out[12] = e->fragOpMode;
    out[13] = e->fragOpShadow;
    out[14] = e->earlyDepth ? 1 : 0;
    out[15] = e->earlyDepth ? 1 : 0;
    out[16] = e->earlyDepthFunc;
    out[17] = e->earlyDepthRef;
}

#endif /* __3DS__ */
