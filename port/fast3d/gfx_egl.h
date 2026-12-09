/* gfx_egl.h -- headless hardware-GL window-manager backend (EGL surfaceless + an FBO render
 * target), the fast counterpart to the software-OSMesa backend. */
#ifndef GFX_EGL_H
#define GFX_EGL_H

#include "gfx_window_manager_api.h"

#ifdef __cplusplus
extern "C" {
#endif

extern struct GfxWindowManagerAPI gfx_egl_wm;

/* read the FBO back and write a top-down RGBA8 PNG; returns 0 on success */
int gfx_egl_save_png(const char *path);

/* TUROK_CAPTURE_DEPTH=<path>: dump the FBO's depth buffer as raw float32, for comparing depth
 * directly rather than through a colour-space proxy. File: "TDPT" magic, int32 w, int32 h, then
 * h*w float32 rows bottom-up (glReadPixels order), in host byte order. */
int gfx_egl_save_depth(const char *path);

#ifdef __cplusplus
}
#endif

#endif
