/*
 * turok_voicestats.c - TUROK_VOICESTATS=1: how hard the game drives the N64 synthesizer's voices.
 *
 * The synth (turoksnd/abi) is the control engine of the planned hardware voice path, so what
 * matters is how many physical voices it has in use at once (the 3DS DSP has 24 channels; the
 * game configures 32) and which waves it starts. Two hooks feed this file:
 *
 *   turokVoiceStatsFrame()  alAudioFrame, once per synth frame: voices allocated (in use, including
 *                           those releasing) and voices whose envelope is playing.
 *   turokVoiceStatsWave()   alLoadParam(AL_FILTER_SET_WAVETABLE): a voice is started on a wave.
 *
 * A summary prints to stderr at exit as "[voicestats]" lines: peaks, the over-24 frame count, a
 * histogram, and one row per distinct wave (bank, sample-table offset, size, loop, start count).
 * Without the variable every entry point returns immediately.
 */
#ifndef PLATFORM_3DS

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include "turok_audiodiag.h"
#include "turok_env.h"

#define DSP_VOICES      24      /* the 3DS DSP's channel count */
#define MAX_TRACKED     64      /* histogram range (the synth allows 32 physical voices) */
#define MAX_WAVES       2048

typedef struct { TurokWaveInfo w; uint32_t starts; } WaveRow;

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static int      s_state = -1;                       /* -1 = not read yet, 0 = off, 1 = on */
static uint64_t s_frames;
static uint64_t s_histAlloc[MAX_TRACKED + 1], s_histPlay[MAX_TRACKED + 1];
static int      s_peakAlloc, s_peakPlay;
static uint64_t s_overAlloc, s_overPlay;
static WaveRow  s_waves[MAX_WAVES];
static int      s_nwaves;

static void report(void);

int turokVoiceStatsEnabled(void)
{
    if (s_state < 0) {
        const char *e = turokEnv(TENV_VOICESTATS);
        s_state = (e && atoi(e)) ? 1 : 0;
        if (s_state) atexit(report);
    }
    return s_state;
}

static int clampIdx(int n) { return n > MAX_TRACKED ? MAX_TRACKED : n; }

void turokVoiceStatsFrame(int allocated, int playing)
{
    if (!turokVoiceStatsEnabled()) return;
    pthread_mutex_lock(&s_lock);
    s_frames++;
    s_histAlloc[clampIdx(allocated)]++;
    s_histPlay[clampIdx(playing)]++;
    if (allocated > s_peakAlloc) s_peakAlloc = allocated;
    if (playing   > s_peakPlay)  s_peakPlay  = playing;
    if (allocated > DSP_VOICES) s_overAlloc++;
    if (playing   > DSP_VOICES) s_overPlay++;
    pthread_mutex_unlock(&s_lock);
}

void turokVoiceStatsWave(const struct ALWaveTable_s *w)
{
    TurokWaveInfo info;
    int i;

    if (!turokVoiceStatsEnabled() || !turokAudioWaveInfo(w, &info)) return;
    pthread_mutex_lock(&s_lock);
    for (i = 0; i < s_nwaves; i++) {
        const TurokWaveInfo *k = &s_waves[i].w;
        if (k->bank == info.bank && k->tblOffset == info.tblOffset && k->nsamples == info.nsamples &&
            k->loopStart == info.loopStart && k->loopEnd == info.loopEnd && k->loopCount == info.loopCount)
            break;
    }
    if (i == s_nwaves && s_nwaves < MAX_WAVES) { s_waves[s_nwaves].w = info; s_nwaves++; }
    if (i < s_nwaves) s_waves[i].starts++;
    pthread_mutex_unlock(&s_lock);
}

static void printHist(const char *name, const uint64_t *h)
{
    int i, last = 0;
    for (i = 0; i <= MAX_TRACKED; i++) if (h[i]) last = i;
    fprintf(stderr, "[voicestats] hist %s:", name);
    for (i = 0; i <= last; i++) fprintf(stderr, " %d=%llu", i, (unsigned long long)h[i]);
    fprintf(stderr, "\n");
}

static void report(void)
{
    uint64_t bytes = 0, loopBytes = 0;
    int i, adpcm = 0, raw = 0, looping = 0;

    for (i = 0; i < s_nwaves; i++) {
        const TurokWaveInfo *w = &s_waves[i].w;
        const int loops = w->loopCount != 0 && w->loopEnd > w->loopStart;
        if (w->isAdpcm) { adpcm++; bytes += w->byteLen; if (loops) loopBytes += w->byteLen; } else raw++;
        if (loops) looping++;
    }
    fprintf(stderr, "[voicestats] synth_frames=%llu\n", (unsigned long long)s_frames);
    fprintf(stderr, "[voicestats] peak_allocated=%d peak_playing=%d frames_over_%d_allocated=%llu frames_over_%d_playing=%llu\n",
            s_peakAlloc, s_peakPlay, DSP_VOICES, (unsigned long long)s_overAlloc, DSP_VOICES, (unsigned long long)s_overPlay);
    printHist("allocated", s_histAlloc);
    printHist("playing", s_histPlay);
    fprintf(stderr, "[voicestats] waves=%d vadpcm=%d raw_pcm16=%d looping=%d non_looping=%d vadpcm_bytes=%llu (looping %llu)\n",
            s_nwaves, adpcm, raw, looping, s_nwaves - looping, (unsigned long long)bytes, (unsigned long long)loopBytes);
    for (i = 0; i < s_nwaves; i++) {
        const TurokWaveInfo *w = &s_waves[i].w;
        fprintf(stderr, "[voicestats] wave bank=%d off=0x%06x bytes=%u type=%s n=%u loop=%u..%u x%u starts=%u\n",
                w->bank, w->tblOffset, w->byteLen, w->isAdpcm ? "vadpcm" : "pcm16", w->nsamples,
                w->loopStart, w->loopEnd, w->loopCount, s_waves[i].starts);
    }
}

#endif /* !PLATFORM_3DS */
