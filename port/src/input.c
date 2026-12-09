/*
 * input.c — host controller seam (the same shared-layer role as perfect_dark /
 * banjo-kazooie `port/src/input.c`; a minimal subset — read + push, no rebind/mouse/rumble).
 *
 * The window/input backend (SDL2 on PC via gfx_sdl2.cpp, hid on 3DS) maps real device input
 * to N64 controller bits and pushes it via inputSetState(). The libultra shim (os_shim.c
 * osContGetReadData) reads the current pad via inputReadController().
 *
 * Headless builds (EGL/OSMesa capture) have no backend feeding input, so the pad stays
 * neutral — unless TUROK_FAKEINPUT is set, which injects synthetic motion so the
 * input -> player-movement path can be exercised without a window.
 *
 * See input.h for the opaque-pad-handle rationale (npad is an OSContPad* passed as void*
 * so the contract header stays libultra-free and C++-includable).
 */
#include <stddef.h>
#include <stdlib.h>
#include <ultra64.h>          /* OSContPad */
#include "input.h"

#define INPUT_MEMZERO(p, n) do { char *_p = (char*)(p); size_t _i; for (_i = 0; _i < (n); _i++) _p[_i] = 0; } while (0)

/* Current mapped N64 pad state (written by the backend, read by the shim). */
static volatile unsigned short g_button = 0;
static volatile signed char    g_stick_x = 0;
static volatile signed char    g_stick_y = 0;

/* PC walk/run toggle (bound to E in the SDL2 backend; read by tmove.c TUROK_WALKCAP). Defined here in
 * an always-linked TU so the EGL/OSMesa headless builds — which don't compile the SDL2 backend — still
 * resolve the symbol. */
int g_turok_walk_mode = 0;

/* Per-frame HELD mouse-look deltas (radians), written by the SDL2 backend (PC) / hid (3DS), consumed +
 * zeroed by the tengine.c mouse-look hook. Held (no spring back to center), gated PLATFORM_PORT. */
float g_look_yaw = 0.0f, g_look_pitch = 0.0f;
/* Analog-stick look RATE (radians per logic step), set by the backend on every present (0 when centred) and
 * applied once per logic tick by tengine.c, so a held stick turns at the same speed at any fps. The mouse
 * deltas above are distances instead: they accumulate over the presents of a logic step. */
float g_look_yaw_rate = 0.0f, g_look_pitch_rate = 0.0f;

/* LOOK sensitivity multiplier (the options-menu "look sensitivity" slider = m_HAnalog/128; default 1.0).
 * Published each frame by tengine.c from m_Options so a backend can read it without the game struct. The PC
 * SDL2 backend scales its analog CONTROLLER look (right stick) by this, so a controller player can set look
 * sensitivity from the menu (the mouse keeps its own mouse_sensitivity; the 3DS/arrow-key N64-stick look is
 * already scaled by m_HAnalog in control.c). Always-linked so headless/EGL builds resolve it. */
float g_turok_look_sens = 1.0f;

/* Analog MOVEMENT levels for the 3DS dual-analog "move stick" (the nub), -1..+1. In Turok's control config the
 * N64 analog stick is the LOOK stick (stick_y = look up/down, stick_x = turn), so a movement stick CANNOT go
 * through stick_x/stick_y — it must inject translation directly into the movement code:
 *   g_turok_forward (+ = forward) -> CTMove__ControlFBward  (translate along m_RotY)
 *   g_turok_strafe  (+ = right)   -> CTMove__ControlSideStep (translate perpendicular)
 * Both frame_increment-gated in CTMove (a LEVEL not a delta — no FPS coupling). Always-linked; only the 3DS
 * backend writes them (keyboard/mouse movement uses its own bind path). */
float g_turok_strafe  = 0.0f;
float g_turok_forward = 0.0f;

/* Discrete weapon-cycle accumulator (signed notch count: +next, -prev), written by the scroll wheel in
 * the SDL2 backend, consumed ONE step per LOGIC TICK by tmove.c (CTMove__UpdateTurokInstance). A dedicated
 * seam — NOT a held N64 button — so each wheel notch switches exactly one weapon regardless of render rate
 * (the button path's SelectWeaponTimer is frame_increment-gated, so a held button over-cycles at FPS>TICK).
 * Defined here (always-linked) so the EGL/OSMesa headless builds resolve the symbol. */
int g_weapon_cycle = 0;

/* 3DS menu CANCEL/back request (set by the input backend when B is pressed while a menu is up; consumed by
 * the pause/options code to back out one level). Always-linked so all builds resolve it; only the 3DS
 * backend writes it and only the 3DS-gated menu code reads it. */
int g_turok_menu_cancel = 0;

/* 3DS pause-menu QUIT request (set by pause.c PAUSE_QUIT on 3DS; consumed by gfx_3ds.c's per-frame
 * handle_events, which does the clean GSP/audio teardown then exit — same path as a HOME-menu close).
 * Always-linked so all builds resolve it; only the 3DS pause code writes it and only gfx_3ds reads it. */
int g_turok_quit_requested = 0;

/* PC-ONLY quick-save / quick-load requests (F5 / F9 in the SDL2 backend), consumed by the tengine.c hook.
 * A PC dev convenience, separate from the in-game N64 save system; the 3DS uses save points + the file-backed
 * pak (os_shim.c) and has no F5/F9. Gated off 3DS so the whole quick-save path is PC-only. */
#if defined(PLATFORM_PORT) && !defined(PLATFORM_3DS)
int g_quicksave_req = 0, g_quickload_req = 0;
#endif

s32 inputInit(void) { return 0; }   /* host: the window manager pumps events; nothing to init here */

/* Backend -> here: set the current N64 pad (button bits + stick, -80..80). */
void inputSetState(u16 button, s8 stick_x, s8 stick_y)
{
    g_button  = button;
    g_stick_x = stick_x;
    g_stick_y = stick_y;
}

/* Shim -> here: fill controller `idx`'s OSContPad (passed opaquely) with the current input. */
#if defined(PLATFORM_PORT)
/* fakeinput 11 -- real-play entry path: boot -> title -> idle until the attract demo has played and
 * finished -> START -> new game -> settle -> the mode-7 patrol walk. Every phase advances on the
 * controller-poll count (one per game frame) and on engine state, never on wall-clock time, so a
 * timedemo run (fps 0, tick 0) repeats frame for frame. Idle caps bound a demo that never starts. */
extern int turok_qa_main_mode(int *pModeFrames, int *pAttract);
enum { QA_MODE_GAME = 4, QA_MODE_TITLE = 3 };   /* tengine.h MainModes: GAME = TITLE + 1 */
#define QA_IDLE_CAP       12000   /* polls to wait for the attract demo before pressing START anyway */
#define QA_TITLE_SETTLE   120     /* frames in MODE_TITLE before START counts (the menu must exist) */
#define QA_GAME_SETTLE    240     /* polls of standing still after the level reaches MODE_GAME */
static void fake11(OSContPad *pad)
{
    static unsigned n, phase, pressed, game, walk;
    static int demo_seen;
    int mf, attract, mode = turok_qa_main_mode(&mf, &attract);

    n++;
    if (attract) demo_seen = 1;
    if (phase == 0 && mode == QA_MODE_TITLE && !attract && mf >= QA_TITLE_SETTLE &&
        (demo_seen || n >= QA_IDLE_CAP))
        phase = 1;
    if (phase == 1) {                              /* START: 3 polls down, 37 up, until the title is left */
        if (mode == QA_MODE_TITLE) { if ((pressed++ % 40) < 3) pad->button = 0x1000; }
        else if (mode == QA_MODE_GAME) { phase = 2; game = 0; }
        return;
    }
    if (phase == 2) {
        if (mode != QA_MODE_GAME) { phase = 1; return; }     /* back to the title: attract again */
        if (++game > QA_GAME_SETTLE) {
            walk++;
            pad->button  = 0x0008;
            pad->stick_x = (signed char)((walk % 240) < 120 ? 40 : -40);
        }
    }
}
#endif

s32 inputReadController(s32 idx, void *npad)
{
    OSContPad *pad = (OSContPad *)npad;
    (void)idx;                          /* turok wires controller 0 only */

    if (!pad)
        return 1;

    INPUT_MEMZERO(pad, sizeof(*pad));    /* clears button/stick/errno */

    /* Synthetic input for headless testing: TUROK_FAKEINPUT drifts the player forward
     * (=1), forward+turn (=2), or patrols (=7) so the movement/collision path can be
     * validated without a window. 3 fwd, 5 fwd+fire, 6 fire, 8/10 map, 9 pause, 11 front-end
     * to new game then patrol (fake11). Any other value drifts forward and turns. */
    {
        static int fake = -1;
#if defined(PLATFORM_3DS) && defined(TUROK_HW_HARNESS)
        /* Harness only: re-read every poll. The first controller poll can precede
         * the cfg load that applies the baked TUROK_HW_FAKEINPUT override, and a
         * latched 0 would silence the instrument for the whole soak. Retail 3DS
         * builds take the latch branch below, exactly as before this instrument
         * existed - a late cfg edit does not change input mid-session. */
        { extern int g_cfg_fakeinput; fake = g_cfg_fakeinput; }
#elif defined(PLATFORM_3DS)
        if (fake < 0) {
            extern int g_cfg_fakeinput;   /* 3DS has no getenv: cfg twin (config.c) */
            fake = g_cfg_fakeinput;
        }
#else
        if (fake < 0) {
            const char *e = getenv("TUROK_FAKEINPUT"); fake = e ? atoi(e) : 0;
        }
#endif
        if (fake == 11) { fake11(pad); return 0; }                     /* ATTRACT-THEN-NEW-GAME, then the patrol walk */
        if (fake == 3) { pad->button = 0x0008; return 0; }            /* forward (C-up) */
        if (fake == 5) { pad->button = 0x0008 | 0x2000; return 0; }   /* forward + fire (Z trigger) */
        if (fake == 6) { pad->button = 0x2000; return 0; }            /* fire only */
        if (fake == 8) {                                              /* MAP render test: walk (reveal regions), then hold L + turn */
            static unsigned t8 = 0; t8++;
            if (t8 < 180) { pad->button = 0x0008; }                   /* phase 1: forward — reveal a few regions */
            else { pad->button = 0x0020;                              /* phase 2: hold MAP (L) */
                   pad->stick_x = (signed char)(((t8 / 60) & 1) ? 40 : -40); }  /* + sweep so the map ROTATES (smear test) */
            return 0;
        }
        if (fake == 9) {                                              /* PAUSE render test: settle, then hold START (golden capture) */
            static unsigned t9 = 0; t9++;
            if (t9 >= 60) { pad->button = 0x1000; }                   /* START -> pause overlay */
            return 0;
        }
        if (fake == 10) {                                             /* MAP render test, STABLE (no sweep): walk, then hold L */
            static unsigned t10 = 0; t10++;
            if (t10 < 180) { pad->button = 0x0008; }                  /* phase 1: forward — reveal regions */
            else { pad->button = 0x0020; }                            /* phase 2: hold MAP (L), no turn = deterministic frame */
            return 0;
        }
        if (fake == 7) {                                              /* PATROL: forward + sweep turn */
            static unsigned t = 0; t++;
            pad->button  = 0x0008;
            pad->stick_x = (signed char)((t % 240) < 120 ? 40 : -40);
            return 0;
        }
        if (fake) {
            pad->stick_y = 64;
            pad->stick_x = (signed char)(fake > 1 ? 28 : 0);
            return 0;
        }
    }

    pad->button  = g_button;
    pad->stick_x = g_stick_x;
    pad->stick_y = g_stick_y;
    return 0;
}
