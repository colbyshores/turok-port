/* turok_gfx.c — the video seam between the libultra shim and the native renderer.
 *
 * gfx_init / gfx_start_frame / gfx_end_frame (tgfx_frame.c) drive the window manager and rendering backend
 * chosen at build time: Citro3D on 3DS; on PC an OpenGL backend under SDL2, surfaceless EGL or OSMesa.
 *
 * The seam (see os_shim.c):
 *   - osSpTaskStartGo(M_GFXTASK) -> turokGfxRun         [replay the frame's staged native draws]
 *   - osViSwapBuffer()           -> turokGfxEndFrame (present), then turokGfxStartFrame for the next frame
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <PR/mbi.h>          /* _SHIFTL (gbi.h's macros need it) */
#include <PR/gbi.h>          /* Gfx */
#include "gfx_api.h"         /* GfxInitSettings, gfx_init, gfx_start_frame, gfx_end_frame */
#include "turok_env.h"
#include "turok_gfx.h"       /* native HAL: tgfx_native_init, tgfx_init */
#include "turok_hwinstr.h"
#if defined(PLATFORM_3DS)
#include "gfx_3ds.h"         /* libctru window manager (top/bottom screens, aptMainLoop) */
#include "gfx_citro3d.h"     /* PICA200 Citro3D renderer */
#define TUROK_WM         gfx_3ds
#define TUROK_RAPI       gfx_citro3d_api
#define TUROK_SAVEPNG(p) (-1)            /* no headless PNG capture on hardware */
#elif defined(GFX_USE_EGL)
#include "gfx_egl.h"         /* surfaceless EGL (hardware GL, headless) */
#define TUROK_WM         gfx_egl_wm
#define TUROK_RAPI       gfx_opengl_api
#define TUROK_SAVEPNG(p) gfx_egl_save_png(p)
#elif defined(GFX_USE_SDL2)
#include "gfx_sdl.h"         /* SDL2 window, hardware GL (the default PC build) */
extern int gfx_glreadpixels_png(const char *path, int w, int h);
#define TUROK_WM         gfx_sdl
#define TUROK_RAPI       gfx_opengl_api
#define TUROK_SAVEPNG(p) gfx_glreadpixels_png(p, s_w, s_h)
#else
#include "gfx_osmesa.h"      /* software OSMesa (slow) */
#define TUROK_WM         gfx_osmesa_wm
#define TUROK_RAPI       gfx_opengl_api
#define TUROK_SAVEPNG(p) gfx_osmesa_save_png(p)
#endif

extern struct GfxWindowManagerAPI TUROK_WM;        /* gfx_3ds / gfx_sdl2 / gfx_egl / gfx_osmesa */
extern struct GfxRenderingAPI     TUROK_RAPI;      /* gfx_citro3d_api / gfx_opengl.cpp */
/* Declared ahead of its definition so the capture hook in turokGfxEndFrame calls it through a real
 * prototype, never an implicit-int declaration. */
int turokGfxSavePng(const char *path);

static int s_inited = 0;
static int s_w = 320, s_h = 240;      /* Turok renders 320x240 */
static int s_frame_open = 0;          /* a gfx frame is in progress (start..end) */

void turokGfxInit(int w, int h)
{
    struct GfxInitSettings settings;
    if (s_inited) return;
    if (w > 0) s_w = w;
    if (h > 0) s_h = h;

    tgfx_native_init();   /* boot-time HAL self-tests */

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
    s_inited = 1;
    /* HAL init is eager, right after gfx_init() has created the backend context, so a backend
     * that fails to build its program (a picasso error baked into the .shbin, a renamed PICA
     * uniform, a missing GL uniform) is a boot-log line rather than a failure at the first level
     * load. tgfx_init only allocates programs/buffers. */
    tgfx_init();
    /* The resource-ownership contract self-test (TUROK_SELFTEST=owner) needs the backend context, which
     * gfx_init just created. (vault: turok/findings/pd-revision-4-resource-ownership) */
    if (turokEnvHasWord(TENV_SELFTEST, "owner")) tgfx_owner_selftest();
    gfx_start_frame();        /* open the first frame so the first gfx task has a frame */
    s_frame_open = 1;
    /* The native-draw staging list starts empty (static zero) and is rewound in turokGfxEndFrame after
     * each present (tgfx_native_end_frame). */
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

/* Finish and present the current frame (osViSwapBuffer). A capture of render frame N is taken here. */
static int s_frame_no = 0;             /* RENDER frame counter (real presents only) */
static int s_cap_render = -2;          /* TUROK_CAPTURE_FRAME = which RENDER frame to PNG */
void turokGfxEndFrame(void)
{
    if (!s_inited) return;
    HWI_MARK(end, 0);
    if (s_frame_open) { gfx_end_frame(); s_frame_open = 0; }   /* buffer now holds this render frame */
    /* Rewind the per-frame native-draw staging list after the frame is submitted and replayed. The 3DS
     * stereo replay reads every slot twice (once per eye) inside gfx_end_frame, so a rewind at start of
     * frame is unsafe. (vault: turok/findings/pd-revision-2-end-of-frame-rewind) */
    tgfx_native_end_frame();

#if defined(PLATFORM_3DS)
    /* Frame-locked device capture. The 3DS has no env vars, so the frame index comes from turok.cfg
     * `capture_frame`. Like PC TUROK_CAPTURE_FRAME it is keyed to real render frames, not frame-pump
     * ticks, and written once. The game keeps running after the write only so the guest stays healthy.
     * plat3dsCaptureTopFB waits one VBlank, then writes a P6 PPM; the host harness copies it out.
     * (vault: turok/findings/3ds6-frame-locked-device-capture) */
    {
        extern int g_cfg_capture_frame;
        static int s_cap_3ds = -2;
        static int s_cap_3ds_done = 0;
        if (s_cap_3ds == -2) s_cap_3ds = g_cfg_capture_frame;
        if (!s_cap_3ds_done && s_cap_3ds >= 0 && s_frame_no == s_cap_3ds) {
            extern int plat3dsCaptureTopFB(const char *path);
            int rc = plat3dsCaptureTopFB("sdmc:/3ds/turok/frame_capture.ppm");
            fprintf(stderr, "[gfx] frame-locked capture at RENDER frame %d (rc=%d)\n", s_frame_no, rc);
            s_cap_3ds_done = 1;
        }
    }
#else
    if (s_cap_render == -2) { const char *e = getenv("TUROK_CAPTURE_FRAME"); s_cap_render = e ? atoi(e) : -1; }
    /* Capture keys off real render frames, not the osRecvMesg frame-pump ticks. */
    if (s_cap_render >= 0 && s_frame_no == s_cap_render) {
        const char *p = getenv("TUROK_CAPTURE_PATH"); if (!p) p = "turok_frame.png";
        int rc = turokGfxSavePng(p);
        fprintf(stderr, "[gfx] captured RENDER frame %d -> %s (rc=%d)\n", s_frame_no, p, rc);
        exit(0);   /* got the requested render frame — done */
    }
#endif
    s_frame_no++;
}

/* The render frame index the harness's captures are keyed to (0-based, incremented only on a real
 * present). A per-frame instrument reports it so its line names the frame that was captured.
 * (vault: turok/findings/3ds6-census-cadence-and-the-shade-lane) */
int turokGfxRenderFrame(void) { return s_frame_no; }

/* Open the next frame. */
void turokGfxStartFrame(void)
{
    if (!s_inited) return;
    if (!s_frame_open) { gfx_start_frame(); s_frame_open = 1; }
    /* The staging list was rewound at the end of the previous frame (turokGfxEndFrame). Do not reset it
     * here: the 3DS stereo replay consumes it during gfx_end_frame. */
}

int turokGfxSavePng(const char *path)
{
    if (!s_inited) return -1;
    return TUROK_SAVEPNG(path);
}

int turokGfxInited(void) { return s_inited; }
