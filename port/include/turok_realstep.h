/* turok_realstep.h - realstep field accounting for one logic step (os_shim.c osViSwapBuffer).
 *
 * On the N64 the scheduler recorded how many vblank fields each frame took and CEngineApp__UpdateGAME
 * sized the next logic step from the last four (CALC_FRAMERATE, tengine.c). The port has no scheduler
 * thread, so os_shim.c measures the wall time since the previous logic step and converts it here.
 * Pure and integer-only so tools/test_realstep.c runs this exact code on the host.
 *
 * Whole fields elapsed, carrying the sub-field remainder in *carry_ns so no time is lost to rounding.
 * The step is at least TUROK_REALSTEP_MIN_FIELDS (2), CALC_FRAMERATE's own floor: a shorter gap still
 * advances 2 fields, and the time taken beyond the wall clock is carried as a negative carry (a debt)
 * that the next gaps repay, so gaps that straddle 2 fields (1.98, 2.02, ...) step 2, 2, ... instead of
 * 1, 3, ... (which CALC_FRAMERATE would floor to 2, 3: 25 % fast). The debt is clamped to
 * TUROK_REALSTEP_MAX_DEBT fields, so logic that ticks faster than 30 Hz runs ahead of wall time by a
 * bounded amount per step instead of building a debt it never repays.
 * Above TUROK_REALSTEP_MAX_FIELDS (7.5 Hz at 60 Hz) the gap is a load hitch, not a slow frame: the step
 * is the engine's normal minimum (2 fields) and the time is dropped (carry 0), the N64's
 * drop-the-outlier behaviour. The caller writes the result into all four field-history slots, so
 * CALC_FRAMERATE returns it exactly and game time tracks wall time.
 */
#ifndef TUROK_REALSTEP_H
#define TUROK_REALSTEP_H

#define TUROK_REALSTEP_MAX_FIELDS   8
#define TUROK_REALSTEP_HITCH_FIELDS 2
#define TUROK_REALSTEP_MIN_FIELDS   2   /* CALC_FRAMERATE(2) never steps less */
#define TUROK_REALSTEP_MAX_DEBT     2   /* fields of negative carry kept at most */

static inline long long turok_realstep_fields(long long el_ns, long long field_ns, long long *carry_ns)
{
    long long f;
    el_ns += *carry_ns;
    f = el_ns / field_ns;
    if (f > TUROK_REALSTEP_MAX_FIELDS) { f = TUROK_REALSTEP_HITCH_FIELDS; el_ns = TUROK_REALSTEP_HITCH_FIELDS * field_ns; }
    if (f < TUROK_REALSTEP_MIN_FIELDS) f = TUROK_REALSTEP_MIN_FIELDS;
    *carry_ns = el_ns - f * field_ns;
    if (*carry_ns < -TUROK_REALSTEP_MAX_DEBT * field_ns) *carry_ns = -TUROK_REALSTEP_MAX_DEBT * field_ns;
    return f;
}

#endif
