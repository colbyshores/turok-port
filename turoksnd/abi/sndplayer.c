/*====================================================================
 * Sndplayer.c
 *
 * Copyright 1993, Silicon Graphics, Inc.
 * All Rights Reserved.
 *
 * This is UNPUBLISHED PROPRIETARY SOURCE CODE of Silicon Graphics,
 * Inc.; the contents of this file may not be disclosed to third
 * parties, copied or duplicated in any form, in whole or in part,
 * without the prior written permission of Silicon Graphics, Inc.
 *
 * RESTRICTED RIGHTS LEGEND:
 * Use, duplication or disclosure by the Government is subject to
 * restrictions as set forth in subdivision (c)(1)(ii) of the Rights
 * in Technical Data and Computer Software clause at DFARS
 * 252.227-7013, and/or in similar or successor clauses in the FAR,
 * DOD or NASA FAR Supplement. Unpublished - rights reserved under the
 * Copyright Laws of the United States.
 *====================================================================*/

#include "sndp.h"
#include <os_internal.h>
#include <ultraerror.h>
#include <assert.h>

#ifdef PLATFORM_PORT
unsigned long g_alSndpCoalesced;   /* posts a full queue freed, or did not make, because they changed nothing */
#endif

static s32 _sndpReclaim(ALSndPlayer *sndp, ALSndpEvent *next);


void alSndpNew(ALSndPlayer *sndp, ALSndpConfig *c) 
{    
    u8            *ptr;
    ALEvent       evt;
    ALSoundState  *sState;
    u32           i;

    /*
     * Init member variables
     */
    sndp->maxSounds = c->maxSounds;
    sndp->target = -1;
    sndp->frameTime = AL_USEC_PER_FRAME;        /* time between API events */
    sState = (ALSoundState*)alHeapAlloc(c->heap, 1,
                                        c->maxSounds * sizeof(ALSoundState));
    sndp->sndState = sState;

    for(i = 0; i < c->maxSounds; i++)
	sState[i].sound = 0;

    /*
     * init the event queue
     */
    ptr = alHeapAlloc(c->heap, 1, c->maxEvents * sizeof(ALEventListItem));
    alEvtqNew(&sndp->evtq, (ALEventListItem *)ptr, c->maxEvents);
    
    /*
     * add ourselves to the driver
     */
    sndp->drvr = &alGlobals->drvr;
    sndp->node.next = NULL;
    sndp->node.handler = _sndpVoiceHandler;
    sndp->node.clientData = sndp;
    alSynAddPlayer(sndp->drvr, &sndp->node);

    /*
     * Start responding to API events
     */
    evt.type = AL_SNDP_API_EVT;
    alEvtqPostEvent(&sndp->evtq, (ALEvent *)&evt, sndp->frameTime);
    sndp->nextDelta = _sndpNextEvent(sndp);

}

/*************************************************************
 * Sound Player private routines
 *************************************************************/
ALMicroTime _sndpVoiceHandler(void *node)
{
    ALSndPlayer *sndp = (ALSndPlayer *) node;

    do {
        switch (sndp->nextEvent.type) {
            case (AL_SNDP_API_EVT):
                /* nothing to do: _sndpNextEvent put the next one on the queue */
                break;

            default:
                _handleEvent(sndp, (ALSndpEvent *)&sndp->nextEvent);
                break;
        }
        sndp->nextDelta = _sndpNextEvent(sndp);
        
    } while (sndp->nextDelta == 0);
    sndp->curTime += sndp->nextDelta;
    return sndp->nextDelta;
}

/*
 * Take the next event off the queue. The API event is the one that brings the
 * handler back every frameTime, and the handler loops until it reads an event
 * with a delta, so the queue must always hold it: an empty queue reads as type
 * -1, delta 0, for ever. It goes back on the queue here, into the item
 * alEvtqNextEvent has just freed, so the post cannot fail when the application
 * has filled every other item. Its state is 0 so that _removeEvents never takes
 * it for a sound's event. Both calls run under the lock the caller holds.
 */
static
ALMicroTime _sndpNextEvent(ALSndPlayer *sndp)
{
    ALSndpEvent evt;
    ALMicroTime delta;

    delta = alEvtqNextEvent(&sndp->evtq, &sndp->nextEvent);
    if (sndp->nextEvent.type == AL_SNDP_API_EVT) {
        evt.common.type = AL_SNDP_API_EVT;
        evt.common.state = 0;
        alEvtqPostEvent(&sndp->evtq, (ALEvent *)&evt, sndp->frameTime);
    }
    return delta;
}

/*
 * The application's posts. The game sets each playing sound's volume, pan,
 * pitch and fx mix every logic tick, and stops (or starts) a sound every tick
 * until the handler has changed its state; the handler takes everything
 * posted since its last call in one go, every frameTime. When the game runs
 * more ticks than that between two handler calls (an unpaced host run: dozens
 * per synth frame), those posts fill the queue and alEvtqPostEvent drops the
 * rest - a stop among them leaves a looping sound playing. So on a full queue
 * _sndpReclaim makes room: it keeps only the newest post of each parameter of
 * a sound, and drops a play or stop repeating the sound's last one (it would
 * find the sound already in that state). Sound states and the voices' last
 * values match a big queue (tools/test_evtq_diff.c); it is not strictly a
 * no-op, though: the envelope mixer does not restart its ramp on a pan or fx
 * update (env.c), so a skipped one can move where a running ramp (a volume
 * post's: 1 ms) goes on from - only on a full queue, where posts were lost.
 * The handler's posts come here too (the game may have used the item of the
 * event it holds), but with nothing to reclaim one is still dropped (an end:
 * the sound stays stopping). With a free item, paced play is as before.
 */
void __sndpPostEvent(ALSndPlayer *sndp, ALSndpEvent *evt, ALMicroTime delta)
{
    if (!sndp->evtq.freeList.next && _sndpReclaim(sndp, delta == 0 ? evt : 0) == 2) {
#ifdef PLATFORM_PORT
        g_alSndpCoalesced++;
#endif
        return;
    }
    alEvtqPostEvent(&sndp->evtq, (ALEvent *)evt, delta);
}

/* The sound an event is for, as an index into sndState; -1 for none (the API event) or past 32. */
static s32 _sndpIndex(ALSndPlayer *sndp, ALSndpEvent *e)
{
    s32 i;

    if (!e->common.state)
        return -1;
    i = (s32)(e->common.state - (ALSoundState *)sndp->sndState);
    return (i >= 0 && i < sndp->maxSounds && i < 32) ? i : -1;
}

/* A parameter event's slot (0-3), or -1. */
static s32 _sndpParamSlot(s16 type)
{
    switch (type) {
        case AL_SNDP_PAN_EVT:   return 0;
        case AL_SNDP_VOL_EVT:   return 1;
        case AL_SNDP_PITCH_EVT: return 2;
        case AL_SNDP_FX_EVT:    return 3;
        default:                return -1;
    }
}

/*
 * Make room on a full queue. Only the leading events with delta 0 are looked
 * at: the handler has not taken them yet and they all fire at once, in order;
 * a post with delta 0 goes at their end, so `next` (the post being made, or 0)
 * comes last. Going forward, per sound:
 *   param[slot] - its latest parameter event of that kind since the last event
 *                 that reads the parameters (a play, a stop, a decay, an end);
 *                 a later one of the same kind supersedes it: freed (newest kept);
 *   last        - the last play or stop seen (or -1): a play after a play, or a
 *                 stop after a stop, with only parameters between them, finds
 *                 the sound already in the state it asks for and does nothing,
 *                 so it is freed (or, being `next`, not posted) and it does not
 *                 count as reading the parameters.
 * Returns 1 if an item was freed, 2 if `next` is a redundant play or stop, 0
 * otherwise (the post is then dropped). The API event (no sound) is untouched.
 */
static s32 _sndpReclaim(ALSndPlayer *sndp, ALSndpEvent *next)
{
    ALEventListItem     *param[4][32];
    s16                 last[32];
    ALLink              *node;
    ALEventListItem     *item, *drop;
    ALSndpEvent         *e;
    s32                 i, k, slot, ret = 0;
    OSIntMask           mask;

    mask = osSetIntMask(OS_IM_NONE);
    for (i = 0; i < 32; i++) {
        last[i] = -1;
        for (k = 0; k < 4; k++)
            param[k][i] = 0;
    }
    node = sndp->evtq.allocList.next;
    for (;;) {
        if (node && ((ALEventListItem *)node)->delta != 0)
            node = 0;                                   /* past the leading run */
        item = (ALEventListItem *)node;
        if (!(e = item ? (ALSndpEvent *)&item->evt : next))
            break;
        drop = 0;
        if ((i = _sndpIndex(sndp, e)) >= 0) {
            slot = _sndpParamSlot(e->common.type);
            if (slot >= 0) {
                if (param[slot][i])
                    drop = param[slot][i];
                param[slot][i] = item;
            } else if ((e->common.type == AL_SNDP_PLAY_EVT || e->common.type == AL_SNDP_STOP_EVT) &&
                       last[i] == e->common.type) {
                if (!item) {
                    ret = 2;
                    break;
                }
                drop = item;
            } else {
                for (k = 0; k < 4; k++)
                    param[k][i] = 0;
                last[i] = (e->common.type == AL_SNDP_PLAY_EVT || e->common.type == AL_SNDP_STOP_EVT)
                          ? e->common.type : -1;
            }
        }
        if (drop) {
            alUnlink((ALLink *)drop);   /* delta 0: the next item's delta is unchanged */
            alLink((ALLink *)drop, &sndp->evtq.freeList);
#ifdef PLATFORM_PORT
            g_alSndpCoalesced++;
#endif
            ret = 1;
            break;
        }
        if (!item)
            break;
        node = node->next;
    }
    osSetIntMask(mask);
    return ret;
}

void _handleEvent(ALSndPlayer *sndp, ALSndpEvent *event) 
{
    ALVoiceConfig       vc;
    ALSound             *snd;
    ALVoice             *voice;
    ALPan               pan;
    f32                 pitch;
    ALSndpEvent         evt;
    ALMicroTime         delta;

    s16                 vol;
    s16                 tmp;
    s32                 vtmp;
    ALSoundState        *state;

    state = event->common.state;
    snd   = state->sound;
            

    switch (event->msg.type) {
        case (AL_SNDP_PLAY_EVT):
            if (state->state != AL_STOPPED || !snd)
                return;
            
            vc.fxBus      = 0;            /* effect buss 0 */
            vc.priority   = state->priority;
	    vc.unityPitch = 0;

            voice = &state->voice;
            alSynAllocVoice(sndp->drvr, voice, &vc);

            vol   = (s16) ((s32) snd->envelope->attackVolume*state->vol/AL_VOL_FULL);
            tmp   = state->pan - AL_PAN_CENTER + snd->samplePan;
            tmp   = MAX(tmp, AL_PAN_LEFT);
            pan   = (ALPan) MIN(tmp, AL_PAN_RIGHT);
            pitch = state->pitch;
            delta   = snd->envelope->attackTime;
            
            alSynStartVoice(sndp->drvr, voice, snd->wavetable);
            state->state = AL_PLAYING;
            
            alSynSetPan(sndp->drvr, voice, pan);
            alSynSetVol(sndp->drvr, voice, vol, delta);
            alSynSetPitch(sndp->drvr, voice, pitch);
            alSynSetFXMix(sndp->drvr, voice, state->fxMix);
            
            evt.common.type     = AL_SNDP_DECAY_EVT;
            evt.common.state    = state;
	    delta = (ALMicroTime) _DivS32ByF32 (snd->envelope->attackTime, state->pitch);
            __sndpPostEvent(sndp, &evt, delta);
            break;
                
        case (AL_SNDP_STOP_EVT):
            if (state->state != AL_PLAYING || !snd)
                return;

	    delta = (ALMicroTime) _DivS32ByF32 (snd->envelope->releaseTime, state->pitch);
            alSynSetVol(sndp->drvr, &state->voice, 0, delta);

            if (delta) {
                evt.common.type  = AL_SNDP_END_EVT;
                evt.common.state = state;
                __sndpPostEvent(sndp, &evt, delta);
                state->state = AL_STOPPING;
            } else {
                /* note: this code is repeated in AL_SNDP_END_EVT */
                alSynStopVoice(sndp->drvr, &state->voice);
                alSynFreeVoice(sndp->drvr, &state->voice);
                _removeEvents(&sndp->evtq, state);
                state->state = AL_STOPPED;
            }            
            break;

        case (AL_SNDP_PAN_EVT):
            state->pan = event->pan.pan;
            if (state->state == AL_PLAYING && snd){
                tmp   = state->pan - AL_PAN_CENTER + snd->samplePan;
                tmp   = MAX(tmp, AL_PAN_LEFT);
                pan   = (ALPan) MIN(tmp, AL_PAN_RIGHT);
                alSynSetPan(sndp->drvr, &state->voice, pan);
            }
            break;

        case (AL_SNDP_PITCH_EVT):
	    /* Limit the pitch to a practical value even though we only need */
	    /* to limit it to a non-zero number to avoid divide by zero. */
            if ((state->pitch = event->pitch.pitch) < MIN_RATIO)
		state->pitch = MIN_RATIO;
	    
            if (state->state == AL_PLAYING){
                alSynSetPitch(sndp->drvr, &state->voice, state->pitch);
            }
            break;
            
        case (AL_SNDP_FX_EVT):
            state->fxMix = event->fx.mix;
            if (state->state == AL_PLAYING)
                alSynSetFXMix(sndp->drvr, &state->voice, state->fxMix);
            break;

        case (AL_SNDP_VOL_EVT):
            state->vol = event->vol.vol;
            if (state->state == AL_PLAYING && snd){
                vtmp  = snd->envelope->decayVolume * state->vol/AL_VOL_FULL;            
                alSynSetVol(sndp->drvr, &state->voice, (s16) vtmp, 1000);
            }
            break;

        case (AL_SNDP_DECAY_EVT):
            /*
             * The voice has theoretically reached its attack velocity,
             * set up callback for release envelope - except for a looped sound
             */
            if (snd->envelope->decayTime != -1){
                vtmp   = snd->envelope->decayVolume * state->vol/AL_VOL_FULL;            
		delta = (ALMicroTime) _DivS32ByF32 (snd->envelope->decayTime, state->pitch);
                alSynSetVol(sndp->drvr, &state->voice, (s16) vtmp, delta);
                evt.common.type        = AL_SNDP_STOP_EVT;
                evt.common.state       = state;
                __sndpPostEvent(sndp, &evt, delta);
            }
            break;

        case (AL_SNDP_END_EVT):
            /* note: this code is repeated in AL_SNDP_STOP_EVT */
            alSynStopVoice(sndp->drvr, &state->voice);
            alSynFreeVoice(sndp->drvr, &state->voice);
            _removeEvents(&sndp->evtq, state);
            state->state = AL_STOPPED;
            break;

        default:
            break;
    }
}

static
void _removeEvents(ALEventQueue *evtq, ALSoundState *state)
{
    ALLink              *thisNode;
    ALLink              *nextNode;
    ALEventListItem     *thisItem;
    ALSndpEvent         *thisEvent;
    OSIntMask           mask;

    mask = osSetIntMask(OS_IM_NONE);

    thisNode = evtq->allocList.next;
    while( thisNode != 0 ) {
	nextNode = thisNode->next;
        thisItem = (ALEventListItem *)thisNode;
        thisEvent = (ALSndpEvent *) &thisItem->evt;
        if (thisEvent->common.state == state){
            alUnlink(thisNode);
            alLink(thisNode, &evtq->freeList);
        }
	thisNode = nextNode;
    }
    
    osSetIntMask(mask);
}


/*
  This routine safely divides a signed 32-bit integer
  by a floating point value.  It avoids overflow by using
  a double to store the result and then before truncating
  to an integer it compares the result to the limit and
  limits it on overflow.  Underflow is handled automatically
  by the CPU which limits the value to zero.

  Presently this routine is  used to divide a time in usecs
  by a pitch ratio. Since the time could be a very large number,
  very small pitch ratios can cause the reult to overflow,
  causing a floating point exception.
*/
static
s32 _DivS32ByF32 (s32 i, f32 f)
{
    #define INT_MAX         2147483647      /* Should be in a limits.h file. */

    f64	rd;
    int	ri;

    assert(f!=0);	/* Caller must make sure we do not divide by zero! */

    rd = i/f;		/* Store result as a double to avoid overflow. */
    
    if (rd > INT_MAX)	/* Limit the value if necessary. */
	ri = INT_MAX;
    else
	ri = rd;

    return ri;
}
