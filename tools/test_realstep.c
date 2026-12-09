/* Host test for realstep: port/include/turok_realstep.h (the code os_shim.c runs per logic step) fed
 * through the engine's own CALC_FRAMERATE and REFRESHES_TO_FRAME_INC, which tools/test_realstep.sh
 * extracts from tengine.c / defs.h into engine_macros.h. Run: tools/test_realstep.sh (exit 0 = pass).
 *
 * Each step is a wall-clock gap in fields (may be fractional). Per step, as os_shim.c + UpdateGAME do:
 *   f = turok_realstep_fields(gap); n_fields = n_l = n_ll = n_lll = f;
 *   nNextFields = CALC_FRAMERATE(2); frame_increment = REFRESHES_TO_FRAME_INC(nNextFields, hz).
 * Checks (the design kept by the owner 2026-12-09: game time tracks wall time, no N64 slowdown):
 *   1. nNextFields = the measured whole fields, floored at 2 (CALC_FRAMERATE's minimum), and 2 for a
 *      gap over the 8-field cap (a hitch: discontinuity); a fractional gap may round up by one field
 *      through the carry, and a step after a sub-2-field one may be up to the carried debt shorter;
 *   2. total game fields = total wall fields minus what hitches drop, within one field (exact for
 *      integer gaps, the carry for fractional ones) -- including gaps that straddle 2 fields, whose
 *      sub-2 steps are floored to 2 and repaid by the next ones (the alternating 1.98/2.02 row);
 *      rows marked FLOOR tick faster than 30 Hz on average: every step is 2 fields, game time runs
 *      ahead of wall time, and the carried debt stays within TUROK_REALSTEP_MAX_DEBT fields;
 *   3. frame_increment never exceeds REFRESHES_TO_FRAME_INC(8, hz) (2.0 at 60 Hz).
 */
#include <math.h>
#include <stdio.h>
#include "turok_realstep.h"
#include "engine_macros.h"

unsigned long n_fields, n_l_fields, n_ll_fields, n_lll_fields;
static int s_fail;

static void run(const char *name, const double *gap, int n, int hz, int floor_row)
{
    long long per = 1000000000LL / hz, carry = 0;   /* as os_shim.c */
    double wall = 0, expect = 0, finc_max = 0;
    double finc_cap = REFRESHES_TO_FRAME_INC(TUROK_REALSTEP_MAX_FIELDS, (float) hz);
    long long game = 0, debt_max = 0;
    int i;
    for (i = 0; i < n; i++) {
        long long el = llround(gap[i] * 1e9 / hz);
        long long debt = carry < 0 ? (-carry + per - 1) / per : 0;   /* whole fields owed before this step */
        long long f = turok_realstep_fields(el, per, &carry);
        int whole = (int) floor(gap[i] + 1e-9), want, lo, hi, nNextFields;
        float frame_increment;
        n_fields = n_l_fields = n_ll_fields = n_lll_fields = (unsigned long) f;
        nNextFields = CALC_FRAMERATE(2);
        frame_increment = REFRESHES_TO_FRAME_INC(nNextFields, (float) hz);
        if (whole > TUROK_REALSTEP_MAX_FIELDS) want = lo = hi = TUROK_REALSTEP_HITCH_FIELDS;
        else {
            want = whole < 2 ? 2 : whole;
            lo = want - (int) debt < 2 ? 2 : want - (int) debt;
            hi = want + (gap[i] == whole ? 0 : 1);   /* a fractional gap may round up through the carry */
        }
        if (nNextFields < lo || nNextFields > hi) {
            printf("FAIL %s @%dHz step %d: gap %.2f fields -> nNextFields %d, want %d (%d..%d)\n",
                   name, hz, i, gap[i], nNextFields, want, lo, hi);
            s_fail++;
        }
        if (frame_increment > finc_cap + 1e-6) {
            printf("FAIL %s @%dHz step %d: frame_increment %.3f > cap %.3f\n", name, hz, i, frame_increment, finc_cap);
            s_fail++;
        }
        if (frame_increment > finc_max) finc_max = frame_increment;
        if (-carry > debt_max) debt_max = -carry;
        wall += gap[i];
        expect += whole > TUROK_REALSTEP_MAX_FIELDS ? TUROK_REALSTEP_HITCH_FIELDS : gap[i];
        game += nNextFields;
    }
    if (floor_row ? (game != 2LL * n || (double) game < wall || debt_max > TUROK_REALSTEP_MAX_DEBT * per)
                  : fabs((double) game - expect) > 1.0) {
        printf("FAIL %s @%dHz: game %lld fields, wall %.2f, expected %.2f%s (max debt %.2f fields)\n", name, hz,
               game, wall, floor_row ? 2.0 * n : expect, floor_row ? " (FLOOR: every step 2)" : "",
               (double) debt_max / per);
        s_fail++;
    }
    printf("%-34s @%dHz  steps=%-3d wall=%7.2f game=%5lld (game/wall %.3f)  max frame_increment %.2f (cap %.2f)\n",
           name, hz, n, wall, game, (double) game / wall, finc_max, finc_cap);
}

#define RUNF(name, fl, ...) do { static const double g_[] = { __VA_ARGS__ }; \
    run(name, g_, (int) (sizeof g_ / sizeof g_[0]), 60, fl); run(name, g_, (int) (sizeof g_ / sizeof g_[0]), 50, fl); } while (0)
#define RUN(name, ...) RUNF(name, 0, __VA_ARGS__)

int main(void)
{
    double jit[600], alt[600];
    unsigned x = 12345u;
    int i;
    RUN("uneven 2,2,6,2,8,2", 2, 2, 6, 2, 8, 2);
    RUN("sustained 6,6,6,6", 6, 6, 6, 6, 6, 6, 6, 6);
    RUN("12-field hitch 2,2,12,2,2", 2, 2, 12, 2, 2);
    RUN("1 s hitch (60 fields)", 2, 2, 60, 2, 2);
    RUN("cap edge 8,9,8", 8, 9, 8);
    RUNF("1-field steps (logic > 30 Hz) FLOOR", 1, 1, 1, 1, 1, 1, 1);
    for (i = 0; i < 600; i++) { x = x * 1664525u + 1013904223u; jit[i] = 2.0 + (x >> 8) % 5500 / 1000.0; }
    run("jitter 2.0-7.5 fields x600", jit, 600, 60, 0);
    run("jitter 2.0-7.5 fields x600", jit, 600, 50, 0);
    /* frames near 30 fps that straddle 2 fields (uncapped fps 0, tick 0): measured 1,3,1,3 -> 25 % fast before */
    for (i = 0; i < 600; i++) alt[i] = (i & 1) ? 2.02 : 1.98;
    run("alternating 1.98/2.02 x600", alt, 600, 60, 0);
    run("alternating 1.98/2.02 x600", alt, 600, 50, 0);
    /* uneven pacing around 30 fps: a sub-2 step must be repaid, not just floored (11 % fast if not) */
    for (i = 0; i < 600; i++) alt[i] = (i & 1) ? 3.0 : 1.5;
    run("alternating 1.5/3.0 x600", alt, 600, 60, 0);
    run("alternating 1.5/3.0 x600", alt, 600, 50, 0);
    if (s_fail) { printf("test_realstep: FAIL (%d)\n", s_fail); return 1; }
    printf("test_realstep: PASS\n");
    return 0;
}
