/* c3d_ctx_3ds.c -- addresses inside the vendored citro3d's private context, for the native encoder
 * (port/include/c3d_ctx.h, plan item 37 DIRECT-CMD).
 *
 * Compiled with the LIBRARY's flags, not the game's (Makefile.3ds, the rule beside the library's):
 * C3D_Context holds enum fields and the library uses the toolchain's short enums, so only a
 * translation unit built that way sees the struct as the library lays it out. Nothing here emits a
 * GPU command or changes citro3d state. */
#if defined(__3DS__)

#include "internal.h"       /* lib/citro3d/source: C3D_Context, C3DiF_* */
#include "c3d_ctx.h"

extern C3D_Context __C3D_Context;   /* lib/citro3d/source/base.c */

_Static_assert(C3DCTX_F_DRAWUSED == C3DiF_DrawUsed, "c3d_ctx.h flag values follow lib/citro3d/source/internal.h");

const C3dCtx g_c3d_ctx = {
    .flags = &__C3D_Context.flags,
};

#endif /* __3DS__ */
