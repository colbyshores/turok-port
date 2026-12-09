/*
 * turok_wavedump.c - TUROK_WAVEDUMP=<dir>: dump every wave of the game's two sound banks, then exit.
 *
 * The dump is the first stage of the voice pack (tools/mkvoicepack.c, format in
 * port/include/turok_voicepack.h). It goes through the game's own bank loader, so the waves are
 * exactly the ones the synthesizer can start, and it decodes each VADPCM wave with the software
 * mixer's own kernel (turokAmixerDecodeVadpcm), so the PCM is bit-exactly what the N64 decode
 * produces. Run it headless with the retail ROM:
 *
 *     TUROK_ROM=baserom.us.v12.z64 TUROK_WAVEDUMP=<dir> turok
 *
 * Output in <dir>:
 *   waves.tsv      one row per distinct wave, sorted by key: id, bank, sample-table offset, stored
 *                  byte length, type (vadpcm|pcm16), decoded sample count, loop start/end/count, and
 *                  loopctx (1 = the stored loop context equals the first pass's output for the loop-start frame,
 *                  so every pass of the loop decodes like the first; 0 = it does not; - = no loop)
 *   wNNNN.s16le    the decoded PCM, 16-bit little-endian mono
 *
 * Two entries are the same wave when bank, offset, sample count and loop all match: sounds may share
 * a sample with different byte lengths or loops, so the length alone is not a key.
 */
#ifndef PLATFORM_3DS

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <PR/ultratypes.h>
#include <PR/libaudio.h>
#include "turok_audiodiag.h"
#include "turok_env.h"

extern int turokAmixerDecodeVadpcm(int order, int npredictors, const int16_t *book,
                                   const uint8_t *frames, int nframes, int16_t *pcm);

typedef struct {
    TurokWaveInfo   info;
    const ALWaveTable *wt;
} DumpWave;

static DumpWave *s_waves;
static int       s_count, s_cap;

static int compareWaves(const void *pa, const void *pb)
{
    const TurokWaveInfo *a = &((const DumpWave *)pa)->info, *b = &((const DumpWave *)pb)->info;
#define CMP(f) if (a->f != b->f) return a->f < b->f ? -1 : 1
    CMP(bank); CMP(tblOffset); CMP(nsamples); CMP(loopStart); CMP(loopEnd); CMP(loopCount);
#undef CMP
    return 0;
}

static void addWave(const ALWaveTable *wt)
{
    TurokWaveInfo info;
    int i;

    if (!wt || !turokAudioWaveInfo((const struct ALWaveTable_s *)wt, &info)) return;
    for (i = 0; i < s_count; i++) {
        DumpWave k = { info, wt };
        if (!compareWaves(&s_waves[i], &k)) return;
    }
    if (s_count == s_cap) {
        s_cap = s_cap ? s_cap * 2 : 256;
        s_waves = (DumpWave *)realloc(s_waves, (size_t)s_cap * sizeof(DumpWave));
        if (!s_waves) { fprintf(stderr, "[wavedump] out of memory\n"); exit(1); }
    }
    s_waves[s_count].info = info;
    s_waves[s_count].wt = wt;
    s_count++;
}

static void collectInstrument(const ALInstrument *inst)
{
    int i;
    if (!inst) return;
    for (i = 0; i < inst->soundCount; i++)
        if (inst->soundArray[i]) addWave(inst->soundArray[i]->wavetable);
}

static void collectBank(int bank)
{
    const ALBankFile *bf = (const ALBankFile *)turokAudioBankFile(bank);
    int b, i;
    if (!bf) { fprintf(stderr, "[wavedump] bank %d not loaded\n", bank); exit(1); }
    for (b = 0; b < bf->bankCount; b++) {
        const ALBank *bk = bf->bankArray[b];
        if (!bk) continue;
        collectInstrument(bk->percussion);
        for (i = 0; i < bk->instCount; i++) collectInstrument(bk->instArray[i]);
    }
}

/* Is the stored loop context what the first pass decodes? On a wrap the synth does not re-decode the
 * frame that holds loopStart: it takes that frame's 16 output samples from the loop's `state` and decodes
 * on from the next frame (turoksnd/abi/load.c, A_LOOP). Every pass then equals the first when `state`
 * is the first pass's own output for that frame. */
static int loopContextMatches(const ALADPCMloop *lp, const int16_t *pcm)
{
    const int16_t *st = (const int16_t *)lp->state;
    const uint32_t frameStart = lp->start & ~15u;
    int i;
    for (i = 0; i < 16; i++)
        if (st[i] != pcm[frameStart + i]) return 0;
    return 1;
}

void turokWaveDumpIfRequested(void)
{
    const char *dir = turokEnv(TENV_WAVEDUMP);
    char path[1024];
    FILE *tsv;
    int i, bank, adpcm = 0, raw = 0, bad = 0, loopCtxBad = 0;

    if (!dir || !*dir) return;
    mkdir(dir, 0755);
    for (bank = 0; bank < TUROK_BANK_COUNT; bank++) collectBank(bank);
    qsort(s_waves, (size_t)s_count, sizeof(DumpWave), compareWaves);

    snprintf(path, sizeof path, "%s/waves.tsv", dir);
    tsv = fopen(path, "w");
    if (!tsv) { fprintf(stderr, "[wavedump] cannot write %s\n", path); exit(1); }
    fprintf(tsv, "# id\tbank\ttbl_offset\tbyte_len\ttype\tnsamples\tloop_start\tloop_end\tloop_count\tloopctx\n");

    for (i = 0; i < s_count; i++) {
        const TurokWaveInfo *w = &s_waves[i].info;
        const ALWaveTable *wt = s_waves[i].wt;
        int16_t *pcm = (int16_t *)calloc((size_t)w->nsamples + 16, sizeof(int16_t));
        const char *ctx = "-";
        FILE *f;
        uint32_t k;

        if (!pcm) { fprintf(stderr, "[wavedump] out of memory\n"); exit(1); }
        if (w->isAdpcm) {
            const ALADPCMBook *bk = wt->waveInfo.adpcmWave.book;
            const ALADPCMloop *lp = wt->waveInfo.adpcmWave.loop;
            if (!bk || turokAmixerDecodeVadpcm(bk->order, bk->npredictors, bk->book, wt->base,
                                               (int)(w->byteLen / 9), pcm) != 0) {
                fprintf(stderr, "[wavedump] bank %d off 0x%x: unsupported codebook, skipped\n", w->bank, w->tblOffset);
                bad++; free(pcm); continue;
            }
            if (lp && w->loopCount) {
                ctx = loopContextMatches(lp, pcm) ? "1" : "0";
                if (ctx[0] == '0') loopCtxBad++;
            }
            adpcm++;
        } else {
            for (k = 0; k < w->nsamples; k++) pcm[k] = (int16_t)(wt->base[2 * k] << 8 | wt->base[2 * k + 1]);
            raw++;
        }
        snprintf(path, sizeof path, "%s/w%04d.s16le", dir, i);
        f = fopen(path, "wb");
        if (!f) { fprintf(stderr, "[wavedump] cannot write %s\n", path); exit(1); }
        for (k = 0; k < w->nsamples; k++) { fputc(pcm[k] & 0xff, f); fputc((pcm[k] >> 8) & 0xff, f); }
        fclose(f);
        fprintf(tsv, "%d\t%d\t0x%06x\t%u\t%s\t%u\t%u\t%u\t%u\t%s\n", i, w->bank, w->tblOffset, w->byteLen,
                w->isAdpcm ? "vadpcm" : "pcm16", w->nsamples, w->loopStart, w->loopEnd, w->loopCount, ctx);
        free(pcm);
    }
    fclose(tsv);
    fprintf(stderr, "[wavedump] %d waves (%d vadpcm, %d pcm16, %d skipped, %d loops with a non-running context) -> %s\n",
            s_count, adpcm, raw, bad, loopCtxBad, dir);
    exit(bad ? 1 : 0);
}

#endif /* !PLATFORM_3DS */
