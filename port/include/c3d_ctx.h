/* c3d_ctx.h -- the native encoder's view of the vendored citro3d's context (plan item 37 DIRECT-CMD).
 *
 * A native draw writes its own PICA command words (port/src/tgfx_c3d.c, tgfx_c3d_native_draw_arrays).
 * citro3d stays the one record of GPU state: the encoder reads what citro3d's setters stored and
 * clears the dirty bits it has served, exactly as C3Di_UpdateContext would, so a later citro3d draw
 * finds its context as if citro3d had emitted those words itself.
 *
 * C3D_Context is private to the library (lib/citro3d/source/internal.h) and the library is built
 * with the toolchain's short enums while the game is built with -fno-short-enums, so the game cannot
 * include that header: the struct would be laid out differently. port/src/c3d_ctx_3ds.c is compiled
 * with the library's flags (Makefile.3ds) and exports addresses instead. It also asserts every
 * C3DCTX_F_* value below against the library's C3DiF_* at compile time.
 *
 * This depends on the vendored version exactly like the eye-list replay does
 * (lib/citro3d/PROVENANCE.md, "What depends on this exact version"). */
#ifndef C3D_CTX_H
#define C3D_CTX_H

#include <3ds.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bits of C3D_Context.flags (internal.h C3DiF_*). */
enum {
    C3DCTX_F_DRAWUSED = 1u << 1,    /* a draw was emitted since the last flush: C3Di_SplitFrame and a
                                       render-target switch flush the framebuffer caches when it is set */
};

typedef struct {
    u32 *flags;                     /* C3D_Context.flags */
} C3dCtx;

extern const C3dCtx g_c3d_ctx;

#ifdef __cplusplus
}
#endif

#endif /* C3D_CTX_H */
