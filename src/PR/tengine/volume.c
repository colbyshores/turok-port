// volume.c
//

#include "stdafx.h"
#include "volume.h"
#include "tengine.h"

#include "debug.h"

// CPlane
/////////////////////////////////////////////////////////////////////////////

void CPlane__BuildFromVectors(CPlane *pThis, CVector3 *pvA, CVector3 *pvB, CVector3 *pvC)
{
	CVector3 vAB, vBC;

	ASSERT(pvA && pvB && pvC);

	pThis->m_vPoint = *pvA;

	CVector3__Subtract(&vAB, pvB, pvA);
	CVector3__Subtract(&vBC, pvC, pvB);

	CVector3__Cross(&pThis->m_vNormal, &vAB, &vBC);
}

BOOL CPlane__Inside(CPlane *pThis, CVector3 *pvPoint)
{
	CVector3		vDelta;

	CVector3__Subtract(&vDelta, pvPoint, &pThis->m_vPoint);

	return (CVector3__Dot(&pThis->m_vNormal, &vDelta) >= 0);
}

float CPlane__Intersect(CPlane *pThis, CVector3 *pvA, CVector3 *pvB)
{
	CVector3		vDelta, vPointDelta;
	float			normalDotDelta, normalDotPointDelta;

	CVector3__Subtract(&vDelta, pvB, pvA);
	
	normalDotDelta = CVector3__Dot(&pThis->m_vNormal, &vDelta);

	if (normalDotDelta == 0)
		return 1;

	CVector3__Subtract(&vPointDelta, &pThis->m_vPoint,  pvA);
	normalDotPointDelta = CVector3__Dot(&pThis->m_vNormal, &vPointDelta);

	return normalDotPointDelta/normalDotDelta;
}

// CViewVolume
/////////////////////////////////////////////////////////////////////////////

void CViewVolume__BuildFromVectors(CViewVolume *pThis,
											  CVector3 *pvEye,
											  CVector3 *pvUpLeft,
											  CVector3 *pvUpRight,
											  CVector3 *pvLowLeft,
											  CVector3 *pvLowRight)
{
	// far plane
	CPlane__BuildFromVectors(&pThis->m_Planes[0], pvUpLeft, pvUpRight, pvLowRight);

	// near plane
	pThis->m_Planes[1].m_vNormal.x = -pThis->m_Planes[0].m_vNormal.x;
	pThis->m_Planes[1].m_vNormal.y = -pThis->m_Planes[0].m_vNormal.y;
	pThis->m_Planes[1].m_vNormal.z = -pThis->m_Planes[0].m_vNormal.z;
	pThis->m_Planes[1].m_vPoint = *pvEye;

	// left plane
	CPlane__BuildFromVectors(&pThis->m_Planes[2], pvEye, pvUpLeft, pvLowLeft);

	// right plane
	CPlane__BuildFromVectors(&pThis->m_Planes[3], pvEye, pvLowRight, pvUpRight);

	// top plane
	CPlane__BuildFromVectors(&pThis->m_Planes[4], pvEye, pvUpRight, pvUpLeft);

	// bottom plane
	CPlane__BuildFromVectors(&pThis->m_Planes[5], pvEye, pvLowLeft, pvLowRight);
}

BOOL CViewVolume__Inside(CViewVolume *pThis, CVector3 *pvPoint)
{
	int			p;

	ASSERT(pvPoint);
	
	for (p=0; p<6; p++)
		if (!CPlane__Inside(&pThis->m_Planes[p], pvPoint))
			return FALSE;

	return TRUE;
}

BOOL CViewVolume__IsOverlapping(CViewVolume *pThis, int nPts, CVector3 V[])
{
	int		cPlane, cPoint;
	CPlane	*pPlane;
	BOOL		anyInside;

	for (cPlane=0; cPlane<6; cPlane++)
	{
		pPlane = &pThis->m_Planes[cPlane];

		anyInside = FALSE;
		for (cPoint=0; cPoint<nPts; cPoint++)
		{
			if (CPlane__Inside(pPlane, &V[cPoint]))
			{
				anyInside = TRUE;
				break;
			}
		}

		if (!anyInside)
			return FALSE;
	}

	return TRUE;
}

BOOL CViewVolume__IsOverlappingNoFarClip(CViewVolume *pThis, int nPts, CVector3 V[])
{
	int		cPlane, cPoint;
	CPlane	*pPlane;
	BOOL		anyInside;

	for (cPlane=1; cPlane<6; cPlane++)
	{
		pPlane = &pThis->m_Planes[cPlane];

		anyInside = FALSE;
		for (cPoint=0; cPoint<nPts; cPoint++)
		{
			if (CPlane__Inside(pPlane, &V[cPoint]))
			{
				anyInside = TRUE;
				break;
			}
		}

		if (!anyInside)
			return FALSE;
	}

	return TRUE;
}

#ifdef PLATFORM_PORT
/* Coordinate limit for CViewVolume__IsOverlappingBoxCorner, 2^100: below it V - P rounds to a finite
 * value for any finite plane point P (the excess over FLT_MAX stays under half an ulp of FLT_MAX). */
#define VOLUME_BOX_LIMIT	0x1p100f

/* CViewVolume__IsOverlapping over the 8 corners of an axis-aligned box, decided with one corner per
 * plane; -1 when the box is outside the range the argument below covers.
 *
 * CPlane__Inside computes n.(V - P) >= 0 from correctly rounded subtracts, multiplies and adds (VFP
 * single precision, or x87 extended), and rounding is monotone, so each term n.x*(V.x - P.x) is
 * non-decreasing in V.x where n.x > 0, non-increasing where n.x < 0 and equal for every corner where n.x
 * is zero or the subtract is infinite, and so is the sum. The corner that takes m_vMax on the axes whose
 * normal component has a clear sign bit and m_vMin on the others has, on every axis, the largest term of
 * the 8 corners or a NaN term that makes every corner's sum NaN or -inf; it is inside exactly when some
 * corner is. The planes are ANDed, so testing that corner per plane gives the 8-corner result.
 * A corner found inside is one of the 8, so a plane passes on it unconditionally. A plane fails only
 * through the argument, which needs m_vMin <= m_vMax on each axis and a finite V - P: for a box with a
 * NaN, an inverted axis or a coordinate beyond VOLUME_BOX_LIMIT the function returns -1 instead, and the
 * caller takes the 8-corner test. */
static int CViewVolume__IsOverlappingBoxCorner(CViewVolume *pThis, CROMBounds *pBounds)
{
	union { float f; unsigned int u; }	nx, ny, nz;
	CVector3	*pvMin = &pBounds->m_vMin,
				*pvMax = &pBounds->m_vMax,
				vCorner;
	CPlane	*pPlane;
	int		cPlane;

	for (cPlane=0; cPlane<6; cPlane++)
	{
		pPlane = &pThis->m_Planes[cPlane];

		nx.f = pPlane->m_vNormal.x;
		ny.f = pPlane->m_vNormal.y;
		nz.f = pPlane->m_vNormal.z;
		vCorner.x = (nx.u >> 31) ? pvMin->x : pvMax->x;
		vCorner.y = (ny.u >> 31) ? pvMin->y : pvMax->y;
		vCorner.z = (nz.u >> 31) ? pvMin->z : pvMax->z;

		if (!CPlane__Inside(pPlane, &vCorner))
		{
			if (pvMin->x >= -VOLUME_BOX_LIMIT && pvMin->x <= pvMax->x && pvMax->x <= VOLUME_BOX_LIMIT
					&& pvMin->y >= -VOLUME_BOX_LIMIT && pvMin->y <= pvMax->y && pvMax->y <= VOLUME_BOX_LIMIT
					&& pvMin->z >= -VOLUME_BOX_LIMIT && pvMin->z <= pvMax->z && pvMax->z <= VOLUME_BOX_LIMIT)
				return FALSE;
			return -1;
		}
	}

	return TRUE;
}
#endif

BOOL CViewVolume__IsOverlappingBounds(CViewVolume *pThis, CROMBounds *pBounds)
{
	CVector3		vCorners[8];

#ifdef PLATFORM_PORT
	int			result;

	result = CViewVolume__IsOverlappingBoxCorner(pThis, pBounds);
	if (result >= 0)
		return result;
#endif

   vCorners[0].x = pBounds->m_vMin.x;
	vCorners[0].y = pBounds->m_vMin.y;
	vCorners[0].z = pBounds->m_vMin.z;

   vCorners[1].x = pBounds->m_vMax.x;
	vCorners[1].y = pBounds->m_vMin.y;
	vCorners[1].z = pBounds->m_vMin.z;

	vCorners[2].x = pBounds->m_vMax.x;
	vCorners[2].y = pBounds->m_vMin.y;
	vCorners[2].z = pBounds->m_vMax.z;

   vCorners[3].x = pBounds->m_vMin.x;
	vCorners[3].y = pBounds->m_vMin.y;
	vCorners[3].z = pBounds->m_vMax.z;

   vCorners[4].x = pBounds->m_vMin.x;
	vCorners[4].y = pBounds->m_vMax.y;
	vCorners[4].z = pBounds->m_vMin.z;

	vCorners[5].x = pBounds->m_vMax.x;
	vCorners[5].y = pBounds->m_vMax.y;
	vCorners[5].z = pBounds->m_vMin.z;

   vCorners[6].x = pBounds->m_vMax.x;
	vCorners[6].y = pBounds->m_vMax.y;
	vCorners[6].z = pBounds->m_vMax.z;

	vCorners[7].x = pBounds->m_vMin.x;
	vCorners[7].y = pBounds->m_vMax.y;
	vCorners[7].z = pBounds->m_vMax.z;

	return CViewVolume__IsOverlapping(pThis, 8, vCorners);
}

