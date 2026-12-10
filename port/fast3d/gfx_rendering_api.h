#ifndef GFX_RENDERING_API_H
#define GFX_RENDERING_API_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

// The rendering API is the frame half of a backend: tgfx_frame.c is its only caller. Draws go
// through the native HAL (turok_gfx.h), never through this table.
struct GfxRenderingAPI {
    void (*init)(void);
    void (*start_frame)(void);
    void (*end_frame)(void);
    void (*finish_render)(void);
    void (*update_framebuffer_parameters)(int fb_id, uint32_t width, uint32_t height, uint32_t msaa_level,
                                          bool opengl_invert_y, bool render_target, bool has_depth_buffer,
                                          bool can_extract_depth);
    bool (*start_draw_to_framebuffer)(int fb_id, float noise_scale);
    void (*clear_framebuffer)(bool clear_color, bool clear_depth);
    // PC-only INTERNAL RESOLUTION pair (NULL on 3DS): turok.cfg's resolution row picked a non-native
    // size while fullscreen (gfx_sdl2.cpp refresh_internal_resolution()). Fullscreen never mode-switches
    // the display, so the chosen size is realized as a render-target scale: a self-contained GL object
    // pair, independent of update_framebuffer_parameters.
    //   internal_res_bind: ensure (create/resize as needed) and BIND the dedicated internal
    //   render target for this frame's draws, at exactly width x height.
    void (*internal_res_bind)(uint32_t width, uint32_t height);
    //   internal_res_present: scale+letterbox the internal target onto the real screen at the
    //   given dest rect (the caller has already computed an aspect-preserving fit) — clears the
    //   screen to black first, which becomes the letterbox bars. screen_fb is the GL framebuffer
    //   OBJECT id the CALLER's window-manager backend treats as "the real screen"
    //   (GfxWindowManagerAPI::get_screen_framebuffer) — NOT always literal GL id 0: a surfaceless
    //   EGL context has no default framebuffer 0 at all and renders into its own FBO instead.
    void (*internal_res_present)(uint32_t screen_fb, int dst_x, int dst_y, int dst_width, int dst_height);
};

#endif
