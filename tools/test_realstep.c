/* Host test for realstep: port/include/turok_realstep.h (the code os_shim.c runs per logic step) fed
 * through the engine's own CALC_FRAMERATE and REFRESHES_TO_FRAME_INC, which tools/test_realstep.sh
 * extracts from tengine.c / defs.h into engine_macros.h. Run: tools/test_realstep.sh (exit 0 = pass).
 *
 * Each step is a wall-clock gap in fields (may be fractional). Per step, as os_shim.c + UpdateGAME do:
 *   f = turok_realstep_fields(gap); n_fields = n_l = n_ll = n_lll = f;
 *   nNextFields = CALC_FRAMERATE(2); frame_increment = REFRESHES_TO_FRAME_INC(nNextFields, hz).
 * Checks (the design kept by the owner 2026-12-09: game time tracks wall time, no N64 slowdown):
 *   1. nNextFields = the measured whole fields, floored at 2 (CALC_FRAMERATE's minimum), and 2 for a
 *      gap over the 8-field cap (a hitch: discontinuity);
 *   2. total game fields = total wall fields, minus what hitches drop, plus what the floor adds;
 *      with no hitch and no sub-2-field step that is exact (integer gaps) or within one field
 *      (fractional gaps, the carry);
 *   3. frame_increment never exceeds REFRESHES_TO_FRAME_INC(8, hz) (2.0 at 60 Hz).
 */
#include <math.h>
#include <stdio.h>
#include "turok_realstep.h"
#include "engine_macros.h"

unsigned long n_fields, n_l_fields, n_ll_fields, n_lll_fields;
static int s_fail;

static void run(const char *name, const double *gap, int n, int hz)
{
    long long per = 1000000000LL / hz, carry = 0;   /* as os_shim.c */
    double wall = 0, expect = 0, finc_max = 0;
    double finc_cap = REFRESHES_TO_FRAME_INC(TUROK_REALSTEP_MAX_FIELDS, (float) hz);
    long long game = 0;
    int i, exact = 1;
    for (i = 0; i < n; i++) {
        long long el = llround(gap[i] * 1e9 / hz);
        long long f = turok_realstep_fields(el, per, &carry);
        int whole = (int) floor(gap[i] + 1e-9), want, nNextFields;
        float frame_increment;
        n_fields = n_l_fields = n_ll_fields = n_lll_fields = (unsigned long) f;
        nNextFields = CALC_FRAMERATE(2);
        frame_increment = REFRESHES_TO_FRAME_INC(nNextFields, (float) hz);
        if (whole > TUROK_REALSTEP_MAX_FIELDS) want = TUROK_REALSTEP_HITCH_FIELDS;
        else want = whole < 2 ? 2 : whole;
        /* a fractional gap may round up through the carry, never by more than one field */
        if (gap[i] == whole ? nNextFields != want : (nNextFields != want && nNextFields != want + 1)) {
            printf("FAIL %s @%dHz step %d: gap %.2f fields -> nNextFields %d, want %d\n", name, hz, i, gap[i], nNextFields, want);
            s_fail++;
        }
        if (frame_increment > finc_cap + 1e-6) {
            printf("FAIL %s @%dHz step %d: frame_increment %.3f > cap %.3f\n", name, hz, i, frame_increment, finc_cap);
            s_fail++;
        }
        if (frame_increment > finc_max) finc_max = frame_increment;
        if (whole > TUROK_REALSTEP_MAX_FIELDS || whole < 2) exact = 0;
        wall += gap[i];
        expect += whole > TUROK_REALSTEP_MAX_FIELDS ? TUROK_REALSTEP_HITCH_FIELDS : (gap[i] < 2 ? 2 : gap[i]);
        game += nNextFields;
    }
    if (fabs((double) game - expect) > 1.0 || (exact && fabs((double) game - wall) > 1.0)) {
        printf("FAIL %s @%dHz: game %lld fields, wall %.2f, expected %.2f\n", name, hz, game, wall, expect);
        s_fail++;
    }
    printf("%-34s @%dHz  steps=%-3d wall=%7.2f game=%5lld (game/wall %.3f)  max frame_increment %.2f (cap %.2f)\n",
           name, hz, n, wall, game, (double) game / wall, finc_max, finc_cap);
}

#define RUN(name, ...) do { static const double g_[] = { __VA_ARGS__ }; \
    run(name, g_, (int) (sizeof g_ / sizeof g_[0]), 60); run(name, g_, (int) (sizeof g_ / sizeof g_[0]), 50); } while (0)

int main(void)
{
    double jit[600];
    unsigned x = 12345u;
    int i;
    RUN("uneven 2,2,6,2,8,2", 2, 2, 6, 2, 8, 2);
    RUN("sustained 6,6,6,6", 6, 6, 6, 6, 6, 6, 6, 6);
    RUN("12-field hitch 2,2,12,2,2", 2, 2, 12, 2, 2);
    RUN("1 s hitch (60 fields)", 2, 2, 60, 2, 2);
    RUN("cap edge 8,9,8", 8, 9, 8);
    RUN("1-field steps (logic > 30 Hz)", 1, 1, 1, 1, 1, 1);
    for (i = 0; i < 600; i++) { x = x * 1664525u + 1013904223u; jit[i] = 2.0 + (x >> 8) % 5500 / 1000.0; }
    run("jitter 2.0-7.5 fields x600", jit, 600, 60);
    run("jitter 2.0-7.5 fields x600", jit, 600, 50);
    if (s_fail) { printf("test_realstep: FAIL (%d)\n", s_fail); return 1; }
    printf("test_realstep: PASS\n");
    return 0;
}
