/*
 * turok_voice.h - the voice interface: how the N64 synthesizer's voices reach an audio backend.
 *
 * The libaudio synthesizer (turoksnd/abi) keeps running every audio frame as the CONTROL engine: the
 * same client callbacks, update queue, envelope arithmetic and voice allocation and stealing as the
 * original. Where it used to build ADPCM / resample / envelope-mix commands for a physical voice, it
 * now describes the voice's state through this interface instead. One voice index is one physical
 * voice of the synthesizer (0 .. TUROK_VOICE_MAX - 1).
 *
 *   backend         file             plays the voices with
 *   software        voice_soft.c     a CPU model: DSP-ADPCM decode, the N64 4-tap resampler, a gain
 *                                    ramp; returns the mixed buses for the reverb pass (PC)
 *   hardware        voice_3ds.c      one ndsp channel per voice (3DS); the CPU keeps only the reverb: the
 *                                    software engine renders the effects bus for the voices that send to it
 *
 * Both play the one shared pack (turok_voicepack.h), so the PC tests the data the 3DS plays. The
 * calls map 1:1 onto an ndsp channel:
 *
 *   turokVoiceStart     queue the sample's parts (intro, then the loop part as a looping buffer, then
 *                       the tail of a finite loop), each with its stored decoder history
 *   turokVoiceSetRate   ndspChnSetRate(rateHz)
 *   turokVoiceSetMix    ndspChnSetMix: front L/R = mix[0], mix[1]; aux send L/R = mix[4], mix[5]
 *   turokVoiceStop      ndspChnReset
 *   turokVoiceFrame     the frame boundary: commit the parameters set since the last call
 *
 * Contract:
 *  - Calls come from the synthesizer's control pass (under the synth lock). Changes made between two
 *    turokVoiceFrame() calls take effect together at the next one; of several calls on a voice the
 *    last wins (stop then start = start; start then stop = nothing plays).
 *  - Gains are linear, 1.0 = full scale. The control engine already folds the envelope, pan and the
 *    dry/wet split into them, so a backend applies them as given: levels ramp linearly from the
 *    previous frame's values to the new ones over the frame.
 *  - rateHz is the voice's sample rate (pitch ratio x the synthesizer's output rate), so a sample
 *    stored at the output rate plays at its natural speed when rateHz equals the output rate.
 *  - A voice whose sample has played out stays allocated and silent until turokVoiceStop().
 *  - The software backend renders into the buses returned by turokVoiceBus(); the pointers are fixed
 *    for the life of the backend and a frame's contents are valid until the next turokVoiceFrame().
 *    The hardware backend's buses have no dry signal (dryL, dryR are NULL: the DSP plays it); the effects
 *    bus is the software render of the voices that send to the reverb.
 */
#ifndef TUROK_VOICE_H
#define TUROK_VOICE_H

#include <stdint.h>

/* The pack types (turok_voicepack.h) are opaque here, so this header stays free of <string.h>, which
 * the libaudio build cannot take after the libultra headers. */
typedef struct TurokVoiceSample TurokVoiceSample;
typedef struct TurokVoicePack   TurokVoicePack;
struct ALWaveTable_s;

/* A voice backend exists in this build (the software one on the PC, ndsp on the 3DS). */
#define TUROK_VOICES 1

#define TUROK_VOICE_MAX         32      /* the synthesizer's physical voices (maxPVoices) */
#define TUROK_VOICE_BUS_SAMPLES 1024    /* the largest frame the software buses hold */

/* A voice's gains, Q15 (0x8000 = 1.0) as the envmixer computes them; each is within +-0x7FFF. */
typedef struct {
    int16_t front[2];   /* dry send, left and right */
    int16_t aux[2];     /* effects send, left and right */
} TurokVoiceMix;

/* The mixed signal of one frame. All four are TUROK_VOICE_BUS_SAMPLES long; dryL/dryR are NULL when the
 * dry signal is played elsewhere (hardware backend). */
typedef struct {
    int16_t *dryL, *dryR;
    int16_t *auxL, *auxR;
} TurokVoiceBus;

/* ---- the pack and the mode switch (turok_voice.c) ---- */

/* Is the synthesizer playing its voices through this interface? (cfg `audio_voices 1`, and a usable
 * pack and backend; otherwise 0 and the software Acmd mixer plays everything.) */
extern int g_turokVoiceActive;

/* Open the pack and start the backend, if `audio_voices` asks for it. Once, before the synth runs. */
void turokVoiceSetup(int outputRate);

/* The pack sample for a wave of the synthesizer's banks; NULL when the pack lacks it. */
const TurokVoiceSample *turokVoiceResolve(const struct ALWaveTable_s *wave);

/* Write the waves turokVoiceResolve() could not find (it only records them: it runs on the audio thread).
 * Main thread, once per present (os_shim.c on the PC, audioFlushReport on the 3DS). */
void turokVoiceReport(void);

/* ---- the backend ---- */

int  turokVoiceInit(const TurokVoicePack *pack, int outputRate);    /* 0 = ok */
void turokVoiceStart(int voice, const TurokVoiceSample *sample, float rateHz, const TurokVoiceMix *mix);
void turokVoiceSetRate(int voice, float rateHz);
void turokVoiceSetMix(int voice, const TurokVoiceMix *mix);
void turokVoiceStop(int voice);
void turokVoiceFrame(int nSamples);
const TurokVoiceBus *turokVoiceBus(void);

#ifdef PLATFORM_3DS
/* Hardware backend statistics over a window (for the [audio] report); turokVoiceTakeWindow() returns them
 * and starts a new window. Audio thread only. */
typedef struct {
    unsigned frames;
    unsigned voicesSum, voicesPeak;         /* synth voices playing a sample */
    unsigned channelsSum, channelsPeak;     /* ndsp channels in use */
    unsigned auxSum, auxPeak;               /* voices the CPU renders for the reverb */
    unsigned steals, dropped, full;         /* voices stolen, voices left unheard, frames with every channel busy */
    unsigned commitUs, commitMaxUs;         /* ndsp commit (stops, starts, parameter pushes) per window / worst frame */
    unsigned auxRenderUs;                   /* the software effects-bus render, per window */
} TurokVoiceWindow;
void turokVoiceTakeWindow(TurokVoiceWindow *w);
#endif

#endif
