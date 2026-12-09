#include "internal.h"
#include <c3d/uniforms.h>
#include <string.h>
#include "gdx_submit.h" // GDX (c5submit)

C3D_FVec C3D_FVUnif[2][C3D_FVUNIF_COUNT];
C3D_IVec C3D_IVUnif[2][C3D_IVUNIF_COUNT];
u16      C3D_BoolUnifs[2];

// GDX (c5submit): 4-byte aligned for the word-at-a-time scan (gdx/c3d_gdx_scan.h).
bool C3D_FVUnifDirty[2][C3D_FVUNIF_COUNT] __attribute__((aligned(4)));
bool C3D_IVUnifDirty[2][C3D_IVUNIF_COUNT] __attribute__((aligned(4)));
bool C3D_BoolUnifsDirty[2];

static struct
{
	bool dirty;
	int count;
	float24Uniform_s* data;
} C3Di_ShaderFVecData[2];

static bool C3Di_FVUnifEverDirty[2][C3D_FVUNIF_COUNT];
static bool C3Di_IVUnifEverDirty[2][C3D_IVUNIF_COUNT];

void C3D_UpdateUniforms(GPU_SHADER_TYPE type)
{
	int offset = type == GPU_GEOMETRY_SHADER ? (GPUREG_GSH_BOOLUNIFORM-GPUREG_VSH_BOOLUNIFORM) : 0;
	int i = 0;

	// Update FVec uniforms that come from shader constants
	if (C3Di_ShaderFVecData[type].dirty)
	{
		while (i < C3Di_ShaderFVecData[type].count)
		{
			float24Uniform_s* u = &C3Di_ShaderFVecData[type].data[i++];
			GPUCMD_AddIncrementalWrites(GPUREG_VSH_FLOATUNIFORM_CONFIG+offset, (u32*)u, 4);
			C3D_FVUnifDirty[type][u->id] = false;
		}
		C3Di_ShaderFVecData[type].dirty = false;
		i = 0;
	}

	// Update FVec uniforms
	while (i < C3D_FVUNIF_COUNT)
	{
		if (!C3D_FVUnifDirty[type][i])
		{
			i ++;
			continue;
		}

		// Find the number of consecutive dirty uniforms
		int j;
		for (j = i; j < C3D_FVUNIF_COUNT && C3D_FVUnifDirty[type][j]; j ++);

		// Upload the uniforms
		GPUCMD_AddWrite(GPUREG_VSH_FLOATUNIFORM_CONFIG+offset, 0x80000000|i);
		GPUCMD_AddWrites(GPUREG_VSH_FLOATUNIFORM_DATA+offset, (u32*)&C3D_FVUnif[type][i], (j-i)*4);

		// Clear the dirty flag
		int k;
		for (k = i; k < j; k ++)
		{
			C3D_FVUnifDirty[type][k] = false;
			C3Di_FVUnifEverDirty[type][k] = true;
		}

		// Advance
		i = j;
	}

	// Update IVec uniforms
	for (i = 0; i < C3D_IVUNIF_COUNT; i ++)
	{
		if (!C3D_IVUnifDirty[type][i]) continue;

		GPUCMD_AddWrite(GPUREG_VSH_INTUNIFORM_I0+offset+i, C3D_IVUnif[type][i]);
		C3D_IVUnifDirty[type][i] = false;
		C3Di_IVUnifEverDirty[type][i] = false;
	}

	// Update bool uniforms
	if (C3D_BoolUnifsDirty[type])
	{
		GPUCMD_AddWrite(GPUREG_VSH_BOOLUNIFORM+offset, 0x7FFF0000 | C3D_BoolUnifs[type]);
		C3D_BoolUnifsDirty[type] = false;
	}
}

void C3Di_DirtyUniforms(GPU_SHADER_TYPE type)
{
	int i;
	C3D_BoolUnifsDirty[type] = true;
	if (C3Di_ShaderFVecData[type].count)
		C3Di_ShaderFVecData[type].dirty = true;
	for (i = 0; i < C3D_FVUNIF_COUNT; i ++)
		C3D_FVUnifDirty[type][i] = C3D_FVUnifDirty[type][i] || C3Di_FVUnifEverDirty[type][i];
	for (i = 0; i < C3D_IVUNIF_COUNT; i ++)
		C3D_IVUnifDirty[type][i] = C3D_IVUnifDirty[type][i] || C3Di_IVUnifEverDirty[type][i];
}

void C3Di_LoadShaderUniforms(shaderInstance_s* si)
{
	GPU_SHADER_TYPE type = si->dvle->type;
	if (si->boolUniformMask)
	{
		C3D_BoolUnifs[type] &= ~si->boolUniformMask;
		C3D_BoolUnifs[type] |= si->boolUniforms;
	}

	if (type == GPU_GEOMETRY_SHADER)
		C3D_BoolUnifs[type] &= ~BIT(15);
	C3D_BoolUnifsDirty[type] = true;

	if (si->intUniformMask)
	{
		int i;
		for (i = 0; i < 4; i ++)
		{
			if (si->intUniformMask & BIT(i))
			{
				C3D_IVUnif[type][i] = si->intUniforms[i];
				C3D_IVUnifDirty[type][i] = true;
			}
		}
	}
	C3Di_ShaderFVecData[type].dirty = true;
	C3Di_ShaderFVecData[type].count = si->numFloat24Uniforms;
	C3Di_ShaderFVecData[type].data = si->float24Uniforms;
}

void C3Di_ClearShaderUniforms(GPU_SHADER_TYPE type)
{
	C3Di_ShaderFVecData[type].dirty = false;
	C3Di_ShaderFVecData[type].count = 0;
	C3Di_ShaderFVecData[type].data = NULL;
}

// ---------------------------------------------------------------------------------------------
// GDX (c5submit): the diet's C3D_UpdateUniforms, plus the verify mode's state save/restore.
// ---------------------------------------------------------------------------------------------

// C3D_UpdateUniforms with the dirty runs found four flags per load (C3Dgdx_NextDirty /
// C3Dgdx_RunEnd return exactly the run boundaries of the stock byte loop) and, under
// C3DGDX_DIET_EMIT, the packets written straight into gpuCmdBuf. The packets, their order and
// every flag update are the stock function's, including stock's IVUnifEverDirty = false.
void C3Di_GdxUpdateUniforms(GPU_SHADER_TYPE type, u32 mode)
{
	int offset = type == GPU_GEOMETRY_SHADER ? (GPUREG_GSH_BOOLUNIFORM-GPUREG_VSH_BOOLUNIFORM) : 0;
	u32 emitInline = mode & C3DGDX_DIET_EMIT;
	int i = 0;

	// Update FVec uniforms that come from shader constants
	if (C3Di_ShaderFVecData[type].dirty)
	{
		while (i < C3Di_ShaderFVecData[type].count)
		{
			float24Uniform_s* u = &C3Di_ShaderFVecData[type].data[i++];
			C3Dgdx_WriteN(emitInline, C3DGDX_HDR_INC(GPUREG_VSH_FLOATUNIFORM_CONFIG+offset), (u32*)u, 4);
			C3D_FVUnifDirty[type][u->id] = false;
		}
		C3Di_ShaderFVecData[type].dirty = false;
	}

	// Update FVec uniforms, one dirty run at a time
	const u8* dirty = (const u8*)C3D_FVUnifDirty[type];
	i = C3Dgdx_NextDirty(dirty, 0, C3D_FVUNIF_COUNT);
	while (i < C3D_FVUNIF_COUNT)
	{
		int j = C3Dgdx_RunEnd(dirty, i, C3D_FVUNIF_COUNT);

		C3Dgdx_Write1(emitInline, C3DGDX_HDR(GPUREG_VSH_FLOATUNIFORM_CONFIG+offset, 0xF), 0x80000000|i);
		C3Dgdx_WriteN(emitInline, C3DGDX_HDR(GPUREG_VSH_FLOATUNIFORM_DATA+offset, 0xF), (u32*)&C3D_FVUnif[type][i], (j-i)*4);

		memset(&C3D_FVUnifDirty[type][i], false, j-i);
		memset(&C3Di_FVUnifEverDirty[type][i], true, j-i);

		i = C3Dgdx_NextDirty(dirty, j, C3D_FVUNIF_COUNT);
	}

	// Update IVec uniforms (the four flags are one aligned word)
	if (C3Dgdx_LoadFlags4((const u8*)C3D_IVUnifDirty[type], 0))
	{
		for (i = 0; i < C3D_IVUNIF_COUNT; i ++)
		{
			if (!C3D_IVUnifDirty[type][i])
			{
				continue;
			}
			C3Dgdx_Write1(emitInline, C3DGDX_HDR(GPUREG_VSH_INTUNIFORM_I0+offset+i, 0xF), C3D_IVUnif[type][i]);
			C3D_IVUnifDirty[type][i] = false;
			C3Di_IVUnifEverDirty[type][i] = false;
		}
	}

	// Update bool uniforms
	if (C3D_BoolUnifsDirty[type])
	{
		C3Dgdx_Write1(emitInline, C3DGDX_HDR(GPUREG_VSH_BOOLUNIFORM+offset, 0xF), 0x7FFF0000 | C3D_BoolUnifs[type]);
		C3D_BoolUnifsDirty[type] = false;
	}
}

void C3Di_GdxUnifSave(C3Di_GdxUnifState* s)
{
	int t;
	memcpy(s->fvDirty, C3D_FVUnifDirty, sizeof(s->fvDirty));
	memcpy(s->ivDirty, C3D_IVUnifDirty, sizeof(s->ivDirty));
	memcpy(s->boolDirty, C3D_BoolUnifsDirty, sizeof(s->boolDirty));
	memcpy(s->boolUnifs, C3D_BoolUnifs, sizeof(s->boolUnifs));
	memcpy(s->fvEverDirty, C3Di_FVUnifEverDirty, sizeof(s->fvEverDirty));
	memcpy(s->ivEverDirty, C3Di_IVUnifEverDirty, sizeof(s->ivEverDirty));
	for (t = 0; t < 2; t ++)
	{
		s->shaderFVecDirty[t] = C3Di_ShaderFVecData[t].dirty;
		s->shaderFVecCount[t] = C3Di_ShaderFVecData[t].count;
		s->shaderFVecData[t] = C3Di_ShaderFVecData[t].data;
	}
}

void C3Di_GdxUnifLoad(const C3Di_GdxUnifState* s)
{
	int t;
	memcpy(C3D_FVUnifDirty, s->fvDirty, sizeof(s->fvDirty));
	memcpy(C3D_IVUnifDirty, s->ivDirty, sizeof(s->ivDirty));
	memcpy(C3D_BoolUnifsDirty, s->boolDirty, sizeof(s->boolDirty));
	memcpy(C3D_BoolUnifs, s->boolUnifs, sizeof(s->boolUnifs));
	memcpy(C3Di_FVUnifEverDirty, s->fvEverDirty, sizeof(s->fvEverDirty));
	memcpy(C3Di_IVUnifEverDirty, s->ivEverDirty, sizeof(s->ivEverDirty));
	for (t = 0; t < 2; t ++)
	{
		C3Di_ShaderFVecData[t].dirty = s->shaderFVecDirty[t];
		C3Di_ShaderFVecData[t].count = s->shaderFVecCount[t];
		C3Di_ShaderFVecData[t].data = s->shaderFVecData[t];
	}
}
