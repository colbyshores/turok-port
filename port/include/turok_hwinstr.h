/* turok_hwinstr.h - sub-bucket instrumentation call-site macros (PERF item 1, INSTR).
 *
 * EVERYTHING here compiles to nothing unless the hardware soak harness is on:
 *     PLATFORM_3DS && TUROK_HW_HARNESS        (per-draw brackets additionally need TUROK_HW_FINE)
 * Release builds never define TUROK_HW_HARNESS (Makefile.3ds refuses it), so this header adds no
 * code and no symbols to a shipped binary.
 *
 * The hook DEFINITIONS (accumulators, counters, the all-frame ring, the [hwtime] line) are NOT in
 * this tree: they live in the harness overlay's port/src/sys_3ds.c. This file only declares them,
 * so a harness build against a tree without the overlay fails at link time, not silently.
 *
 * Deliberately has no <3ds.h> include (libultra u32 clash in game TUs): ticks come from
 * plat3dsTick() (svcGetSystemTick, 268.111856 MHz). All math is on u64 tick deltas; nothing here
 * divides or touches floating point.
 *
 * Buckets are INCLUSIVE wall time between the two tick reads. They can nest (LoadTexture inside
 * the HUD draw, BlockReceived inside LoadTexture or the sim), so do not sum them blindly.
 */
#ifndef TUROK_HWINSTR_H
#define TUROK_HWINSTR_H

#if defined(PLATFORM_3DS) && defined(TUROK_HW_HARNESS)

#ifdef __cplusplus
extern "C" {
#endif
unsigned long long plat3dsTick(void);
void plat3dsHwAcc(int bucket, unsigned long long dt);   /* bucket += dt ticks (frame-local) */
void plat3dsHwCnt(int counter, unsigned n);             /* counter += n (frame-local)        */
void plat3dsHwMarkTail(void);                           /* turokGfxEndFrame() has returned    */
/* Per-block cart event (item 11 stage 0). Open/Close bracket one CCartCache__BlockReceived (they nest:
 * a requester's block-received callback can request and complete another block synchronously). */
void plat3dsHwBlkOpen(unsigned rlen);                   /* compressed block length                     */
void plat3dsHwBlkDesc(const char *desc);                /* requester description; first call sets type */
void plat3dsHwBlkPhase(int phase, unsigned long long dt); /* 0 = pfnDecompress, 1 = pfnBlockReceived   */
void plat3dsHwBlkUnpack(unsigned dlen, unsigned long long dt); /* pure CMP_DecompressData, decompressed size */
void plat3dsHwBlkClose(void);
#ifdef __cplusplus
}
#endif

enum {                      /* tick accumulators */
    HWB_CAP,                /* stage-time state capture (turok_native_capture_state + mp get)  [FINE]  */
    HWB_MAT,                /* c3d_native_stage_mat                                            [FINE]  */
    HWB_VBO,                /* gfx_citro3d_native_queue (VBO memcpy + cmd record)              [FINE]  */
    HWB_APPLY,              /* tgfx_c3d_apply_native_draw (replay-time plan+uniforms, per eye) [FINE]  */
    HWB_DCALL,              /* C3D_DrawArrays (summed over eyes and ranges)                    [FINE]  */
    HWB_EYEL,               /* left / main eye block of gfx_citro3d_end_frame                          */
    HWB_EYER,               /* right eye block (0 in mono)                                             */
    HWB_PACE,               /* time inside port_sleep_ns in the present-path fps cap                   */
    HWB_LTEX,               /* CTextureLoader__LoadTexture                                             */
    HWB_HUD,                /* COnScreen__Draw                                                         */
    HWB_ENV,                /* CScene__DrawEnvironment                                                 */
    HWB_AI,                 /* CGameObjectInstance__DoAI (all call sites)                              */
    HWB_ADV,                /* CGameObjectInstance__Advance (all call sites)                           */
    HWB_BLK,                /* CCartCache__BlockReceived (outermost event only, so nesting is not double-counted) */
    HWB_UNPACK,             /* CMP_DecompressData: the pure RNC unpack, wherever it is called from           */
    HWB_COUNT
};
enum {                      /* per-frame counters */
    HWC_DRAWS,              /* native draws queued (world + dyn)                                       */
    HWC_DYN,                /* of which dynamic (c3d_dyn_submit)                                       */
    HWC_VERTS,              /* vertices copied into the streaming VBO                                  */
    HWC_MATS,              /* s_nat_mat_count at frame reset (distinct materials this frame)           */
    HWC_BEHIND,             /* s_near_skip at frame reset (meshes dropped wholly behind the eye)       */
    HWC_STEREO,             /* 1 if the end_frame replayed both eyes                                   */
    HWC_BLKN,               /* BlockReceived calls                                                     */
    HWC_ON16MISS,           /* HUD 16-bit block texture creates (on16_tex_full registry misses)        */
    HWC_COUNT
};

#define HWI_BEGIN(v)        unsigned long long v = plat3dsTick();
#define HWI_END(b, v)       plat3dsHwAcc((b), plat3dsTick() - (v))
#define HWI_CNT(c, n)       plat3dsHwCnt((c), (unsigned)(n))
#define HWI_TAIL()          plat3dsHwMarkTail()
#define HWI_BLK_OPEN(rlen)  plat3dsHwBlkOpen((unsigned)(rlen))
#define HWI_BLK_DESC(d)     plat3dsHwBlkDesc(d)
#define HWI_BLK_PHASE(p, v) plat3dsHwBlkPhase((p), plat3dsTick() - (v))
#define HWI_BLK_UNPACK(n, v) plat3dsHwBlkUnpack((unsigned)(n), plat3dsTick() - (v))
#define HWI_BLK_CLOSE()     plat3dsHwBlkClose()
#ifdef TUROK_HW_FINE
#define HWF_BEGIN(v)        unsigned long long v = plat3dsTick();
#define HWF_END(b, v)       plat3dsHwAcc((b), plat3dsTick() - (v))
#else
#define HWF_BEGIN(v)
#define HWF_END(b, v)
#endif

#else /* not a harness build: everything vanishes */

#define HWI_BEGIN(v)
#define HWI_END(b, v)
#define HWI_CNT(c, n)
#define HWI_TAIL()
#define HWI_BLK_OPEN(rlen)
#define HWI_BLK_DESC(d)
#define HWI_BLK_PHASE(p, v)
#define HWI_BLK_UNPACK(n, v)
#define HWI_BLK_CLOSE()
#define HWF_BEGIN(v)
#define HWF_END(b, v)

#endif
#endif
