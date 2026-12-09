/*
 * voice_soft.h - the software voice engine (voice_soft.c): the CPU model of the synthesizer's voices.
 *
 * It takes the same calls as the voice interface (turok_voice.h) and renders into the buses
 * softVoiceBus() returns. The PC's voice backend is this engine unchanged; the 3DS backend (voice_3ds.c)
 * uses it in aux-only mode, for the reverb's input.
 */
#ifndef VOICE_SOFT_H
#define VOICE_SOFT_H

#include "turok_voice.h"

typedef enum {
    SOFT_FULL,          /* every voice, dry and effects buses (the PC backend) */
    SOFT_AUX_ONLY,      /* only the effects bus, and only for voices that send to it; the dry bus is silent */
    SOFT_DRY_MUTE       /* every voice rendered, dry bus silent (test: must equal SOFT_AUX_ONLY's effects bus) */
} SoftVoiceMode;

int  softVoiceInit(const TurokVoicePack *pack, int outputRate, SoftVoiceMode mode);
void softVoiceStart(int voice, const TurokVoiceSample *sample, float rateHz, const TurokVoiceMix *mix);
void softVoiceSetRate(int voice, float rateHz);
void softVoiceSetMix(int voice, const TurokVoiceMix *mix);
void softVoiceStop(int voice);
void softVoiceFrame(int nSamples);
const TurokVoiceBus *softVoiceBus(void);
int  softVoiceRendered(void);   /* voices rendered by the last softVoiceFrame() */

#endif
