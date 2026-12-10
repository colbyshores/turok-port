/*
 * voice_3ds.c - the 3DS voice backend (turok_voice.h): each synth voice plays on an ndsp (DSP) channel.
 *
 * The DSP decodes the pack's DSP-ADPCM, resamples (polyphase) and mixes the dry signal to the output, so the
 * audio thread no longer touches the dry signal at all. What the CPU still plays is the reverb:
 *
 *  - ndsp channel 0 is the synth's own output stream (audio_3ds.c). In hardware mode it carries only the
 *    reverb return: the control engine's Acmd list runs the CPU reverb on the effects bus, and the
 *    result is the stream. The dry bus is not loaded (turokVoiceBus() has no dry pointers).
 *  - the effects bus is fed by the software voice engine (voice_soft.c) in SOFT_AUX_ONLY mode: it decodes and
 *    resamples only the voices whose effects send is audible (a few sounds, not every voice).
 *
 * The libctru ndsp aux bus is not used: its callback is never called (vault note libctru-ndsp-aux-callback-is-
 * never-called), and the effect would have to be ported off the Acmd list, onto the game core. This design
 * keeps the reverb where it was, on the audio thread's core, and its cost is measured in the [audio] report.
 *
 * Channels 1..23 play voices (channel 0 is the stream). When all 23 are busy a new voice steals one:
 * the quietest, then the oldest, non-music voice (see steal()). Music voices are never stolen.
 *
 * Threads: every call here (and the ndsp calls they make) comes from the audio thread - the control pass inside
 * BUILD and turokVoiceFrame in MIX - and the state is private to it. The game thread only reaches the synth
 * through locked alSnd* calls that queue events; it never reaches this file. So the unlocked MIX half is safe.
 */
#include "turok_voice.h"

#if defined(PLATFORM_3DS) && defined(TUROK_VOICES)

#include <3ds.h>
#include <string.h>

#include "turok_voicepack.h"
#include "voice_soft.h"

#define FIRST_CHAN   1          /* ndsp channel 0 carries the synth's own stream */
#define NUM_CHAN     23
#define MAX_BUFS     8          /* wave buffers of one channel: intro + loop (+ finite loop repeats + tail) */
#define MUSIC_BANK   0          /* TUROK_BANK_SEQ: music instruments are never stolen */
#define TONE_HZ      6000.0f    /* per-voice one-pole low-pass: the N64 resampler's tone (see below) */

/*
 * Why 6 kHz. At unity pitch the N64's 4-tap kernel (resample_table[0]) is -0.3 dB at 2 kHz, -1.9 dB at 5.5 kHz and
 * -4.4 dB at 11 kHz. The DSP's resampler is flat, so the voices would sound brighter. libctru's one-pole low-pass
 * at 6 kHz (a one-pole design at the DSP's 32728 Hz) is -0.5, -2.7 and -5.5 dB at those frequencies: within 1.1 dB
 * of the N64 across the band, slightly darker. It is the value that matched Perfect Dark's tone on hardware.
 */

typedef struct {                /* one ndsp channel */
    int voice;                  /* synth voice playing on it, -1 = free */
    int nbufs;                  /* wave buffers queued for it */
    ndspWaveBuf wb[MAX_BUFS];
    ndspAdpcmData ctx[MAX_BUFS];
} Chan;

typedef struct {                /* one synth voice (0 .. TUROK_VOICE_MAX - 1) */
    const TurokVoiceSample *sample;     /* playing sample (placed on a channel or not); NULL = free */
    const TurokVoiceSample *queued;     /* sample to begin at the next frame */
    int       stop;                     /* stop at the next frame */
    int       chan;                     /* index into s_chan, -1 = not on a channel (finished, stolen or dropped) */
    float     rate;                     /* latest requested */
    TurokVoiceMix mix;
    float     sentRate;                 /* last values given to ndsp */
    TurokVoiceMix sentMix;
    unsigned  born;                     /* frame it started on */
} Voice;

static const TurokVoicePack *s_pack;
static Chan     s_chan[NUM_CHAN];
static Voice    s_voice[TUROK_VOICE_MAX];
static unsigned s_frame;

/* statistics window (turokVoiceTakeWindow) */
static TurokVoiceWindow s_win;
static u64 s_winCommit, s_winSoft, s_commitMax;

extern int audio3dsNdspReady(void);        /* audio_3ds.c: ndsp is open */

static int  frontGain(const TurokVoiceMix *m) { return m->front[0] > m->front[1] ? m->front[0] : m->front[1]; }
static int  isMusic(const Voice *v) { return v->sample && v->sample->bank == MUSIC_BANK; }
static int  chanId(int c) { return FIRST_CHAN + c; }

/* ---- channels ---- */

static void setMix(int ch, const TurokVoiceMix *m)
{
    float mix[12];

    memset(mix, 0, sizeof mix);
    mix[0] = (float)m->front[0] * (1.0f / 32768.0f);   /* front left, right; the aux sends stay 0: the reverb's */
    mix[1] = (float)m->front[1] * (1.0f / 32768.0f);   /* input is the software render */
    ndspChnSetMix(ch, mix);
}

/* Stop whatever the channel plays and free it. */
static void release(int c)
{
    Chan *k = &s_chan[c];

    if (k->voice >= 0) {
        ndspChnWaveBufClear(chanId(c));
        s_voice[k->voice].chan = -1;
        k->voice = -1;
    }
}

/* Configure channel `c` for the voice's sample and queue its parts: intro, the loop part as a looping buffer
 * (or one buffer per pass of a finite loop: 1 + loopCount, turokVoiceLoopBuffers), then the tail of a finite
 * loop. Each part starts from its stored decoder context. */
static void play(int c, Voice *v)
{
    Chan *k = &s_chan[c];
    const TurokVoiceSample *s = v->sample;
    const int ch = chanId(c);
    const int forever = s->loopCount == TUROK_VOICE_FOREVER;
    uint32_t p, reps;
    int n = 0;

    ndspChnWaveBufClear(ch);
    ndspChnReset(ch);
    ndspChnSetInterp(ch, NDSP_INTERP_POLYPHASE);
    ndspChnSetFormat(ch, NDSP_FORMAT_MONO_ADPCM);
    ndspChnSetAdpcmCoefs(ch, (u16 *)s->coefs);
    ndspChnSetRate(ch, v->rate);
    setMix(ch, &v->mix);
    ndspChnIirMonoSetParamsLowPassFilter(ch, TONE_HZ);
    ndspChnIirMonoSetEnable(ch, true);

    memset(k->wb, 0, sizeof k->wb);
    for (p = 0; p < s->nparts; p++) {
        const TurokVoicePart part = turokVoicePackPart(s_pack, s, p);
        /* a loop that is not endless repeats as separate buffers; the pack has none, but the format allows them */
        reps = part.kind == TUROK_PART_LOOP ? turokVoiceLoopBuffers(s, MAX_BUFS) : 1;
        while (reps-- && n < MAX_BUFS) {
            ndspWaveBuf *wb = &k->wb[n];
            ndspAdpcmData *cx = &k->ctx[n];
            cx->index = part.frames[0];             /* predictor and scale of the first frame */
            cx->history0 = part.hist1;
            cx->history1 = part.hist2;
            wb->data_adpcm = (u8 *)part.frames;
            wb->nsamples = part.count;
            wb->adpcm_data = cx;
            wb->looping = part.kind == TUROK_PART_LOOP && forever;
            ndspChnWaveBufAdd(ch, wb);
            n++;
        }
    }
    k->nbufs = n;
    k->voice = (int)(v - s_voice);
    v->chan = c;
    v->sentRate = v->rate;
    v->sentMix = v->mix;
}

static int freeChan(void)
{
    int c;
    for (c = 0; c < NUM_CHAN; c++)
        if (s_chan[c].voice < 0) return c;
    return -1;
}

/*
 * All channels are busy: take one from the voice that will be missed least - the lowest current front gain
 * (a voice in its release, or far away, or just starting its attack), the oldest among equals. Music voices
 * are never candidates. Returns the freed channel, or -1 when every channel plays music.
 */
static int steal(void)
{
    int c, best = -1;

    for (c = 0; c < NUM_CHAN; c++) {
        const Voice *v = &s_voice[s_chan[c].voice];
        if (isMusic(v)) continue;
        if (best < 0) { best = c; continue; }
        {   const Voice *b = &s_voice[s_chan[best].voice];
            const int gv = frontGain(&v->mix), gb = frontGain(&b->mix);
            if (gv < gb || (gv == gb && v->born < b->born)) best = c;
        }
    }
    if (best < 0) return -1;
    softVoiceStop(s_chan[best].voice);          /* the reverb stops with it */
    s_win.steals++;
    release(best);
    return best;
}

/* Begin the voice's queued sample on a channel (stealing one if need be). */
static void begin(int vi)
{
    Voice *v = &s_voice[vi];
    int c = freeChan();

    v->sample = v->queued;
    v->queued = NULL;
    v->born = s_frame;
    if (c < 0) c = steal();                     /* a music voice may take an effect's channel, never another music voice's */
    if (c < 0) {                                /* nothing to take: this voice is not heard */
        softVoiceStop(vi);
        v->sample = NULL;
        s_win.dropped++;
        return;
    }
    play(c, v);
}

/* ---- the interface ---- */

int turokVoiceInit(const TurokVoicePack *pack, int outputRate)
{
    int c, i;

    if (!audio3dsNdspReady()) return -1;
    s_pack = pack;
    DSP_FlushDataCache(pack->image, pack->size);        /* the DSP reads the pack by DMA */
    for (c = 0; c < NUM_CHAN; c++) s_chan[c].voice = -1;
    for (i = 0; i < TUROK_VOICE_MAX; i++) s_voice[i].chan = -1;
    return softVoiceInit(pack, outputRate, SOFT_AUX_ONLY);
}

void turokVoiceStart(int voice, const TurokVoiceSample *sample, float rateHz, const TurokVoiceMix *mix)
{
    Voice *v = &s_voice[voice];

    v->queued = sample;
    v->stop = 0;
    v->rate = rateHz;
    v->mix = *mix;
    softVoiceStart(voice, sample, rateHz, mix);
}

void turokVoiceSetRate(int voice, float rateHz)
{
    s_voice[voice].rate = rateHz;
    softVoiceSetRate(voice, rateHz);
}

void turokVoiceSetMix(int voice, const TurokVoiceMix *mix)
{
    s_voice[voice].mix = *mix;
    softVoiceSetMix(voice, mix);
}

void turokVoiceStop(int voice)
{
    Voice *v = &s_voice[voice];

    v->queued = NULL;
    v->stop = 1;
    softVoiceStop(voice);
}

/* The frame boundary: apply the stops and starts, push the new levels and pitches to the DSP, and render the
 * effects bus for the reverb. */
void turokVoiceFrame(int nSamples)
{
    const u64 t0 = svcGetSystemTick();
    int i, c, used = 0, playing = 0, pass;
    u64 t1;

    s_frame++;
    for (i = 0; i < TUROK_VOICE_MAX; i++) {
        Voice *v = &s_voice[i];
        if (v->stop) {
            if (v->chan >= 0) release(v->chan);
            v->sample = NULL;
            v->stop = 0;
        }
        if (v->queued && v->chan >= 0) release(v->chan);    /* restarted without a stop */
    }
    /* a sample that has played out gives its channel back (the voice stays allocated, silent) */
    for (c = 0; c < NUM_CHAN; c++) {
        const Chan *k = &s_chan[c];
        if (k->voice >= 0 && k->nbufs && *(volatile u8 *)&k->wb[k->nbufs - 1].status == NDSP_WBUF_DONE)
            release(c);
    }
    for (pass = 0; pass < 2; pass++)            /* music starts first, so effects cannot starve it of a channel */
        for (i = 0; i < TUROK_VOICE_MAX; i++)
            if (s_voice[i].queued && (s_voice[i].queued->bank == MUSIC_BANK) == (pass == 0)) begin(i);

    for (i = 0; i < TUROK_VOICE_MAX; i++) {
        Voice *v = &s_voice[i];
        if (v->sample) playing++;
        if (v->chan < 0) continue;
        used++;
        if (v->rate != v->sentRate) { ndspChnSetRate(chanId(v->chan), v->rate); v->sentRate = v->rate; }
        if (memcmp(&v->mix, &v->sentMix, sizeof v->mix)) { setMix(chanId(v->chan), &v->mix); v->sentMix = v->mix; }
    }

    t1 = svcGetSystemTick();
    softVoiceFrame(nSamples);                   /* the reverb's input */
    s_winCommit += t1 - t0;
    s_winSoft += svcGetSystemTick() - t1;

    s_win.frames++;
    s_win.voicesSum += (unsigned)playing;
    s_win.channelsSum += (unsigned)used;
    s_win.auxSum += (unsigned)softVoiceRendered();
    if ((unsigned)playing > s_win.voicesPeak) s_win.voicesPeak = (unsigned)playing;
    if ((unsigned)used > s_win.channelsPeak) s_win.channelsPeak = (unsigned)used;
    if ((unsigned)softVoiceRendered() > s_win.auxPeak) s_win.auxPeak = (unsigned)softVoiceRendered();
    if (used >= NUM_CHAN) s_win.full++;
    if (t1 - t0 > s_commitMax) s_commitMax = t1 - t0;
}

const TurokVoiceBus *turokVoiceBus(void)
{
    static TurokVoiceBus bus;

    bus = *softVoiceBus();
    bus.dryL = bus.dryR = NULL;                 /* the dry signal is the DSP's */
    return &bus;
}

/* Audio thread: the counters since the last call (then cleared). */
void turokVoiceTakeWindow(TurokVoiceWindow *w)
{
    const u64 us = SYSCLOCK_ARM11 / 1000000ULL;

    s_win.commitUs = (unsigned)(s_winCommit / us);
    s_win.auxRenderUs = (unsigned)(s_winSoft / us);
    s_win.commitMaxUs = (unsigned)(s_commitMax / us);
    *w = s_win;
    memset(&s_win, 0, sizeof s_win);
    s_winCommit = s_winSoft = s_commitMax = 0;
}

#endif /* PLATFORM_3DS && TUROK_VOICES */
