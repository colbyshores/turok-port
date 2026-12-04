/*
 * tgfx_frame.c — DL=0 (native-only) frame glue for PC, replacing gfx_pc.cpp's
 * frame-open/present half. The interpreter half of gfx_pc is dead in a native
 * build (the game emits no display list and turokGfxRun never walks one), so a
 * native-only PC link drops gfx_pc/gfx_cc entirely and takes its frame
 * lifecycle from here: window/rendering API init, the per-frame target bind +
 * clear + native frame-clear wash, and the present. DL=1 builds and the 3DS
 * keep gfx_pc (this TU is empty there).
 */
#include "turok_port.h"

#if !TUROK_GBI_DL && defined(PLATFORM_3DS)
/* 3DS: gfx_pc stays linked as frame/backend glue (its rasteriser is compiled
 * out and its walker is never called with a game DL), so the frame-open is
 * still its frame-open block, run over an empty terminated list. */
#include <PR/mbi.h>
#include <PR/gbi.h>
#include "gfx_api.h"
void tgfx_native_frame_open(void)
{
    static Gfx s_empty_dl[1];
    static int s_empty_init;
    if (!s_empty_init) { Gfx *p = s_empty_dl; gSPEndDisplayList(p++); s_empty_init = 1; }
    gfx_run(s_empty_dl);
}
#endif

#if !TUROK_GBI_DL && !defined(PLATFORM_3DS)

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <PR/mbi.h>
#include <PR/gbi.h>          /* Gfx (gfx_api.h's gfx_run prototype needs it) */
#include "gfx_api.h"
#include "turok_gfx.h"
#include "turok_statetrace.h"

extern int   g_turok_internal_w, g_turok_internal_h;   /* config.c */
extern float g_turok_aspect;                           /* published for camera.c */

struct GfxDimensions gfx_current_window_dimensions;
struct GfxDimensions gfx_current_dimensions;
struct XYWidthHeight gfx_current_game_window_viewport;
struct XYWidthHeight gfx_current_native_viewport;
float    gfx_current_native_aspect = 320.0f / 240.0f;
uint32_t gfx_msaa_level = 1;
bool     gfx_framebuffers_enabled = false;
bool     gfx_detail_textures_enabled = false;

static int32_t s_window_pos_x, s_window_pos_y;
static struct GfxWindowManagerAPI *s_wapi;
static struct GfxRenderingAPI     *s_rapi;
static int s_using_internal_res;
static int s_frame_open_done;

void gfx_init(const struct GfxInitSettings *settings)
{
    s_wapi = settings->wapi;
    s_rapi = settings->rapi;
    s_wapi->init(&settings->window_settings);
    s_rapi->init();
    s_rapi->update_framebuffer_parameters(0, settings->window_settings.width,
                                          settings->window_settings.height, 1, false, true, true, true);
    gfx_current_dimensions.internal_mul = 1;
    gfx_current_game_window_viewport.width  = gfx_current_dimensions.width  = settings->window_settings.width;
    gfx_current_game_window_viewport.height = gfx_current_dimensions.height = settings->window_settings.height;
    gfx_current_native_viewport.x = 0;
    gfx_current_native_viewport.y = 0;
    gfx_current_native_viewport.width  = 320;
    gfx_current_native_viewport.height = 240;
    gfx_current_native_aspect = 320.0f / 240.0f;
    gfx_current_dimensions.aspect_ratio =
        (float) gfx_current_dimensions.width / (float) gfx_current_dimensions.height;
    gfx_current_window_dimensions.aspect_ratio = gfx_current_dimensions.aspect_ratio;
}

void gfx_destroy(void) { }

struct GfxRenderingAPI *gfx_get_current_rendering_api(void) { return s_rapi; }

void gfx_start_frame(void)
{
    tgfx_statetrace_frame_advance();
    s_wapi->handle_events();
    s_wapi->get_dimensions(&gfx_current_window_dimensions.width, &gfx_current_window_dimensions.height,
                           &s_window_pos_x, &s_window_pos_y);
    if (gfx_current_window_dimensions.height == 0) gfx_current_window_dimensions.height = 1;
    gfx_current_window_dimensions.aspect_ratio =
        (float) gfx_current_window_dimensions.width / (float) gfx_current_window_dimensions.height;
    gfx_current_dimensions = gfx_current_window_dimensions;
    if (gfx_current_dimensions.aspect_ratio > 0.1f) g_turok_aspect = gfx_current_dimensions.aspect_ratio;
    s_using_internal_res = (g_turok_internal_w > 0 && g_turok_internal_h > 0 &&
        ((uint32_t) g_turok_internal_w  != gfx_current_window_dimensions.width ||
         (uint32_t) g_turok_internal_h != gfx_current_window_dimensions.height));
    if (s_using_internal_res) {
        gfx_current_dimensions.width  = (uint32_t) g_turok_internal_w;
        gfx_current_dimensions.height = (uint32_t) g_turok_internal_h;
        gfx_current_dimensions.aspect_ratio = (float) g_turok_internal_w / (float) g_turok_internal_h;
        g_turok_aspect = gfx_current_dimensions.aspect_ratio;
    }
    s_frame_open_done = 0;
}

/* The frame-open act gfx_run used to perform (target bind + clear + the native
 * frame-clear wash), called from turokGfxRun in place of any display-list walk. */
void tgfx_native_frame_open(void)
{
    int first = !s_frame_open_done;
    if (first) {
        /* The window manager's frame begin (binds/creates the render target on
         * headless backends); gfx_run used to call it before the walk. */
        if (!s_wapi->start_frame()) return;
        s_rapi->update_framebuffer_parameters(0, gfx_current_window_dimensions.width,
                                              gfx_current_window_dimensions.height, 1, false, true, true,
                                              true);
        s_rapi->start_frame();
    }
    if (s_using_internal_res) {
        s_rapi->internal_res_bind(gfx_current_dimensions.width, gfx_current_dimensions.height);
    } else {
        s_rapi->start_draw_to_framebuffer(0, (float) gfx_current_dimensions.height / 240.0f);
    }
    s_rapi->clear_framebuffer(first ? true : false, true);
    if (first) tgfx_frame_clear_apply((int) gfx_current_dimensions.width, (int) gfx_current_dimensions.height);
    s_frame_open_done = 1;
}

void gfx_end_frame(void)
{
    if (s_using_internal_res && s_rapi->internal_res_present) {
        int win_w = (int) gfx_current_window_dimensions.width;
        int win_h = (int) gfx_current_window_dimensions.height;
        float internal_aspect = gfx_current_dimensions.aspect_ratio;
        float window_aspect = win_h > 0 ? (float) win_w / (float) win_h : internal_aspect;
        int dst_w, dst_h, dst_x, dst_y;
        if (internal_aspect > window_aspect) {
            dst_w = win_w; dst_h = (int) (win_w / internal_aspect + 0.5f);
            dst_x = 0;     dst_y = (win_h - dst_h) / 2;
        } else {
            dst_h = win_h; dst_w = (int) (win_h * internal_aspect + 0.5f);
            dst_y = 0;     dst_x = (win_w - dst_w) / 2;
        }
        { uint32_t screen_fb = s_wapi->get_screen_framebuffer ? s_wapi->get_screen_framebuffer() : 0;
          s_rapi->internal_res_present(screen_fb, dst_x, dst_y, dst_w, dst_h); }
    }
    s_rapi->end_frame();
    s_wapi->swap_buffers_begin();
    s_wapi->swap_buffers_end();
    s_rapi->finish_render();
}

/* Viewport/scissor conversion (was gfx_pc.cpp's, via its shared adjust):
 * game space is 320x240, scaled to the current dimensions, Y flipped. */
static void tgfx_adjust_rect(int *x, int *y, int *w, int *h)
{
    float rx = (float) gfx_current_dimensions.width / 320.0f;
    float ry = (float) gfx_current_dimensions.height / 240.0f;
    int x1 = (int) ((*x) * rx); if ((*x) * rx > x1) x1 = (int) ((*x) * rx);
    int y1 = (int) ((240.0f - *y) * ry);
    int x2 = (int) (((*x) + (*w)) * rx + 0.999f);
    int y2 = (int) ((240.0f - *y + *h) * ry + 0.999f);
    *x = x1; *y = y1; *w = x2 - x1; *h = y2 - y1;
    (void) x1;
}
void turok_gfx_viewport_rect(const short vscale[4], const short vtrans[4], int out[4])
{
    float width = 2.0f * vscale[0] / 4.0f;
    float height = 2.0f * vscale[1] / 4.0f;
    out[0] = (int) ((vtrans[0] / 4.0f) - width / 2.0f);
    out[1] = (int) ((vtrans[1] / 4.0f) + height / 2.0f);
    out[2] = (int) width; out[3] = (int) height;
    tgfx_adjust_rect(&out[0], &out[1], &out[2], &out[3]);
}
void turok_gfx_scissor_rect(int ulx, int uly, int lrx, int lry, int out[4])
{
    out[0] = ulx; out[1] = lry; out[2] = lrx - ulx; out[3] = lry - uly;
    tgfx_adjust_rect(&out[0], &out[1], &out[2], &out[3]);
}

/* gfx_opengl's per-draw probe globals (defined by the interpreter in DL=1
 * builds; inert zeroes here — no interpreter state exists to probe). */
unsigned long long g_gbiflush_cc, g_gbiflush_cm;
unsigned int g_gbiflush_rm, g_gbiflush_fl, g_gbiflush_prim, g_gbiflush_env;
unsigned int g_gbiflush_cyc;
unsigned int g_gbiflush_texbytes, g_gbiflush_texdims, g_gbiflush_texfmt;
unsigned long g_gbiflush_texaddr;
unsigned int g_gbiflush_fogcol;
int g_gbiflush_fogmul, g_gbiflush_fogoff, g_gbiflush_geomfog;
int g_gbiflush_fogmn, g_gbiflush_fogmx;
float g_gbiflush_uvmn_s, g_gbiflush_uvmx_s, g_gbiflush_uvmn_t, g_gbiflush_uvmx_t;
int g_gbiflush_sc_s, g_gbiflush_sc_t, g_gbiflush_shifts, g_gbiflush_shiftt;
unsigned int g_gbiflush_uls, g_gbiflush_ult;
int g_gbiflush_Umn, g_gbiflush_Umx, g_gbiflush_Vmn, g_gbiflush_Vmx;
int g_gbiflush_uvlist_n;
float g_gbiflush_uvlist[48];
size_t g_turok_tris;

/* No display list exists in a native build; turokGfxRun calls
 * tgfx_native_frame_open() + the staged replay instead. Kept for the API. */
void gfx_run(Gfx *commands) { (void) commands; }

/* Fast3D texture-cache / framebuffer seam stubs: the native texture cache is
 * the HAL's own (tgfx_tex_*), and native draws own their targets. */
void gfx_set_mipmap_filter(enum MipmapFilteringMode mode) { (void) mode; }
void gfx_texture_cache_clear(void) { }
void gfx_texture_cache_delete(const uint8_t *orig_addr) { (void) orig_addr; }
void gfx_texture_cache_delete_range(const uint8_t *start, const uint8_t *end) { (void) start; (void) end; }
void gfx_set_framebuffer(int fb, float noise_scale) { (void) fb; (void) noise_scale; }
void gfx_copy_framebuffer(int fb_dst, int fb_src, int left, int top, int use_back)
{ (void) fb_dst; (void) fb_src; (void) left; (void) top; (void) use_back; }

#endif /* !TUROK_GBI_DL && !PLATFORM_3DS */
