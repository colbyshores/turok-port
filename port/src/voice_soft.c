/*
 * voice_soft.c - the software voice backend (turok_voice.h): plays the shared DSP-ADPCM pack on the CPU.
 *
 * Each voice is the N64 voice pipeline without the envelope: its sample's parts are decoded with the
 * reference DSP-ADPCM decoder, resampled with the N64 resampler's own 64-phase 4-tap kernel (so the
 * tone matches the Acmd mixer's), and added to the dry and effects buses with a gain that ramps
 * linearly across the frame. The levels come from the control engine; nothing here knows envelopes.
 */
#include "turok_voice.h"
#include "turok_voicepack.h"

#ifdef TUROK_VOICES

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "n64_resample_table.inc"

#define UNITY_PITCH 0x8000      /* resampler step for rate == output rate */
#define MAX_PITCH   0xFFFF      /* just under 2x: the synthesizer clips the ratio to 1.99996 */

enum { M_FRONT_L, M_FRONT_R, M_AUX_L, M_AUX_R, M_COUNT };

typedef struct {
    const TurokVoiceSample *sample;     /* playing sample; NULL = voice is free */
    const TurokVoiceSample *queued;     /* sample to begin at the next frame */
    int       stopped;                  /* silence the voice at the next frame */
    float     rateHz;
    float     mix[M_COUNT];             /* level at the end of the last frame */
    float     mixTarget[M_COUNT];       /* level at the end of the coming frame */

    /* source stream: the sample's parts, decoded one at a time */
    uint32_t  part;
    TurokVoicePartKind kind;
    int16_t  *pcm;                      /* the decoded current part */
    uint32_t  pcmCap, pcmCount, pos;
    uint32_t  loopsLeft;                /* wraps still to take (finite loops) */
    int       forever, ended;

    /* resampler: the last four input samples and the 16-bit fractional position */
    int16_t   hist[4];
    uint32_t  acc;
} Voice;

static const TurokVoicePack *s_pack;
static int      s_outputRate = 22050;
static Voice    s_voice[TUROK_VOICE_MAX];
static int16_t  s_bus[4][TUROK_VOICE_BUS_SAMPLES];
static float    s_sum[4][TUROK_VOICE_BUS_SAMPLES];
static TurokVoiceBus s_busPtrs = { s_bus[0], s_bus[1], s_bus[2], s_bus[3] };

/* ---- source stream ---- */

/* Decode part `i` of the voice's sample from its stored history and make it current. */
static void enterPart(Voice *v, uint32_t i)
{
    const TurokVoicePart p = turokVoicePackPart(s_pack, v->sample, i);
    int16_t h1 = p.hist1, h2 = p.hist2;

    if (p.count > v->pcmCap) {
        v->pcm = (int16_t *)realloc(v->pcm, (size_t)p.count * sizeof(int16_t));
        v->pcmCap = v->pcm ? p.count : 0;
    }
    if (!v->pcm) { v->ended = 1; return; }
    turokVoiceDecode(p.frames, p.count, v->sample->coefs, v->pcm, &h1, &h2);
    v->part = i;
    v->kind = p.kind;
    v->pcmCount = p.count;
    v->pos = 0;
}

/* The current part is used up: wrap the loop, go on to the next part, or end the voice. */
static void partDone(Voice *v)
{
    if (v->kind == TUROK_PART_LOOP && (v->forever || v->loopsLeft)) {
        if (!v->forever) v->loopsLeft--;
        v->pos = 0;
    } else if (v->part + 1 < v->sample->nparts && v->kind != TUROK_PART_TAIL) {
        enterPart(v, v->part + 1);
    } else {
        v->ended = 1;
    }
}

/* The next `n` samples of the voice's sample stream (zeros once it has ended). */
static void sourceFill(Voice *v, int16_t *dst, uint32_t n)
{
    while (n) {
        uint32_t avail, take;
        if (v->ended) { memset(dst, 0, n * sizeof(int16_t)); return; }
        avail = v->pcmCount - v->pos;
        if (!avail) { partDone(v); continue; }
        take = avail < n ? avail : n;
        memcpy(dst, v->pcm + v->pos, take * sizeof(int16_t));
        v->pos += take; dst += take; n -= take;
    }
}

static void beginVoice(Voice *v, const TurokVoiceSample *s)
{
    v->sample = s;
    v->queued = NULL;
    v->forever = s->loopCount == TUROK_VOICE_FOREVER;
    v->loopsLeft = v->forever ? 0 : s->loopCount;
    v->ended = 0;
    memset(v->hist, 0, sizeof v->hist);
    v->acc = 0;
    enterPart(v, 0);
}

/* ---- render ---- */

/* Mix `n` output samples of one voice into the float buses. */
static void renderVoice(Voice *v, int n)
{
    /* the resampler step: 0x10000 = one input sample per output sample, as aResample's pitch << 1 */
    long step = lrintf(v->rateHz / (float)s_outputRate * UNITY_PITCH);
    uint32_t acc = v->acc, consumed, p = 0;
    int16_t in[4 + 2 * TUROK_VOICE_BUS_SAMPLES + 4];
    float g[M_COUNT], d[M_COUNT];
    int i, c;

    step = step < 0 ? 0 : step > MAX_PITCH ? MAX_PITCH : step;
    step <<= 1;
    consumed = (uint32_t)(((uint64_t)acc + (uint64_t)step * (uint64_t)n) >> 16);

    memcpy(in, v->hist, sizeof v->hist);
    sourceFill(v, in + 4, consumed);

    for (c = 0; c < M_COUNT; c++) {
        g[c] = v->mix[c];
        d[c] = (v->mixTarget[c] - v->mix[c]) / (float)n;
    }
    for (i = 0; i < n; i++) {
        const int16_t *t = resample_table[acc * 64 >> 16];
        const int16_t *x = in + p;
        const float s = (float)(((x[0] * t[0] + 0x4000) >> 15) + ((x[1] * t[1] + 0x4000) >> 15) +
                                ((x[2] * t[2] + 0x4000) >> 15) + ((x[3] * t[3] + 0x4000) >> 15));
        for (c = 0; c < M_COUNT; c++) { g[c] += d[c]; s_sum[c][i] += s * g[c]; }
        acc += (uint32_t)step;
        p += acc >> 16;
        acc &= 0xFFFF;
    }
    v->acc = acc;
    memcpy(v->hist, in + p, sizeof v->hist);
    memcpy(v->mix, v->mixTarget, sizeof v->mix);
}

static int16_t toS16(float x)
{
    const long r = lrintf(x);
    return (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
}

void turokVoiceFrame(int nSamples)
{
    int v, i, c;

    if (nSamples > TUROK_VOICE_BUS_SAMPLES) nSamples = TUROK_VOICE_BUS_SAMPLES;
    for (c = 0; c < 4; c++) memset(s_sum[c], 0, (size_t)nSamples * sizeof(float));

    for (v = 0; v < TUROK_VOICE_MAX; v++) {
        Voice *vo = &s_voice[v];
        if (vo->stopped) { vo->sample = NULL; vo->stopped = 0; }
        if (vo->queued) beginVoice(vo, vo->queued);
        if (vo->sample) renderVoice(vo, nSamples);
    }
    for (c = 0; c < 4; c++)
        for (i = 0; i < nSamples; i++) s_bus[c][i] = toS16(s_sum[c][i]);
}

/* ---- the interface ---- */

int turokVoiceInit(const TurokVoicePack *pack, int outputRate)
{
    s_pack = pack;
    s_outputRate = outputRate;
    memset(s_voice, 0, sizeof s_voice);
    return 0;
}

static void setMix(Voice *v, const TurokVoiceMix *m)
{
    v->mixTarget[M_FRONT_L] = m->front[0];
    v->mixTarget[M_FRONT_R] = m->front[1];
    v->mixTarget[M_AUX_L]   = m->aux[0];
    v->mixTarget[M_AUX_R]   = m->aux[1];
}

void turokVoiceStart(int voice, const TurokVoiceSample *sample, float rateHz, const TurokVoiceMix *mix)
{
    Voice *v = &s_voice[voice];
    v->queued = sample;
    v->stopped = 0;
    v->rateHz = rateHz;
    setMix(v, mix);
    memcpy(v->mix, v->mixTarget, sizeof v->mix);    /* a new sound starts at its initial level */
}

void turokVoiceSetRate(int voice, float rateHz) { s_voice[voice].rateHz = rateHz; }
void turokVoiceSetMix(int voice, const TurokVoiceMix *mix) { setMix(&s_voice[voice], mix); }

void turokVoiceStop(int voice)
{
    Voice *v = &s_voice[voice];
    v->queued = NULL;
    v->stopped = 1;
}

const TurokVoiceBus *turokVoiceBus(void) { return &s_busPtrs; }

#endif /* TUROK_VOICES */
