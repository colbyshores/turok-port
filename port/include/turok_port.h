/* turok_port.h — port-wide compatibility shim.
 *
 * Force-included into every tengine translation unit via `-include`. It restores the few
 * N64/IDO-era assumptions the original source was written against so the game C compiles on a
 * modern toolchain WITHOUT editing the game files. Keep it tiny and codegen-neutral; anything
 * bigger belongs in a proper port/ source file.
 *
 * ── THREE-TARGET RULE ──────────────────────────────────────────────────────────────────────
 * This header is force-included on ALL THREE builds: PC (PLATFORM_PORT), 3DS (PLATFORM_PORT +
 * PLATFORM_3DS), and the original N64 build (NEITHER define; force-included from
 * src/PR/tengine/makefile). So it is split in two:
 *   - UNCONDITIONAL block: the symbols the game source references WITHOUT a PLATFORM gate
 *     (the turok_align.h accessors, TUROK_TRACE). These MUST resolve on every target, or the
 *     N64 build breaks. turok_align.h emits native reads off-port; TUROK_TRACE is a no-op.
 *   - `#ifdef PLATFORM_PORT` block: host-only shims used ONLY inside #ifdef PLATFORM_PORT in
 *     the game source (the qsort rename, the fmodf prototype, turok_wrap_pi), so the N64 build
 *     never references them and they stay out of its way.
 * Net: with neither define set this header introduces ZERO behavioural change vs the stock
 * N64 source (accessors == direct reads, TUROK_TRACE == nothing).
 *
 * See ../../CLAUDE.md for the porting strategy and milestone roadmap.
 */
#ifndef _TUROK_PORT_H
#define _TUROK_PORT_H

/* ── UNCONDITIONAL (PC + 3DS + N64) ─────────────────────────────────────────────────────────
 * Unaligned-access accessors (turok_rd_u16/s16/u32/s32/f32, turok_memcpy_unaligned). On
 * PLATFORM_PORT they route every float/struct read of a byte-parsed asset buffer through an
 * integer load into an aligned local (ARM-safe, codegen-neutral on x86). On the N64 build they
 * compile to plain native reads (aligned, big-endian native). The game source uses these
 * UNGATED, so they must be defined on every target. See turok_align.h. */
#include "turok_align.h"

/* ── TUROK_GBI_DL — the GBI-removal build flag, now retired ───────────────────────────
 * The GBI is gone from the game path: the flag is pinned 0 on every target (below),
 * the =1 branches have been stripped from the tree, and the Fast3D interpreter
 * (port/fast3d/gfx_pc.cpp + gfx_cc.cpp) is deleted. The game stages its draws
 * directly into the native ordered command stream; there are no display lists.
 *
 * `tools/gbi_census.sh` remains as the mechanical guard: it asserts ZERO GBI
 * commands in the preprocessed game TUs. `tools/gbi_sites.py` names any line
 * that would reintroduce one. See docs/gbi-free/HANDOFF-GBI-FREE-CONTINUATION.md
 * for the removal record. */
/* Pinned 0 on every target: the =1 interpreter (port/fast3d/gfx_pc.cpp +
 * gfx_cc.cpp) was deleted, so no =1 build can link anywhere. The game never
 * emits a display list; the native ordered command stream is the renderer. */
#define TUROK_GBI_DL 0

/* 3DS hang/crash trace: TUROK_TRACE("...") writes one line to sdmc:/3ds/turok/boot.log (when
 * `debug 1` in turok.cfg). The game source uses it UNGATED (e.g. the teleporter/warp chain), so
 * it must be DEFINED on every target — the real call on 3DS, a no-op on PC and N64. */
#ifdef PLATFORM_3DS
extern void plat3dsBootLog(const char *);
extern void plat3dsHeapProbe(const char *tag);
extern unsigned int plat3dsHeapLargestFree(void);
#define TUROK_TRACE(s) plat3dsBootLog(s)
/* Bug B: the camera warp zoom, published to the Citro3D backend (gfx_citro3d buildTransform
 * applies it in clip space instead of the N64 oversized viewport the PICA can't render). */
extern float g_turok_warp_zoom;
#else
#define TUROK_TRACE(s) ((void)0)
#endif

#ifdef PLATFORM_PORT
/* ── PORT-ONLY (PC + 3DS) host shims ─────────────────────────────────────────────────────────
 * Referenced ONLY inside #ifdef PLATFORM_PORT in the game source, so the N64 build never needs
 * them. */

/* GBI-free native-renderer HAL (Stage 3+, branch experimental/gbi-free). The game source feeds
 * the HAL transform/texture/draw seams from inside #ifdef PLATFORM_PORT blocks; the HAL header is
 * C-clean and introduces no game-visible types. Inert while g_turok_native == 0 (Fast3D only). */
#include "turok_gfx.h"

/* GBI-free S4: the Fast3D interpreter's OWN N64 viewport/scissor -> backend clip-rect conversion
 * (defined in port/fast3d/gfx_pc.cpp), so the game-fed HAL clip rect is never a second
 * implementation that can drift from what the interpreter applies. */
extern void turok_gfx_viewport_rect(const short vscale[4], const short vtrans[4], int out[4]);
extern void turok_gfx_scissor_rect(int ulx, int uly, int lrx, int lry, int out[4]);

/* Symbol collision with libc: the game defines its own 5-arg qsort(base,num,wid,comp,SWAP),
 * which interposes (as an executable global) on libc's 4-arg qsort that OSMesa/Mesa call
 * internally — Mesa then invokes the missing `swap` arg as a function pointer (garbage/NULL)
 * and crashes. Rename the game's version so libc keeps its own qsort. (On N64 there is no libc
 * qsort collision, so the rename is intentionally NOT applied there.) */
#define qsort turok_qsort

/* NULL-as-integer note:
 * The IDO N64 toolchain expanded NULL to integer 0, which tengine relied on in a few flag-field
 * initialisers (`NULL | SOME_FLAG`) and switch labels (`case NULL:`). Modern <stddef.h> makes
 * NULL `((void*)0)`, illegal there. A force-include can't fix it (libultra's <stddef.h>
 * re-#defines NULL *after* this header), so those ~10 sites were edited in place to literal `0`
 * (trex.c, campaign.c, loadsave.c, pause.c) — see CLAUDE.md. Those edits are N64-faithful
 * (NULL == 0 on N64), so they don't need a gate. */

/* Single-precision math prototype: the game's math headers declare the DOUBLE variants
 * (sin/cos/sqrt…) but not the float ones, so a bare `fmodf()` is implicitly declared as
 * `int fmodf()` — wrong ABI, garbage result. The port uses fmodf for O(1) angle wrapping in
 * graphu64.c / boss.c / tmove.c (all #ifdef PLATFORM_PORT); declare it with the correct
 * signature. (Matches <math.h>, so a TU that also includes <math.h> sees a compatible decl.) */
extern float fmodf(float, float);

/* SIMGATE: 1 on frames that advance the game LOGIC, 0 on render-only frames (fps above the logic tick
 * rate). Owned by port/src/os_shim.c; one value for the whole frame, set when the main loop starts it. The game simulation (input, attract playback,
 * player update, AI, animation advance, events, pools, particles, RNG) runs only when it is set, so
 * the game plays the same at any fps/tick ratio, as the N64 did with one logic step per present.
 * Rendering and render interpolation still run on every present. */
extern int g_turok_logic_tick;

/* O(1) angle wrap to [-PI, PI) — replaces the spin-prone `while (a > PI) a -= 2PI;` loops in the
 * port's render-interpolation paths (tengine.c/romstruc.c). A garbage/uninitialised prev- or
 * cur-angle makes the delta huge and a raw while-loop spins ~1e17 times = a freeze with no crash
 * dump. fmodf is O(1) for any magnitude; NaN -> 0. */
static __inline__ float turok_wrap_pi(float a) {
    a = fmodf(a, 6.28318531f);
    if (a >  3.14159265f) a -= 6.28318531f;
    else if (a < -3.14159265f) a += 6.28318531f;
    if (a != a) a = 0.0f;
    return a;
}

#endif /* PLATFORM_PORT */
#endif /* _TUROK_PORT_H */
