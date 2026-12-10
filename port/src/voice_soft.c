/*
 * voice_soft.c - the software voice engine (voice_soft.h): plays the shared DSP-ADPCM pack on the CPU.
 *
 * Each voice is the N64 voice pipeline without the envelope: its sample's parts are decoded with the
 * reference DSP-ADPCM decoder, resampled with the N64 resampler's own 64-phase 4-tap kernel (so the
 * tone matches the Acmd mixer's), and added to the dry and effects buses with a gain that ramps
 * linearly across the frame. The levels come from the control engine; nothing here knows envelopes.
 * The mix is integer, as the N64's: Q15 gains, int32 buses.
 *
 * On the PC it is the whole voice backend (the turokVoice* wrappers at the end). On the 3DS the DSP plays
 * the dry signal (voice_3ds.c) and this engine runs in SOFT_AUX_ONLY mode: it renders only the voices that
 * send to the reverb, so the CPU's reverb has its input.
 */
#include "turok_voice.h"
#include "turok_voicepack.h"
#include "voice_soft.h"

#ifdef TUROK_VOICES

#include <stdlib.h>
#include <string.h>

#include "n64_resample_table.inc"

#define UNITY_PITCH 0x8000      /* resampler step for rate == output rate */
#define MAX_PITCH   0xFFFF      /* just under 2x: the synthesizer clips the ratio to 1.99996 */
#define CHUNK       (TUROK_VOICE_FRAME_SAMPLES * 32)    /* samples decoded at a time (a whole number of frames) */

/* The integer mix. A resampled sample is within +-RESAMPLE_MAX (the kernel's largest sum of |taps| times an
 * int16, with its per-tap rounding) and a gain within +-0x7FFF (Q15), so a product is under 34117 * 32767 =
 * 1.12e9 < 2^31; a voice adds it to the bus rounded to BUS_FRAC of its 15 fractional bits, under 3.5e7, and
 * TUROK_VOICE_MAX = 32 of those are still under 2^31. The gain ramps in Q(15 + RAMP_FRAC). */
#define RESAMPLE_MAX 34117
#define BUS_FRAC    10
#define RAMP_FRAC   14
_Static_assert((long long)TUROK_VOICE_MAX * ((RESAMPLE_MAX * 0x7FFFLL) >> (15 - BUS_FRAC)) <= 0x7FFFFFFF,
               "the voice buses overflow int32");
_Static_assert(TUROK_VOICE_BUS_SAMPLES < (1 << (RAMP_FRAC - 1)), "the gain ramp lands short of its target");

enum { M_FRONT_L, M_FRONT_R, M_AUX_L, M_AUX_R, M_COUNT };

typedef struct {
    const TurokVoiceSample *sample;     /* playing sample; NULL = voice is free */
    const TurokVoiceSample *queued;     /* sample to begin at the next frame */
    int       stopped;                  /* silence the voice at the next frame */
    int       begun;                    /* the source stream has been entered (aux-only starts lazily) */
    uint32_t  step;                     /* resampler step, 0x10000 = one input sample per output sample */
    int32_t   mix[M_COUNT];             /* level at the end of the last frame, Q15 */
    int32_t   mixTarget[M_COUNT];       /* level at the end of the coming frame, Q15 */

    /* source stream: the sample's parts, decoded CHUNK samples at a time */
    uint32_t  part;
    TurokVoicePartKind kind;
    const uint8_t *frames;              /* the current part's ADPCM frames */
    uint32_t  partCount, decoded;       /* its length, and how much of it is in pcm[] already */
    int16_t   h1, h2;                   /* decoder context at `decoded` */
    int16_t   pcm[CHUNK];
    uint32_t  pcmCount, pos;
    uint32_t  loopsLeft;                /* wraps still to take (finite loops) */
    int       forever, ended;

    /* resampler: the last four input samples and the 16-bit fractional position */
    int16_t   hist[4];
    uint32_t  acc;
} Voice;

static const TurokVoicePack *s_pack;
static int      s_outputRate = 22050;
static SoftVoiceMode s_mode = SOFT_FULL;
static int      s_rendered;
static unsigned long s_frames, s_renderedSum, s_alive, s_renderedPeak;      /* statistics for the test hook */
static Voice    s_voice[TUROK_VOICE_MAX];
static int16_t  s_bus[4][TUROK_VOICE_BUS_SAMPLES];
static int32_t  s_sum[4][TUROK_VOICE_BUS_SAMPLES];     /* Q(BUS_FRAC) */
static TurokVoiceBus s_busPtrs = { s_bus[0], s_bus[1], s_bus[2], s_bus[3] };

/* ---- source stream ---- */

/* Make part `i` of the voice's sample current, to be decoded from its stored history. */
static void enterPart(Voice *v, uint32_t i)
{
    const TurokVoicePart p = turokVoicePackPart(s_pack, v->sample, i);

    v->part = i;
    v->kind = p.kind;
    v->frames = p.frames;
    v->partCount = p.count;
    v->decoded = 0;
    v->h1 = p.hist1;
    v->h2 = p.hist2;
    v->pcmCount = v->pos = 0;
}

/* Decode the next chunk of the current part; returns 0 when the part is used up. */
static int decodeChunk(Voice *v)
{
    uint32_t n = v->partCount - v->decoded;

    if (!n) return 0;
    if (n > CHUNK) n = CHUNK;
    turokVoiceDecode(v->frames + (size_t)(v->decoded / TUROK_VOICE_FRAME_SAMPLES) * TUROK_VOICE_FRAME_BYTES,
                     n, v->sample->coefs, v->pcm, &v->h1, &v->h2);
    v->decoded += n;
    v->pcmCount = n;
    v->pos = 0;
    return 1;
}

/* The current part is used up: wrap the loop, go on to the next part, or end the voice. */
static void partDone(Voice *v)
{
    if (v->kind == TUROK_PART_LOOP && (v->forever || v->loopsLeft)) {
        if (!v->forever) v->loopsLeft--;
        enterPart(v, v->part);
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
        if (!avail) {
            if (!decodeChunk(v)) partDone(v);
            continue;
        }
        take = avail < n ? avail : n;
        memcpy(dst, v->pcm + v->pos, take * sizeof(int16_t));
        v->pos += take; dst += take; n -= take;
    }
}

static void beginVoice(Voice *v)
{
    const TurokVoiceSample *s = v->sample;

    v->forever = s->loopCount == TUROK_VOICE_FOREVER;
    v->loopsLeft = v->forever ? 0 : s->loopCount;
    v->ended = 0;
    v->begun = 1;
    memset(v->hist, 0, sizeof v->hist);
    v->acc = 0;
    enterPart(v, 0);
}

/* ---- render ---- */

/* Mix `n` output samples of one voice into the buses. */
static void renderVoice(Voice *v, int n)
{
    const int c0 = s_mode == SOFT_AUX_ONLY ? M_AUX_L : M_FRONT_L;      /* the first bus this voice feeds */
    const uint32_t step = v->step;
    uint32_t acc = v->acc, consumed, p = 0;
    int16_t in[4 + 2 * TUROK_VOICE_BUS_SAMPLES + 4];
    int32_t g[M_COUNT], d[M_COUNT];
    int i, c;

    if (n <= 0) return;
    consumed = (uint32_t)(((uint64_t)acc + (uint64_t)step * (uint64_t)n) >> 16);

    memcpy(in, v->hist, sizeof v->hist);
    sourceFill(v, in + 4, consumed);

    /* the gain in Q(15 + RAMP_FRAC), offset by half a Q15 step so the shift back rounds; it reaches the target
     * on the last sample (short by under n / 2^RAMP_FRAC of a step) */
    for (c = c0; c < M_COUNT; c++) {
        g[c] = v->mix[c] * (1 << RAMP_FRAC) + (1 << (RAMP_FRAC - 1));
        d[c] = (v->mixTarget[c] - v->mix[c]) * (1 << RAMP_FRAC) / n;
    }
    for (i = 0; i < n; i++) {
        const int16_t *t = resample_table[acc * 64 >> 16];
        const int16_t *x = in + p;
        const int32_t s = ((x[0] * t[0] + 0x4000) >> 15) + ((x[1] * t[1] + 0x4000) >> 15) +
                          ((x[2] * t[2] + 0x4000) >> 15) + ((x[3] * t[3] + 0x4000) >> 15);
        for (c = c0; c < M_COUNT; c++) {
            g[c] += d[c];
            s_sum[c][i] += (s * (g[c] >> RAMP_FRAC) + (1 << (14 - BUS_FRAC))) >> (15 - BUS_FRAC);
        }
        acc += (uint32_t)step;
        p += acc >> 16;
        acc &= 0xFFFF;
    }
    v->acc = acc;
    memcpy(v->hist, in + p, sizeof v->hist);
}

static int16_t toS16(int32_t x)
{
    const int32_t r = (x + (1 << (BUS_FRAC - 1))) >> BUS_FRAC;
    return (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
}

/* Does the voice send to the effects bus, now or by the end of the frame? */
static int sendsToAux(const Voice *v)
{
    return v->mix[M_AUX_L] > 0 || v->mix[M_AUX_R] > 0 || v->mixTarget[M_AUX_L] > 0 || v->mixTarget[M_AUX_R] > 0;
}

void softVoiceFrame(int nSamples)
{
    const int c0 = s_mode == SOFT_AUX_ONLY ? M_AUX_L : M_FRONT_L;      /* the first bus the mode fills */
    int v, i, c;

    if (nSamples > TUROK_VOICE_BUS_SAMPLES) nSamples = TUROK_VOICE_BUS_SAMPLES;
    for (c = c0; c < M_COUNT; c++) memset(s_sum[c], 0, (size_t)nSamples * sizeof(int32_t));
    s_rendered = 0;

    for (v = 0; v < TUROK_VOICE_MAX; v++) {
        Voice *vo = &s_voice[v];
        if (vo->stopped) { vo->sample = NULL; vo->stopped = 0; }
        if (vo->queued) { vo->sample = vo->queued; vo->queued = NULL; vo->begun = 0; }
        if (!vo->sample) continue;
        s_alive++;
        /* aux-only: a voice that has never sent to the reverb is not played (most sounds are dry); one whose
         * send starts later (an attack that begins at silence) starts from its beginning then, and once
         * playing it plays out, so the reverb keeps its tail */
        if (s_mode != SOFT_AUX_ONLY || vo->begun || sendsToAux(vo)) {
            if (!vo->begun) beginVoice(vo);
            renderVoice(vo, nSamples);
            s_rendered++;
        }
        memcpy(vo->mix, vo->mixTarget, sizeof vo->mix);
    }
    s_frames++;
    s_renderedSum += (unsigned long)s_rendered;
    if ((unsigned long)s_rendered > s_renderedPeak) s_renderedPeak = (unsigned long)s_rendered;
    for (c = 0; c < 4; c++) {
        if ((c < M_AUX_L && s_mode != SOFT_FULL) || !s_rendered)    /* a silent bus: no dry signal here, or no voice */
            memset(s_bus[c], 0, (size_t)nSamples * sizeof(int16_t));
        else
            for (i = 0; i < nSamples; i++) s_bus[c][i] = toS16(s_sum[c][i]);
    }
}

/* ---- the engine interface ---- */

int softVoiceInit(const TurokVoicePack *pack, int outputRate, SoftVoiceMode mode)
{
    s_pack = pack;
    s_outputRate = outputRate;
    s_mode = mode;
    memset(s_voice, 0, sizeof s_voice);
    return 0;
}

/* The resampler step for a rate: aResample's pitch << 1, the pitch clipped just under 2x. Rounded to nearest
 * (the rate is a whole pitch step times the output rate, so it never falls on a half). */
static void setRate(Voice *v, float rateHz)
{
    const float pitch = rateHz / (float)s_outputRate * UNITY_PITCH;

    v->step = (pitch > 0.0f ? (pitch < MAX_PITCH ? (uint32_t)(pitch + 0.5f) : MAX_PITCH) : 0) << 1;
}

static void setMix(Voice *v, const TurokVoiceMix *m)
{
    v->mixTarget[M_FRONT_L] = m->front[0];
    v->mixTarget[M_FRONT_R] = m->front[1];
    v->mixTarget[M_AUX_L]   = m->aux[0];
    v->mixTarget[M_AUX_R]   = m->aux[1];
}

void softVoiceStart(int voice, const TurokVoiceSample *sample, float rateHz, const TurokVoiceMix *mix)
{
    Voice *v = &s_voice[voice];
    v->queued = sample;
    v->stopped = 0;
    setRate(v, rateHz);
    setMix(v, mix);
    memcpy(v->mix, v->mixTarget, sizeof v->mix);    /* a new sound starts at its initial level */
}

void softVoiceSetRate(int voice, float rateHz) { setRate(&s_voice[voice], rateHz); }
void softVoiceSetMix(int voice, const TurokVoiceMix *mix) { setMix(&s_voice[voice], mix); }

void softVoiceStop(int voice)
{
    Voice *v = &s_voice[voice];
    v->queued = NULL;
    v->stopped = 1;
}

const TurokVoiceBus *softVoiceBus(void) { return &s_busPtrs; }
int softVoiceRendered(void) { return s_rendered; }

/* ---- the PC voice backend: the interface, one to one ---- */

#ifndef PLATFORM_3DS
#include <stdio.h>
#include "turok_env.h"

static void printStats(void)
{
    fprintf(stderr, "[voice] soft engine: %lu frames, voices playing %.2f/frame, rendered %.2f/frame (peak %lu)\n",
            s_frames, s_frames ? (double)s_alive / (double)s_frames : 0.0,
            s_frames ? (double)s_renderedSum / (double)s_frames : 0.0, s_renderedPeak);
}

int turokVoiceInit(const TurokVoicePack *pack, int outputRate)
{
    /* test hooks: TUROK_VOICE_SOFT=auxonly plays only what the 3DS CPU plays (the reverb, no dry signal);
     * =drymute renders every voice but drops the dry signal. The two must sound identical. */
    const char *e = turokEnv(TENV_VOICE_SOFT);
    SoftVoiceMode mode = SOFT_FULL;

    if (e && !strcmp(e, "auxonly")) mode = SOFT_AUX_ONLY;
    else if (e && !strcmp(e, "drymute")) mode = SOFT_DRY_MUTE;
    if (e) { fprintf(stderr, "[voice] test mode TUROK_VOICE_SOFT=%s\n", e); atexit(printStats); }
    return softVoiceInit(pack, outputRate, mode);
}

void turokVoiceStart(int voice, const TurokVoiceSample *sample, float rateHz, const TurokVoiceMix *mix)
{
    softVoiceStart(voice, sample, rateHz, mix);
}
void turokVoiceSetRate(int voice, float rateHz) { softVoiceSetRate(voice, rateHz); }
void turokVoiceSetMix(int voice, const TurokVoiceMix *mix) { softVoiceSetMix(voice, mix); }
void turokVoiceStop(int voice) { softVoiceStop(voice); }
void turokVoiceFrame(int nSamples) { softVoiceFrame(nSamples); }
const TurokVoiceBus *turokVoiceBus(void) { return softVoiceBus(); }
#endif /* !PLATFORM_3DS */

#endif /* TUROK_VOICES */
