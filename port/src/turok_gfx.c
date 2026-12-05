/* turok_gfx.c — C-linkage bridge: port video seam -> Fast3D (gfx_pc).
 *
 * gfx_pc.cpp exposes gfx_init/gfx_run/gfx_start_frame/gfx_end_frame as extern "C",
 * so this C TU binds to them directly. For the PC ground-truth build we drive the
 * OSMesa window-manager + the OpenGL rendering API (headless, frame-capturable).
 *
 * The seam (see os_shim.c):
 *   - osSpTaskLoad(M_GFXTASK)  -> turokGfxRun(task->data_ptr)   [interpret the display list]
 *   - osViSwapBuffer()         -> turokGfxEndFrame()+present, then turokGfxStartFrame() for next
 * See ../../CLAUDE.md M2.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <PR/mbi.h>          /* _SHIFTL (gbi.h's macros need it) */
#include <PR/gbi.h>          /* Gfx */
#include "gfx_api.h"         /* GfxInitSettings + gfx_init/gfx_run/... */
#include "turok_gfx.h"       /* GBI-free HAL: tgfx_native_init (the TUROK_NATIVE lever) */
#if defined(PLATFORM_3DS)
#include "gfx_3ds.h"         /* libctru window manager (top/bottom screens, aptMainLoop) */
#include "gfx_citro3d.h"     /* PICA200 Citro3D renderer */
#define TUROK_WM         gfx_3ds
#define TUROK_RAPI       gfx_citro3d_api
#define TUROK_SAVEPNG(p) (-1)            /* no headless PNG capture on hardware */
#elif defined(GFX_USE_EGL)
#include "gfx_egl.h"         /* surfaceless EGL (hardware GL, headless) — WIP: hangs at init */
#define TUROK_WM         gfx_egl_wm
#define TUROK_RAPI       gfx_opengl_api
#define TUROK_SAVEPNG(p) gfx_egl_save_png(p)
#elif defined(GFX_USE_SDL2)
#include "gfx_sdl.h"         /* SDL2 hidden-window hardware GL (fast, via the X display) */
extern int gfx_glreadpixels_png(const char *path, int w, int h);
#define TUROK_WM         gfx_sdl
#define TUROK_RAPI       gfx_opengl_api
#define TUROK_SAVEPNG(p) gfx_glreadpixels_png(p, s_w, s_h)
#else
#include "gfx_osmesa.h"      /* software OSMesa (slow but works, default) */
#define TUROK_WM         gfx_osmesa_wm
#define TUROK_RAPI       gfx_opengl_api
#define TUROK_SAVEPNG(p) gfx_osmesa_save_png(p)
#endif

extern struct GfxWindowManagerAPI TUROK_WM;        /* gfx_3ds / gfx_sdl2 / gfx_egl / gfx_osmesa */
extern struct GfxRenderingAPI     TUROK_RAPI;      /* gfx_citro3d_api / gfx_opengl.cpp */
/* declared here (not just defined below) so the capture hook in turokGfxEndFrame sees a real
 * prototype: an implicit-int declaration would work, but a future signature change must not
 * silently mis-ABI the capture path. */
int turokGfxSavePng(const char *path);
/* gfx_framebuffers_enabled is declared in gfx_api.h (bool) */

static int s_inited = 0;
static int s_w = 320, s_h = 240;      /* N64 hi-res-ish; Turok renders 320x240 */
static int s_frame_open = 0;          /* a gfx frame is in progress (start..end) */

void turokGfxInit(int w, int h)
{
    struct GfxInitSettings settings;
    if (s_inited) return;
    if (w > 0) s_w = w;
    if (h > 0) s_h = h;

    tgfx_native_init();   /* parse TUROK_NATIVE before any seam reads g_turok_native */

    for (size_t i = 0; i < sizeof(settings); i++) ((char*)&settings)[i] = 0;
    settings.wapi = &TUROK_WM;
    settings.rapi = &TUROK_RAPI;
    settings.window_settings.title = "turok";
    settings.window_settings.width = (uint32_t)s_w;
    settings.window_settings.height = (uint32_t)s_h;

#ifdef PLATFORM_3DS
    {   extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx] gfx_init: enter"); }
#endif
    gfx_init(&settings);
#ifdef PLATFORM_3DS
    {   extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx] gfx_init: done"); }
#endif
    /* ★ REFERENCE-ARM MIP LEVER (TUROK_GBI_NOMIP=1, diagnostic only). The GBI/Fast3D arm honours a
     * PER-DRAW texture-LOD enable bit (rdp.tex_lod = other_mode_h & G_TL_LOD, gfx_pc.cpp:3200) and
     * only samples the mip chain when it is set; with MIPMAP_DISABLED the min filter collapses to
     * GL_LINEAR (gfx_opengl.cpp:782-783). Turok emits G_TL_LOD ONLY for MM16RGBA sections
     * (geometry.c:1103) and G_TL_TILE otherwise (geometry.c:1522), while the native material key has
     * no LOD field — so forcing both arms mip-less (this + TUROK_NATIVE_MINFILTER_OFF=2) is the
     * matched A/A that isolates the `map` residual to the mip path. Default off = shipped policy. */
    {
        const char *e = getenv("TUROK_GBI_NOMIP");
        if (e && e[0] && e[0] != '0') {
            gfx_set_mipmap_filter(MIPMAP_DISABLED);
            fprintf(stderr, "[turok_gfx] GBI arm MIPMAP_DISABLED (TUROK_GBI_NOMIP)\n");
        }
    }
    /* render straight to the default (captured) framebuffer — no FBO indirection. The
     * game's framebuffer-effect draws (G_SETCIMAGE to cfb) otherwise land in an FBO that
     * isn't blitted to the OSMesa buffer, giving a black capture. */
    gfx_framebuffers_enabled = 0;
    s_inited = 1;
    /* ★ GBI-free HAL init is EAGER, right after gfx_init() has created the backend context.
     * It used to be purely lazy (the first tgfx_mesh_create / tgfx_begin_frame), which meant a
     * backend that failed to build its program (a picasso error baked into the .shbin, a renamed
     * PICA uniform, a missing GL uniform) surfaced only once a level loaded — and on the 3DS, only
     * once someone ARMED the seam, because with `native 0` nothing touches the HAL at all. Arming
     * the HAL here makes "the native renderer initialised" a boot-time fact on every platform, and
     * its failure a boot-log line: the rule that a probe must be able to fail (§44.30).
     * Rendering is unchanged — both backends' tgfx_init only allocates programs/buffers. */
    tgfx_init();
    /* PD-revision 4: the resource-ownership contract self-test (needs the backend context, which
     * gfx_init just created). Falsifiable with no capture and no device: TUROK_NATIVE_OWNERTEST=1. */
    if (getenv("TUROK_NATIVE_OWNERTEST")) tgfx_owner_selftest();
    gfx_start_frame();        /* open the first frame so the first gfx task has a frame */
    s_frame_open = 1;
    /* NOTE: the native-draw staging list starts empty (static zero) and is rewound in
     * turokGfxEndFrame after each present — see tgfx_native_end_frame() (PD failure-cat #7). */
}

/* The game never builds a display list: it stages its draws directly into the
 * native command stream during the build phase. The native frame glue
 * (tgfx_frame.c) opens the frame (target bind, clear, native wash) and the
 * staged list replays in stage order. */
void turokGfxRun(void *dl)
{
    if (!s_inited || !dl) return;
    if (!s_frame_open) { gfx_start_frame(); s_frame_open = 1; }
    (void) dl;
    tgfx_native_frame_open();
    tgfx_native_replay_all();
}

/* Finish + present the current frame (osViSwapBuffer). Caller may capture between
 * this and turokGfxStartFrame(). */
extern unsigned long g_turok_tris;     /* size_t in gfx_pc; per-frame triangle count */
static int s_frame_no = 0;             /* RENDER frame counter (real presents only) */
static int s_cap_render = -2;          /* TUROK_CAPTURE_FRAME = which RENDER frame to PNG */
void turokGfxEndFrame(void)
{
    if (!s_inited) return;
#if defined(PLATFORM_3DS) && defined(TUROK_HW_HARNESS)
    { extern void plat3dsHwMarkEnd(void); plat3dsHwMarkEnd(); }  /* P0.2: end-frame entry */
#endif
    if (s_frame_open) { gfx_end_frame(); s_frame_open = 0; }   /* buffer now holds this render frame */
    /* GBI-free S2 / PD-revision-2: rewind the per-frame native-draw staging list AFTER the
     * frame is submitted/replayed (both stereo eyes on 3DS) — PD failure-catalogue #7. Doing
     * it at start-of-frame (the old tgfx_native_begin_frame placement) is unsafe once the C3D
     * stereo replay reads these slots twice inside gfx_end_frame. */
    tgfx_native_end_frame();

#if defined(PLATFORM_3DS)
    /* GBI-free 3DS-6: frame-locked device capture. The 3DS has no env vars, so the frame index comes
     * from turok.cfg `capture_frame` (config.c). This mirrors the PC TUROK_CAPTURE_FRAME contract: keyed
     * off REAL render frames, not frame-pump ticks, and written once at the requested index. Unlike the
     * emulator's wall-clock screenshot it does not keep running into a different game state between arms;
     * the game continues after the write only so the emulator/guest stays healthy (the file is final).
     * `plat3dsCaptureTopFB` waits one VBlank, then writes a P6 PPM. The host harness copies it out. */
    {
        extern int g_cfg_capture_frame;
        static int s_cap_3ds = -2;
        static int s_cap_3ds_done = 0;
        if (s_cap_3ds == -2) s_cap_3ds = g_cfg_capture_frame;
        if (!s_cap_3ds_done && s_cap_3ds >= 0 && s_frame_no == s_cap_3ds) {
            extern int plat3dsCaptureTopFB(const char *path);
            /* Harness builds write the capture with a `.log` suffix (MDK `hwcap.bmp.log`
             * precedent): the ATM :8080 file service answers `403` for `frame_capture.ppm`
             * (cycle H) while `.log`/`.txt` names serve fine, and the host runner pulls
             * the capture over the same HTTP path as boot.log. Bytes are PPM either way. */
#ifdef TUROK_HW_HARNESS
            int rc = plat3dsCaptureTopFB("sdmc:/3ds/turok/frame_capture.ppm.log");
#else
            int rc = plat3dsCaptureTopFB("sdmc:/3ds/turok/frame_capture.ppm");
#endif
            fprintf(stderr, "[gfx] frame-locked capture at RENDER frame %d (rc=%d)\n", s_frame_no, rc);
            s_cap_3ds_done = 1;
        }
    }
#else
    if (s_cap_render == -2) { const char *e = getenv("TUROK_CAPTURE_FRAME"); s_cap_render = e ? atoi(e) : -1; }
    /* Capture keys off REAL render frames (not the osRecvMesg frame-pump ticks). */
    if (s_cap_render >= 0 && s_frame_no == s_cap_render) {
        const char *p = getenv("TUROK_CAPTURE_PATH"); if (!p) p = "turok_frame.png";
        int rc = turokGfxSavePng(p);
        fprintf(stderr, "[gfx] captured RENDER frame %d -> %s (rc=%d)\n", s_frame_no, p, rc);
        exit(0);   /* got the requested render frame — done */
    }
#endif
    g_turok_tris = 0;
    s_frame_no++;
}

/* The RENDER frame index the harness's captures are keyed to (0-based, incremented only on a real
 * present). Exposed so a per-frame instrument can say WHICH frame it is describing: the 3DS-6 census
 * used to report on its own stager-call cadence, so no census line ever described the frame that was
 * actually captured (findings/3ds6-census-cadence-and-the-shade-lane.md). Read-only. */
int turokGfxRenderFrame(void) { return s_frame_no; }

/* Open the next frame. */
void turokGfxStartFrame(void)
{
    if (!s_inited) return;
    if (!s_frame_open) { gfx_start_frame(); s_frame_open = 1; }
    /* The staging list was rewound at the end of the previous frame (turokGfxEndFrame); do
     * NOT reset it here — that is the start-of-frame rewind PD failure-catalogue #7 warns
     * against once the C3D stereo replay consumes the list during end_frame. */
}

int turokGfxSavePng(const char *path)
{
    if (!s_inited) return -1;
    return TUROK_SAVEPNG(path);
}

int turokGfxInited(void) { return s_inited; }
