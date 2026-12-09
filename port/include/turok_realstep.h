/* turok_realstep.h - realstep field accounting for one logic step (os_shim.c osViSwapBuffer).
 *
 * On the N64 the scheduler recorded how many vblank fields each frame took and CEngineApp__UpdateGAME
 * sized the next logic step from the last four (CALC_FRAMERATE, tengine.c). The port has no scheduler
 * thread, so os_shim.c measures the wall time since the previous logic step and converts it here.
 * Pure and integer-only so tools/test_realstep.c runs this exact code on the host.
 *
 * Whole fields elapsed, carrying the sub-field remainder in *carry_ns so no time is lost to rounding;
 * at least 1. Above TUROK_REALSTEP_MAX_FIELDS (7.5 Hz at 60 Hz) the gap is a load hitch, not a slow
 * frame: the step is the engine's normal minimum (2 fields) and the time is dropped (carry 0), the N64's
 * drop-the-outlier behaviour. The caller writes the result into all four field-history slots, so
 * CALC_FRAMERATE returns it exactly (floored at its own minimum) and game time tracks wall time.
 */
#ifndef TUROK_REALSTEP_H
#define TUROK_REALSTEP_H

#define TUROK_REALSTEP_MAX_FIELDS   8
#define TUROK_REALSTEP_HITCH_FIELDS 2

static inline long long turok_realstep_fields(long long el_ns, long long field_ns, long long *carry_ns)
{
    long long f;
    el_ns += *carry_ns;
    f = el_ns / field_ns;
    if (f < 1) f = 1;
    if (f > TUROK_REALSTEP_MAX_FIELDS) { f = TUROK_REALSTEP_HITCH_FIELDS; el_ns = TUROK_REALSTEP_HITCH_FIELDS * field_ns; }
    *carry_ns = el_ns - f * field_ns;
    if (*carry_ns < -field_ns) *carry_ns = -field_ns;
    return f;
}

#endif
