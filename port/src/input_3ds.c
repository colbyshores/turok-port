/*
 * input_3ds.c — Turok 3DS controller source (libctru HID).
 *
 * Reads the 3DS pad each frame and pushes it through the same portable seam the PC backend uses:
 * inputSetState() -> g_button/g_stick in input.c, which the libultra shim (os_shim.c osContGetReadData)
 * reads with inputReadController(). input.c stays platform-agnostic; this file adds the HID poll and the
 * 3DS button map.
 *
 * input3dsScan() runs once per frame from gfx_3ds.c handle_events (the per-frame wapi callback).
 *
 * The default button layout is turokPadSetDefaults (config.c), remappable from the options menu. It
 * drives the engine's default right-handed config: movement on the C-buttons, jump on R_TRIG, fire on
 * Z_TRIG, weapon next/prev on A/B. START is always pause. The Circle Pad is the N64 analog stick.
 */
#ifdef PLATFORM_3DS
#include <3ds.h>
#include <PR/ultratypes.h>
#include "input.h"
#include "turok_padbinds.h"   /* shared gamepad button-remap table + capture seam (defined in config.c) */

/* N64 OSContPad button bits (match gfx_sdl2.cpp / ultra64 CONT_*). */
#define N64_A     0x8000u
#define N64_B     0x4000u
#define N64_Z     0x2000u
#define N64_START 0x1000u
#define N64_DU    0x0800u
#define N64_DD    0x0400u
#define N64_DL    0x0200u
#define N64_DR    0x0100u
#define N64_L     0x0020u
#define N64_R     0x0010u
#define N64_CU    0x0008u
#define N64_CD    0x0004u
#define N64_CL    0x0002u
#define N64_CR    0x0001u

extern int   g_turok_walk_mode;        /* input.c — E-equivalent run/walk toggle (SELECT) */
extern int   g_cfg_swap_sticks;        /* config.c — 0 (default): nub = analog move; 1: swapped (New 3DS) */
extern float g_turok_strafe;           /* input.c — analog strafe level (-1..+1, + = right), read by CTMove */
extern float g_turok_forward;          /* input.c — analog forward level (-1..+1, + = forward), read by CTMove */

/* Map an abstract PADBTN_* to its 3DS HID key mask (ZL/ZR are New-3DS only; never fire on an OG 3DS). */
static u32 pad_btn_key(int pb)
{
    switch (pb) {
        case PADBTN_A:      return KEY_A;
        case PADBTN_B:      return KEY_B;
        case PADBTN_X:      return KEY_X;
        case PADBTN_Y:      return KEY_Y;
        case PADBTN_L:      return KEY_L;
        case PADBTN_R:      return KEY_R;
        case PADBTN_ZL:     return KEY_ZL;
        case PADBTN_ZR:     return KEY_ZR;
        case PADBTN_START:  return KEY_START;
        case PADBTN_SELECT: return KEY_SELECT;
        case PADBTN_DUP:    return KEY_DUP;
        case PADBTN_DDOWN:  return KEY_DDOWN;
        case PADBTN_DLEFT:  return KEY_DLEFT;
        case PADBTN_DRIGHT: return KEY_DRIGHT;
        default:            return 0;
    }
}
/* PADACT_* -> the N64 held bit on 3DS. Weapon cycle is the held A/B bit (the engine's SelectWeaponTimer is
 * tick-gated at the locked-30Hz 3DS rate, so a held bit is safe — unlike PC's uncapped render, which cycles
 * via the g_weapon_cycle edge seam). 0 = WALK, an edge (button-DOWN) toggle. */
static const u16 s_padact_bit3ds[PADACT_MAX] = {
    N64_CU, N64_CD, N64_CL, N64_CR,   /* forward, back, strafe_l, strafe_r */
    N64_Z,  N64_R,  N64_L,  0,        /* fire, jump, map, walk(edge) */
    N64_A,  N64_B                     /* weap_next, weap_prev (held bits) */
};

static s8 cpad_axis(int v)             /* circle pad ~±156 -> N64 stick ±80, deadzone */
{
    if (v > -24 && v < 24) return 0;
    int s = (v * 80) / 156;
    if (s >  80) s =  80;
    if (s < -80) s = -80;
    return (s8)s;
}

/* C-stick nub scale. The New 3DS nub is stiffer, with a smaller raw range than the Circle Pad, so the
 * /156 pad scale never reaches ±80: as the analog move stick it would top out below full run speed,
 * enough on flat ground but too slow to climb slopes (the digital forward ramps to TMOVE_MAX_RUNSPEED).
 * Normalizing by the nub's own range (/90) and clamping makes a firm push ±80 = 1.0 = full run speed,
 * proportional below that. */
static s8 cstick_axis(int v)
{
    if (v > -24 && v < 24) return 0;
    int s = (v * 80) / 90;
    if (s >  80) s =  80;
    if (s < -80) s = -80;
    return (s8)s;
}

void input3dsScan(void)
{
    u32 kHeld, kDown;
    circlePosition cp, cs = {0};        /* cs zero-init = fail-safe: if the New-3DS C-stick (irrst) read
                                           fails to populate it, the seams see 0, not stack garbage. */
    u16 btn = 0;
    s8  sx = 0, sy = 0;
    s8  cpx, cpy, csx, csy;
    static int s_new3ds = -1;           /* -1 = not yet probed; 0 = OG 3DS (no nub); 1 = New 3DS */

    hidScanInput();
    kHeld = hidKeysHeld();
    kDown = hidKeysDown();
    hidCircleRead(&cp);

    /* The New 3DS has the C-stick nub; the Old 3DS does not. Probed once. The nub move stick and the swap
     * need two sticks, so an Old 3DS keeps the Circle Pad on its classic move+turn scheme. */
    if (s_new3ds < 0) { bool n = false; APT_CheckNew3DS(&n); s_new3ds = n ? 1 : 0; }

    /* C-stick (the nub). irrst is a libctru service separate from hid and needs its own init, done once.
     * (vault: 30-architecture/patterns/3ds-cstick-requires-irrstinit) */
    if (s_new3ds) {
        static int s_irrst = 0; if (!s_irrst) { irrstInit(); s_irrst = 1; }
        irrstScanInput();
        hidCstickRead(&cs);             /* macro -> irrstCstickRead */
    } else { cs.dx = cs.dy = 0; }

    cpx = cpad_axis(cp.dx);    cpy = cpad_axis(cp.dy);   /* circle pad -80..80 (its ±156 range) */
    csx = cstick_axis(cs.dx);  csy = cstick_axis(cs.dy); /* C-stick nub -80..80 (reaches full for climb) */

    /* Turok's N64 analog stick is the look stick (stick_x = turn, stick_y = look up/down). The two roles:
     *   look stick:          X -> stick_x (turn), Y -> stick_y (look up/down), as the N64 stick.
     *   move stick (analog): X -> g_turok_strafe, Y -> g_turok_forward, injected into CTMove. Never the
     *                        analog stick, or "move up" would look up.
     * Default (swap_sticks 0): Circle Pad = look, C-stick nub = move; swap_sticks 1 swaps them.
     * Old 3DS (no nub): the Circle Pad is the look stick; movement is the face-button C-buttons. */
    {
        s8 lkx, lky, mvx, mvy;
        if (s_new3ds && g_cfg_swap_sticks) { lkx = csx; lky = csy; mvx = cpx; mvy = cpy; }  /* flip: nub=LOOK, pad=MOVE */
        else if (s_new3ds)                 { lkx = cpx; lky = cpy; mvx = csx; mvy = csy; }  /* default: pad=LOOK, nub=MOVE */
        else                               { lkx = cpx; lky = cpy; mvx = 0;   mvy = 0;   }  /* OG: pad=LOOK only */

        sx = lkx;                                     /* LOOK X -> stick_x = TURN  (untouched) */
        {   extern int g_cfg_invert_look;             /* LOOK Y -> stick_y = LOOK up/down */
            sy = g_cfg_invert_look ? (s8)(-lky) : lky;/* invert ON (default) = push up looks DOWN */
        }
        g_turok_strafe  = (float)mvx / 80.0f;         /* MOVE X -> analog STRAFE (-1..+1, + = right) */
        g_turok_forward = (float)mvy / 80.0f;         /* MOVE Y -> analog FWD/BACK (-1..+1, + = forward) */
    }

    /* ── Pause / options menu: the D-pad navigates (the menu reads U/D/L/R_JPAD for navigation and L/R_JPAD
     * for sliders), A accepts (N64 A_BUTTON, the menu's UseMenu), B cancels one level, START passes
     * through. The in-game movement, weapon and look buttons are suppressed while a menu is up so they
     * cannot leak into it, and the analog seams are zeroed so the player does not drift while paused. */
    {   extern int turokMenuActive(void);
        extern int g_turok_menu_cancel;
        if (turokMenuActive()) {
            /* Pad rebind capture (armed by the options gamepad submenu). The two meta-actions live on the
             * bottom touchscreen (drawn by options_pad_draw_bottom, lit by gfx_3ds.c only while capturing),
             * so every physical button, B and SELECT included, stays bindable:
             *   touch left half (px < 160)   = cancel (a stray touch never deletes a binding)
             *   touch right half (px >= 160) = clear  (the binding becomes none, freeing that button)
             * Any real button press becomes the new binding; START is reserved for pause. Navigation and
             * movement are suppressed while armed, so the press only rebinds. */
            if (g_padbind_capture_action >= 0) {
                if (kDown & KEY_TOUCH) {                 /* bottom-screen touch buttons */
                    touchPosition tp; hidTouchRead(&tp);
                    if (tp.px < 160) {                   /* LEFT = cancel */
                        g_padbind_capture_cancel = 1; g_padbind_capture_done = 1; g_padbind_capture_action = -1;
                    } else {                             /* RIGHT = clear (set none) */
                        g_padbind_capture_result = PADBTN_NONE; g_padbind_capture_done = 1; g_padbind_capture_action = -1;
                    }
                } else {
                    int a;
                    for (a = PADBTN_A; a < PADBTN_MAX; a++) {
                        u32 km;
                        if (a == PADBTN_START) continue;   /* START reserved (always pause) — not bindable */
                        km = pad_btn_key(a);
                        if (km && (kDown & km)) { g_padbind_capture_result = a; g_padbind_capture_done = 1; g_padbind_capture_action = -1; break; }
                    }
                }
                g_turok_menu_cancel = 0;
                g_turok_strafe = 0.0f; g_turok_forward = 0.0f;
                inputSetState(0, 0, 0);
                return;
            }
            u16 mb = 0;
            if (kHeld & KEY_DUP)    mb |= N64_DU;      /* menu up    */
            if (kHeld & KEY_DDOWN)  mb |= N64_DD;      /* menu down  */
            if (kHeld & KEY_DLEFT)  mb |= N64_DL;      /* menu left / slider - */
            if (kHeld & KEY_DRIGHT) mb |= N64_DR;      /* menu right / slider + */
            if (kHeld & KEY_A)      mb |= N64_A;       /* accept (menu accept is single-press) */
            if (kHeld & KEY_START)  mb |= N64_START;   /* start also accepts / toggles pause */
            g_turok_menu_cancel = (kDown & KEY_B) ? 1 : 0;   /* B = cancel / back one level */
            g_turok_strafe = 0.0f;  g_turok_forward = 0.0f;  /* no player movement while paused */
            inputSetState(mb, 0, 0);
            return;
        }
        g_turok_menu_cancel = 0;
    }

    /* ── In-play buttons, remappable from the options gamepad submenu (g_cfg_padbind) ──────────────────
     * Each PADACT_* is bound to an abstract PADBTN_* (a KEY_ mask through pad_btn_key). Held actions assert
     * an N64 bit; weapon cycle uses the held A/B bit (the engine tick-gates it at the locked 30 Hz, which is
     * safe on 3DS); WALK toggles on the button-down edge. Default scheme (turokPadSetDefaults): face diamond
     * X/B/Y/A = forward/back/strafe left/strafe right, R = fire, L = jump, D-up/down = weapon next/prev,
     * SELECT = walk. The N64 D-pad is never asserted, because it is the engine's run/walk toggle; movement is
     * the C-buttons. START stays wired to pause below, so a bad rebind cannot lock out the menu. */
    {   int a;
        for (a = 0; a < PADACT_MAX; a++) {
            u32 km = pad_btn_key(g_cfg_padbind[a]);
            if (!km) continue;
            if (s_padact_bit3ds[a]) { if (kHeld & km) btn |= s_padact_bit3ds[a]; }              /* held N64 bit */
            else if ((kDown & km) && a == PADACT_WALK) g_turok_walk_mode = !g_turok_walk_mode;  /* edge toggle  */
        }
    }
    if (kHeld & KEY_START) btn |= N64_START;   /* pause — fixed, never remappable */

    inputSetState(btn, sx, sy);
}
#endif /* PLATFORM_3DS */
