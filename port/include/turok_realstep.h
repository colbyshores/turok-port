/* turok_realstep.h - realstep field accounting (os_shim.c osViSwapBuffer, once per present).
 *
 * On the N64 the scheduler recorded how many vblank fields each frame took and the engine sized the next
 * step from the last four: nNextFields = CALC_FRAMERATE(min) (tengine.c), at least the call site's
 * minimum: 2 in CEngineApp__UpdateGAME (3 or 4 for some cinematics, 1 in the cheat gallery), 1 for the
 * front-end screens through CEngineApp__PrepareFrame (GAMEPAK, LEGALSCREEN, TITLE), 4 for the credits.
 * The port has no scheduler thread, so os_shim.c measures the wall time instead and offers the engine
 * a field count here. Pure and integer-only so tools/test_realstep.c runs this exact code on the host.
 *
 * The rule is a wall-clock budget. *owed_ns is the wall time not yet stepped: every present adds the
 * time since the previous present and subtracts the fields the engine actually stepped in the frame
 * just presented (`consumed`: the nNextFields of every step taken, counted where the step is applied,
 * 0 for a GAME render-only frame or a frame that took no step). The offer is the whole fields owed, at
 * least 1, written into all four field-history slots so CALC_FRAMERATE returns max(min, offer).
 *   - Game time tracks wall time whatever the call site's minimum: a front-end screen (min 1) stepping
 *     every present at 60 fps is offered 1 and steps 1; a game step (min 2) offered 1 steps 2 and the
 *     extra field becomes debt (negative owed) that the next presents repay, so gaps that straddle 2
 *     fields (1.98, 2.02, ...) step 2, 2, ... at wall speed instead of 1, 3, ... (2, 3 after the floor).
 *   - Render-only GAME frames (tick 30 at fps 60) step nothing, so their time stays owed for the next
 *     logic step; a front-end screen steps on every present, also on those.
 *   - The debt is clamped to TUROK_REALSTEP_MAX_DEBT fields: a site whose minimum exceeds the present
 *     interval (logic above 30 Hz at min 2, the credits' min 4 at 30 fps, the min 3/4 intro cinematics)
 *     runs ahead of wall time by its minimum, as it did before realstep (the N64 scheduler held such
 *     frames on screen for m_nPredictFields fields; the port's present pacing does not).
 *   - Above TUROK_REALSTEP_MAX_FIELDS owed (7.5 Hz at 60 Hz) the gap is a load hitch, not a slow frame:
 *     the offer is the engine's normal step (2 fields) and the rest is dropped, the N64's drop-the-outlier
 *     behaviour (also after a level load, whose frames step nothing).
 */
#ifndef TUROK_REALSTEP_H
#define TUROK_REALSTEP_H

#define TUROK_REALSTEP_MAX_FIELDS   8
#define TUROK_REALSTEP_HITCH_FIELDS 2
#define TUROK_REALSTEP_MAX_DEBT     2   /* fields of negative owed kept at most */

/* el_ns: wall time since the previous call; field_ns: one field; consumed: fields stepped since the
 * previous call. Returns the field count to offer the next step. */
static inline long long turok_realstep_fields(long long el_ns, long long field_ns, long long consumed,
                                              long long *owed_ns)
{
    long long owed = *owed_ns + el_ns - consumed * field_ns, f;
    if (owed < -TUROK_REALSTEP_MAX_DEBT * field_ns) owed = -TUROK_REALSTEP_MAX_DEBT * field_ns;
    f = owed / field_ns;
    if (f > TUROK_REALSTEP_MAX_FIELDS) { f = TUROK_REALSTEP_HITCH_FIELDS; owed = TUROK_REALSTEP_HITCH_FIELDS * field_ns; }
    if (f < 1) f = 1;
    *owed_ns = owed;
    return f;
}

#endif
