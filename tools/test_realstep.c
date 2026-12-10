/* Host test for realstep: port/include/turok_realstep.h (the code os_shim.c runs once per present) fed
 * through the engine's own CALC_FRAMERATE and REFRESHES_TO_FRAME_INC, which tools/test_realstep.sh
 * extracts from tengine.c / defs.h into engine_macros.h. Run: tools/test_realstep.sh (exit 0 = pass).
 *
 * A row is a list of present intervals in fields (may be fractional), the call site's minimum
 * (CALC_FRAMERATE(min): 2 = UpdateGAME, 1 = front-end PrepareFrame and the cheat gallery, 3/4 = intro
 * cinematics and credits) and which presents take a step (every present, or every other one: a GAME
 * render-only frame at tick 30 / fps 60, GAME or front-end). Per present, as os_shim.c + the engine do:
 *   f = turok_realstep_fields(gap, consumed); n_fields = n_l = n_ll = n_lll = f;
 *   if the next frame steps: nNextFields = CALC_FRAMERATE(min); consumed = nNextFields; else consumed = 0;
 *   frame_increment = REFRESHES_TO_FRAME_INC(nNextFields, hz).
 * Checks (the design kept by the owner 2026-12-09: game time tracks wall time, no N64 slowdown):
 *   1. every step is at least the minimum and at most max(min, 8) fields; frame_increment never exceeds
 *      REFRESHES_TO_FRAME_INC(max(min, 8), hz);
 *   2. total game fields = total wall fields minus what hitches drop (a gap over 8 fields steps 2), within
 *      one field when every present steps and two when every other does (one step in flight) -- at every
 *      minimum, including gaps that straddle it (1.98/2.02 at min 2, 0.98/1.02 at min 1);
 *   3. rows marked FLOOR present faster than their minimum: every step is exactly the minimum, game time
 *      runs ahead of wall time by that, and the debt stays within TUROK_REALSTEP_MAX_DEBT fields (an
 *      unpaced fps 0 tick 0 run; a paced run holds such frames instead, see below).
 *
 * HOLD rows (pace()) model os_shim.c's whole present: frame cost, the fps cap (which waits for the hold
 * at tick 0), the tick gate (whose span is the hold when longer), realstep, on a virtual clock, with the
 * hold from turok_hold_fields / turok_hold_span_ns. Checks:
 *   4. a min 3/4 site (intro cinematics, credits) keeps game time within 1 % of wall time at fps 30 tick 0,
 *      fps 60 tick 30 and fps 0 tick 30, realstep on and off, and under a slow frame cost;
 *   5. min 1/2 (front-end, gameplay) at fps 30 tick 0, fps 60 tick 30 and fps 0 tick 30 present and step
 *      exactly as with no hold (same present times, same steps), so normal play is untouched;
 *   6. a hold never paces a present or tick past the step's minimum: after a hitch realstep's catch-up
 *      step (up to 8 fields) holds nothing.
 */
#include <math.h>
#include <stdio.h>
#include "turok_realstep.h"
#include "engine_macros.h"

unsigned long n_fields, n_l_fields, n_ll_fields, n_lll_fields;
static int s_fail;

enum { EVERY = 1, ALTERNATE = 2 };          /* which presents take a step */

static void run(const char *name, const double *gap, int n, int hz, int min, int steps, int floor_row)
{
    long long per = 1000000000LL / hz, owed = 0, consumed = 0, game = 0, debt_max = 0;
    double wall = 0, expect = 0, finc_max = 0, tol = steps == EVERY ? 1.0 : 2.0;
    const int top = min > TUROK_REALSTEP_MAX_FIELDS ? min : TUROK_REALSTEP_MAX_FIELDS;
    double finc_cap = REFRESHES_TO_FRAME_INC(top, (float) hz);
    int i, nsteps = 0;
    for (i = 0; i < n; i++) {
        long long el = llround(gap[i] * 1e9 / hz);
        long long f = turok_realstep_fields(el, per, consumed, &owed);
        if (-owed > debt_max) debt_max = -owed;
        n_fields = n_l_fields = n_ll_fields = n_lll_fields = (unsigned long) f;
        wall += gap[i];
        expect += floor(gap[i] + 1e-9) > TUROK_REALSTEP_MAX_FIELDS ? TUROK_REALSTEP_HITCH_FIELDS : gap[i];
        consumed = 0;
        if (steps == EVERY || (i & 1)) {
            int nNextFields = CALC_FRAMERATE(min);
            float frame_increment = REFRESHES_TO_FRAME_INC(nNextFields, (float) hz);
            if (nNextFields < min || nNextFields > top) {
                printf("FAIL %s @%dHz present %d: gap %.2f -> nNextFields %d outside %d..%d\n", name, hz, i, gap[i], nNextFields, min, top);
                s_fail++;
            }
            if (frame_increment > finc_cap + 1e-6) {
                printf("FAIL %s @%dHz present %d: frame_increment %.3f > cap %.3f\n", name, hz, i, frame_increment, finc_cap);
                s_fail++;
            }
            if (frame_increment > finc_max) finc_max = frame_increment;
            consumed = nNextFields;
            game += nNextFields;
            nsteps++;
        }
    }
    if (floor_row ? (game != (long long) min * nsteps || debt_max > TUROK_REALSTEP_MAX_DEBT * per)
                  : fabs((double) game - expect) > tol) {
        printf("FAIL %s @%dHz: game %lld fields, wall %.2f, expected %.2f%s (max debt %.2f fields)\n", name, hz,
               game, wall, floor_row ? (double) min * nsteps : expect, floor_row ? " (FLOOR: every step the minimum)" : "",
               (double) debt_max / per);
        s_fail++;
    }
    printf("%-44s @%dHz  presents=%-3d wall=%7.2f game=%5lld (game/wall %.3f)  max frame_increment %.2f\n",
           name, hz, n, wall, game, (double) game / wall, finc_max);
}

#define ROW(name, min, steps, fl, ...) do { static const double g_[] = { __VA_ARGS__ }; \
    run(name, g_, (int) (sizeof g_ / sizeof g_[0]), 60, min, steps, fl); \
    run(name, g_, (int) (sizeof g_ / sizeof g_[0]), 50, min, steps, fl); } while (0)
#define ROWA(name, arr, min, steps, fl) do { run(name, arr, 600, 60, min, steps, fl); run(name, arr, 600, 50, min, steps, fl); } while (0)

/* One run of the present loop on a virtual clock (ns). cost: the frame's own time in fields (a hitch at
 * present `hitch_at` costs `hitch` fields). hold_on 0 models the port before the hold (fps cap and tick gate
 * at their plain intervals). Returns the game fields stepped; *wall the wall fields, *maxspan the longest
 * interval the fps cap or the tick gate paced to, in fields, *sig a signature of every present time and step. */
static long long pace(int fps, int tick, int realstep, int hold_on, int min, double cost, int hitch_at, double hitch,
                      int n, double *wall, double *maxspan, unsigned long long *sig)
{
    const long long field = 1000000000LL / 60, interval = tick > 0 ? 1000000000LL / tick : 0;
    long long now = 1000000000LL, plast = 0, tlast = 0, span = 0, flast = 0, owed = 0, offer = 0, game = 0, t0 = now;
    int i, logic_next = 1;
    *maxspan = 0; *sig = 1469598103934665603ULL;
    n_fields = n_l_fields = n_ll_fields = n_lll_fields = 0;
    for (i = 0; i < n; i++) {
        long long consumed = 0, hold;
        if (logic_next) {                                                       /* the frame's step */
            consumed = CALC_FRAMERATE(min);
            /* PrepareFrame (min 1): without realstep a front-end step is at least one tick interval */
            if (min == 1 && !realstep && tick > 0 && consumed < (60 * interval + 500000000LL) / 1000000000LL)
                consumed = (60 * interval + 500000000LL) / 1000000000LL;
            game += consumed;
        }
        now += llround((i == hitch_at ? hitch : cost) * field);                 /* the frame's work */
        hold = hold_on ? turok_hold_fields(consumed, realstep ? offer : 0) : 0;
        if (fps > 0) {                                                          /* fps cap */
            long long tgt = 1000000000LL / fps;
            if (tick <= 0) tgt = turok_hold_span_ns(tgt, hold, field);
            if ((double) tgt / field > *maxspan) *maxspan = (double) tgt / field;
            if (plast && now - plast < tgt) now = plast + tgt;
            plast = now;
        }
        if (tick > 0) {                                                         /* tick gate */
            if (consumed > 0 || span <= 0) span = turok_hold_span_ns(interval, hold, field);
            if ((double) span / field > *maxspan) *maxspan = (double) span / field;
            if (!tlast) { tlast = now; logic_next = 1; }
            else if (now - tlast >= span) { logic_next = 1; tlast += span; if (now - tlast >= span) tlast = now; }
            else logic_next = 0;
        } else logic_next = 1;
        if (realstep) {                                                         /* realstep */
            if (flast) { offer = turok_realstep_fields(now - flast, field, consumed, &owed);
                         n_fields = n_l_fields = n_ll_fields = n_lll_fields = (unsigned long) offer; }
            flast = now;
        }
        *sig = (*sig ^ (unsigned long long) now) * 1099511628211ULL;
        *sig = (*sig ^ (unsigned long long) consumed) * 1099511628211ULL;
    }
    *wall = (double) (now - t0) / field;
    return game;
}

static void hold_row(const char *name, int fps, int tick, int realstep, int min, double cost, int hitch_at, double hitch)
{
    const int n = 1200;
    double wall, span, wall0, span0, top;
    unsigned long long sig, sig0;
    long long game = pace(fps, tick, realstep, 1, min, cost, hitch_at, hitch, n, &wall, &span, &sig);
    long long game0 = pace(fps, tick, realstep, 0, min, cost, hitch_at, hitch, n, &wall0, &span0, &sig0);
    double expect = wall - (hitch_at >= 0 && hitch > TUROK_REALSTEP_MAX_FIELDS ? hitch - TUROK_REALSTEP_HITCH_FIELDS : 0);
    const char *why = 0;
    if (min >= 3 && fabs((double) game - expect) > 0.01 * expect + min) why = "game time is not wall time";
    if (min <= 2 && (sig != sig0 || game != game0)) why = "a min 1/2 run changed with the hold";
    top = span0 > min ? span0 : min;          /* the plain interval, or the minimum when longer */
    if (span > top + 1e-6) why = "a hold paced past the minimum";
    if (why) { printf("FAIL %s: %s (game %lld, wall %.1f, expected %.1f; no hold: game %lld wall %.1f; max span %.2f)\n",
                      name, why, game, wall, expect, game0, wall0, span); s_fail++; }
    printf("%-52s game/wall %.3f (no hold %.3f)  max span %.2f fields\n", name, (double) game / expect,
           (double) game0 / (wall0 - (wall - expect)), span);
}

int main(void)
{
    double a[600];
    unsigned x = 12345u;
    int i;
#define FILL(expr) for (i = 0; i < 600; i++) { x = x * 1664525u + 1013904223u; a[i] = (expr); }

    /* CALC_FRAMERATE(2): UpdateGAME, logic every present (3DS default fps 30 / tick 0) */
    ROW("min2 uneven 2,2,6,2,8,2", 2, EVERY, 0, 2, 2, 6, 2, 8, 2);
    ROW("min2 sustained 6,6,6,6", 2, EVERY, 0, 6, 6, 6, 6, 6, 6, 6, 6);
    ROW("min2 12-field hitch 2,2,12,2,2", 2, EVERY, 0, 2, 2, 12, 2, 2);
    ROW("min2 1 s hitch (60 fields)", 2, EVERY, 0, 2, 2, 60, 2, 2);
    ROW("min2 cap edge 8,9,8", 2, EVERY, 0, 8, 9, 8);
    FILL(2.0 + (x >> 8) % 5500 / 1000.0)
    ROWA("min2 jitter 2.0-7.5 x600", a, 2, EVERY, 0);
    FILL((i & 1) ? 2.02 : 1.98)
    ROWA("min2 alternating 1.98/2.02 x600", a, 2, EVERY, 0);
    FILL((i & 1) ? 3.0 : 1.5)
    ROWA("min2 alternating 1.5/3.0 x600", a, 2, EVERY, 0);
    /* vsync-locked 30 fps whose timestamps jitter by up to +-0.1 field: gaps straddle 2 without drifting */
    { double t0 = 0; for (i = 0; i < 600; i++) { double t; x = x * 1664525u + 1013904223u;
      t = 2.0 * (i + 1) + ((double) ((x >> 8) % 201) - 100.0) / 1000.0; a[i] = t - t0; t0 = t; } }
    ROWA("min2 vsync 30, timestamp jitter +-0.1 x600", a, 2, EVERY, 0);
    /* short presents (uncapped fps 0, tick 0) between slow ones: the floor's overshoot is repaid as debt */
    FILL(i % 3 == 2 ? 5.0 : 0.5)
    ROWA("min2 bursts 0.5,0.5,5 x600", a, 2, EVERY, 0);
    ROW("min2 1-field presents, logic each FLOOR", 2, EVERY, 1, 1, 1, 1, 1, 1, 1);
    /* CALC_FRAMERATE(2) at the play settings fps 60 / tick 30: logic on every other present */
    FILL(1.0)
    ROWA("min2 fps60 tick30 1-field presents x600", a, 2, ALTERNATE, 0);
    { double t0 = 0; for (i = 0; i < 600; i++) { double t; x = x * 1664525u + 1013904223u;
      t = 1.0 * (i + 1) + ((double) ((x >> 8) % 101) - 50.0) / 1000.0; a[i] = t - t0; t0 = t; } }
    ROWA("min2 fps60 tick30 timestamp jitter +-0.05", a, 2, ALTERNATE, 0);

    /* CALC_FRAMERATE(1): front-end screens (PrepareFrame), step on logic ticks (SIMGATE): every present
     * at tick 0, every other one at fps 60 / tick 30 */
    FILL(1.0)
    ROWA("min1 front-end fps 60 tick 0 x600", a, 1, EVERY, 0);
    ROWA("min1 front-end fps 60 tick 30 x600", a, 1, ALTERNATE, 0);
    FILL(2.0)
    ROWA("min1 front-end fps 30 x600", a, 1, EVERY, 0);
    FILL((i & 1) ? 1.02 : 0.98)
    ROWA("min1 alternating 0.98/1.02 x600", a, 1, EVERY, 0);
    FILL(1.0 + (x >> 8) % 4000 / 1000.0)
    ROWA("min1 jitter 1.0-5.0 x600", a, 1, EVERY, 0);
    ROW("min1 12-field hitch 1,1,12,1,1", 1, EVERY, 0, 1, 1, 12, 1, 1);
    ROW("min1 half-field presents (fps 120) FLOOR", 1, EVERY, 1, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5);

    /* CALC_FRAMERATE(3) / (4): intro cinematics, credits */
    FILL(3.0 + (x >> 8) % 4500 / 1000.0)
    ROWA("min3 jitter 3.0-7.5 x600", a, 3, EVERY, 0);
    ROW("min3 sustained 3", 3, EVERY, 0, 3, 3, 3, 3, 3, 3);
    ROW("min3 2-field presents (fps 30) FLOOR", 3, EVERY, 1, 2, 2, 2, 2, 2, 2);
    FILL(4.0 + (x >> 8) % 3500 / 1000.0)
    ROWA("min4 jitter 4.0-7.5 x600", a, 4, EVERY, 0);
    ROW("min4 uneven 4,5,6,4", 4, EVERY, 0, 4, 5, 6, 4);
    ROW("min4 2-field presents (fps 30) FLOOR", 4, EVERY, 1, 2, 2, 2, 2, 2, 2);

    /* HOLD: the whole present loop (fps, tick, realstep, min, frame cost in fields, hitch present, hitch fields) */
    { static const struct { int fps, tick; } cf[] = { {30, 0}, {60, 30}, {0, 30} };
      static const char *const cn[] = { "fps 30 tick 0", "fps 60 tick 30", "fps 0 tick 30" };
      int c, rs, m; char nm[96];
      for (c = 0; c < 3; c++) for (rs = 0; rs < 2; rs++) for (m = 1; m <= 4; m++) {
          snprintf(nm, sizeof nm, "HOLD min%d %s realstep %d", m, cn[c], rs);
          hold_row(nm, cf[c].fps, cf[c].tick, rs, m, 0.3, -1, 0);
          snprintf(nm, sizeof nm, "HOLD min%d %s realstep %d cost 2.6", m, cn[c], rs);
          if (rs) hold_row(nm, cf[c].fps, cf[c].tick, rs, m, 2.6, -1, 0);
          snprintf(nm, sizeof nm, "HOLD min%d %s realstep %d 20-field hitch", m, cn[c], rs);
          if (rs) hold_row(nm, cf[c].fps, cf[c].tick, rs, m, 0.3, 300, 20);
      } }

    if (s_fail) { printf("test_realstep: FAIL (%d)\n", s_fail); return 1; }
    printf("test_realstep: PASS\n");
    return 0;
}
