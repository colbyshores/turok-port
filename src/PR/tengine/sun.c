// sun.cpp
//

#include "stdafx.h"
#include "sun.h"
#include "tengine.h"
#include "scaling.h"
#include "geometry.h"
#include "textload.h"
#include "tmove.h"

#include "debug.h"

#ifdef PLATFORM_PORT
#include "turok_gfx.h"      /* GBI-free HAL (S12: native sun occlusion) */
#endif

/////////////////////////////////////////////////////////////////////////////

// globals
CSun		sun;

// CSunFrameData
/////////////////////////////////////////////////////////////////////////////

void CSunFrameData__Construct(CSunFrameData *pThis)
{
	pThis->m_Visible = FALSE;
	pThis->m_VisibleZ = FALSE;
}

// called every frame when RDP is complete
void CSunFrameData__RDPComplete(CSunFrameData *pThis)
{
	unsigned short		*zValues;
	int					i, v;

	// depth data must be on own cache line
	//osSyncPrintf("depth addr:%x\n", pThis->m_DepthData);
	ASSERT(!(((DWORD)pThis->m_DepthData) & 0xf));
	osInvalDCache(pThis->m_DepthData, 2*sizeof(u64));

	// should only be called by scheduler when last RDP task is complete
	ASSERT(osGetThreadPri(NULL) == PRIORITY_SCHEDULER);

#ifdef PLATFORM_PORT
	/* S12 (GBI-free): under the native seam the depth image is never copied back to m_DepthData
	 * (CSun__ReadZDepth computes sun.m_Opacity from the region graph instead — see Sun__NativeOpacity),
	 * so the z-block below is stale garbage. Propagate visibility only and keep the computed opacity. */
	if (tgfx_native_seam(TGFX_SEAM_S12))
	{
		sun.m_Visible = pThis->m_Visible;
		return;
	}
#endif

	if (pThis->m_Visible)
	{
		zValues = (unsigned short*) pThis->m_DepthData;
		
		v = 0;
		for (i=0; i<8; i++)
		{
			if (zValues[i] > 0xfff0)
			{
				if (i == pThis->m_DepthPos)
					v += 3;	// sun pixel is weighted 3 times surrounding pixels
				else
					v++;		// surrounding pixel
			}
		}
		sun.m_Opacity = v*(1.0/10.0);
	}

	sun.m_Visible = pThis->m_Visible;
	{ extern int fprintf(void*,const char*,...); extern void*stderr; static int _m=0; if(_m++<4) fprintf(stderr,"[SUN] RDPComplete frame vis=%d opacity=%.2f\n",(int)pThis->m_Visible,(double)sun.m_Opacity); }
}

// CSun
/////////////////////////////////////////////////////////////////////////////

void CSun__Construct(CSun *pThis)
{
	pThis->m_vDir.x = -0.667424;
	pThis->m_vDir.y = 2*0.476731;
	pThis->m_vDir.z = -0.572078;
	CVector3__Normalize(&pThis->m_vDir);

	pThis->m_Visible = FALSE;
}

void CSun__SetSunDir(CSun *pThis, CVector3 *pvDir)
{
	pThis->m_vDir = *pvDir;
	
	CVector3__Normalize(&pThis->m_vDir);
}

// read sun visibility and position
void CSun__GetSunData(CSun *pThis, BOOL *pVisible, float *pX, float *pY, float *pOpacity)
{
	OSPri					ospri;

	ospri = osGetThreadPri(NULL);
	osSetThreadPri(NULL, PRIORITY_SCHEDLOCK);

	// m_Visible and m_Opacity are accessed by two threads, so they need synchronization
	*pVisible = pThis->m_Visible;
	*pOpacity = pThis->m_Opacity;

	osSetThreadPri(NULL, ospri);

	*pX = pThis->m_ScreenX;
	*pY = pThis->m_ScreenY;
}

#ifdef PLATFORM_PORT
/* ==============================================================================================
 * S12 (GBI-free) — native sun occlusion, spec §4.7 option 1.
 *
 * WHAT THE ORIGINAL DID. CSun__ReadZDepth points the RDP color image at an off-screen buffer and
 * copies an 8x1 z-block into it with a texrect; the scheduler's RDP-complete callback
 * (CSunFrameData__RDPComplete) then counts the samples still at the far value (z > 0xfff0) and
 * derives sun.m_Opacity = v/10 with the sun's own pixel weighted 3x. "Occluded" therefore means:
 * level geometry was the nearest surface at the sun's screen position.
 *
 * WHY A CPU RAY. Fast3D does not honour the color-image redirect, so the port skipped the readback
 * and hard-coded every sample to the far value (= "never occluded"): whenever the sun was in the
 * frustum the flare showed at full strength even with a cliff between the player and the sky. The
 * GBI path cannot be repaired without a real depth readback, and a one-pixel readback stalls the
 * PICA on the 3DS. A CPU ray is deterministic, backend-independent and identical on both targets.
 *
 * WHAT IT TESTS. March along the ray and compare the ray's Y against the ground plane of the region
 * the sample is standing OVER: if the ray dips below the ground surface, geometry is in front of the
 * sun. The region is carried along by hopping the populated `m_pNeighbors[]` graph (decoded by
 * CGameRegion__TakeFromROMRegion, romstruc.c:283-288) so a sample on the far side of a ridge is
 * compared against THAT ridge's height and not the player's. No CScene__NearestRegion — that is an
 * O(nRegions) scan (scene.c:4552) and a per-frame scan is exactly what made the 3DS key-cinematic
 * run in slow motion (CLAUDE.md §10), so this must not reintroduce it.
 *
 * LIMITS (stated, not hidden): it models GROUND surfaces (ridge/cliff/hill) and misses a pure
 * overhang spanning the ray with ground still below it, and it stops at SUN_RayMaxDist instead of
 * the sun's full 1000*SCALING_FACTOR distance because past that the ray is thousands of units above
 * any Turok terrain. Both fail OPEN (no occlusion), i.e. towards the old behaviour.
 * ============================================================================================ */
#define SUN_RAY_MAX_DIST 4096.0f      /* march cap, world units                        */
#define SUN_RAY_FIRST    8.0f         /* first sample distance from the eye            */
#define SUN_RAY_GROWTH   1.25f        /* geometric spacing: dense near, coarse far     */
#define SUN_RAY_STEPS    40           /* hard step budget                              */
#define SUN_RAY_HOPS     6            /* neighbour hops per sample before giving up    */

/* 3 px of a 320x240 screen at the engine's 47.5 deg vertical FOV (scaling.h
 * DEFAULT_FIELD_OF_VIEW): the angular radius of the RDP's 8x1 z-block footprint. */
#define SUN_RAY_ANGLE    0.010364f

static BOOL Sun__SampleBlocked(CGameRegion **ppRegion, CVector3 *pvSample)
{
	CGameRegion	*pRegion = *ppRegion;
	int			hop, n;

	if (!pRegion)
		return FALSE;

	/* carry the region across the sample: hop the neighbour graph until one contains the XZ point */
	for (hop = 0; hop < SUN_RAY_HOPS; hop++)
	{
		if (CGameRegion__InRegion(pRegion, pvSample->x, pvSample->z))
			break;

		for (n = 0; n < 3; n++)
		{
			CGameRegion *pNext = pRegion->m_pNeighbors[n];

			if (pNext && !PORT_REGION_BAD(pNext) && CGameRegion__InRegion(pNext, pvSample->x, pvSample->z))
			{
				pRegion = pNext;
				break;
			}
		}
		if (n == 3)
			break;                       /* left the decoded region graph — keep the last region */
	}

	*ppRegion = pRegion;

	if (PORT_REGION_BAD(pRegion))
		return FALSE;

	/* below the ground surface of the region under this sample => geometry in front of the sun */
	return (pvSample->y < CGameRegion__GetGroundHeight(pRegion, pvSample->x, pvSample->z));
}

/* TRUE when the segment pvFrom->pvTo is clear of level ground geometry. */
static BOOL Sun__RayClear(CVector3 *pvFrom, CVector3 *pvTo)
{
	CGameObjectInstance	*pPlayer = CEngineApp__GetPlayer(GetApp());
	CGameRegion			*pRegion;
	CVector3				vDelta, vSample;
	float					dist, d;
	int					steps;

	if (!pPlayer)
		return TRUE;

	pRegion = pPlayer->ah.ih.m_pCurrentRegion;
	if (!pRegion || PORT_REGION_BAD(pRegion))
		return TRUE;

	CVector3__Subtract(&vDelta, pvTo, pvFrom);
	dist = CVector3__Magnitude(&vDelta);
	if (!(dist > 0.0f))
		return TRUE;

	/* unit direction × step distance, marched out from the eye */
	CVector3__MultScaler(&vDelta, &vDelta, 1.0f / dist);

	if (dist > SUN_RAY_MAX_DIST)
		dist = SUN_RAY_MAX_DIST;

	for (d = SUN_RAY_FIRST, steps = 0; (d < dist) && (steps < SUN_RAY_STEPS); d *= SUN_RAY_GROWTH, steps++)
	{
		CVector3__MultScaler(&vSample, &vDelta, d);
		CVector3__Add(&vSample, pvFrom, &vSample);

		if (Sun__SampleBlocked(&pRegion, &vSample))
			return FALSE;
	}

	return TRUE;
}

/* Fraction of the sun's RDP footprint (9 rays, centre weighted 3x like the original 8x1 block)
 * that is clear of geometry — 1.0 = fully visible, 0.0 = fully occluded. */
static float Sun__NativeOpacity(CVector3 *pvSunPos)
{
	static const signed char	kOffset[9][2] = { {0,0}, {-1,0}, {1,0}, {0,-1}, {0,1}, {-1,-1}, {1,-1}, {-1,1}, {1,1} };
	static const int				kWeight[9]    = { 3,     1,      1,     1,      1,     1,       1,      1,      1 };
	CVector3						vEye, vDir, vRight, vAxis, vUp, vOffX, vOffY, vTarget;
	float							dist, radius;
	int								i, v;

	vEye = CEngineApp__GetEyePos(GetApp());
	CVector3__Subtract(&vDir, pvSunPos, &vEye);
	dist = CVector3__Magnitude(&vDir);
	if (!(dist > 0.0f))
		return 1.0f;
	CVector3__MultScaler(&vDir, &vDir, 1.0f / dist);

	/* any perpendicular basis — the 3x3 cluster is symmetric so its orientation does not matter */
	if (fabs(vDir.y) > 0.99f)
	{
		CVector3__Set(&vAxis, 1.0f, 0.0f, 0.0f);
	}
	else
	{
		CVector3__Set(&vAxis, 0.0f, 1.0f, 0.0f);
	}

	CVector3__Cross(&vRight, &vDir, &vAxis);
	CVector3__Normalize(&vRight);
	CVector3__Cross(&vUp, &vRight, &vDir);
	CVector3__Normalize(&vUp);

	radius = dist * SUN_RAY_ANGLE;

	v = 0;
	for (i = 0; i < 9; i++)
	{
		CVector3__MultScaler(&vOffX, &vRight, (float) kOffset[i][0] * radius);
		CVector3__MultScaler(&vOffY, &vUp,    (float) kOffset[i][1] * radius);
		CVector3__Add(&vTarget, &vOffX, &vOffY);
		CVector3__Add(&vTarget, &vTarget, pvSunPos);

		if (Sun__RayClear(&vEye, &vTarget))
			v += kWeight[i];
	}

	return (float) v * (1.0f / 11.0f);
}

/* Falsifiable self-test (TUROK_NATIVE_SUNTEST=1): a ray straight DOWN from the eye MUST hit the ground
 * the player is standing on. If the ray machinery is inert (the old always-clear behaviour) it reports
 * down=clear and FAILS, so a green result cannot be produced by a dead code path. */
static void Sun__SelfTest(CVector3 *pvEye)
{
	CVector3 vDown, vUp, vSlant;
	BOOL		bDown, bUp, bSlant;

	CVector3__Set(&vDown, pvEye->x, pvEye->y - 512.0f, pvEye->z);
	CVector3__Set(&vUp,   pvEye->x, pvEye->y + 512.0f, pvEye->z);
	/* descends 256 over 128 units of travel: below any ground a player can stand on, and it leaves the
	 * player's own region, so a green slant also exercises the neighbour hop in Sun__SampleBlocked. */
	CVector3__Set(&vSlant, pvEye->x + 128.0f, pvEye->y - 256.0f, pvEye->z + 128.0f);

	bDown  = Sun__RayClear(pvEye, &vDown);
	bUp    = Sun__RayClear(pvEye, &vUp);
	bSlant = Sun__RayClear(pvEye, &vSlant);

	{ extern int fprintf(void*,const char*,...); extern void *stderr;
	  fprintf(stderr, "[suntest] down=%s (MUST be blocked) up=%s slant=%s -> %s\n",
	          bDown ? "clear" : "blocked", bUp ? "clear" : "blocked", bSlant ? "clear" : "blocked",
	          bDown ? "FAIL (ray test is inert)" : "PASS"); }
}
#endif /* PLATFORM_PORT */

// must call every frame for CSunFrame__RDPComplete() to work properly
void CSun__ReadZDepth(CSun *pThis, Gfx **ppDLP)
{
	int					alignedX;
	unsigned short		*pSource, *pDest;
	CVector3				vOffset, vPos;
	int					x, y,
							xm3;
	CSunFrameData		*pSunFrame;

	
	pSunFrame = CEngineApp__GetSunFrameData(GetApp());

#ifdef PLATFORM_PORT
	/* S12 self-test: run once the player exists (env-gated, no effect unset). */
	if (tgfx_native_seam(TGFX_SEAM_S12) && CEngineApp__GetPlayer(GetApp()))
	{
		extern char *getenv(const char*);
		static int s_suntest = -2;

		if (s_suntest == -2)
		{
			const char *e = getenv("TUROK_NATIVE_SUNTEST");
			s_suntest = (e && *e == '1') ? 0 : 1;
		}
		if (s_suntest == 0)
		{
			s_suntest = 1;
			Sun__SelfTest(&CEngineApp__GetEyePos(GetApp()));
		}
	}
#endif

	if (		(!CTurokMovement.InSun)
			&& (!(GetApp()->m_WarpID == CREDITS_WARP_ID)) )
	{
		pSunFrame->m_Visible = FALSE;
		return;
	}
	
	// calculate visibility

#define SUN_DISTANCE		1000*SCALING_FACTOR
	CVector3__MultScaler(&vOffset, &pThis->m_vDir, SUN_DISTANCE);
	CVector3__Add(&vPos, &(CEngineApp__GetEyePos(GetApp())), &vOffset);
	
	pSunFrame->m_Visible = CViewVolume__IsOverlappingNoFarClip(&view_volume, 1, &vPos);
	{ extern int fprintf(void*,const char*,...); extern void*stderr; static int _n=0; if(_n++<4) fprintf(stderr,"[SUN] sunpos=(%.0f,%.0f,%.0f) vis=%d\n",(double)vPos.x,(double)vPos.y,(double)vPos.z,(int)pSunFrame->m_Visible); }

	if (!pSunFrame->m_Visible)
		return;

	CEngineApp__GetScreenCoordinates(GetApp(), &vPos, &pThis->m_ScreenX, &pThis->m_ScreenY);

	x = (int) pThis->m_ScreenX;
	y = (int) pThis->m_ScreenY;

	x = max(0, min(SCREEN_WD-1, x));
	y = max(0, min(SCREEN_HT-1, y));

	xm3 = max(0, x-3);

#ifdef PLATFORM_PORT
	/* S12 (GBI-free): replace the (unimplementable) z readback with the CPU ray. Nothing is emitted
	 * into the display list, so under the native seam this function is state-free apart from
	 * m_Visible / m_Opacity. */
	if (tgfx_native_seam(TGFX_SEAM_S12))
	{
		sun.m_Opacity = Sun__NativeOpacity(&vPos);
		{ extern int fprintf(void*,const char*,...); extern char *getenv(const char*); extern void *stderr;
		  if (getenv("TUROK_NATIVE_SUNLOG"))
		  {
			static int _n = 0;
			if (_n++ < 8)
				fprintf(stderr, "[sun] native opacity=%.2f sun=(%.0f,%.0f,%.0f) screen=(%.0f,%.0f)\n",
				        (double) sun.m_Opacity, (double) vPos.x, (double) vPos.y, (double) vPos.z,
				        (double) pThis->m_ScreenX, (double) pThis->m_ScreenY);
		  } }
		(void) pSource; (void) alignedX; (void) xm3; (void) x; (void) y;
		return;
	}
#endif

	alignedX = xm3 & 0xfffffffc;
	pSunFrame->m_DepthPos = x - alignedX;

	pSource = &zbuffer[alignedX + y*SCREEN_WD];
	pDest = (unsigned short*) pSunFrame->m_DepthData;

#ifdef PLATFORM_PORT
	/* PORT: the N64 reads the z-buffer back into m_DepthData by pointing the RDP color image at an
	 * OFF-SCREEN buffer (pDest) and copying an 8x1 z-block there with a texrect at N64 (0,0)-(7,0). The
	 * Fast3D port does NOT honor that color-image redirect, so the copy texrect renders to the REAL
	 * framebuffer instead — a small black rectangle at the top of the centered 4:3 band (widescreen maps
	 * N64 x=0 to ~the left edge of the 4:3 region), visible whenever the sun is in view (looking up).
	 * Skip the readback DL entirely and mark the sun UNOCCLUDED (all depth samples at the far value) so
	 * the lens-flare/glare opacity still reads fully visible when the sun is in the frustum. */
	{ int i; for (i = 0; i < 8; i++) pDest[i] = 0xffff; }
	(void) pSource;
	return;
#endif

	/* ★ P5 / TUROK_GBI_DL — the z-readback display list. This is the FIFTH conversion class: a block
	 * that is DEAD ON THE PORT ALREADY. Both port arms above return before reaching it (`tgfx_native_seam
	 * (TGFX_SEAM_S12)` is the native one; the `#ifdef PLATFORM_PORT` block below is the Fast3D one, which
	 * skips the readback because Fast3D does not honour the color-image redirect), so on PC and 3DS the
	 * gate deletes code that can never execute — its neutrality is a reachability fact, not a pixel
	 * measurement. On N64 (where TUROK_GBI_DL is 1) it is the only z-readback path and is left untouched.
	 * `CTextureLoader__InvalidateTextureCache()` stays OUTSIDE the gate: it is a cache decision, not an
	 * emit (same rule as textload.c / fx.c). */
#if TUROK_GBI_DL
	// read value from Z buffer
	gDPLoadTextureBlock(((*ppDLP)++),
							  RDP_ADDRESS(pSource), G_IM_FMT_RGBA, G_IM_SIZ_16b,
							  8, 1,		// width, height
							  0,
							  G_TX_NOMIRROR, G_TX_NOMIRROR,
							  G_TX_NOMASK, G_TX_NOMASK,
							  G_TX_NOLOD, G_TX_NOLOD);
	gDPSetTextureLUT((*ppDLP)++, G_TT_NONE);

	gDPSetTexturePersp((*ppDLP)++, G_TP_NONE);
	CGeometry__SetRenderMode(ppDLP, G_RM_NOOP__G_RM_NOOP2);
	gDPSetColorImage((*ppDLP)++, G_IM_FMT_RGBA, G_IM_SIZ_16b,
						  SCREEN_WD, RDP_ADDRESS(pDest));

	gDPPipeSync((*ppDLP)++);
	gDPSetCycleType((*ppDLP)++, G_CYC_COPY);


	// write value to CSun
	gSPTextureRectangle((*ppDLP)++,
							  0, 0,					// dest left/top (10.2)
							  7<<2, 0<<2,			// dest right/bottom (10.2)
							  0, 0, 0,				// tile, src left/top (S10.5)
							  4<<10, 1<<10);		// dsdx/dsdz (S5.10)


	gDPSetColorImage((*ppDLP)++, G_IM_FMT_RGBA, G_IM_SIZ_16b, SCREEN_WD,
		   			  RDP_ADDRESS(CEngineApp__GetFrameData(GetApp())->m_pFrameBuffer));
	gDPPipeSync((*ppDLP)++);

	gDPSetTexturePersp((*ppDLP)++, G_TP_PERSP);
#endif /* TUROK_GBI_DL */

	CTextureLoader__InvalidateTextureCache();

	// leaves in copy mode
}
