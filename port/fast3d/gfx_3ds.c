/*
 * gfx_3ds.c — Perfect Dark window manager for the Nintendo 3DS (libctru +
 * Citro3D). Implements `struct GfxWindowManagerAPI`, replacing gfx_sdl2.cpp.
 *
 * Owns C3D init, the three render targets (top-left, top-right for stereo, and
 * the bottom screen), the 3D-slider read, the APT main-loop / event handling,
 * and frame timing. The actual C3D_FrameBegin/End live in the renderer
 * (gfx_citro3d.cpp) which performs the per-eye replay; the swap hooks here are
 * intentionally no-ops. See CLAUDE.md §6.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <3ds.h>
#include <citro3d.h>

#include "gfx_window_manager_api.h"
#include "gfx_3ds.h"
#include "turok_trace.h"

#define DISPLAY_TRANSFER_FLAGS \
    (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
     GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | \
     GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

static C3D_RenderTarget *sTopLeft  = NULL;
static C3D_RenderTarget *sTopRight = NULL;
static C3D_RenderTarget *sBottom   = NULL;

static bool  sStereoActive = false;
static float sStereoLevel  = 0.0f;
static bool  sStereoEnabled = true;   // master toggle (config/arg)

static int   sTargetFps = 60;

// ── Bottom-screen backlight (battery) ──────────────────────────────────────
// The bottom screen is UNUSED (Turok's HUD is all top-screen; the bottom target is only cleared to black),
// so its backlight is wasted power. Turn it off (turok.cfg bottom_backlight, default 0 = off). ★ But whenever
// we LEAVE the game — HOME menu (ONSUSPEND) or sleep (ONSLEEP) — power it back ON so the HOME menu / other
// titles have a lit bottom screen; then re-apply our preference on return (ONRESTORE/ONWAKEUP). Without the
// ONSUSPEND restore the HOME menu's bottom screen stays dark. gfx_3ds had no other APT hook, so this is it.
static aptHookCookie s_lcd_hook;
static void lcd_set_bottom(int on) {
    if (R_SUCCEEDED(gspLcdInit())) {                       // transient gsp::Lcd session (standard idiom)
        if (on) GSPLCD_PowerOnBacklight(GSPLCD_SCREEN_BOTTOM);
        else    GSPLCD_PowerOffBacklight(GSPLCD_SCREEN_BOTTOM);
        gspLcdExit();
    }
}
static void lcd_backlight_apply(void) {
    extern int g_cfg_bottom_backlight;                     // 1 = keep lit, 0 = off (save battery)
    lcd_set_bottom(g_cfg_bottom_backlight);
}
// Live re-apply from the options menu when the player toggles bottom_backlight (both directions).
void turok3dsRefreshBottomBacklight(void) { lcd_backlight_apply(); }
static void lcd_apt_hook(APT_HookType hook, void *param) {
    (void)param;
    if (hook == APTHOOK_ONSUSPEND || hook == APTHOOK_ONSLEEP)    // HOME menu / sleep → give the bottom screen back
        lcd_set_bottom(1);
    else if (hook == APTHOOK_ONRESTORE || hook == APTHOOK_ONWAKEUP)  // back in-game → our preference (off by default)
        lcd_backlight_apply();
}

// ---------------------------------------------------------------------------

void *gfx3dsTopTarget(int eye) {
    return eye == 0 ? sTopLeft : sTopRight;
}
void *gfx3dsBottomTarget(void) {
    return sBottom;
}
float gfx3dsStereoLevel(void) {
    return sStereoLevel;
}
int gfx3dsStereoActive(void) {
    return sStereoActive ? 1 : 0;
}

// ---------------------------------------------------------------------------

static void gfx_3ds_init(const struct GfxWindowInitSettings *settings) {
    (void)settings;

    // Run the New 3DS at full clock + extra L2 cache if available (no-op on O3DS).
    osSetSpeedupEnable(true);

    // gfxInit(..., true) puts the screen framebuffers in VRAM (0x1F000000+),
    // NOT at the start of the linear heap. gfxInitDefault() uses the linear heap
    // WITHOUT registering the buffers with linearAlloc's bookkeeping, so
    // citro3d's linearAlloc calls (13 sites in gfx_citro3d) return overlapping
    // addresses and the GPU's display transfer overwrites them with the screen
    // image — a hardware-only corruption (emulators don't model the overlap).
    // (Rosetta: the Forsaken 3DS port hit and fixed exactly this.)
    { extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx3ds] gfxInit: enter"); }
    gfxInit(GSP_BGR8_OES, GSP_BGR8_OES, true);
    { extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx3ds] gfxInit: done"); }
    gfxSet3D(true); // enable the stereo display; per-frame we toggle via gfxSet3D
    { extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx3ds] C3D_Init: enter"); }
    /* Command-buffer sizing is the stereo crash bound. Citro3d accumulates a whole eye
     * replay into one GPU command segment, and C3D_FrameSplit only SUBDIVIDES that buffer
     * at the current offset (measured: a split at 112054 of 119120 words left a 7056-word
     * remainder for the next segment). Stereo therefore needs the TOTAL of both eyes'
     * commands inside one allocation: ~112K words/eye on the legal screen (measured
     * segOff at cmd 290), ~230K/eye in the dense temple cinematic. *4 gave a ~119K-word
     * segment — one eye — which is why stereo died in GPUCMD_Add (Luma dumps 00000045/46:
     * svcBreak at GPUCMD_AddInternal from replayRange) while mono passed. *16 gives a
     * ~500K-word segment; both eyes fit with headroom, and the mid-replay backstop splits
     * never fire (0 measured across legal + temple stereo cycles). Cost: +3MB of linear
     * heap (linFree after tex init 4087KB -> 1015KB), the budget the texture arena shares —
     * watched via the MEM log line; no texture upload failures at this size. */
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 16)) {
        extern void plat3dsBootLog(const char *);
        plat3dsBootLog("[tgfx3ds] C3D_Init FAILED at the x16 command-buffer size");
    }
    { extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx3ds] C3D_Init: done"); }

    // Top screen GPU framebuffers are 240 wide x 400 tall (portrait). We render
    // rotated (see the vertex-shader transform). Depth+stencil per target.
    /* DIAGNOSTIC ORDER: the BOTTOM target is created FIRST. The bottom screen is not the stereo
     * top and is always powered, so if the bottom target succeeds and the TOP one hangs, the
     * blocker is the top-screen path (the display being blanked / the stereo top), not the
     * allocation itself. The heap has room (linFree > want), so exhaustion is already ruled out. */
    { extern void plat3dsBootLog(const char *); char b[160];
      snprintf(b, sizeof b, "[tgfx3ds] RT create: enter linFree=%u want=%u",
               (unsigned) linearSpaceFree(),
               (unsigned)(240*400*4 + 240*400*4 + 240*320*4 + 240*320*4));
      plat3dsBootLog(b); }
    sBottom   = C3D_RenderTargetCreate(240, 320, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    { extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx3ds] RT create: bottom done"); }
    sTopLeft  = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    { extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx3ds] RT create: topL done"); }
    sTopRight = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    { extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx3ds] RT create: topR done"); }

    /* DIAGNOSTIC: the display-transfer setup is bracketed. C3D_RenderTargetSetOutput drives the
     * GPU's display transfer for a screen; on a console whose top screen is BLANKED (the ATM
     * reports lid closed_blanked) the top screen's transfer may never signal completion. The
     * bottom screen is always powered, so it is set first: if the bottom completes and a top one
     * hangs, the blocker is the blanked top screen's display transfer, not the allocation. */
    { extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx3ds] setoutput: bottom enter"); }
    C3D_RenderTargetSetOutput(sBottom,   GFX_BOTTOM, GFX_LEFT,  DISPLAY_TRANSFER_FLAGS);
    { extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx3ds] setoutput: bottom done"); }
    { extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx3ds] setoutput: topL enter"); }
    C3D_RenderTargetSetOutput(sTopLeft,  GFX_TOP,    GFX_LEFT,  DISPLAY_TRANSFER_FLAGS);
    { extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx3ds] setoutput: topL done"); }
    { extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx3ds] setoutput: topR enter"); }
    C3D_RenderTargetSetOutput(sTopRight, GFX_TOP,    GFX_RIGHT, DISPLAY_TRANSFER_FLAGS);
    { extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx3ds] setoutput: topR done"); }

    { extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx3ds] init: RTs created"); }

    // Power off the unused bottom-screen backlight (battery), and keep it off across sleep/wake.
    { extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx3ds] init: backlight enter"); }
    lcd_backlight_apply();
    { extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx3ds] init: backlight done"); }
    { extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx3ds] init: aptHook enter"); }
    aptHook(&s_lcd_hook, lcd_apt_hook, NULL);
    { extern void plat3dsBootLog(const char *); plat3dsBootLog("[tgfx3ds] init: aptHook done"); }
}

static void gfx_3ds_close(void) {
    // Restore the bottom backlight before we exit — the HOME menu / Homebrew Launcher needs it lit, and a
    // direct exit() (pause-menu "quit game") does NOT fire APTHOOK_ONSUSPEND, so we must power it on here.
    // Covers every teardown path (HOME-close AND pause-quit, which both call gfx_3ds_close).
    lcd_set_bottom(1);
    aptUnhook(&s_lcd_hook);
    C3D_Fini();
    gfxExit();
}

static int gfx_3ds_get_display_mode(int modenum, int *w, int *h) {
    (void)modenum;
    *w = 400; *h = 240;
    return 1;
}
static int gfx_3ds_get_current_display_mode(int *w, int *h) {
    *w = 400; *h = 240;
    return 1;
}
static int gfx_3ds_get_num_display_modes(void) { return 1; }

static int32_t gfx_3ds_get_fullscreen_state(void) { return 1; }
static void gfx_3ds_set_fullscreen_changed_callback(void (*cb)(bool)) { (void)cb; }
static void gfx_3ds_set_fullscreen(bool enable) { (void)enable; }
static void gfx_3ds_set_fullscreen_exclusive(bool exc) { (void)exc; }
static void gfx_3ds_set_fullscreen_flag(int32_t mode) { (void)mode; }
static int32_t gfx_3ds_get_fullscreen_flag_mode(void) { return 1; }
static int32_t gfx_3ds_get_maximized_state(void) { return 0; }
static void gfx_3ds_set_maximize(bool enable) { (void)enable; }
static void gfx_3ds_get_active_window_refresh_rate(uint32_t *rr) { if (rr) *rr = 60; }
static void gfx_3ds_set_cursor_visibility(bool v) { (void)v; }
static void gfx_3ds_set_closest_resolution(int32_t w, int32_t h, bool c) { (void)w; (void)h; (void)c; }
static void gfx_3ds_set_dimensions(uint32_t w, uint32_t h, int32_t x, int32_t y) { (void)w; (void)h; (void)x; (void)y; }
static void gfx_3ds_get_dimensions(uint32_t *w, uint32_t *h, int32_t *x, int32_t *y) {
    if (w) *w = 400; if (h) *h = 240; if (x) *x = 0; if (y) *y = 0;
}
static void gfx_3ds_get_centered_positions(int32_t w, int32_t h, int32_t *x, int32_t *y) {
    (void)w; (void)h; if (x) *x = 0; if (y) *y = 0;
}

static void gfx_3ds_handle_events(void) {
    extern int g_turok_quit_requested;   // pause-menu "quit game" → clean exit to HOME (same path as HOME-close)
#if defined(TUROK_AUTOQUIT) && TUROK_AUTOQUIT > 0
    /* Hardware soak harness (runbook: 3ds-autonomous-hardware-profiling-loop):
     * arm the deadline on the first frame (svcGetSystemTick — an svc, so no
     * symbol can collide with it the way osGetTime did in PD), then take the
     * normal clean-exit path below, whose atexit chain-loads the netload stub.
     * Build-flagged only; a release build never defines TUROK_AUTOQUIT. */
    {   static u64 sQuitAtTick = 0;
        u64 now = svcGetSystemTick();
        if (sQuitAtTick == 0) {
            sQuitAtTick = now + (u64)(TUROK_AUTOQUIT) * (u64)SYSCLOCK_ARM11;
        } else if (now >= sQuitAtTick) {
            g_turok_quit_requested = 1;
        }
    }
#endif
    if (!aptMainLoop() || g_turok_quit_requested) {
        // HOME-menu close / power / pause-menu quit → return to the homebrew menu. videoShutdown() does NOT call
        // wmAPI->close, so C3D/gfx were never torn down on exit: the GSP event thread kept running and
        // faulted (gspWaitForAnyEvent → syncArbitrateAddress) when svcExitProcess unmapped its stack —
        // the quit crash (Luma data-abort, far≈sp). The standard teardown (C3D_Fini + gfxExit) stops the
        // GSP thread cleanly before exit. (Do NOT C3D_FrameSync here — after HOME-close no new frame is
        // submitted, so it blocks forever → the "closing software" hang.)
        extern void audioThreadStop(void);  // join OUR audio worker (no-op if PD_AUDIO_THREAD=0); it is
        audioThreadStop();                  // JOINABLE, so left running it would also crash on svcExitProcess
        // ★ THEN stop libctru's OWN internal ndsp thread via ndspExit() (audioClose): ndspInit() spawns it,
        // and if it's still running its update loop when svcExitProcess unmaps memory it data-aborts on its
        // own stack (Luma quit dump: DFSR=0x805 write/translation, PC in ndspiReadChnState←ndspUpdateCapture,
        // far≈sp — the exact crash the user hit). audioThreadStop() only joins OUR producer, not this
        // library-internal thread; audioClose() is idempotent (sReady) and must run AFTER it so we're not
        // feeding ndsp during teardown. Mirrors ../perfect_dark's §36.5 fix.
        extern void audioClose(void);
        audioClose();
        gfx_3ds_close();   // C3D_Fini() + gfxExit() — joins/stops the GSP event thread before we exit
        exit(0);
    }

    { extern void input3dsScan(void); input3dsScan(); }   // poll HID -> the inputSetState seam each frame

    // ★ Gamepad-rebind bottom-screen touch buttons: light the bottom backlight ONLY while a capture is armed
    // (the "press a button" window), then restore the user's preference (normally off = battery). Edge-only so
    // we don't hit gspLcdInit/Exit every frame. The buttons themselves are drawn by options_pad_draw_bottom.
    { extern int g_padbind_capture_action;
      static int s_bl_prev = 0;
      int active = (g_padbind_capture_action >= 0) ? 1 : 0;
      if (active != s_bl_prev) {
          if (active) lcd_set_bottom(1);        // light up for the cancel/clear touch buttons
          else        lcd_backlight_apply();    // restore the turok.cfg preference (usually off)
          s_bl_prev = active;
      }
    }

    // 3D slider: osGet3DSliderState() returns garbage in Mandarine, so clamp.
    float s = osGet3DSliderState();
    if (s < 0.0f || s > 1.0f || s != s /* NaN */) s = 0.0f;
    sStereoLevel = s;
    sStereoActive = sStereoEnabled && (s > 0.0f) && (sTopRight != NULL);

    // Toggle the parallax barrier each frame: off when mono so we only draw the
    // left target once (the single-pass fast path), on when the slider is up.
    gfxSet3D(sStereoActive);
}

static bool gfx_3ds_start_frame(void) {
    return true;
}
static void gfx_3ds_swap_buffers_begin(void) {} // present is C3D_FrameEnd in the renderer
static void gfx_3ds_swap_buffers_end(void) {}

static double gfx_3ds_get_time(void) {
    // Use the CPU tick directly rather than osGetTime() — PD's libultra defines
    // its own osGetTime (which wins at link), so its units aren't libctru's ms.
    // Only used for the FPS-counter delta, so the exact epoch doesn't matter.
    return svcGetSystemTick() / (double)SYSCLOCK_ARM11; // seconds
}
static int32_t gfx_3ds_get_target_fps(void) { return sTargetFps; }
static void gfx_3ds_set_target_fps(int fps) { sTargetFps = fps; }
static bool gfx_3ds_can_disable_vsync(void) { return false; }
static void *gfx_3ds_get_window_handle(void) { return (void *)sTopLeft; }
static void gfx_3ds_set_window_title(const char *title) { (void)title; }
static int gfx_3ds_get_swap_interval(void) { return 1; }
static bool gfx_3ds_set_swap_interval(int interval) { (void)interval; return true; }

// ---------------------------------------------------------------------------

struct GfxWindowManagerAPI gfx_3ds = {
    gfx_3ds_init,
    gfx_3ds_close,
    gfx_3ds_get_display_mode,
    gfx_3ds_get_current_display_mode,
    gfx_3ds_get_num_display_modes,
    gfx_3ds_get_fullscreen_state,
    gfx_3ds_set_fullscreen_changed_callback,
    gfx_3ds_set_fullscreen,
    gfx_3ds_set_fullscreen_exclusive,
    gfx_3ds_set_fullscreen_flag,
    gfx_3ds_get_fullscreen_flag_mode,
    gfx_3ds_get_maximized_state,
    gfx_3ds_set_maximize,
    gfx_3ds_get_active_window_refresh_rate,
    gfx_3ds_set_cursor_visibility,
    gfx_3ds_set_closest_resolution,
    gfx_3ds_set_dimensions,
    gfx_3ds_get_dimensions,
    gfx_3ds_get_centered_positions,
    gfx_3ds_handle_events,
    gfx_3ds_start_frame,
    gfx_3ds_swap_buffers_begin,
    gfx_3ds_swap_buffers_end,
    gfx_3ds_get_time,
    gfx_3ds_get_target_fps,
    gfx_3ds_set_target_fps,
    gfx_3ds_can_disable_vsync,
    gfx_3ds_get_window_handle,
    gfx_3ds_set_window_title,
    gfx_3ds_get_swap_interval,
    gfx_3ds_set_swap_interval,
};
