/* turok_hwinstr.h - hardware-harness profiling markers.
 *
 * Contract: in every build except a hardware-harness build (PLATFORM_3DS && TUROK_HW_HARNESS) each
 * marker is a no-op that generates no code: release objects are byte-identical with or without the
 * marker lines (tools/verify_identical.sh). Master never defines TUROK_HW_HARNESS and
 * `make -f Makefile.3ds release` refuses it. The hook definitions are NOT in this tree: they live in
 * the hw-soak harness overlay (port/src/hw_harness.c), so a harness build without the overlay fails
 * at link time instead of measuring nothing.
 *
 * Call sites hold one marker per line and no other harness code; tools/check_hwi_sites.sh enforces
 * this (TUROK_HW_HARNESS and the hook names appear only in this header).
 *
 *   HWI_ZONE_BEGIN(z); ... HWI_ZONE_END(z);   inclusive wall time of a region (zones nest LIFO;
 *                                             every exit of the region needs its END)
 *   HWI_COUNT(c, n);                          add n to a per-frame value
 *   HWI_MARK(m, p);                           a point in the frame, with a context pointer or 0
 *
 * Zones from HWZ_FINE_FIRST on are per-draw; they also need TUROK_HW_FINE, so a coarse harness
 * build pays nothing for them.
 */
#ifndef TUROK_HWINSTR_H
#define TUROK_HWINSTR_H

enum {
    HWZ_sim, HWZ_simB, HWZ_simT, HWZ_simC, HWZ_simG, HWZ_simR, HWZ_simM,
    HWZ_stage, HWZ_capture, HWZ_drawp, HWZ_draws, HWZ_texr, HWZ_texd, HWZ_texdec,
    HWZ_ltex, HWZ_hud, HWZ_env, HWZ_ai, HWZ_adv,
    HWZ_blk, HWZ_blkdec, HWZ_blkrecv, HWZ_unpack, HWZ_pace, HWZ_eyeL, HWZ_eyeR,
    HWZ_FINE_FIRST,
    HWZ_mat = HWZ_FINE_FIRST, HWZ_vbo, HWZ_apply, HWZ_dcall,
    HWZ_COUNT
};
enum { HWC_draws, HWC_dyn, HWC_verts, HWC_mats, HWC_behind, HWC_stereo, HWC_blkrlen, HWC_unpackbytes, HWC_on16miss, HWC_COUNT };
enum { HWM_update, HWM_gfx, HWM_present, HWM_end, HWM_tail, HWM_frame, HWM_campos, HWM_blkdesc, HWM_audio, HWM_COUNT };

#if defined(PLATFORM_3DS) && defined(TUROK_HW_HARNESS)

#ifdef __cplusplus
extern "C" {
#endif
void plat3dsHwZoneBegin(int zone);
void plat3dsHwZoneEnd(int zone);
void plat3dsHwCount(int counter, unsigned n);
void plat3dsHwMark(int mark, const void *context);
#ifdef __cplusplus
}
#endif

#ifdef TUROK_HW_FINE
#define HWI_ZONE_ON(z)      1
#else
#define HWI_ZONE_ON(z)      ((z) < HWZ_FINE_FIRST)
#endif
#define HWI_ZONE_BEGIN(z)   (HWI_ZONE_ON(HWZ_##z) ? plat3dsHwZoneBegin(HWZ_##z) : (void)0)
#define HWI_ZONE_END(z)     (HWI_ZONE_ON(HWZ_##z) ? plat3dsHwZoneEnd(HWZ_##z) : (void)0)
#define HWI_COUNT(c, n)     plat3dsHwCount(HWC_##c, (unsigned)(n))
#define HWI_MARK(m, p)      plat3dsHwMark(HWM_##m, (const void *)(p))

#else /* not a harness build: the names are still checked, nothing is generated */

#define HWI_ZONE_BEGIN(z)   ((void)HWZ_##z)
#define HWI_ZONE_END(z)     ((void)HWZ_##z)
#define HWI_COUNT(c, n)     ((void)HWC_##c)
#define HWI_MARK(m, p)      ((void)HWM_##m)

#endif
#endif
