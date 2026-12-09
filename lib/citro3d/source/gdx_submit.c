// GDX (c5submit): the citro3d submission diet, its verify mode and its profiler, taken from the
// sibling project gdx-3ds (port/3ds/vendor/citro3d/source/gdx_submit.c). What was taken and what
// was left out: ../PROVENANCE.md. Control surface and bit meanings: gdx/c3d_gdx.h.
//
// Every function here that emits commands is a copy of a stock citro3d 1.7.1 function (named
// beside it) that differs only in HOW it appends the same words: inline stores instead of the
// GPUCMD_Add call chain (C3DGDX_DIET_EMIT), the word-wise uniform scan (C3DGDX_DIET_UNIFSCAN),
// and one early test of the dirty flags (C3DGDX_DIET_FLAGSKIP). C3DGDX_VERIFY proves the
// equivalence per draw at run time.
#include <string.h>
#include "gdx_submit.h"
#include <c3d/base.h>

// base.c's weak hooks (strong definitions come from lightenv.c / proctex.c / gas.c if linked).
void C3Di_LightEnvUpdate(C3D_LightEnv* env);
void C3Di_ProcTexUpdate(C3D_Context* ctx);

uint32_t C3Dgdx_mode;

static C3Dgdx_Stats s_stats;
static u32 s_drawIndex;

static inline u64 C3Dgdx_Now(void)
{
	return svcGetSystemTick();
}

// ---------------------------------------------------------------------------------------------
// Diet copies of the per-draw state binds (stock: attribs.c, buffers.c, effect.c, texture.c,
// texenv.c). Same packets, same order.
// ---------------------------------------------------------------------------------------------

static void DietAttrInfoBind(u32 e, C3D_AttrInfo* info) // C3Di_AttrInfoBind
{
	C3Dgdx_WriteN(e, C3DGDX_HDR_INC(GPUREG_ATTRIBBUFFERS_FORMAT_LOW), (u32*)info->flags, sizeof(info->flags)/sizeof(u32));
	C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_VSH_INPUTBUFFER_CONFIG, 0xB), 0xA0000000 | (info->attrCount - 1));
	C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_VSH_NUM_ATTR, 0xF), info->attrCount - 1);
	C3Dgdx_WriteN(e, C3DGDX_HDR_INC(GPUREG_VSH_ATTRIBUTES_PERMUTATION_LOW), (u32*)&info->permutation, 2);
}

static void DietBufInfoBind(u32 e, C3D_BufInfo* info) // C3Di_BufInfoBind
{
	C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_ATTRIBBUFFERS_LOC, 0xF), info->base_paddr >> 3);
	C3Dgdx_WriteN(e, C3DGDX_HDR_INC(GPUREG_ATTRIBBUFFER0_OFFSET), (u32*)info->buffers, sizeof(info->buffers)/sizeof(u32));
}

static void DietEffectBind(u32 e, C3D_Effect* fx) // C3Di_EffectBind
{
	C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_DEPTHMAP_ENABLE, 0xF), fx->zBuffer ? 1 : 0);
	C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_FACECULLING_CONFIG, 0xF), fx->cullMode & 0x3);
	C3Dgdx_WriteN(e, C3DGDX_HDR_INC(GPUREG_DEPTHMAP_SCALE), (u32*)&fx->zScale, 2);
	C3Dgdx_WriteN(e, C3DGDX_HDR_INC(GPUREG_FRAGOP_ALPHA_TEST), (u32*)&fx->alphaTest, 4);
	C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_GAS_DELTAZ_DEPTH, 0x8), (u32)GPU_MAKEGASDEPTHFUNC((fx->depthTest>>4)&7) << 24);
	C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_BLEND_COLOR, 0xF), fx->blendClr);
	C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_BLEND_FUNC, 0xF), fx->alphaBlend);
	C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_LOGIC_OP, 0xF), fx->clrLogicOp);
	C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_COLOR_OPERATION, 7), fx->fragOpMode);
	C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_FRAGOP_SHADOW, 0xF), fx->fragOpShadow);
	C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_EARLYDEPTH_TEST1, 1), fx->earlyDepth ? 1 : 0);
	C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_EARLYDEPTH_TEST2, 0xF), fx->earlyDepth ? 1 : 0);
	C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_EARLYDEPTH_FUNC, 1), fx->earlyDepthFunc);
	C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_EARLYDEPTH_DATA, 0x7), fx->earlyDepthRef);
}

// C3Di_SetTex for a 2D texture; cube maps go to the stock function.
static void DietSetTex(u32 e, int unit, C3D_Tex* tex)
{
	static const u16 borderReg[3] = { GPUREG_TEXUNIT0_BORDER_COLOR, GPUREG_TEXUNIT1_BORDER_COLOR, GPUREG_TEXUNIT2_BORDER_COLOR };
	static const u16 typeReg[3] = { GPUREG_TEXUNIT0_TYPE, GPUREG_TEXUNIT1_TYPE, GPUREG_TEXUNIT2_TYPE };
	u32 reg[5];

	if (!C3Di_TexIs2D(tex) || unit < 0 || unit > 2)
	{
		C3Di_SetTex(unit, tex);
		return;
	}
	reg[0] = tex->border;
	reg[1] = tex->dim;
	reg[2] = tex->param;
	reg[3] = tex->lodParam;
	reg[4] = osConvertVirtToPhys(tex->data) >> 3;
	C3Dgdx_WriteN(e, C3DGDX_HDR_INC(borderReg[unit]), reg, 5);
	C3Dgdx_Write1(e, C3DGDX_HDR(typeReg[unit], 0xF), tex->fmt);
}

static void DietTexEnvBind(u32 e, int id, C3D_TexEnv* env) // C3Di_TexEnvBind
{
	if (id >= 4)
	{
		id += 2;
	}
	C3Dgdx_WriteN(e, C3DGDX_HDR_INC(GPUREG_TEXENV0_SOURCE + id*8), (u32*)env, sizeof(C3D_TexEnv)/sizeof(u32));
}

// ---------------------------------------------------------------------------------------------
// C3Di_UpdateContext, diet form. The state part is stock's sequence with the diet binds; the
// uniform part is C3Di_GdxUpdateUniforms (uniforms.c) under UNIFSCAN.
// ---------------------------------------------------------------------------------------------

// Every ctx->flags bit C3Di_UpdateContext acts on.
#define C3DGDX_CTX_WORK_FLAGS (C3DiF_FrameBuf | C3DiF_Viewport | C3DiF_Scissor | C3DiF_Program \
	| C3DiF_AttrInfo | C3DiF_BufInfo | C3DiF_Effect | C3DiF_TexAll | C3DiF_TexStatus \
	| C3DiF_ProcTex | C3DiF_ProcTexColorLut | C3DiF_ProcTexLutAll | C3DiF_TexEnvBuf \
	| C3DiF_FogLut | C3DiF_TexEnvAll | C3DiF_LightEnv)

// True when stock C3Di_UpdateContext would do anything before its uniform updates.
static inline bool ContextHasWork(C3D_Context* ctx)
{
	return (ctx->flags & C3DGDX_CTX_WORK_FLAGS) || (ctx->texEnvBuf&7) == GPU_GAS
		|| ctx->lightEnv || ctx->fixedAttribDirty;
}

static void DietUpdateTextures(u32 e, C3D_Context* ctx)
{
	int i;
	if (ctx->flags & C3DiF_TexAll)
	{
		u32 units = 0;
		for (i = 0; i < 3; i ++)
		{
			if (ctx->tex[i])
			{
				units |= BIT(i);
				if (ctx->flags & C3DiF_Tex(i))
				{
					DietSetTex(e, i, ctx->tex[i]);
				}
			}
		}

		// Enable texture units and clear texture cache
		ctx->texConfig &= ~7;
		ctx->texConfig |= units | BIT(16);
		ctx->flags &= ~C3DiF_TexAll;
		ctx->flags |= C3DiF_TexStatus;
	}

	if (ctx->flags & C3DiF_TexStatus)
	{
		ctx->flags &= ~C3DiF_TexStatus;
		C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_TEXUNIT_CONFIG, 0xB), ctx->texConfig);
		// Clear texture cache if requested *after* configuring texture units
		if (ctx->texConfig & BIT(16))
		{
			ctx->texConfig &= ~BIT(16);
			C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_TEXUNIT_CONFIG, 0x4), BIT(16));
		}
		C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_TEXUNIT0_SHADOW, 0xF), ctx->texShadow);
	}
}

static void DietUpdateCombiners(u32 e, C3D_Context* ctx)
{
	int i;
	if (ctx->flags & (C3DiF_ProcTex | C3DiF_ProcTexColorLut | C3DiF_ProcTexLutAll))
	{
		C3Di_ProcTexUpdate(ctx);
	}

	if (ctx->flags & C3DiF_TexEnvBuf)
	{
		ctx->flags &= ~C3DiF_TexEnvBuf;
		C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_TEXENV_UPDATE_BUFFER, 0x7), ctx->texEnvBuf);
		C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_TEXENV_BUFFER_COLOR, 0xF), ctx->texEnvBufClr);
		C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_FOG_COLOR, 0xF), ctx->fogClr);
	}

	if ((ctx->flags & C3DiF_FogLut) && (ctx->texEnvBuf&7) != GPU_NO_FOG)
	{
		ctx->flags &= ~C3DiF_FogLut;
		if (ctx->fogLut)
		{
			C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_FOG_LUT_INDEX, 0xF), 0);
			C3Dgdx_WriteN(e, C3DGDX_HDR(GPUREG_FOG_LUT_DATA0, 0xF), ctx->fogLut->data, 128);
		}
	}

	if ((ctx->texEnvBuf&7) == GPU_GAS)
	{
		C3Di_GasUpdate(ctx);
	}

	if (ctx->flags & C3DiF_TexEnvAll)
	{
		for (i = 0; i < 6; i ++)
		{
			if (!(ctx->flags & C3DiF_TexEnv(i)))
			{
				continue;
			}
			DietTexEnvBind(e, i, &ctx->texEnv[i]);
		}
		ctx->flags &= ~C3DiF_TexEnvAll;
	}
}

static void DietUpdateLightAndFixed(u32 e, C3D_Context* ctx)
{
	int i;
	C3D_LightEnv* env = ctx->lightEnv;

	if (ctx->flags & C3DiF_LightEnv)
	{
		u32 enable = env != NULL;
		C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_LIGHTING_ENABLE0, 0xF), enable);
		C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_LIGHTING_ENABLE1, 0xF), !enable);
		ctx->flags &= ~C3DiF_LightEnv;
	}

	if (env)
	{
		C3Di_LightEnvUpdate(env);
	}

	if (ctx->fixedAttribDirty)
	{
		for (i = 0; i < 12; i ++)
		{
			if (!(ctx->fixedAttribDirty & BIT(i)))
			{
				continue;
			}
			C3D_FVec* v = &ctx->fixedAttribs[i];

			C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_FIXEDATTRIB_INDEX, 0xF), i);
			C3D_ImmSendAttrib(v->x, v->y, v->z, v->w);
		}
		ctx->fixedAttribDirty = 0;
	}
}

static void DietUpdateState(u32 e, C3D_Context* ctx)
{
	if (ctx->flags & C3DiF_FrameBuf)
	{
		ctx->flags &= ~C3DiF_FrameBuf;
		if (ctx->flags & C3DiF_DrawUsed)
		{
			ctx->flags &= ~C3DiF_DrawUsed;
			C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_FRAMEBUFFER_FLUSH, 0xF), 1);
			C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_EARLYDEPTH_CLEAR, 0xF), 1);
		}
		C3Di_FrameBufBind(&ctx->fb);
	}

	if (ctx->flags & C3DiF_Viewport)
	{
		ctx->flags &= ~C3DiF_Viewport;
		C3Dgdx_WriteN(e, C3DGDX_HDR_INC(GPUREG_VIEWPORT_WIDTH), ctx->viewport, 4);
		C3Dgdx_Write1(e, C3DGDX_HDR(GPUREG_VIEWPORT_XY, 0xF), ctx->viewport[4]);
	}

	if (ctx->flags & C3DiF_Scissor)
	{
		ctx->flags &= ~C3DiF_Scissor;
		C3Dgdx_WriteN(e, C3DGDX_HDR_INC(GPUREG_SCISSORTEST_MODE), ctx->scissor, 3);
	}

	if (ctx->flags & C3DiF_Program)
	{
		shaderProgramConfigure(ctx->program, (ctx->flags & C3DiF_VshCode) != 0, (ctx->flags & C3DiF_GshCode) != 0);
		ctx->flags &= ~(C3DiF_Program | C3DiF_VshCode | C3DiF_GshCode);
	}

	if (ctx->flags & C3DiF_AttrInfo)
	{
		ctx->flags &= ~C3DiF_AttrInfo;
		DietAttrInfoBind(e, &ctx->attrInfo);
	}

	if (ctx->flags & C3DiF_BufInfo)
	{
		ctx->flags &= ~C3DiF_BufInfo;
		DietBufInfoBind(e, &ctx->bufInfo);
	}

	if (ctx->flags & C3DiF_Effect)
	{
		ctx->flags &= ~C3DiF_Effect;
		DietEffectBind(e, &ctx->effect);
	}

	DietUpdateTextures(e, ctx);
	DietUpdateCombiners(e, ctx);
	DietUpdateLightAndFixed(e, ctx);
}

static void DietUpdateContext(u32 mode)
{
	C3D_Context* ctx = C3Di_GetContext();
	u32 e = mode & C3DGDX_DIET_EMIT;

	if (!(mode & C3DGDX_DIET_FLAGSKIP) || ContextHasWork(ctx))
	{
		DietUpdateState(e, ctx);
	}

	if (mode & C3DGDX_DIET_UNIFSCAN)
	{
		C3Di_GdxUpdateUniforms(GPU_VERTEX_SHADER, mode);
		C3Di_GdxUpdateUniforms(GPU_GEOMETRY_SHADER, mode);
	}
	else
	{
		C3D_UpdateUniforms(GPU_VERTEX_SHADER);
		C3D_UpdateUniforms(GPU_GEOMETRY_SHADER);
	}
}

// ---------------------------------------------------------------------------------------------
// The draw calls' own packets (stock: drawElements.c / drawArrays.c after C3Di_UpdateContext).
// ---------------------------------------------------------------------------------------------

static inline void PutPair(u32* p, int k, u32 header, u32 param)
{
	p[2*k] = param;
	p[2*k + 1] = header;
}

static void ElementsPacketsStockCalls(GPU_Primitive_t primitive, int count, u32 indexConfig)
{
	GPUCMD_AddMaskedWrite(GPUREG_PRIMITIVE_CONFIG, 2, primitive != GPU_TRIANGLES ? primitive : GPU_GEOMETRY_PRIM);
	GPUCMD_AddWrite(GPUREG_RESTART_PRIMITIVE, 1);
	GPUCMD_AddWrite(GPUREG_INDEXBUFFER_CONFIG, indexConfig);
	GPUCMD_AddWrite(GPUREG_NUMVERTICES, count);
	GPUCMD_AddWrite(GPUREG_VERTEX_OFFSET, 0);
	if (primitive == GPU_TRIANGLES)
	{
		GPUCMD_AddMaskedWrite(GPUREG_GEOSTAGE_CONFIG, 2, 0x100);
		GPUCMD_AddMaskedWrite(GPUREG_GEOSTAGE_CONFIG2, 2, 0x100);
	}
	GPUCMD_AddMaskedWrite(GPUREG_START_DRAW_FUNC0, 1, 0);
	GPUCMD_AddWrite(GPUREG_DRAWELEMENTS, 1);
	GPUCMD_AddMaskedWrite(GPUREG_START_DRAW_FUNC0, 1, 1);
	if (primitive == GPU_TRIANGLES)
	{
		GPUCMD_AddMaskedWrite(GPUREG_GEOSTAGE_CONFIG, 2, 0);
		GPUCMD_AddMaskedWrite(GPUREG_GEOSTAGE_CONFIG2, 2, 0);
	}
	GPUCMD_AddWrite(GPUREG_VTX_FUNC, 1);
	GPUCMD_AddMaskedWrite(GPUREG_PRIMITIVE_CONFIG, 0x8, 0);
	GPUCMD_AddMaskedWrite(GPUREG_PRIMITIVE_CONFIG, 0x8, 0);
}

// The same 11 (or 15, for triangles) single-parameter packets, one bounds check.
static void ElementsPacketsInline(GPU_Primitive_t primitive, int count, u32 indexConfig)
{
	bool tris = primitive == GPU_TRIANGLES;
	u32* p = C3Dgdx_Reserve(tris ? 30 : 22);
	int k = 0;
	PutPair(p, k++, C3DGDX_HDR(GPUREG_PRIMITIVE_CONFIG, 2), tris ? GPU_GEOMETRY_PRIM : primitive);
	PutPair(p, k++, C3DGDX_HDR(GPUREG_RESTART_PRIMITIVE, 0xF), 1);
	PutPair(p, k++, C3DGDX_HDR(GPUREG_INDEXBUFFER_CONFIG, 0xF), indexConfig);
	PutPair(p, k++, C3DGDX_HDR(GPUREG_NUMVERTICES, 0xF), count);
	PutPair(p, k++, C3DGDX_HDR(GPUREG_VERTEX_OFFSET, 0xF), 0);
	if (tris)
	{
		PutPair(p, k++, C3DGDX_HDR(GPUREG_GEOSTAGE_CONFIG, 2), 0x100);
		PutPair(p, k++, C3DGDX_HDR(GPUREG_GEOSTAGE_CONFIG2, 2), 0x100);
	}
	PutPair(p, k++, C3DGDX_HDR(GPUREG_START_DRAW_FUNC0, 1), 0);
	PutPair(p, k++, C3DGDX_HDR(GPUREG_DRAWELEMENTS, 0xF), 1);
	PutPair(p, k++, C3DGDX_HDR(GPUREG_START_DRAW_FUNC0, 1), 1);
	if (tris)
	{
		PutPair(p, k++, C3DGDX_HDR(GPUREG_GEOSTAGE_CONFIG, 2), 0);
		PutPair(p, k++, C3DGDX_HDR(GPUREG_GEOSTAGE_CONFIG2, 2), 0);
	}
	PutPair(p, k++, C3DGDX_HDR(GPUREG_VTX_FUNC, 0xF), 1);
	PutPair(p, k++, C3DGDX_HDR(GPUREG_PRIMITIVE_CONFIG, 0x8), 0);
	PutPair(p, k++, C3DGDX_HDR(GPUREG_PRIMITIVE_CONFIG, 0x8), 0);
}

static void ArraysPacketsStockCalls(GPU_Primitive_t primitive, int first, int size)
{
	GPUCMD_AddMaskedWrite(GPUREG_PRIMITIVE_CONFIG, 2, primitive);
	GPUCMD_AddWrite(GPUREG_RESTART_PRIMITIVE, 1);
	GPUCMD_AddWrite(GPUREG_INDEXBUFFER_CONFIG, 0x80000000);
	GPUCMD_AddWrite(GPUREG_NUMVERTICES, size);
	GPUCMD_AddWrite(GPUREG_VERTEX_OFFSET, first);
	GPUCMD_AddMaskedWrite(GPUREG_GEOSTAGE_CONFIG2, 1, 1);
	GPUCMD_AddMaskedWrite(GPUREG_START_DRAW_FUNC0, 1, 0);
	GPUCMD_AddWrite(GPUREG_DRAWARRAYS, 1);
	GPUCMD_AddMaskedWrite(GPUREG_START_DRAW_FUNC0, 1, 1);
	GPUCMD_AddMaskedWrite(GPUREG_GEOSTAGE_CONFIG2, 1, 0);
	GPUCMD_AddWrite(GPUREG_VTX_FUNC, 1);
}

static void ArraysPacketsInline(GPU_Primitive_t primitive, int first, int size)
{
	u32* p = C3Dgdx_Reserve(22);
	PutPair(p, 0, C3DGDX_HDR(GPUREG_PRIMITIVE_CONFIG, 2), primitive);
	PutPair(p, 1, C3DGDX_HDR(GPUREG_RESTART_PRIMITIVE, 0xF), 1);
	PutPair(p, 2, C3DGDX_HDR(GPUREG_INDEXBUFFER_CONFIG, 0xF), 0x80000000);
	PutPair(p, 3, C3DGDX_HDR(GPUREG_NUMVERTICES, 0xF), size);
	PutPair(p, 4, C3DGDX_HDR(GPUREG_VERTEX_OFFSET, 0xF), first);
	PutPair(p, 5, C3DGDX_HDR(GPUREG_GEOSTAGE_CONFIG2, 1), 1);
	PutPair(p, 6, C3DGDX_HDR(GPUREG_START_DRAW_FUNC0, 1), 0);
	PutPair(p, 7, C3DGDX_HDR(GPUREG_DRAWARRAYS, 0xF), 1);
	PutPair(p, 8, C3DGDX_HDR(GPUREG_START_DRAW_FUNC0, 1), 1);
	PutPair(p, 9, C3DGDX_HDR(GPUREG_GEOSTAGE_CONFIG2, 1), 0);
	PutPair(p, 10, C3DGDX_HDR(GPUREG_VTX_FUNC, 0xF), 1);
}

// Stock: (pa - base) | (type << 31), with type an int (0 or 1: C3D_UNSIGNED_BYTE / _SHORT).
static inline u32 IndexConfig(u32 pa, u32 base, int type)
{
	return (pa - base) | ((u32)type << 31);
}

static void DietDrawElements(u32 mode, GPU_Primitive_t primitive, int count, int type, const void* indices)
{
	C3D_Context* ctx = C3Di_GetContext();
	u32 pa = osConvertVirtToPhys(indices);
	u32 base = ctx->bufInfo.base_paddr;
	if (pa < base)
	{
		return;
	}

	DietUpdateContext(mode);

	if (mode & C3DGDX_DIET_EMIT)
	{
		ElementsPacketsInline(primitive, count, IndexConfig(pa, base, type));
	}
	else
	{
		ElementsPacketsStockCalls(primitive, count, IndexConfig(pa, base, type));
	}
	ctx->flags |= C3DiF_DrawUsed;
}

static void DietDrawArrays(u32 mode, GPU_Primitive_t primitive, int first, int size)
{
	DietUpdateContext(mode);

	if (mode & C3DGDX_DIET_EMIT)
	{
		ArraysPacketsInline(primitive, first, size);
	}
	else
	{
		ArraysPacketsStockCalls(primitive, first, size);
	}
	C3Di_GetContext()->flags |= C3DiF_DrawUsed;
}

// ---------------------------------------------------------------------------------------------
// C3DGDX_PROF_SPLIT: stock C3Di_UpdateContext (base.c), verbatim apart from a tick read and a
// word count at each section boundary. It calls the stock binds and C3D_UpdateUniforms.
// ---------------------------------------------------------------------------------------------

typedef struct
{
	u64 last;
	u32 lastOffset;
} SplitClock;

static void SplitMark(SplitClock* c, int sec)
{
	u64 now = C3Dgdx_Now();
	u32 words = gpuCmdBufOffset - c->lastOffset;
	s_stats.secTicks[sec] += now - c->last;
	s_stats.secWords[sec] += words;
	if (words)
	{
		s_stats.secFired[sec] ++;
	}
	c->last = now;
	c->lastOffset = gpuCmdBufOffset;
}

static void SplitClockStart(SplitClock* c)
{
	c->lastOffset = gpuCmdBufOffset;
	c->last = C3Dgdx_Now();
}

static void SplitUpdateContext(SplitClock* clk)
{
	int i;
	C3D_Context* ctx = C3Di_GetContext();

	if (ctx->flags & C3DiF_FrameBuf)
	{
		ctx->flags &= ~C3DiF_FrameBuf;
		if (ctx->flags & C3DiF_DrawUsed)
		{
			ctx->flags &= ~C3DiF_DrawUsed;
			GPUCMD_AddWrite(GPUREG_FRAMEBUFFER_FLUSH, 1);
			GPUCMD_AddWrite(GPUREG_EARLYDEPTH_CLEAR, 1);
		}
		C3Di_FrameBufBind(&ctx->fb);
	}

	if (ctx->flags & C3DiF_Viewport)
	{
		ctx->flags &= ~C3DiF_Viewport;
		GPUCMD_AddIncrementalWrites(GPUREG_VIEWPORT_WIDTH, ctx->viewport, 4);
		GPUCMD_AddWrite(GPUREG_VIEWPORT_XY, ctx->viewport[4]);
	}

	if (ctx->flags & C3DiF_Scissor)
	{
		ctx->flags &= ~C3DiF_Scissor;
		GPUCMD_AddIncrementalWrites(GPUREG_SCISSORTEST_MODE, ctx->scissor, 3);
	}
	SplitMark(clk, C3DGDX_SEC_FB);

	if (ctx->flags & C3DiF_Program)
	{
		shaderProgramConfigure(ctx->program, (ctx->flags & C3DiF_VshCode) != 0, (ctx->flags & C3DiF_GshCode) != 0);
		ctx->flags &= ~(C3DiF_Program | C3DiF_VshCode | C3DiF_GshCode);
	}
	SplitMark(clk, C3DGDX_SEC_PROGRAM);

	if (ctx->flags & C3DiF_AttrInfo)
	{
		ctx->flags &= ~C3DiF_AttrInfo;
		C3Di_AttrInfoBind(&ctx->attrInfo);
	}
	SplitMark(clk, C3DGDX_SEC_ATTR);

	if (ctx->flags & C3DiF_BufInfo)
	{
		ctx->flags &= ~C3DiF_BufInfo;
		C3Di_BufInfoBind(&ctx->bufInfo);
	}
	SplitMark(clk, C3DGDX_SEC_BUF);

	if (ctx->flags & C3DiF_Effect)
	{
		ctx->flags &= ~C3DiF_Effect;
		C3Di_EffectBind(&ctx->effect);
	}
	SplitMark(clk, C3DGDX_SEC_EFFECT);

	if (ctx->flags & C3DiF_TexAll)
	{
		u32 units = 0;
		for (i = 0; i < 3; i ++)
		{
			if (ctx->tex[i])
			{
				units |= BIT(i);
				if (ctx->flags & C3DiF_Tex(i))
				{
					C3Di_SetTex(i, ctx->tex[i]);
				}
			}
		}

		// Enable texture units and clear texture cache
		ctx->texConfig &= ~7;
		ctx->texConfig |= units | BIT(16);
		ctx->flags &= ~C3DiF_TexAll;
		ctx->flags |= C3DiF_TexStatus;
	}

	if (ctx->flags & C3DiF_TexStatus)
	{
		ctx->flags &= ~C3DiF_TexStatus;
		GPUCMD_AddMaskedWrite(GPUREG_TEXUNIT_CONFIG, 0xB, ctx->texConfig);
		// Clear texture cache if requested *after* configuring texture units
		if (ctx->texConfig & BIT(16))
		{
			ctx->texConfig &= ~BIT(16);
			GPUCMD_AddMaskedWrite(GPUREG_TEXUNIT_CONFIG, 0x4, BIT(16));
		}
		GPUCMD_AddWrite(GPUREG_TEXUNIT0_SHADOW, ctx->texShadow);
	}
	SplitMark(clk, C3DGDX_SEC_TEX);

	if (ctx->flags & (C3DiF_ProcTex | C3DiF_ProcTexColorLut | C3DiF_ProcTexLutAll))
	{
		C3Di_ProcTexUpdate(ctx);
	}

	if (ctx->flags & C3DiF_TexEnvBuf)
	{
		ctx->flags &= ~C3DiF_TexEnvBuf;
		GPUCMD_AddMaskedWrite(GPUREG_TEXENV_UPDATE_BUFFER, 0x7, ctx->texEnvBuf);
		GPUCMD_AddWrite(GPUREG_TEXENV_BUFFER_COLOR, ctx->texEnvBufClr);
		GPUCMD_AddWrite(GPUREG_FOG_COLOR, ctx->fogClr);
	}

	if ((ctx->flags & C3DiF_FogLut) && (ctx->texEnvBuf&7) != GPU_NO_FOG)
	{
		ctx->flags &= ~C3DiF_FogLut;
		if (ctx->fogLut)
		{
			GPUCMD_AddWrite(GPUREG_FOG_LUT_INDEX, 0);
			GPUCMD_AddWrites(GPUREG_FOG_LUT_DATA0, ctx->fogLut->data, 128);
		}
	}

	if ((ctx->texEnvBuf&7) == GPU_GAS)
	{
		C3Di_GasUpdate(ctx);
	}
	SplitMark(clk, C3DGDX_SEC_TEXENVBUF);

	if (ctx->flags & C3DiF_TexEnvAll)
	{
		for (i = 0; i < 6; i ++)
		{
			if (!(ctx->flags & C3DiF_TexEnv(i)))
			{
				continue;
			}
			C3Di_TexEnvBind(i, &ctx->texEnv[i]);
		}
		ctx->flags &= ~C3DiF_TexEnvAll;
	}
	SplitMark(clk, C3DGDX_SEC_TEXENV);

	C3D_LightEnv* env = ctx->lightEnv;

	if (ctx->flags & C3DiF_LightEnv)
	{
		u32 enable = env != NULL;
		GPUCMD_AddWrite(GPUREG_LIGHTING_ENABLE0, enable);
		GPUCMD_AddWrite(GPUREG_LIGHTING_ENABLE1, !enable);
		ctx->flags &= ~C3DiF_LightEnv;
	}

	if (env)
	{
		C3Di_LightEnvUpdate(env);
	}

	if (ctx->fixedAttribDirty)
	{
		for (i = 0; i < 12; i ++)
		{
			if (!(ctx->fixedAttribDirty & BIT(i)))
			{
				continue;
			}
			C3D_FVec* v = &ctx->fixedAttribs[i];

			GPUCMD_AddWrite(GPUREG_FIXEDATTRIB_INDEX, i);
			C3D_ImmSendAttrib(v->x, v->y, v->z, v->w);
		}
		ctx->fixedAttribDirty = 0;
	}
	SplitMark(clk, C3DGDX_SEC_LIGHTFIX);

	C3D_UpdateUniforms(GPU_VERTEX_SHADER);
	SplitMark(clk, C3DGDX_SEC_VSUNIF);
	C3D_UpdateUniforms(GPU_GEOMETRY_SHADER);
	SplitMark(clk, C3DGDX_SEC_GSUNIF);
}

GDX_COLD static void SplitDrawElements(GPU_Primitive_t primitive, int count, int type, const void* indices)
{
	SplitClock clk;
	C3D_Context* ctx = C3Di_GetContext();
	SplitClockStart(&clk);
	u32 pa = osConvertVirtToPhys(indices);
	u32 base = ctx->bufInfo.base_paddr;
	if (pa < base)
	{
		return;
	}
	SplitMark(&clk, C3DGDX_SEC_DRAW);
	SplitUpdateContext(&clk);
	ElementsPacketsStockCalls(primitive, count, IndexConfig(pa, base, type));
	ctx->flags |= C3DiF_DrawUsed;
	SplitMark(&clk, C3DGDX_SEC_DRAW);
	s_stats.splitDraws ++;
}

GDX_COLD static void SplitDrawArrays(GPU_Primitive_t primitive, int first, int size)
{
	SplitClock clk;
	SplitClockStart(&clk);
	SplitMark(&clk, C3DGDX_SEC_DRAW); // two DRAW intervals per draw, like elements
	SplitUpdateContext(&clk);
	ArraysPacketsStockCalls(primitive, first, size);
	C3Di_GetContext()->flags |= C3DiF_DrawUsed;
	SplitMark(&clk, C3DGDX_SEC_DRAW);
	s_stats.splitDraws ++;
}

// ---------------------------------------------------------------------------------------------
// Uniform reuse census (profile modes only): how many of the vertex-shader vec4s about to be
// uploaded hold the value the last upload of that register carried. Sizes the "skip identical
// uniform writes" idea; shader-constant uploads at program bind are not tracked.
// ---------------------------------------------------------------------------------------------

static C3D_FVec s_lastUpload[C3D_FVUNIF_COUNT];
static u8 s_lastUploadValid[C3D_FVUNIF_COUNT];

GDX_COLD static void CountUniformReuse(void)
{
	const u8* dirty = (const u8*)C3D_FVUnifDirty[GPU_VERTEX_SHADER];
	int i = C3Dgdx_NextDirty(dirty, 0, C3D_FVUNIF_COUNT);
	while (i < C3D_FVUNIF_COUNT)
	{
		int j = C3Dgdx_RunEnd(dirty, i, C3D_FVUNIF_COUNT);
		int k;
		for (k = i; k < j; k ++)
		{
			const C3D_FVec* v = &C3D_FVUnif[GPU_VERTEX_SHADER][k];
			if (s_lastUploadValid[k] && memcmp(v, &s_lastUpload[k], sizeof(*v)) == 0)
			{
				s_stats.unifSame ++;
			}
			s_lastUpload[k] = *v;
			s_lastUploadValid[k] = 1;
		}
		s_stats.unifVec4 += j - i;
		i = C3Dgdx_NextDirty(dirty, j, C3D_FVUNIF_COUNT);
	}
}

// ---------------------------------------------------------------------------------------------
// C3DGDX_VERIFY: run the stock draw and the diet draw from the same citro3d state; compare the
// words each appended and the state each left. The stock result is kept.
// ---------------------------------------------------------------------------------------------

#define C3DGDX_VERIFY_MAX_WORDS 2048
#define C3DGDX_SELFTEST_PERIOD 997

typedef struct
{
	C3D_Context ctx;
	C3Di_GdxUnifState unif;
} Snapshot;

static Snapshot s_snapBefore, s_snapStock, s_snapDiet;
static u32 s_stockWords[C3DGDX_VERIFY_MAX_WORDS];

// The context's first member is libctru's GX command queue, whose counters the GSP interrupt
// thread advances while the queue runs. A whole-context copy and restore can roll a completion
// back and leave the main thread waiting on an idle GPU (seen on hardware in gdx-3ds; an emulator's
// synchronous GSP never shows it). Everything after the queue is saved and restored; the queue is
// never touched, and the copies hold zeros there so that two snapshots compare on state alone.
_Static_assert(offsetof(C3D_Context, gxQueue) == 0, "gxQueue must be the first C3D_Context member");
#define GDX_CTX_KEEP_OFF offsetof(C3D_Context, cmdBuf)

static void GdxCtxSaveNoQueue(C3D_Context* dst)
{
	memcpy((u8*)dst + GDX_CTX_KEEP_OFF, (const u8*)C3Di_GetContext() + GDX_CTX_KEEP_OFF,
	       sizeof(C3D_Context) - GDX_CTX_KEEP_OFF);
}

static void GdxCtxLoadNoQueue(const C3D_Context* src)
{
	memcpy((u8*)C3Di_GetContext() + GDX_CTX_KEEP_OFF, (const u8*)src + GDX_CTX_KEEP_OFF,
	       sizeof(C3D_Context) - GDX_CTX_KEEP_OFF);
}

static void SnapshotSave(Snapshot* s)
{
	memset(s, 0, sizeof(*s));
	GdxCtxSaveNoQueue(&s->ctx);
	C3Di_GdxUnifSave(&s->unif);
}

static void SnapshotLoad(const Snapshot* s)
{
	GdxCtxLoadNoQueue(&s->ctx);
	C3Di_GdxUnifLoad(&s->unif);
}

// State the snapshot does not hold: the light environment, procedural texture and gas LUT
// objects that their update hooks change. Draws with any of them bound are not compared.
static bool VerifySupported(void)
{
	C3D_Context* ctx = C3Di_GetContext();
	return !ctx->lightEnv && !ctx->procTex && (ctx->texEnvBuf&7) != GPU_GAS;
}

static void NoteWordMismatch(const u32* diet, u32 dietWords, u32 stockWords)
{
	u32 n = dietWords < stockWords ? dietWords : stockWords;
	u32 k = 0;
	while (k < n && diet[k] == s_stockWords[k])
	{
		k ++;
	}
	s_stats.mismatchWords ++;
	if (s_stats.firstBadDraw == 0)
	{
		s_stats.firstBadDraw = s_drawIndex;
		s_stats.firstBadWord = k;
		s_stats.firstBadStock = k < stockWords ? s_stockWords[k] : 0xFFFFFFFF;
		s_stats.firstBadDiet = k < dietWords ? diet[k] : 0xFFFFFFFF;
	}
}

typedef enum { VERIFY_ELEMENTS, VERIFY_ARRAYS } VerifyKind;

typedef struct
{
	VerifyKind kind;
	GPU_Primitive_t primitive;
	int a, b; // count/type (elements) or first/size (arrays)
	const void* indices;
} VerifyDraw;

static void RunStock(const VerifyDraw* d)
{
	if (d->kind == VERIFY_ELEMENTS)
	{
		C3Di_DrawElementsStock(d->primitive, d->a, d->b, d->indices);
	}
	else
	{
		C3Di_DrawArraysStock(d->primitive, d->a, d->b);
	}
}

static void RunDiet(u32 mode, const VerifyDraw* d)
{
	if (d->kind == VERIFY_ELEMENTS)
	{
		DietDrawElements(mode, d->primitive, d->a, d->b, d->indices);
	}
	else
	{
		DietDrawArrays(mode, d->primitive, d->a, d->b);
	}
}

static void SelfTestCorrupt(u32 mode, u32* words, u32 n)
{
	if ((mode & C3DGDX_VERIFY_SELFTEST) && n && (s_drawIndex % C3DGDX_SELFTEST_PERIOD) == 0)
	{
		words[n / 2] ^= 0x00000100; // flip a bit mid-stream: the detector must see it
	}
}

// The two are byte-identical when they match; stock's words and state are kept either way.
GDX_COLD static void VerifyOne(u32 mode, const VerifyDraw* d)
{
	u32 diet = mode & C3DGDX_DIET_MASK;
	if (!VerifySupported())
	{
		s_stats.unverifiable ++;
		RunStock(d);
		return;
	}

	u32* buf = gpuCmdBuf;
	u32 start = gpuCmdBufOffset;
	SnapshotSave(&s_snapBefore);
	RunStock(d);
	u32 stockWords = gpuCmdBufOffset - start;
	if (stockWords > C3DGDX_VERIFY_MAX_WORDS)
	{
		s_stats.unverifiable ++;
		return;
	}
	memcpy(s_stockWords, &buf[start], stockWords * sizeof(u32));
	SnapshotSave(&s_snapStock);

	SnapshotLoad(&s_snapBefore);
	gpuCmdBufOffset = start;
	RunDiet(diet, d);
	u32 dietWords = gpuCmdBufOffset - start;
	SnapshotSave(&s_snapDiet);
	SelfTestCorrupt(mode, &buf[start], dietWords);

	s_stats.verified ++;
	bool wordsEqual = dietWords == stockWords && memcmp(&buf[start], s_stockWords, stockWords * sizeof(u32)) == 0;
	bool stateEqual = memcmp(&s_snapDiet, &s_snapStock, sizeof(Snapshot)) == 0;
	if (!wordsEqual)
	{
		NoteWordMismatch(&buf[start], dietWords, stockWords);
	}
	if (!stateEqual)
	{
		s_stats.mismatchState ++;
	}
	// Keep what stock citro3d would have left.
	memcpy(&buf[start], s_stockWords, stockWords * sizeof(u32));
	gpuCmdBufOffset = start + stockWords;
	SnapshotLoad(&s_snapStock);
}

// ---------------------------------------------------------------------------------------------
// Entry points (drawElements.c / drawArrays.c call these when C3Dgdx_mode != 0).
// ---------------------------------------------------------------------------------------------

static void Dispatch(u32 mode, const VerifyDraw* d)
{
	u32 diet = mode & C3DGDX_DIET_MASK;
	u32 start = gpuCmdBufOffset;
	u32* buf = gpuCmdBuf;

	s_drawIndex ++;
	s_stats.draws ++;
	if (!diet)
	{
		s_stats.drawsStock ++;
	}
	if (GDX_UNLIKELY(mode & (C3DGDX_PROF_SPLIT | C3DGDX_PROF_TOTAL)))
	{
		CountUniformReuse();
	}

	if (GDX_UNLIKELY(mode & C3DGDX_VERIFY))
	{
		VerifyOne(mode, d);
	}
	else if (mode & C3DGDX_PROF_SPLIT)
	{
		if (d->kind == VERIFY_ELEMENTS)
		{
			SplitDrawElements(d->primitive, d->a, d->b, d->indices);
		}
		else
		{
			SplitDrawArrays(d->primitive, d->a, d->b);
		}
	}
	else if (GDX_UNLIKELY(mode & C3DGDX_PROF_TOTAL))
	{
		u64 t0 = C3Dgdx_Now();
		if (diet)
		{
			RunDiet(diet, d);
		}
		else
		{
			RunStock(d);
		}
		s_stats.totTicks += C3Dgdx_Now() - t0;
		s_stats.totDraws ++;
	}
	else if (diet)
	{
		RunDiet(diet, d);
	}
	else
	{
		RunStock(d);
	}

	if (gpuCmdBuf == buf)
	{
		s_stats.words += gpuCmdBufOffset - start;
	}
}

void C3Dgdx_DrawElements(GPU_Primitive_t primitive, int count, int type, const void* indices)
{
	VerifyDraw d = { VERIFY_ELEMENTS, primitive, count, type, indices };
	Dispatch(C3Dgdx_mode, &d);
}

void C3Dgdx_DrawArrays(GPU_Primitive_t primitive, int first, int size)
{
	VerifyDraw d = { VERIFY_ARRAYS, primitive, first, size, NULL };
	Dispatch(C3Dgdx_mode, &d);
}

uint32_t C3Dgdx_Calibrate(void)
{
	u64 best = ~0ull;
	int i;
	for (i = 0; i < 256; i ++)
	{
		u64 t0 = C3Dgdx_Now();
		u64 t1 = C3Dgdx_Now();
		if (t1 - t0 < best)
		{
			best = t1 - t0;
		}
	}
	return (uint32_t)best;
}

void C3Dgdx_GetStats(C3Dgdx_Stats* out, int reset)
{
	*out = s_stats;
	if (reset)
	{
		u32 firstBadDraw = s_stats.firstBadDraw;
		u32 firstBadWord = s_stats.firstBadWord;
		u32 firstBadStock = s_stats.firstBadStock;
		u32 firstBadDiet = s_stats.firstBadDiet;
		memset(&s_stats, 0, sizeof(s_stats));
		// The first mismatch is sticky: it names the draw since arming.
		s_stats.firstBadDraw = firstBadDraw;
		s_stats.firstBadWord = firstBadWord;
		s_stats.firstBadStock = firstBadStock;
		s_stats.firstBadDiet = firstBadDiet;
	}
}
