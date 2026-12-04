// map.c

#include "cppu64.h"
#include "os_internal.h"

#include "tengine.h"
#include "dlists.h"
#include "map.h"
#include "tmove.h"
#include "scaling.h"
#include "regtype.h"
#include "cartdir.h"
#ifdef PLATFORM_PORT
#include "turok_gfx.h"       /* GBI-free HAL (S11: native automap lines) */

/* Todo 9 (GBI-free): matrix/pop emits. DL=1 keeps the GBI word (the walk feeds the
 * native stack); DL=0 feeds the native stack directly at build time and each staged
 * draw snapshots its MP at stage time. Flags are the build's G_MTX_* == native flags
 * (tools/check_gbi_flags.sh). The address argument is the RAW host pointer (the feed
 * decodes the Mtx bytes now); the DL form re-wraps it in RSP_ADDRESS. */
#ifdef PLATFORM_PORT
#if TUROK_GBI_DL
#define TUROK_MATRIX(pp, a, f)      gSPMatrix((*(pp))++, RSP_ADDRESS(a), (f))
#define TUROK_POP_MATRIX(pp)        gSPPopMatrix((*(pp))++, G_MTX_MODELVIEW)
#else
#define TUROK_MATRIX(pp, a, f)      turok_native_walk_matrix_n64((int)(f), (const void *)(a))
#define TUROK_POP_MATRIX(pp)        turok_native_walk_pop()
#endif
#else
#define TUROK_MATRIX(pp, a, f)      gSPMatrix((*(pp))++, RSP_ADDRESS(a), (f))
#define TUROK_POP_MATRIX(pp)        gSPPopMatrix((*(pp))++, G_MTX_MODELVIEW)
#endif

#endif



/////////////////////////////////////////////////////////////////////////////
// Constants
/////////////////////////////////////////////////////////////////////////////
#define ENABLE_MAP			1		// Set to 1 for final game! (0 for recording demos)



/////////////////////////////////////////////////////////////////////////////
// Variables
/////////////////////////////////////////////////////////////////////////////

#if ENABLE_MAP

void SetupMapVertices();
void DoDrawMap(Gfx **ppDLP);

#define	NOMAP_CLIPX		64
#define	NOMAP_CLIPY		(NOMAP_CLIPX*SCREEN_HT/SCREEN_WD)



#ifndef KANJI
#define MAX_MAP_VTXS 512
#define MAX_VISIBLE_ENEMIES 10
#else
#define MAX_MAP_VTXS 500
#define MAX_VISIBLE_ENEMIES 8
#endif

Vtx	map_vtxs[2][MAX_MAP_VTXS];		// map
Vtx	ply_vtxs[2][3];					// player
Vtx	enm_vtxs[2][MAX_VISIBLE_ENEMIES*3];				// enemies
Vtx	cmp_vtxs[2][8];					// compass
Mtx	mtx_map;

u16	Connections[MAX_MAP_VTXS+MAX_MAP_VTXS] ;

#ifdef PLATFORM_PORT
/* ★ S11 automap (native): the map draws with the gspL3DEX line microcode. The native path accumulates
 * the SAME endpoints (one Vtx pair per segment) and stages them as ONE dynamic draw per MATRIX SCOPE
 * — the map uses two, `mMap` for the region/player/enemy lines and `mIdent` for the compass — which
 * is replayed at a NOOP marker so it lands at its DL position with the interpreter's live MVP (the
 * same transport the sky fan and the particles use; see turok_gfx.h). Segment expansion to a
 * screen-space quad happens in the backend, mirroring the interpreter's own gfx_sp_line3d. */
#define	MAP_NATIVE_MAX_VTX		(2*MAX_MAP_VTXS + 4*MAX_VISIBLE_ENEMIES + 32)
static TGfxVtxDyn	s_mapNativeV[MAP_NATIVE_MAX_VTX];
static int			s_mapNativeN;
static int			s_mapNativeOn;

/* The four emit sites below each become ONE macro call, so the GBI emit and its native
 * accumulation can never drift apart: the native arm appends the same endpoints, the GBI arm
 * is the untouched gSPVertex/gSPLine3D. On an N64 build both macros are the plain emits. */
#if TUROK_GBI_DL
#define	MAP_VTX(ppDLP, pbase, n, v0) \
	do { if (!s_mapNativeOn) { gSPVertex((*ppDLP)++, RSP_ADDRESS(pbase), (n), (v0)); } } while (0)
#define	MAP_LINE(ppDLP, pbase, a, b) \
	do { if (s_mapNativeOn) { MapNativeVert(&(pbase)[(a)]); MapNativeVert(&(pbase)[(b)]); } \
	     else { gSPLine3D((*ppDLP)++, (a), (b), 0); } } while (0)
#else
/* ★ P5 (TUROK_GBI_DL=0): the gspL3DEX emits are gone, so the native accumulation is the ONLY
 * consumer. `s_mapNativeOn` is deliberately NOT forced on: with the native seam off there is no
 * map renderer at all in this build — a named hole, exactly like fx.c's declined ribbons, rather
 * than a silent Fast3D fallback that P5 acceptance would have to keep alive. */
#define	MAP_VTX(ppDLP, pbase, n, v0) ((void)0)
#define	MAP_LINE(ppDLP, pbase, a, b) \
	do { if (s_mapNativeOn) { MapNativeVert(&(pbase)[(a)]); MapNativeVert(&(pbase)[(b)]); } } while (0)
#endif
#define	MAP_LINE_IDX(ppDLP, pbase, a, b) MAP_LINE(ppDLP, pbase, a, b)
#else
#define	MAP_VTX(ppDLP, pbase, n, v0)     gSPVertex((*ppDLP)++, RSP_ADDRESS(pbase), (n), (v0))
#define	MAP_LINE(ppDLP, pbase, a, b)     gSPLine3D((*ppDLP)++, (a), (b), 0)
#define	MAP_LINE_IDX(ppDLP, pbase, a, b) gSPLine3D((*ppDLP)++, (a), (b), 0)
#endif



#define		REVEAL_DIST			(40*SCALING_FACTOR)

#endif



void DoRevealMap(CGameRegion *pRegion)
{
#if ENABLE_MAP

	// limit recursion if we're running out of stack space
	if ( (DWORD)&pRegion < ((DWORD)main_thread_stack + MAIN_STACKSIZE/10) )
		return;

#ifdef PLATFORM_PORT
	/* M5 collision parse: skip a region whose corner pointers are NULL/stale — the m_pCorners[]->m_vCorner
	 * reads below SEGV on host (harmless low-RDRAM read on N64). Same unparsed-region class the collision
	 * guard handles; the minimap reveal recurses from the player's region, which during a cinematic can
	 * be such a region. */
	if (PORT_REGION_BAD(pRegion))
		return;
#endif

	if (!(pRegion->m_wFlags & REGFLAG_REGIONENTERED))
	{
		CScene__SetRegionFlag(&GetApp()->m_Scene,
									 CScene__GetRegionIndex(&GetApp()->m_Scene, pRegion),
									 TRUE);
	}

	pRegion->m_wFlags |= REGFLAG_REGIONENTERED | REGFLAG_RECURSE;

#ifdef PLATFORM_PORT
	/* m_vCorner is a float CVector3 in the byte-parsed corner buffer; a direct .x/.z read emits vldr
	 * (ARM11 fault on a non-4-aligned corner). Copy the three corners into aligned locals first. */
	{
	CVector3 _c0, _c1, _c2;
	turok_memcpy_unaligned(&_c0, &pRegion->m_pCorners[0]->m_vCorner, sizeof _c0);
	turok_memcpy_unaligned(&_c1, &pRegion->m_pCorners[1]->m_vCorner, sizeof _c1);
	turok_memcpy_unaligned(&_c2, &pRegion->m_pCorners[2]->m_vCorner, sizeof _c2);
	if (		((SQR(_c0.x - GetApp()->m_XPos) + SQR(_c0.z - GetApp()->m_ZPos)) < SQR(REVEAL_DIST))
			|| ((SQR(_c1.x - GetApp()->m_XPos) + SQR(_c1.z - GetApp()->m_ZPos)) < SQR(REVEAL_DIST))
			|| ((SQR(_c2.x - GetApp()->m_XPos) + SQR(_c2.z - GetApp()->m_ZPos)) < SQR(REVEAL_DIST)) )
#else
	if (		((SQR(pRegion->m_pCorners[0]->m_vCorner.x - GetApp()->m_XPos) + SQR(pRegion->m_pCorners[0]->m_vCorner.z - GetApp()->m_ZPos)) < SQR(REVEAL_DIST))
			|| ((SQR(pRegion->m_pCorners[1]->m_vCorner.x - GetApp()->m_XPos) + SQR(pRegion->m_pCorners[1]->m_vCorner.z - GetApp()->m_ZPos)) < SQR(REVEAL_DIST))
			|| ((SQR(pRegion->m_pCorners[2]->m_vCorner.x - GetApp()->m_XPos) + SQR(pRegion->m_pCorners[2]->m_vCorner.z - GetApp()->m_ZPos)) < SQR(REVEAL_DIST)) )
#endif
	{
		if (pRegion->m_pNeighbors[0])
			if (!(pRegion->m_pNeighbors[0]->m_wFlags & REGFLAG_RECURSE))
				if (!(pRegion->m_pNeighbors[0]->m_wFlags & REGFLAG_DOOR) || (pRegion->m_pNeighbors[0]->m_wFlags & REGFLAG_OPENDOOR))
					DoRevealMap(pRegion->m_pNeighbors[0]);

		if (pRegion->m_pNeighbors[1])
			if (!(pRegion->m_pNeighbors[1]->m_wFlags & REGFLAG_RECURSE))
				if (!(pRegion->m_pNeighbors[1]->m_wFlags & REGFLAG_DOOR) || (pRegion->m_pNeighbors[1]->m_wFlags & REGFLAG_OPENDOOR))
					DoRevealMap(pRegion->m_pNeighbors[1]);

		if (pRegion->m_pNeighbors[2])
			if (!(pRegion->m_pNeighbors[2]->m_wFlags & REGFLAG_RECURSE))
				if (!(pRegion->m_pNeighbors[2]->m_wFlags & REGFLAG_DOOR) || (pRegion->m_pNeighbors[2]->m_wFlags & REGFLAG_OPENDOOR))
					DoRevealMap(pRegion->m_pNeighbors[2]);
	}
#ifdef PLATFORM_PORT
	}	/* close the _c0/_c1/_c2 aligned-corner scope */
#endif
#endif
}


void ClearRecurseFlags(CGameRegion *pRegion)
{
#if ENABLE_MAP

	pRegion->m_wFlags &= ~REGFLAG_RECURSE;

	if (pRegion->m_pNeighbors[0])
		if (pRegion->m_pNeighbors[0]->m_wFlags & REGFLAG_RECURSE)
			ClearRecurseFlags(pRegion->m_pNeighbors[0]);

	if (pRegion->m_pNeighbors[1])
		if (pRegion->m_pNeighbors[1]->m_wFlags & REGFLAG_RECURSE)
			ClearRecurseFlags(pRegion->m_pNeighbors[1]);

	if (pRegion->m_pNeighbors[2])
		if (pRegion->m_pNeighbors[2]->m_wFlags & REGFLAG_RECURSE)
			ClearRecurseFlags(pRegion->m_pNeighbors[2]);

#endif
}

#define REVEAL_EVERY		5
void RevealMap()
{
#if ENABLE_MAP

	CGameObjectInstance *pPlayer;
//	OSTime	startTime;
	static int occasion = REVEAL_EVERY;

	if (--occasion)
		return;
	else
		occasion = REVEAL_EVERY;

	pPlayer = CEngineApp__GetPlayer(GetApp());
	if (!pPlayer)
		return;

	if (!pPlayer->ah.ih.m_pCurrentRegion)
		return;

#ifdef PLATFORM_PORT
	/* M5 collision parse: if the player's region has NULL/stale corner pointers, skip the minimap reveal
	 * entirely — both DoRevealMap (corners) and ClearRecurseFlags (neighbor pointers) would SEGV. */
	if (PORT_REGION_BAD(pPlayer->ah.ih.m_pCurrentRegion))
		return;
#endif

	DoRevealMap(pPlayer->ah.ih.m_pCurrentRegion);
	ClearRecurseFlags(pPlayer->ah.ih.m_pCurrentRegion);

#endif
}

void CEngineApp__SetupMap(CEngineApp *pThis)
{
#if ENABLE_MAP

  guOrtho(&mtx_map,
	  0, SCREEN_WD-1,
	  0, SCREEN_HT-1,
	  -200, 200,
	  32);		// precision scaler

  SetupMapVertices();

#endif
}

void SetupMapVertices()
{
#if ENABLE_MAP

	int e, i;


	for (e=0; e<2; e++)
	{
		for (i=0; i<MAX_MAP_VTXS; i++)
		{
			map_vtxs[e][i].v.ob[0] = 0;
			map_vtxs[e][i].v.ob[1] = 0;
			map_vtxs[e][i].v.ob[2] = 0;
			map_vtxs[e][i].v.flag = 0;
			map_vtxs[e][i].v.tc[0] = 0;
			map_vtxs[e][i].v.tc[1] = 0;
			map_vtxs[e][i].v.cn[0] = 0;
			map_vtxs[e][i].v.cn[1] = 200;
			map_vtxs[e][i].v.cn[2] = 0;
			map_vtxs[e][i].v.cn[3] = 255;
		}

		for (i=0; i<3; i++)
		{
			ply_vtxs[e][i].v.ob[0] = 0;
			ply_vtxs[e][i].v.ob[1] = 0;
			ply_vtxs[e][i].v.ob[2] = 0;
			ply_vtxs[e][i].v.flag = 0;
			ply_vtxs[e][i].v.tc[0] = 0;
			ply_vtxs[e][i].v.tc[1] = 0;
			ply_vtxs[e][i].v.cn[0] = 200;
			ply_vtxs[e][i].v.cn[1] = 200;
			ply_vtxs[e][i].v.cn[2] = 0;
			ply_vtxs[e][i].v.cn[3] = 255;
		}

		for (i=0; i<MAX_VISIBLE_ENEMIES*3; i++)
		{
			enm_vtxs[e][i].v.ob[0] = 0;
			enm_vtxs[e][i].v.ob[1] = 0;
			enm_vtxs[e][i].v.ob[2] = 0;
			enm_vtxs[e][i].v.flag = 0;
			enm_vtxs[e][i].v.tc[0] = 0;
			enm_vtxs[e][i].v.tc[1] = 0;
			enm_vtxs[e][i].v.cn[0] = 200;
			enm_vtxs[e][i].v.cn[1] = 0;
			enm_vtxs[e][i].v.cn[2] = 0;
			enm_vtxs[e][i].v.cn[3] = 255;
		}

		for (i=0; i<8; i++)
		{
			cmp_vtxs[e][i].v.ob[0] = 0;
			cmp_vtxs[e][i].v.ob[1] = 0;
			cmp_vtxs[e][i].v.ob[2] = 0;
			cmp_vtxs[e][i].v.flag = 0;
			cmp_vtxs[e][i].v.tc[0] = 0;
			cmp_vtxs[e][i].v.tc[1] = 0;
			cmp_vtxs[e][i].v.cn[0] = 200;
			cmp_vtxs[e][i].v.cn[1] = 0;
			cmp_vtxs[e][i].v.cn[2] = 200;
			cmp_vtxs[e][i].v.cn[3] = 255;
		}
	}

#endif
}



void CEngineApp__DrawMap(CEngineApp *pThis)
{
#if ENABLE_MAP

	CEngineApp__SetupSegments(pThis);

#if TUROK_GBI_DL
	/* ★ P5 (TUROK_GBI_DL=0): this prologue is pure EMIT with no decision half to preserve — the
	 * native map's material is fixed in MapNativeFlush (it names G_CC_SHADE and G_RM_AA_XLU_LINE's
	 * net effect itself, precisely because this DL is written by hand and says nothing to the
	 * geometry.c mode cache), and the render target is the backend's own frame. The PROJECTION
	 * load below is NOT part of the prologue: it is the map's MVP authority, which the native
	 * batches replay under at their NOOP markers, so it must stay (the particle.c lesson — an
	 * emit that is also an INPUT cannot be deleted). */
	gSPDisplayList(pThis->m_pDLP++, RSP_ADDRESS(rspinit_dl));
	gSPDisplayList(pThis->m_pDLP++, RDP_ADDRESS(rdpinit_dl));

	gDPSetColorImage(pThis->m_pDLP++, G_IM_FMT_RGBA, G_IM_SIZ_16b, SCREEN_WD,
		   			  RDP_ADDRESS(CEngineApp__GetFrameData(pThis)->m_pFrameBuffer));

	gDPPipeSync(pThis->m_pDLP++);

	gDPSetCycleType(pThis->m_pDLP++, G_CYC_1CYCLE);

	gDPSetRenderMode(pThis->m_pDLP++, G_RM_AA_XLU_LINE, G_RM_AA_XLU_LINE2);
	gDPSetCombineMode(pThis->m_pDLP++, G_CC_SHADE, G_CC_SHADE);
	gSPClearGeometryMode(pThis->m_pDLP++, -1);
	gSPSetGeometryMode(pThis->m_pDLP++, G_SHADE | G_SHADING_SMOOTH) ;
	gSPTexture(pThis->m_pDLP++, 0, 0, 0, 0, G_OFF);
	gSPClipRatio(pThis->m_pDLP++, FRUSTRATIO_6);
#endif

	TUROK_MATRIX(&pThis->m_pDLP, &mtx_map, G_MTX_PROJECTION | G_MTX_LOAD | G_MTX_NOPUSH);

//  	gDPSetScissor(pThis->m_pDLP++, G_SC_NON_INTERLACE, NOMAP_CLIPX, NOMAP_CLIPY-1, SCREEN_WD-NOMAP_CLIPX+1, SCREEN_HT-NOMAP_CLIPY) ;

	if (pThis->m_Scene.m_LevelInfo.m_bFlags & LEVEL_STORE_MAP)
		RevealMap();
	
	DoDrawMap(&pThis->m_pDLP);

/*
	gDPPipeSync(pThis->m_pDLP++);
	gDPSetCycleType(pThis->m_pDLP++, G_CYC_1CYCLE);
	gDPSetBlendColor(pThis->m_pDLP++, 255, 255, 255, 255);
	gDPSetPrimDepth(pThis->m_pDLP++, 0xffff, 0xffff);
	gDPSetDepthSource(pThis->m_pDLP++, G_ZS_PRIM);
	gDPSetRenderMode(pThis->m_pDLP++, G_RM_VISCVG, G_RM_VISCVG2);
	gDPFillRectangle(pThis->m_pDLP++, 0, 0, SCREEN_WD-1, SCREEN_HT-1);
*/

#endif
}

BOOL ClipLine2D(CVector3 vCorners[], CVector3 *pvA, CVector3 *pvB)
{
#if ENABLE_MAP

	int			e;
	CVector3		*pvCornerA, *pvCornerB;
	float			vNX, vNY;

	for (e=0; e<4; e++)
	{
		pvCornerA = &vCorners[e];
		pvCornerB = &vCorners[(e == 3) ? 0 : (e + 1)];

		vNX = pvCornerB->y - pvCornerA->y;
		vNY = pvCornerA->x - pvCornerB->x;

		if (		((vNX*(pvA->x - pvCornerA->x) + vNY*(pvA->z - pvCornerA->y)) > 0)
				&& ((vNX*(pvB->x - pvCornerA->x) + vNY*(pvB->z - pvCornerA->y)) > 0) )
		{
			return FALSE;
		}
	}

	return TRUE;

#endif
}


// carls smashing macro to color a piece of map
#define	COLOR_VERTEX													\
{																				\
	opac = 255 ;															\
	col = 200 ;																\
	diff = ((pvCorner->y-pApp->m_YPos)/SCALING_FACTOR) *4 ;	\
																				\
	col += diff ;															\
	if (col < 150)															\
		col = 150 ;															\
	else if (col >255)													\
		col = 255 ;															\
	if (diff > 50)															\
	{																			\
		opac -= (diff-50) ;												\
		if (opac < 75)														\
			opac = 75 ;														\
	}																			\
	else if (diff < -50)													\
	{																			\
		opac -= (50-diff) ;												\
		if (opac < 75)														\
			opac = 75 ;														\
	}																			\
																				\
	switch (pRegionSet->m_MapColor)									\
	{																			\
		case REG_MAPCOLOR_WHITE:										\
			vtxs[cVertex].v.cn[0] = col; 								\
			vtxs[cVertex].v.cn[1] = col;								\
			vtxs[cVertex].v.cn[2] = col; 								\
			break ;															\
		case REG_MAPCOLOR_GREEN:										\
			vtxs[cVertex].v.cn[0] = 0;									\
			vtxs[cVertex].v.cn[1] = col;								\
			vtxs[cVertex].v.cn[2] = 0;									\
			break ;															\
		case REG_MAPCOLOR_BLUE:											\
			vtxs[cVertex].v.cn[0] = 0;									\
			vtxs[cVertex].v.cn[1] = 0;									\
			vtxs[cVertex].v.cn[2] = col;								\
			break ;															\
		case REG_MAPCOLOR_RED:											\
			vtxs[cVertex].v.cn[0] = col;								\
			vtxs[cVertex].v.cn[1] = 0;									\
			vtxs[cVertex].v.cn[2] = 0;									\
			break ;															\
		case REG_MAPCOLOR_PINK:											\
			vtxs[cVertex].v.cn[0] = col;								\
			vtxs[cVertex].v.cn[1] = 0;									\
			vtxs[cVertex].v.cn[2] = col/2; 							\
			break ;															\
		case REG_MAPCOLOR_PURPLE:										\
			vtxs[cVertex].v.cn[0] = col;								\
			vtxs[cVertex].v.cn[1] = 0;									\
			vtxs[cVertex].v.cn[2] = col; 								\
			break ;															\
		case REG_MAPCOLOR_BROWN:										\
			vtxs[cVertex].v.cn[0] = col/2; 							\
			vtxs[cVertex].v.cn[1] = col/4; 							\
			vtxs[cVertex].v.cn[2] = 0;									\
			break ;															\
		case REG_MAPCOLOR_CYAN:											\
			vtxs[cVertex].v.cn[0] = 0;									\
			vtxs[cVertex].v.cn[1] = col;								\
			vtxs[cVertex].v.cn[2] = col;								\
			break ;															\
		case REG_MAPCOLOR_YELLOW:										\
			vtxs[cVertex].v.cn[0] = col;								\
			vtxs[cVertex].v.cn[1] = col;								\
			vtxs[cVertex].v.cn[2] = 0;									\
			break ;															\
		case REG_MAPCOLOR_ORANGE:										\
			vtxs[cVertex].v.cn[0] = col;								\
			vtxs[cVertex].v.cn[1] = col/2;							\
			vtxs[cVertex].v.cn[2] = 0;									\
			break ;															\
		case REG_MAPCOLOR_BLACK:										\
			vtxs[cVertex].v.cn[0] = 0;									\
			vtxs[cVertex].v.cn[1] = 0;									\
			vtxs[cVertex].v.cn[2] = 0;									\
			break ;															\
	}																			\
	vtxs[cVertex].v.cn[3] = opac * GetApp()->m_MapAlpha ;		\
}


#define		VIEW_DEPTH		(SQR(20*SCALING_FACTOR))

#define CLIP_LEFT		(1 << 0)
#define CLIP_TOP		(1 << 1)
#define CLIP_RIGHT	(1 << 2)
#define CLIP_BOTTOM	(1 << 3)
#ifdef PLATFORM_PORT
/* S11: append one N64 Vtx's endpoint (object-space x/z, per-vertex shade incl. the opacity in
 * cn[3]) to the pending native batch. */
static void MapNativeVert(Vtx *v)
{
	if (s_mapNativeN >= MAP_NATIVE_MAX_VTX)
		return;
	s_mapNativeV[s_mapNativeN].x = (float) v->v.ob[0];
	s_mapNativeV[s_mapNativeN].y = (float) v->v.ob[1];
	s_mapNativeV[s_mapNativeN].z = (float) v->v.ob[2];
	s_mapNativeV[s_mapNativeN].u = 0.0f;
	s_mapNativeV[s_mapNativeN].v = 0.0f;
	s_mapNativeV[s_mapNativeN].rgba[0] = v->v.cn[0];
	s_mapNativeV[s_mapNativeN].rgba[1] = v->v.cn[1];
	s_mapNativeV[s_mapNativeN].rgba[2] = v->v.cn[2];
	s_mapNativeV[s_mapNativeN].rgba[3] = v->v.cn[3];
	s_mapNativeN++;
}

/* Stage this matrix scope's segments and emit the marker that replays them (in place of the
 * gSPVertex/gSPLine3D emits, which the caller suppresses under the same flag). Un-textured,
 * alpha-blended, no depth test — the state the map's own DL head sets up. */
static void MapNativeFlush(Gfx **ppDLP)
{
	TGfxMaterial	mat;
	uint32_t		idx;

	if (s_mapNativeN >= 2)
	{
		/* G_CC_SHADE (the map's gDPSetCombineMode, CEngineApp__DrawMap): the numeric mode id from
		 * geometry.h is used directly because the map emits its DL state directly and so the
		 * geometry.c cache (current_combine_mode) says nothing about it. */
		mat.key.combine = (uint16_t) G_CC_SHADE__G_CC_SHADE;
		/* G_RM_AA_XLU_LINE = AA_EN|IM_RD|CVG_DST_CLAMP|**CVG_X_ALPHA**|ALPHA_CVG_SEL|FORCE_BL|
		 * ZMODE_OPA + (CLR_IN, A_IN, CLR_MEM, 1MA) — gbi.h:795. CVG_X_ALPHA is the TEX_EDGE bit,
		 * and the interpreter's fragment rule for it is `if (texel.a > 0.19) texel.a = 1.0; else
		 * discard;` (gfx_opengl.cpp:537). That rule is what draws the map: the lines are OPAQUE
		 * wherever the per-vertex cn[3] opacity clears 0.19 and absent below it (the fade-in
		 * snaps on rather than ramping). Using XLU_SURF_NODEPTH here blended every line by its
		 * cn[3] instead, so the map came out ~40-95% of the reference's brightness with a half-
		 * covered edge — measured as the whole of the S11 A/B residual
		 * (findings/s11-map-residual-is-missing-segments.md). The preset that says that net effect in
		 * one name is TGFX_RM_TEX_EDGE_OPAQUE_NODEPTH: the reference's 0.19 cutout, then the fragment
		 * written OPAQUE (blend off), depth off as the map's cleared G_ZBUFFER wants. Both backends
		 * realize it in the same change (tgfx_gl.c,tgfx_c3d.c) — TEX_EDGE_NODEPTH would have been the
		 * C3D arm's 0xC0 HW-foliage cutout, which DISCARDS a dim region instead of drawing it. */
		mat.key.render  = (uint16_t) TGFX_RM_TEX_EDGE_OPAQUE_NODEPTH;
		mat.key.flags   = 0;
		mat.tex         = TGFX_NULL;
		mat.prim[0] = mat.prim[1] = mat.prim[2] = mat.prim[3] = 255;
		mat.env[0] = mat.env[1] = mat.env[2] = mat.env[3] = 255;
		mat.prim_lod    = 0;
		mat.tex_scale_s = 1.0f; mat.tex_scale_t = 1.0f;
		mat.tex_q_s     = 1.0f; mat.tex_q_t     = 1.0f;

		idx = tgfx_native_stage_dyn(s_mapNativeV, s_mapNativeN, &mat, TGFX_PRIM_LINES);
		if (idx != 0)
		{
#if TUROK_GBI_DL
			gDPNoOpTag((*ppDLP)++, TGFX_NATIVE_TAG_MASK | (idx & 0xffffu));
#else
			(void) idx;
#endif
		}
	}
	s_mapNativeN = 0;
}
#endif

void DoDrawMap(Gfx **ppDLP)
{
#if ENABLE_MAP

	CGameRegion			*regions, *pRegion;
	int					cRegion,
							nBlocks,
							cBlock,
							cCorner,
							cEdge, cNextEdge;
	CIndexedSet			isCollision;
	CUnindexedSet		usRegions,
							usBlocks;
	void					*pbRegions,
							*pbBlocks;
	int					cVertex,
							nRemainingVertices,
							nLoad,
							i;
	DWORD					clip[3], *pClip;
	CVector3				*pvCorner, *pvCorner2;
#ifdef PLATFORM_PORT
	CVector3				_alignedCorner, _alignedCorner2;	/* aligned copies of byte-parsed corner-buffer vectors (ARM11 vldr) */
#endif
	Vtx					*vtxs ;
	CMtxF					mfMap, mfInvMap, mfNorth;
	static Mtx			mMap[2], mIdent[2];
	float					scaleX, scaleY;//, yrot;
	CROMRegionBlock	*blocks, *pBlock;
	CBoundsRect			clipRect;
	CEngineApp			*pApp;
	CGameObjectInstance	*pInstance, *pPlayer ;
	int					nInsts ;
	CVector3				vCorners[4], vTCorners[4];

	float					cx, cz ;
	float					opacity ;
	float					sinTheta, cosTheta;
	BOOL					addvertex, drawedge, drawWholeMap, showenemy;
	int					cConnection ;
	int					diff, col, opac ;

	CUnindexedSet			usRegionAttributes;
	CROMRegionSet			*regionSets, *pRegionSet;
	void						*pbRegionAttributes;

#ifdef PLATFORM_PORT
	s_mapNativeOn = tgfx_native_seam(TGFX_SEAM_S11) && tgfx_native_seam_supported(TGFX_SEAM_S11);
	s_mapNativeN  = 0;
#endif

	pApp = GetApp();

	if (!cache_is_valid)
		return;

	if (!pApp->m_Scene.m_pceCollision)
		return;

	vtxs = map_vtxs[even_odd];

	// get the centre position
	cx = pApp->m_XPos ;
	cz = pApp->m_ZPos ;

	// rotate the fucker so movements on x and z will be not dependant on the direction you're facing
	sinTheta = sin(pApp->m_RotY);
	cosTheta = cos(pApp->m_RotY);
	cx += (CTurokMovement.MapOffsetZ * sinTheta) - (CTurokMovement.MapOffsetX * cosTheta) ;
	cz += (CTurokMovement.MapOffsetZ * cosTheta) + (CTurokMovement.MapOffsetX * sinTheta) ;

	scaleX = 0.1;
	scaleY = 0.1;

	// Translate around player, and scale it
	cx = max(-32000, min(32000, cx));
	cz = max(-32000, min(32000, cz));
	CMtxF__Translate(mfMap, -cx, -cz, 0);

	CMtxF__PostMultScale(mfMap, scaleX, scaleY, 1);
	CMtxF__PostMultRotateZ(mfMap, pApp->m_RotY + ANGLE_DTOR(180));

	// translate to center of screen
	CMtxF__PostMultTranslate(mfMap, SCREEN_WD/2, SCREEN_HT/2, 0);

	CMtxF__Invert(mfInvMap, mfMap);

#if 1
	vCorners[0].x = 0;			vCorners[0].y = 0;			vCorners[0].z = 0;
	vCorners[1].x = SCREEN_WD;	vCorners[1].y = 0;			vCorners[1].z = 0;
	vCorners[2].x = SCREEN_WD;	vCorners[2].y = SCREEN_HT;	vCorners[2].z = 0;
	vCorners[3].x = 0;			vCorners[3].y = SCREEN_HT;	vCorners[3].z = 0;
#else
	vCorners[0].x = NOMAP_CLIPX;				vCorners[0].y = NOMAP_CLIPY; 	vCorners[0].z = 0;
	vCorners[1].x = SCREEN_WD-NOMAP_CLIPX;	vCorners[1].y = NOMAP_CLIPY;	vCorners[1].z = 0;
	vCorners[2].x = SCREEN_WD-NOMAP_CLIPX;	vCorners[2].y = SCREEN_HT-NOMAP_CLIPY;	vCorners[2].z = 0;
	vCorners[3].x = NOMAP_CLIPX;				vCorners[3].y = SCREEN_HT-NOMAP_CLIPY;	vCorners[3].z = 0;
#endif

	for (i=0; i<4; i++)
		CMtxF__VectorMult(mfInvMap, &vCorners[i], &vTCorners[i]);

	clipRect.m_MinX = clipRect.m_MaxX = vTCorners[0].x;
	clipRect.m_MinZ = clipRect.m_MaxZ = vTCorners[0].y;
	for (i=1; i<4; i++)
	{
		clipRect.m_MinX = min(clipRect.m_MinX, vTCorners[i].x);
		clipRect.m_MinZ = min(clipRect.m_MinZ, vTCorners[i].y);

		clipRect.m_MaxX = max(clipRect.m_MaxX, vTCorners[i].x);
		clipRect.m_MaxZ = max(clipRect.m_MaxZ, vTCorners[i].y);
	}

	CMtxF__ToMtx(mfMap, mMap[even_odd]);
	TUROK_MATRIX(ppDLP, &mMap[even_odd], G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);


	// use CCacheEntry__GetDataPtr() if accessing cache in higher priority thread
	CIndexedSet__ConstructFromRawData(&isCollision,
												 CCacheEntry__GetData(pApp->m_Scene.m_pceCollision),
												 FALSE);


	pbRegions = CIndexedSet__GetBlock(&isCollision, CART_COLLISION_usRegions);
	CUnindexedSet__ConstructFromRawData(&usRegions, pbRegions, FALSE);

	regions = (CGameRegion*) CUnindexedSet__GetBasePtr(&usRegions);

	pbBlocks =  CIndexedSet__GetBlock(&isCollision, CART_COLLISION_usBlockBounds);
	CUnindexedSet__ConstructFromRawData(&usBlocks, pbBlocks, FALSE);

	blocks = (CROMRegionBlock*) CUnindexedSet__GetBasePtr(&usBlocks);
	nBlocks = CUnindexedSet__GetBlockCount(&usBlocks);


	pbRegionAttributes = CIndexedSet__GetBlock(&isCollision, CART_COLLISION_usRegionAttributes);

	CUnindexedSet__ConstructFromRawData(&usRegionAttributes, pbRegionAttributes, FALSE);
	regionSets = (CROMRegionSet*) CUnindexedSet__GetBasePtr(&usRegionAttributes);


	cVertex = 0;
	cConnection = 0 ;
	//rmonPrintf("nBlocks:%d, nRegions:%d\n", nBlocks, CUnindexedSet__GetBlockCount(&usRegions));

	drawWholeMap = !(pApp->m_Scene.m_LevelInfo.m_bFlags & LEVEL_STORE_MAP);

	if (GetApp()->m_dwCheatFlags & CHEATFLAG_ALLMAP)
		drawWholeMap = TRUE ;

	// search through blocks
	cRegion = 0;
	for (cBlock=0; cBlock<nBlocks; cBlock++)
	{
		pBlock = &blocks[cBlock];

#ifdef PLATFORM_PORT
		/* m_BoundsRect floats live in the byte-parsed (CROMRegionBlock) collision buffer; reading them
		 * directly emits vldr -> ARM11 data abort on a non-4-aligned block. Copy to an aligned local. */
		{
		CBoundsRect _blockBounds;
		turok_memcpy_unaligned(&_blockBounds, &pBlock->m_BoundsRect, sizeof _blockBounds);
		if (CBoundsRect__IsOverlapping(&_blockBounds, &clipRect))
#else
		if (CBoundsRect__IsOverlapping(&pBlock->m_BoundsRect, &clipRect))
#endif
		{
			for (i=0; i<pBlock->m_nRegions; i++)
			{
				// get a pointer to current region
				pRegion = &regions[cRegion];

				pRegionSet = &regionSets[pRegion->m_nRegionSet];
				if ((pRegionSet->m_dwFlags & REGFLAG_DONTDRAWONMAP) == 0)
				{
					// check if entire triangle is clipped
					for (cCorner=0; cCorner<3; cCorner++)
					{
						pvCorner = &pRegion->m_pCorners[cCorner]->m_vCorner;
#ifdef PLATFORM_PORT
						/* m_vCorner is a float CVector3 in the byte-parsed corner buffer; reading
						 * .x/.y/.z directly emits vldr (ARM11 fault on a non-4-aligned corner). Copy
						 * into an aligned local once and use it for every component read below. */
						turok_memcpy_unaligned(&_alignedCorner, pvCorner, sizeof _alignedCorner);
						pvCorner = &_alignedCorner;
#endif
						pClip = &clip[cCorner];

						if (pvCorner->x < clipRect.m_MinX)
							*pClip = CLIP_LEFT;
						else if (pvCorner->x >= clipRect.m_MaxX)
							*pClip = CLIP_RIGHT;
						else
							*pClip = 0;

						if (pvCorner->z < clipRect.m_MinZ)
							*pClip |= CLIP_BOTTOM;
						else if (pvCorner->z >= clipRect.m_MaxZ)
							*pClip |= CLIP_TOP;
					}

 					// if not completly clipped
					if (!(clip[0] & clip[1] & clip[2]))
					{
#if 0
#if 0
						// make visible if in clipping region
						if ( ((cx - pApp->m_XPos) < 1.0) && ((cz - pApp->m_ZPos) < 1.0))
							pRegion->m_wFlags |= REGFLAG_REGIONENTERED ;
#else
						// check if already visible, or should become visible
						if (!(pRegion->m_wFlags & REGFLAG_REGIONENTERED))
						{
							for (cEdge=0; cEdge<3; cEdge++)
							{
								pvCorner = &pRegion->m_pCorners[cEdge]->m_vCorner;
								dx = pApp->m_XPos - pvCorner->x ;
								dz = pApp->m_ZPos - pvCorner->z ;
								dx = SQR(dx) + SQR(dz) ;
								if (dx < VIEW_DEPTH)
								{
									pRegion->m_wFlags |= REGFLAG_REGIONENTERED ;
									CScene__SetRegionFlag(&GetApp()->m_Scene, cRegion, TRUE) ;
									break ;
								}
							}
						}
#endif
#endif
						if (drawWholeMap || (pRegion->m_wFlags & REGFLAG_REGIONENTERED))
						{
							// check each edge
							for (cEdge=0; cEdge<3; cEdge++)
							{
								drawedge = FALSE ;
								// if this edge has no neighbor, or is different from its neighbor
								if (!pRegion->m_pNeighbors[cEdge])
									drawedge = TRUE ;
								else if (pRegion->m_nRegionSet < pRegion->m_pNeighbors[cEdge]->m_nRegionSet)
									drawedge = TRUE ;

								//else if (pRegion->m_pNeighbors[cEdge]->m_wFlags & REGFLAG_CLIFF)
								//	drawedge = TRUE ;


								if (drawedge)
								{
									cNextEdge = (cEdge == 2) ? 0 : (cEdge + 1);

									// if edge is not completely clipped
									if (!(clip[cEdge] & clip[cNextEdge]))
									{
										pvCorner = &pRegion->m_pCorners[cEdge]->m_vCorner;
										pvCorner2 = &pRegion->m_pCorners[cNextEdge]->m_vCorner;
#ifdef PLATFORM_PORT
										/* aligned copies of the two byte-parsed corner-buffer vectors
										 * so every float read below (incl. inside ClipLine2D and the
										 * COLOR_VERTEX macro) hits a 4-aligned local, not the buffer. */
										turok_memcpy_unaligned(&_alignedCorner,  pvCorner,  sizeof _alignedCorner);
										turok_memcpy_unaligned(&_alignedCorner2, pvCorner2, sizeof _alignedCorner2);
										pvCorner  = &_alignedCorner;
										pvCorner2 = &_alignedCorner2;
#endif


										// exact clip
										if (ClipLine2D(vTCorners, pvCorner, pvCorner2))
										{

											//---------------------------------- point 1
											//ASSERT(fabs(pvCorner->x) < 32767);
											//ASSERT(fabs(pvCorner->z) < 32767);

											addvertex = TRUE ;

											// check if connecting to previous vertex
								  			if ((cVertex !=0) &&
								  				 (vtxs[cVertex-1].v.ob[0] == (short)pvCorner->x) &&
								  				 (vtxs[cVertex-1].v.ob[1] == (short)pvCorner->z))
								  			{
								  					addvertex = FALSE ;
								  			}

											if (addvertex)
								  			{
												Connections[cConnection++] = cVertex ;
												vtxs[cVertex].v.ob[0] = (short) pvCorner->x;
												vtxs[cVertex].v.ob[1] = (short) pvCorner->z;

												COLOR_VERTEX ;
												cVertex++;
											}
											else
												Connections[cConnection++] = cVertex-1 ;

											//---------------------------------- point 2
											//ASSERT(fabs(pvCorner2->x) < 32767);
											//ASSERT(fabs(pvCorner2->z) < 32767);
											Connections[cConnection++] = cVertex ;
											vtxs[cVertex].v.ob[0] = (short) pvCorner2->x;
											vtxs[cVertex].v.ob[1] = (short) pvCorner2->z;

											COLOR_VERTEX ;
											cVertex++;

											if (cVertex >= (MAX_MAP_VTXS-1))
												goto map_finished_adding_vertices;
										}
									}
								}
							}
						}
					}
				}

				cRegion++;
			}
		}
		else
		{
			cRegion += pBlock->m_nRegions;
		}
#ifdef PLATFORM_PORT
		}	/* close the _blockBounds scope opened above */
#endif
	}
	ASSERT(cRegion == CUnindexedSet__GetBlockCount(&usRegions));

map_finished_adding_vertices:

	opacity = 255 * GetApp()->m_MapAlpha ;

	// draw all the added regions
	nRemainingVertices = cVertex;
	cVertex = 0;
	i = 0 ;
	while (nRemainingVertices > 1)
	{
		nLoad = min(VERTEX_CACHE_SIZE, nRemainingVertices);
		MAP_VTX(ppDLP, &vtxs[cVertex], nLoad, 0);

//rmonPrintf("loaded %d, from %d\n", nLoad, cVertex) ;

		// go through the lines until trying to draw out of loaded vertices range
		//while ((Connections[i]-cVertex < (nLoad-1)) && (i < (cConnection-1)))
		while ((Connections[i+1]-cVertex < nLoad) && (i < (cConnection-1)))
		{
			ASSERT(Connections[i]-cVertex >=0) ;
			ASSERT(Connections[i]-cVertex < nLoad) ;

//rmonPrintf("connecting %d to %d\n", Connections[i]-cVertex, Connections[i+1]-cVertex) ;
			MAP_LINE_IDX(ppDLP, &vtxs[cVertex], Connections[i]-cVertex, Connections[i+1]-cVertex);

 			i += 2 ;
		}

		if (Connections[i+1]-cVertex == nLoad)
		{
			nLoad-- ;
	  	}

		nRemainingVertices -= nLoad;
		cVertex += nLoad;
	}


	// draw the player
	vtxs = ply_vtxs[even_odd];

#define XOFFSET	25
#define YOFFSET	40

	vtxs[0].v.ob[0] = pApp->m_XPos - (YOFFSET * sinTheta);
	vtxs[0].v.ob[1] = pApp->m_ZPos - (YOFFSET * cosTheta);

	vtxs[1].v.ob[0] = pApp->m_XPos + (XOFFSET * cosTheta) + (YOFFSET * sinTheta);
	vtxs[1].v.ob[1] = pApp->m_ZPos - (XOFFSET * sinTheta) + (YOFFSET * cosTheta);

	vtxs[2].v.ob[0] = pApp->m_XPos - (XOFFSET * cosTheta) + (YOFFSET * sinTheta);
	vtxs[2].v.ob[1] = pApp->m_ZPos + (XOFFSET * sinTheta) + (YOFFSET * cosTheta);

	vtxs[0].v.cn[3] = opacity ;
	vtxs[1].v.cn[3] = opacity ;
	vtxs[2].v.cn[3] = opacity ;

	MAP_VTX(ppDLP, vtxs, 3, 0);
	MAP_LINE(ppDLP, vtxs, 0, 1);
	MAP_LINE(ppDLP, vtxs, 0, 2);


	// draw animated instances
	vtxs = enm_vtxs[even_odd];
	cVertex = 0 ;
	nInsts = pApp->m_Scene.m_nActiveAnimInstances;

	pPlayer = CEngineApp__GetPlayer(pApp) ;

	for (i=1; i<nInsts; i++)
	{
		pInstance = GetApp()->m_Scene.m_pActiveAnimInstances[i];

		//rmonPrintf("flag:%d\n", AI_GetEA(pInstance)->m_dwTypeFlags2 & AI_TYPE2_DONTDRAWONMAP) ;

		showenemy = FALSE ;


//		if ((GetApp()->m_dwCheatFlags & CHEATFLAG_SHOWALLENEMIES) &&
//			(!CGameObjectInstance__IsDevice(pInstance)))
//			showenemy = TRUE ;

//		else
		if ((CAnimInstanceHdr__CastYeThyRay(&pPlayer->ah, &pInstance->ah.ih)) &&
			(!CGameObjectInstance__IsDevice(pInstance)) &&
			(!(AI_GetEA(pInstance)->m_dwTypeFlags2 & AI_TYPE2_DONTDRAWONMAP)))
			showenemy = TRUE ;

		// don't show interactive animations
		if ((showenemy) && (AI_GetDyn(pInstance)->m_dwStatusFlags & AI_INTERACTIVEANIMATION))
			showenemy = FALSE ;

		// if enemy is dead, don't show it
		if ((showenemy) && (AI_GetDyn(pInstance)->m_Health <=0))
			showenemy = FALSE ;

		if (showenemy)
		{
			sinTheta = sin(pInstance->m_RotY);
			cosTheta = cos(pInstance->m_RotY);
			
			vtxs[(cVertex*3)+0].v.ob[0] = pInstance->ah.ih.m_vPos.x - (YOFFSET * sinTheta);
			vtxs[(cVertex*3)+0].v.ob[1] = pInstance->ah.ih.m_vPos.z - (YOFFSET * cosTheta);

			vtxs[(cVertex*3)+1].v.ob[0] = pInstance->ah.ih.m_vPos.x + (XOFFSET * cosTheta) + (YOFFSET * sinTheta);
			vtxs[(cVertex*3)+1].v.ob[1] = pInstance->ah.ih.m_vPos.z - (XOFFSET * sinTheta) + (YOFFSET * cosTheta);

			vtxs[(cVertex*3)+2].v.ob[0] = pInstance->ah.ih.m_vPos.x - (XOFFSET * cosTheta) + (YOFFSET * sinTheta);
			vtxs[(cVertex*3)+2].v.ob[1] = pInstance->ah.ih.m_vPos.z + (XOFFSET * sinTheta) + (YOFFSET * cosTheta);


			opacity = 255 ;
			diff = ((pInstance->ah.ih.m_vPos.y-pApp->m_YPos)/SCALING_FACTOR) *4 ;
			if (diff > 50)
			{
				opacity -= (diff-50) ;
				if (opacity < 75)
					opacity = 75 ;
			}
			else if (diff < -50)
			{
				opacity -= (50-diff) ;
				if (opacity < 75)
					opacity = 75 ;
			}
			vtxs[(cVertex*3)+0].v.cn[3] = opacity * GetApp()->m_MapAlpha ;
			vtxs[(cVertex*3)+1].v.cn[3] = opacity * GetApp()->m_MapAlpha ;
			vtxs[(cVertex*3)+2].v.cn[3] = opacity * GetApp()->m_MapAlpha ;

			MAP_VTX(ppDLP, &vtxs[cVertex*3], 3, 0);
			MAP_LINE(ppDLP, &vtxs[cVertex*3], 0, 1);
			MAP_LINE(ppDLP, &vtxs[cVertex*3], 0, 2);

			cVertex++ ;
			if (cVertex == MAX_VISIBLE_ENEMIES)
				break ;
		}
	}

	// draw a compass
#define	CW		15
#define	CH		15
	vtxs = cmp_vtxs[even_odd];

	CMtxF__Scale(mfNorth, .5, .5, 1);
	CMtxF__PostMultTranslate(mfNorth, SCREEN_WD/2, 32, 0);

#ifdef PLATFORM_PORT
	/* the matrix scope changes here: replay the mMap batch (region edges + player + enemy
	 * markers) while mMap is still the live modelview */
	MapNativeFlush(ppDLP);
#endif
	CMtxF__ToMtx(mfNorth, mIdent[even_odd]);
	TUROK_MATRIX(ppDLP, &mIdent[even_odd], G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);


	// arrow head
	vtxs[0].v.ob[0] = CW*sin(pApp->m_RotY) ;
	vtxs[0].v.ob[1] = -CH*cos(pApp->m_RotY) ;
	vtxs[1].v.ob[0] = vtxs[0].v.ob[0] - (40 * sin(-pApp->m_RotY)) ;
	vtxs[1].v.ob[1] = vtxs[0].v.ob[1] - (40 * cos(-pApp->m_RotY)) ;
	vtxs[2].v.ob[0] = vtxs[1].v.ob[0] + (15 * sin(-pApp->m_RotY-.4));
	vtxs[2].v.ob[1] = vtxs[1].v.ob[1] + (15 * cos(-pApp->m_RotY-.4));
	vtxs[3].v.ob[0] = vtxs[1].v.ob[0] + (15 * sin(-pApp->m_RotY+.4));
	vtxs[3].v.ob[1] = vtxs[1].v.ob[1] + (15 * cos(-pApp->m_RotY+.4));

	// N
	vtxs[4].v.ob[0] = -CW/2 ;
	vtxs[4].v.ob[1] = -CH/2 ;
	vtxs[5].v.ob[0] = vtxs[4].v.ob[0] ;
	vtxs[5].v.ob[1] = vtxs[4].v.ob[1] +CH;
	vtxs[6].v.ob[0] = vtxs[5].v.ob[0] +CW; 
	vtxs[6].v.ob[1] = vtxs[5].v.ob[1] -CH;
	vtxs[7].v.ob[0] = vtxs[6].v.ob[0] ;
	vtxs[7].v.ob[1] = vtxs[6].v.ob[1] +CH;

	vtxs[0].v.cn[3] = opacity ;
	vtxs[1].v.cn[3] = opacity ;
	vtxs[2].v.cn[3] = opacity ;
	vtxs[3].v.cn[3] = opacity ;
	vtxs[4].v.cn[3] = opacity ;
	vtxs[5].v.cn[3] = opacity ;
	vtxs[6].v.cn[3] = opacity ;
	vtxs[7].v.cn[3] = opacity ;

	MAP_VTX(ppDLP, vtxs, 8, 0);
	MAP_LINE(ppDLP, vtxs, 0, 1);
	MAP_LINE(ppDLP, vtxs, 1, 2);
	MAP_LINE(ppDLP, vtxs, 1, 3);

	MAP_LINE(ppDLP, vtxs, 4, 5);
	MAP_LINE(ppDLP, vtxs, 5, 6);
	MAP_LINE(ppDLP, vtxs, 6, 7);

#ifdef PLATFORM_PORT
	/* end of the mIdent (compass) scope */
	MapNativeFlush(ppDLP);
#endif






	CUnindexedSet__Destruct(&usRegions);
	CUnindexedSet__Destruct(&usBlocks);
	CUnindexedSet__Destruct(&usRegionAttributes);
	CIndexedSet__Destruct(&isCollision);


	CEngineApp__DrawWarp(GetApp());
	CEngineApp__DrawDeath(GetApp());
	CEngineApp__DrawFade(GetApp()) ;

#endif
}


BOOL CEngineApp__DrawingMap(CEngineApp *pThis)
{
	return (pThis->m_MapMode && (pThis->m_Mode == MODE_GAME) && cache_is_valid);
}


// non drawing version, for walking through map and having it reveal iteslf
void CEngineApp__RevealMap(CEngineApp *pThis)
{
	RevealMap();
}

/*
void CEngineApp__RevealAllMap(CEngineApp *pThis)
{
	CGameRegion			*regions, *pRegion;
	int					cRegion,
							nBlocks,
							cBlock,
							i ;
	CIndexedSet			isCollision;
	CUnindexedSet		usRegions,
							usBlocks;
	void					*pbRegions,
							*pbBlocks;
	CROMRegionBlock	*blocks, *pBlock;


	if (!cache_is_valid)
		return ;


	// use CCacheEntry__GetDataPtr() if accessing cache in higher priority thread
	CIndexedSet__ConstructFromRawData(&isCollision,
												 CCacheEntry__GetData(pThis->m_Scene.m_pceCollision),
												 FALSE);


	pbRegions = CIndexedSet__GetBlock(&isCollision, CART_COLLISION_usRegions);
	CUnindexedSet__ConstructFromRawData(&usRegions, pbRegions, FALSE);

	regions = (CGameRegion*) CUnindexedSet__GetBasePtr(&usRegions);

	pbBlocks =  CIndexedSet__GetBlock(&isCollision, CART_COLLISION_usBlockBounds);
	CUnindexedSet__ConstructFromRawData(&usBlocks, pbBlocks, FALSE);

	blocks = (CROMRegionBlock*) CUnindexedSet__GetBasePtr(&usBlocks);
	nBlocks = CUnindexedSet__GetBlockCount(&usBlocks);

	// search through blocks
	cRegion = 0;
	for (cBlock=0; cBlock<nBlocks; cBlock++)
	{
		pBlock = &blocks[cBlock];

		for (i=0; i<pBlock->m_nRegions; i++)
		{
			// get a pointer to current region
			pRegion = &regions[cRegion];

			pRegion->m_wFlags |= REGFLAG_REGIONENTERED ;
			CScene__SetRegionFlag(&pThis->m_Scene, cRegion, TRUE) ;

			cRegion++;
		}
	}
}
*/


