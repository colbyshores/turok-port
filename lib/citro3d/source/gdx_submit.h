// GDX (c5submit): internals of the submission diet shared between gdx_submit.c, uniforms.c
// and the draw entry points. The control surface is gdx/c3d_gdx.h.
#pragma once
#include "internal.h"
#include <c3d/uniforms.h>
#include "../gdx/c3d_gdx.h"
#include "../gdx/c3d_gdx_scan.h"

// The verify and profile paths are extracted as cold functions so the diet's straight-line code
// stays compact (the Old 3DS has a 16 KiB instruction cache).
#define GDX_COLD __attribute__((cold, noinline))
#define GDX_UNLIKELY(x) __builtin_expect(!!(x), 0)

// Everything C3D_UpdateUniforms reads and may change, for the verify mode's save/restore.
typedef struct
{
	bool fvDirty[2][C3D_FVUNIF_COUNT];
	bool ivDirty[2][C3D_IVUNIF_COUNT];
	bool boolDirty[2];
	u16 boolUnifs[2];
	bool fvEverDirty[2][C3D_FVUNIF_COUNT];
	bool ivEverDirty[2][C3D_IVUNIF_COUNT];
	bool shaderFVecDirty[2];
	int shaderFVecCount[2];
	float24Uniform_s* shaderFVecData[2];
} C3Di_GdxUnifState;

void C3Di_GdxUpdateUniforms(GPU_SHADER_TYPE type, u32 mode);
void C3Di_GdxUnifSave(C3Di_GdxUnifState* s);
void C3Di_GdxUnifLoad(const C3Di_GdxUnifState* s);

void C3Di_DrawElementsStock(GPU_Primitive_t primitive, int count, int type, const void* indices);
void C3Di_DrawArraysStock(GPU_Primitive_t primitive, int first, int size);
void C3Dgdx_DrawElements(GPU_Primitive_t primitive, int count, int type, const void* indices);
void C3Dgdx_DrawArrays(GPU_Primitive_t primitive, int first, int size);

// Words appended to gpuCmdBuf, exactly as libctru's GPUCMD_AddInternal lays them out: first
// parameter, header with (count-1) in bits 20-27, the other parameters, and a zero pad word
// when count-1 is odd. The bounds test is GPUCMD_AddInternal's, per packet.
static inline u32* C3Dgdx_Reserve(u32 words)
{
	if (!gpuCmdBuf || gpuCmdBufOffset + words > gpuCmdBufSize)
	{
		svcBreak(USERBREAK_PANIC); // Shouldn't happen (GPUCMD_AddInternal's own reaction).
	}
	u32* p = &gpuCmdBuf[gpuCmdBufOffset];
	gpuCmdBufOffset += words;
	return p;
}

static inline void C3Dgdx_Put1(u32 header, u32 param)
{
	u32* p = C3Dgdx_Reserve(2);
	p[0] = param;
	p[1] = header;
}

// One GPUCMD_AddInternal packet of 1..256 parameters.
static inline void C3Dgdx_PutChunk(u32 header, const u32* param, u32 count)
{
	u32 extra = count - 1;
	u32 words = extra + 2 + (extra & 1);
	if (!gpuCmdBuf || gpuCmdBufOffset + count + 1 > gpuCmdBufSize)
	{
		svcBreak(USERBREAK_PANIC);
	}
	u32* p = &gpuCmdBuf[gpuCmdBufOffset];
	u32 i;
	p[0] = param[0];
	p[1] = header | ((extra & 0xff) << 20);
	for (i = 1; i < count; i ++)
	{
		p[1 + i] = param[i];
	}
	if (extra & 1)
	{
		p[1 + count] = 0;
	}
	gpuCmdBufOffset += words;
}

// GPUCMD_Add: chunks of at most 256 parameters, the register advanced for incremental writes.
static inline void C3Dgdx_PutN(u32 header, const u32* param, u32 count)
{
	if (!count)
	{
		count = 1;
	}
	while (count)
	{
		u32 chunk = count > 0x100 ? 0x100 : count;
		C3Dgdx_PutChunk(header, param, chunk);
		param += chunk;
		count -= chunk;
		if (header & BIT(31))
		{
			header += chunk;
		}
	}
}

// Single-parameter write: inline when emitInline, else the stock libctru call chain.
static inline void C3Dgdx_Write1(u32 emitInline, u32 header, u32 param)
{
	if (emitInline)
	{
		C3Dgdx_Put1(header, param);
	}
	else
	{
		GPUCMD_AddSingleParam(header, param);
	}
}

static inline void C3Dgdx_WriteN(u32 emitInline, u32 header, const u32* param, u32 count)
{
	if (emitInline)
	{
		C3Dgdx_PutN(header, param, count);
	}
	else
	{
		GPUCMD_Add(header, param, count);
	}
}

#define C3DGDX_HDR(reg, mask) GPUCMD_HEADER(0, (mask), (reg))
#define C3DGDX_HDR_INC(reg) GPUCMD_HEADER(1, 0xF, (reg))
