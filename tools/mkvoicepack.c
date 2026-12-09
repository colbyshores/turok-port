/*
 * mkvoicepack.c - build and verify the voice pack (port/include/turok_voicepack.h documents the format).
 *
 *   mkvoicepack build <dumpdir> <out.pak>            encode every dumped wave and write the pack
 *   mkvoicepack check <dumpdir> <out.pak> [report]   decode the pack back and compare with the originals
 *
 * <dumpdir> is the output of the game's TUROK_WAVEDUMP (port/src/turok_wavedump.c): waves.tsv plus the
 * N64 decode of every wave as 16-bit PCM. tools/build_voicepack.sh runs the whole chain. The pack is
 * derived from the owner's ROM and must never be committed.
 *
 * ENCODING. Each wave gets one set of eight coefficient pairs, then is cut into parts at its N64 loop
 * points (INTRO / LOOP / TAIL, see the header) and each part is encoded from its own starting
 * decoder history:
 *   - the INTRO from silence, as the N64 decoder starts;
 *   - the LOOP from the history it wraps from: the decoded values of its own last two samples,
 *     iterated until encoding from them reproduces them. Then a second pass decodes identically
 *     whether the DSP restores the stored context at the wrap or carries the history it reached, so
 *     the seam does not depend on behaviour of the hardware that cannot be seen;
 *   - the TAIL from the loop's wrap history.
 * The encoder is the Perfect Dark port's (tools/xbla/dspadpcm.c): per-wave LPC coefficient search,
 * then per frame the coefficient pair and scale with the smallest error, encoded against the decoded
 * history so the decoder reproduces exactly what the encoder measured. It contains no game data.
 *
 * CHECK. Decodes every part back out of the written file (through the same reader the game will use),
 * and reports per wave the SNR and largest sample error against the N64 decode, and for each loop the
 * seam error of a second pass both ways (restored context and carried history). Exit status is nonzero
 * if any seam is not exact or a wave's SNR is implausibly low.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <float.h>
#include <stdint.h>
#include "../port/include/turok_voicepack.h"

/* ---------------- DSP-ADPCM encoder core ---------------- */
#include <math.h>
#include <float.h>
#include <stdint.h>

typedef double tvec[3];

static void InnerProductMerge(tvec vecOut, const short *pcmBuf) {        /* pcmBuf points at hist[1]; [-14..13] valid */
    for (int i = 0; i <= 2; i++) {
        vecOut[i] = 0.0;
        for (int x = 0; x < 14; x++) vecOut[i] -= (double)pcmBuf[x - i] * pcmBuf[x];
    }
}
static void OuterProductMerge(tvec mtxOut[3], const short *pcmBuf) {
    for (int x = 1; x <= 2; x++)
        for (int y = 1; y <= 2; y++) {
            mtxOut[x][y] = 0.0;
            for (int z = 0; z < 14; z++) mtxOut[x][y] += (double)pcmBuf[z - x] * pcmBuf[z - y];
        }
}
static int AnalyzeRanges(tvec mtx[3], int *vecIdxsOut) {
    double recips[3], val, tmp, mn, mx;
    for (int x = 1; x <= 2; x++) {
        val = fmax(fabs(mtx[x][1]), fabs(mtx[x][2]));
        if (val < DBL_EPSILON) return 1;
        recips[x] = 1.0 / val;
    }
    int maxIndex = 0;
    for (int i = 1; i <= 2; i++) {
        for (int x = 1; x < i; x++) {
            tmp = mtx[x][i];
            for (int y = 1; y < x; y++) tmp -= mtx[x][y] * mtx[y][i];
            mtx[x][i] = tmp;
        }
        val = 0.0;
        for (int x = i; x <= 2; x++) {
            tmp = mtx[x][i];
            for (int y = 1; y < i; y++) tmp -= mtx[x][y] * mtx[y][i];
            mtx[x][i] = tmp;
            tmp = fabs(tmp) * recips[x];
            if (tmp >= val) { val = tmp; maxIndex = x; }
        }
        if (maxIndex != i) {
            for (int y = 1; y <= 2; y++) { tmp = mtx[maxIndex][y]; mtx[maxIndex][y] = mtx[i][y]; mtx[i][y] = tmp; }
            recips[maxIndex] = recips[i];
        }
        vecIdxsOut[i] = maxIndex;
        if (mtx[i][i] == 0.0) return 1;
        if (i != 2) {
            tmp = 1.0 / mtx[i][i];
            for (int x = i + 1; x <= 2; x++) mtx[x][i] *= tmp;
        }
    }
    mn = 1.0e10; mx = 0.0;
    for (int i = 1; i <= 2; i++) { tmp = fabs(mtx[i][i]); if (tmp < mn) mn = tmp; if (tmp > mx) mx = tmp; }
    return (mn / mx < 1.0e-10) ? 1 : 0;
}
static void BidirectionalFilter(tvec mtx[3], const int *vecIdxs, tvec vecOut) {
    double tmp;
    for (int i = 1, x = 0; i <= 2; i++) {
        int index = vecIdxs[i];
        tmp = vecOut[index];
        vecOut[index] = vecOut[i];
        if (x != 0) for (int y = x; y <= i - 1; y++) tmp -= vecOut[y] * mtx[i][y];
        else if (tmp != 0.0) x = i;
        vecOut[i] = tmp;
    }
    for (int i = 2; i > 0; i--) {
        tmp = vecOut[i];
        for (int y = i + 1; y <= 2; y++) tmp -= vecOut[y] * mtx[i][y];
        vecOut[i] = tmp / mtx[i][i];
    }
    vecOut[0] = 1.0;
}
static int QuadraticMerge(tvec v) {
    double v2 = v[2], tmp = 1.0 - v2 * v2;
    if (tmp == 0.0) return 1;
    double v0 = (v[0] - v2 * v2) / tmp, v1 = (v[1] - v[1] * v2) / tmp;
    v[0] = v0; v[1] = v1;
    return fabs(v1) > 1.0;
}
static void FinishRecord(tvec in, tvec out) {
    for (int z = 1; z <= 2; z++) {
        if (in[z] >= 1.0) in[z] = 0.9999999999;
        else if (in[z] <= -1.0) in[z] = -0.9999999999;
    }
    out[0] = 1.0; out[1] = in[2] * in[1] + in[1]; out[2] = in[2];
}
static void MatrixFilter(const tvec src, tvec dst) {
    tvec mtx[3];
    mtx[2][0] = 1.0;
    for (int i = 1; i <= 2; i++) mtx[2][i] = -src[i];
    for (int i = 2; i > 0; i--) {
        double val = 1.0 - mtx[i][i] * mtx[i][i];
        for (int y = 1; y <= i; y++) mtx[i - 1][y] = (mtx[i][i] * mtx[i][y] + mtx[i][y]) / val;
    }
    dst[0] = 1.0;
    for (int i = 1; i <= 2; i++) {
        dst[i] = 0.0;
        for (int y = 1; y <= i; y++) dst[i] += mtx[i][y] * dst[i - y];
    }
}
static void MergeFinishRecord(const tvec src, tvec dst) {
    double val = src[0];
    dst[0] = 1.0;
    for (int i = 1; i <= 2; i++) {
        double v2 = 0.0;
        for (int y = 1; y < i; y++) v2 += dst[y] * src[i - y];
        dst[i] = (val > 0.0) ? -(v2 + src[i]) / val : 0.0;
        for (int y = 1; y < i; y++) dst[y] += dst[i] * dst[i - y];
        val *= 1.0 - dst[i] * dst[i];
    }
}
static double ContrastVectors(const tvec s1, const tvec s2) {
    double val = (s2[2] * s2[1] + -s2[1]) / (1.0 - s2[2] * s2[2]);
    double val1 = s1[0] * s1[0] + s1[1] * s1[1] + s1[2] * s1[2];
    double val2 = s1[0] * s1[1] + s1[1] * s1[2];
    double val3 = s1[0] * s1[2];
    return val1 + 2.0 * val * val2 + 2.0 * (-s2[1] * val + -s2[2]) * val3;
}
static void FilterRecords(tvec vecBest[8], int exp, tvec records[], int recordCount) {
    tvec bufferList[8], buffer2;
    int buffer1[8];
    for (int x = 0; x < 2; x++) {
        for (int y = 0; y < exp; y++) { buffer1[y] = 0; for (int i = 0; i <= 2; i++) bufferList[y][i] = 0.0; }
        for (int z = 0; z < recordCount; z++) {
            int index = 0; double value = 1.0e30;
            for (int i = 0; i < exp; i++) {
                double t = ContrastVectors(vecBest[i], records[z]);
                if (t < value) { value = t; index = i; }
            }
            buffer1[index]++;
            MatrixFilter(records[z], buffer2);
            for (int i = 0; i <= 2; i++) bufferList[index][i] += buffer2[i];
        }
        for (int i = 0; i < exp; i++) if (buffer1[i] > 0) for (int y = 0; y <= 2; y++) bufferList[i][y] /= buffer1[i];
        for (int i = 0; i < exp; i++) MergeFinishRecord(bufferList[i], vecBest[i]);
    }
}
static short clampd(double d) { return d > 32767.0 ? 32767 : d < -32768.0 ? -32768 : (short)lround(d); }

static void DSPCorrelateCoefs(const short *source, int samples, short coefsOut[8][2]) {
    int numFrames = (samples + 13) / 14;
    short *blockBuffer = (short *)calloc(0x3800 + 14, sizeof(short));
    short hist[28] = {0};                       /* hist[0..13] = previous frame, hist[14..27] = current */
    tvec vec1, vec2, mtx[3], vecBest[8];
    int vecIdxs[3];
    tvec *records = (tvec *)calloc((size_t)numFrames * 2 + 2, sizeof(tvec));
    int recordCount = 0;
    for (int x = samples; x > 0;) {
        int frameSamples;
        if (x > 0x3800) { frameSamples = 0x3800; x -= 0x3800; }
        else { frameSamples = x; x = 0; }
        memset(blockBuffer, 0, (0x3800 + 14) * sizeof(short));
        memcpy(blockBuffer, source, (size_t)frameSamples * sizeof(short));
        source += frameSamples;
        for (int i = 0; i < frameSamples;) {
            memcpy(hist, hist + 14, 14 * sizeof(short));
            for (int z = 0; z < 14; z++) hist[14 + z] = blockBuffer[i++];
            InnerProductMerge(vec1, hist + 14);
            if (fabs(vec1[0]) > 10.0) {
                OuterProductMerge(mtx, hist + 14);
                if (!AnalyzeRanges(mtx, vecIdxs)) {
                    BidirectionalFilter(mtx, vecIdxs, vec1);
                    if (!QuadraticMerge(vec1)) { FinishRecord(vec1, records[recordCount]); recordCount++; }
                }
            }
        }
    }
    vec1[0] = 1.0; vec1[1] = 0.0; vec1[2] = 0.0;
    for (int z = 0; z < recordCount; z++) {
        MatrixFilter(records[z], vecBest[0]);
        for (int y = 1; y <= 2; y++) vec1[y] += vecBest[0][y];
    }
    if (recordCount > 0) for (int y = 1; y <= 2; y++) vec1[y] /= recordCount;
    MergeFinishRecord(vec1, vecBest[0]);
    int exp = 1;
    for (int w = 0; w < 3;) {
        vec2[0] = 0.0; vec2[1] = -1.0; vec2[2] = 0.0;
        for (int i = 0; i < exp; i++) for (int y = 0; y <= 2; y++) vecBest[exp + i][y] = 0.01 * vec2[y] + vecBest[i][y];
        ++w; exp = 1 << w;
        FilterRecords(vecBest, exp, records, recordCount);
    }
    for (int z = 0; z < 8; z++) { coefsOut[z][0] = clampd(-vecBest[z][1] * 2048.0); coefsOut[z][1] = clampd(-vecBest[z][2] * 2048.0); }
    free(records); free(blockBuffer);
}

/* pcm[0]=hist2, pcm[1]=hist1, pcm[2..15]=samples; on return pcm[2..] hold the DECODED samples (next history). */
static void DSPEncodeFrame(short pcm[16], int sampleCount, unsigned char out[8], const short coefs[8][2]) {
    int inS[8][16], outS[8][14], scale[8], best = 0;
    double dist[8];
    for (int i = 0; i < 8; i++) {
        int v1, v2, v3, distance = 0, index;
        inS[i][0] = pcm[0]; inS[i][1] = pcm[1];
        for (int s = 0; s < sampleCount; s++) {
            inS[i][s + 2] = v1 = (pcm[s] * coefs[i][1] + pcm[s + 1] * coefs[i][0]) / 2048;
            v2 = pcm[s + 2] - v1;
            v3 = v2 >= 32767 ? 32767 : v2 <= -32768 ? -32768 : v2;
            if (abs(v3) > abs(distance)) distance = v3;
        }
        for (scale[i] = 0; scale[i] <= 12 && (distance > 7 || distance < -8); scale[i]++, distance /= 2) {}
        scale[i] = scale[i] <= 1 ? -1 : scale[i] - 2;
        do {
            scale[i]++; dist[i] = 0; index = 0;
            for (int s = 0; s < sampleCount; s++) {
                v1 = inS[i][s] * coefs[i][1] + inS[i][s + 1] * coefs[i][0];
                v2 = ((pcm[s + 2] << 11) - v1) / 2048;
                v3 = v2 > 0 ? (int)((double)v2 / (1 << scale[i]) + 0.4999999f) : (int)((double)v2 / (1 << scale[i]) - 0.4999999f);
                if (v3 < -8) { if (index < (v3 = -8 - v3)) index = v3; v3 = -8; }
                else if (v3 > 7) { if (index < (v3 -= 7)) index = v3; v3 = 7; }
                outS[i][s] = v3;
                v1 = (v1 + ((v3 * (1 << scale[i])) << 11) + 1024) >> 11;
                inS[i][s + 2] = v2 = v1 >= 32767 ? 32767 : v1 <= -32768 ? -32768 : v1;
                v3 = pcm[s + 2] - v2;
                dist[i] += (double)v3 * v3;
            }
            for (int x = index + 8; x > 256; x >>= 1) if (++scale[i] >= 12) scale[i] = 11;
        } while (scale[i] < 12 && index > 1);
    }
    double mn = DBL_MAX;
    for (int i = 0; i < 8; i++) if (dist[i] < mn) { mn = dist[i]; best = i; }
    for (int s = 0; s < sampleCount; s++) pcm[s + 2] = (short)inS[best][s + 2];
    out[0] = (unsigned char)((best << 4) | (scale[best] & 0xF));
    for (int s = sampleCount; s < 14; s++) outS[best][s] = 0;
    for (int y = 0; y < 7; y++) out[y + 1] = (unsigned char)((outS[best][y * 2] << 4) | (outS[best][y * 2 + 1] & 0xF));
}

/* ---------------- dump input ---------------- */

typedef struct {
    int      id;
    uint32_t bank, tblOffset, byteLen, nsamples, loopStart, loopEnd, loopCount;
    char     isAdpcm;
    char     loopCtx;           /* '1', '0' or '-' as dumped */
    short   *pcm;               /* the N64 decode, nsamples + 16 (zero padded) */
} Wave;

static void die(const char *msg, const char *arg) { fprintf(stderr, "mkvoicepack: %s%s%s\n", msg, arg ? ": " : "", arg ? arg : ""); exit(2); }

static Wave *loadDump(const char *dir, int *countOut)
{
    char path[1024], line[512];
    FILE *tsv;
    Wave *w = NULL;
    int n = 0, cap = 0;

    snprintf(path, sizeof path, "%s/waves.tsv", dir);
    tsv = fopen(path, "r");
    if (!tsv) die("cannot open", path);
    while (fgets(line, sizeof line, tsv)) {
        char type[16], ctx[4];
        Wave *e;
        if (line[0] == '#' || line[0] == '\n') continue;
        if (n == cap) { cap = cap ? cap * 2 : 256; w = (Wave *)realloc(w, (size_t)cap * sizeof *w); if (!w) die("out of memory", NULL); }
        e = &w[n];
        if (sscanf(line, "%d %u %x %u %15s %u %u %u %u %3s", &e->id, &e->bank, &e->tblOffset, &e->byteLen, type,
                   &e->nsamples, &e->loopStart, &e->loopEnd, &e->loopCount, ctx) != 10) die("bad row", line);
        e->isAdpcm = !strcmp(type, "vadpcm");
        e->loopCtx = ctx[0];
        snprintf(path, sizeof path, "%s/w%04d.s16le", dir, e->id);
        {
            FILE *f = fopen(path, "rb");
            uint8_t *raw = (uint8_t *)malloc((size_t)e->nsamples * 2 + 2);
            uint32_t k;
            if (!f || !raw || fread(raw, 2, e->nsamples, f) != e->nsamples) die("cannot read", path);
            fclose(f);
            e->pcm = (short *)calloc((size_t)e->nsamples + 16, sizeof(short));
            for (k = 0; k < e->nsamples; k++) e->pcm[k] = (short)(raw[2 * k] | raw[2 * k + 1] << 8);
            free(raw);
        }
        n++;
    }
    fclose(tsv);
    *countOut = n;
    return w;
}

/* ---------------- encoding ---------------- */

/* encode pcm[0..n) as frames starting from decoder history (h1, h2) */
static void encodePart(const short *pcm, int n, int h1, int h2, const short coefs[8][2], unsigned char *adp)
{
    short buf[16] = {0};
    buf[0] = (short)h2; buf[1] = (short)h1;
    for (int fr = 0; fr * 14 < n; fr++) {
        int cnt = n - fr * 14 < 14 ? n - fr * 14 : 14;
        memset(buf + 2, 0, 14 * sizeof(short));
        memcpy(buf + 2, pcm + fr * 14, (size_t)cnt * sizeof(short));
        DSPEncodeFrame(buf, cnt, adp + 8 * fr, coefs);
        buf[0] = buf[14]; buf[1] = buf[15];
        if (cnt < 14) { buf[0] = buf[cnt]; buf[1] = buf[cnt + 1]; }
    }
}

typedef struct {
    TurokVoiceSample s;         /* index entry (dataOffset filled in when written) */
    uint8_t         *data;      /* all parts' frames */
    int              iters;     /* loop-history iterations used (0 = no loop) */
} Encoded;

static void encodeWave(const Wave *w, Encoded *out)
{
    TurokVoiceSample *s = &out->s;
    short coefs[8][2];
    uint32_t first[3], count[3], p;
    int h1[3] = {0}, h2[3] = {0}, loopPart = -1, wrap1 = 0, wrap2 = 0;
    uint8_t *frames[3];
    uint32_t total = 0;

    memset(out, 0, sizeof *out);
    s->bank = w->bank; s->tblOffset = w->tblOffset; s->nsamples = w->nsamples;
    s->loopStart = w->loopStart; s->loopEnd = w->loopEnd; s->loopCount = w->loopCount;
    s->nparts = turokVoicePartCount(s);
    for (p = 0; p < s->nparts; p++) {
        TurokVoicePartKind kind;
        turokVoicePartLayout(s, p, &kind, &first[p]);
        if (kind == TUROK_PART_LOOP) { loopPart = (int)p; count[p] = s->loopEnd - s->loopStart; }
        else if (kind == TUROK_PART_INTRO) count[p] = s->loopStart;
        else if (kind == TUROK_PART_TAIL) count[p] = s->nsamples - s->loopEnd;
        else count[p] = s->nsamples;
    }
    /* one coefficient set per wave, from the part of it that is actually played */
    {
        uint32_t played = turokVoiceSampleLoops(s) && s->loopCount == TUROK_VOICE_FOREVER ? s->loopEnd : s->nsamples;
        DSPCorrelateCoefs(w->pcm, (int)played, coefs);
    }
    for (int i = 0; i < 8; i++) { s->coefs[2 * i] = coefs[i][0]; s->coefs[2 * i + 1] = coefs[i][1]; }
    for (p = 0; p < s->nparts; p++) {
        frames[p] = (uint8_t *)calloc(turokVoiceFrames(count[p]) * 8 + 8, 1);
        total += turokVoiceFrames(count[p]) * 8;
    }
    for (p = 0; p < s->nparts; p++) {
        if ((int)p == loopPart) {
            int a1 = w->pcm[first[p] + count[p] - 1], a2 = w->pcm[first[p] + count[p] - 2];
            int16_t *scratch = (int16_t *)malloc((size_t)count[p] * 2 + 32);
            for (out->iters = 1; out->iters <= 16; out->iters++) {
                int16_t e1 = (int16_t)a1, e2 = (int16_t)a2;
                encodePart(w->pcm + first[p], (int)count[p], a1, a2, coefs, frames[p]);
                turokVoiceDecode(frames[p], count[p], s->coefs, scratch, &e1, &e2);
                if (e1 == a1 && e2 == a2) break;     /* the wrap history is self-consistent */
                a1 = e1; a2 = e2;
            }
            free(scratch);
            h1[p] = a1; h2[p] = a2;
            wrap1 = a1; wrap2 = a2;
        } else {
            if (loopPart >= 0 && (int)p > loopPart) { h1[p] = wrap1; h2[p] = wrap2; }   /* tail starts where the loop wraps */
            encodePart(w->pcm + first[p], (int)count[p], h1[p], h2[p], coefs, frames[p]);
        }
        s->part[p].count = count[p]; s->part[p].hist1 = (int16_t)h1[p]; s->part[p].hist2 = (int16_t)h2[p];
    }
    s->dataBytes = total;
    out->data = (uint8_t *)malloc(total);
    for (total = 0, p = 0; p < s->nparts; p++) {
        uint32_t bytes = turokVoiceFrames(count[p]) * 8;
        memcpy(out->data + total, frames[p], bytes);
        total += bytes;
        free(frames[p]);
    }
}

static int cmpEncoded(const void *a, const void *b)
{
    const TurokVoiceSample *x = &((const Encoded *)a)->s, *y = &((const Encoded *)b)->s;
    return turokVoiceKeyCompare(x, y->bank, y->tblOffset, y->nsamples, y->loopStart, y->loopEnd, y->loopCount);
}

static void put32(FILE *f, uint32_t v) { fwrite(&v, 4, 1, f); }    /* the tool and the pack are little-endian */

static int build(const char *dumpDir, const char *outPath)
{
    int n, i, over = 0;
    Wave *w = loadDump(dumpDir, &n);
    Encoded *enc = (Encoded *)calloc((size_t)n, sizeof *enc);
    uint32_t pos, totalSamples = 0, pcmBytes = 0, maxIters = 0;
    char tmpPath[1100];
    FILE *f;

    for (i = 0; i < n; i++) {
        if (!w[i].isAdpcm) fprintf(stderr, "mkvoicepack: wave %d is raw PCM16; encoded like any other\n", w[i].id);
        encodeWave(&w[i], &enc[i]);
        if (turokVoiceSampleLoops(&enc[i].s) == 0 && w[i].loopCount != 0)
            fprintf(stderr, "mkvoicepack: wave %d has a loop the pack cannot express (%u..%u x%u of %u); stored whole\n",
                    w[i].id, w[i].loopStart, w[i].loopEnd, w[i].loopCount, w[i].nsamples);
        if ((uint32_t)enc[i].iters > maxIters) maxIters = (uint32_t)enc[i].iters;
        if (enc[i].iters > 16) over++;
    }
    qsort(enc, (size_t)n, sizeof *enc, cmpEncoded);
    for (i = 1; i < n; i++)
        if (!cmpEncoded(&enc[i - 1], &enc[i])) die("two waves share one identity", NULL);

    pos = TUROK_VOICEPACK_HEADER + TUROK_VOICEPACK_ENTRY * (uint32_t)n;
    snprintf(tmpPath, sizeof tmpPath, "%s.part", outPath);
    f = fopen(tmpPath, "wb");
    if (!f) die("cannot write", tmpPath);
    for (i = 0; i < n; i++) { totalSamples += enc[i].s.nsamples; pcmBytes += enc[i].s.nsamples * 2; }
    fwrite(TUROK_VOICEPACK_MAGIC, 1, 8, f);
    put32(f, TUROK_VOICEPACK_VERSION); put32(f, (uint32_t)n); put32(f, TUROK_VOICEPACK_HEADER); put32(f, pos);
    put32(f, totalSamples); put32(f, 0);
    for (i = 0; i < n; i++) {
        enc[i].s.dataOffset = pos;
        fwrite(&enc[i].s, sizeof(TurokVoiceSample), 1, f);
        pos += enc[i].s.dataBytes;
    }
    for (i = 0; i < n; i++) fwrite(enc[i].data, 1, enc[i].s.dataBytes, f);
    fclose(f);
    if (rename(tmpPath, outPath)) die("cannot rename to", outPath);
    printf("mkvoicepack: %d samples, %u samples total, %u bytes (PCM16 %u: %.2fx), loop-history iterations max %u%s\n",
           n, totalSamples, pos, pcmBytes, (double)pcmBytes / pos, maxIters, over ? " (NOT converged)" : "");
    return over ? 1 : 0;
}

/* ---------------- check ---------------- */

static int cmpDouble(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }

static int check(const char *dumpDir, const char *packPath, const char *reportPath)
{
    int n, i, bad = 0, nloops = 0, ctxBad = 0, nsnr = 0;
    Wave *w = loadDump(dumpDir, &n);
    FILE *pf = fopen(packPath, "rb"), *rep = reportPath ? fopen(reportPath, "w") : NULL;
    uint8_t *image;
    long size;
    TurokVoicePack pack;
    double *snrs = (double *)malloc((size_t)n * sizeof(double));
    double snrSum = 0, sigAll = 0, errAll = 0;
    int maxErrAll = 0, seamCarryMax = 0, seamRestoreMax = 0, worst[5] = {-1, -1, -1, -1, -1};
    double worstSnr[5] = {1e9, 1e9, 1e9, 1e9, 1e9};
    int rc;

    if (!pf) die("cannot open", packPath);
    fseek(pf, 0, SEEK_END); size = ftell(pf); fseek(pf, 0, SEEK_SET);
    image = (uint8_t *)aligned_alloc(8, ((size_t)size + 7) & ~(size_t)7);
    if (!image || fread(image, 1, (size_t)size, pf) != (size_t)size) die("cannot read", packPath);
    fclose(pf);
    rc = turokVoicePackOpen(&pack, image, (size_t)size);
    if (rc) { fprintf(stderr, "mkvoicepack: the pack is malformed (%d)\n", rc); return 1; }
    if ((int)pack.count != n) { fprintf(stderr, "mkvoicepack: pack has %u samples, dump has %d\n", pack.count, n); return 1; }

    if (rep) fprintf(rep, "# id\tbank\ttbl_offset\tnsamples\tparts\tloop\tbytes\tsnr_db\tmax_err\tseam_carry\tseam_restore\tn64_loopctx\n");
    for (i = 0; i < n; i++) {
        const Wave *e = &w[i];
        const TurokVoiceSample *s = turokVoicePackFind(&pack, e->bank, e->tblOffset, e->nsamples, e->loopStart, e->loopEnd, e->loopCount);
        const int loops = s && turokVoiceSampleLoops(s);
        uint32_t played, p, k;
        int16_t *dec, h1, h2;
        double sig = 0, err = 0, snr;
        int maxErr = 0, seamCarry = 0, seamRestore = 0;

        if (!s) { fprintf(stderr, "mkvoicepack: wave %d missing from the pack\n", e->id); bad++; continue; }
        played = loops && s->loopCount == TUROK_VOICE_FOREVER ? s->loopEnd : s->nsamples;
        dec = (int16_t *)calloc((size_t)s->nsamples + 16, sizeof(int16_t));
        for (p = 0; p < s->nparts; p++) {
            TurokVoicePart part = turokVoicePackPart(&pack, s, p);
            h1 = part.hist1; h2 = part.hist2;
            turokVoiceDecode(part.frames, part.count, s->coefs, dec + part.firstSample, &h1, &h2);
            if (part.kind == TUROK_PART_LOOP) {
                /* a second pass of the loop: (a) the DSP carries the history it reached (h1, h2 now),
                 * (b) it restores the stored context */
                int16_t *again = (int16_t *)calloc((size_t)part.count + 16, sizeof(int16_t));
                int16_t c1 = h1, c2 = h2;
                turokVoiceDecode(part.frames, part.count, s->coefs, again, &c1, &c2);
                for (k = 0; k < part.count; k++) { int d = abs(again[k] - dec[part.firstSample + k]); if (d > seamCarry) seamCarry = d; }
                c1 = part.hist1; c2 = part.hist2;
                turokVoiceDecode(part.frames, part.count, s->coefs, again, &c1, &c2);
                for (k = 0; k < part.count; k++) { int d = abs(again[k] - dec[part.firstSample + k]); if (d > seamRestore) seamRestore = d; }
                free(again);
                nloops++;
            }
        }
        for (k = 0; k < played; k++) {
            int d = abs(e->pcm[k] - dec[k]);
            sig += (double)e->pcm[k] * e->pcm[k]; err += (double)d * d;
            if (d > maxErr) maxErr = d;
        }
        snr = err > 0 ? 10.0 * log10(sig > 0 ? sig / err : 1e-9) : 99.0;
        if (played > 64) {
            int q;
            snrs[nsnr++] = snr; snrSum += snr;
            for (q = 0; q < 5; q++) if (snr < worstSnr[q]) {
                int r;
                for (r = 4; r > q; r--) { worstSnr[r] = worstSnr[r - 1]; worst[r] = worst[r - 1]; }
                worstSnr[q] = snr; worst[q] = e->id; break;
            }
            if (snr < 12.0) { fprintf(stderr, "mkvoicepack: wave %d SNR %.1f dB is implausibly low\n", e->id, snr); bad++; }
        }
        sigAll += sig; errAll += err;
        if (maxErr > maxErrAll) maxErrAll = maxErr;
        if (seamCarry > seamCarryMax) seamCarryMax = seamCarry;
        if (seamRestore > seamRestoreMax) seamRestoreMax = seamRestore;
        if (seamCarry || seamRestore) { fprintf(stderr, "mkvoicepack: wave %d loop seam not exact (carry %d, restore %d)\n", e->id, seamCarry, seamRestore); bad++; }
        if (e->loopCtx == '0') ctxBad++;
        if (rep) fprintf(rep, "%d\t%u\t0x%06x\t%u\t%u\t%s\t%u\t%.2f\t%d\t%d\t%d\t%c\n", e->id, e->bank, e->tblOffset, e->nsamples,
                         s->nparts, loops ? "loop" : "-", s->dataBytes, snr, maxErr, seamCarry, seamRestore, e->loopCtx);
        free(dec);
    }
    qsort(snrs, (size_t)nsnr, sizeof(double), cmpDouble);
    printf("check: %d samples decoded back from %s\n", n, packPath);
    printf("check: SNR dB over the played samples: min %.1f, median %.1f, mean %.1f, max %.1f; pooled %.1f\n",
           snrs[0], snrs[nsnr / 2], snrSum / nsnr, snrs[nsnr - 1], 10.0 * log10(sigAll / errAll));
    printf("check: lowest five: ");
    for (i = 0; i < 5; i++) printf("wave %d %.1f dB%s", worst[i], worstSnr[i], i < 4 ? ", " : "\n");
    printf("check: largest single-sample error %d (of 32768)\n", maxErrAll);
    printf("check: %d loops; second-pass seam error: carried history %d, restored context %d\n", nloops, seamCarryMax, seamRestoreMax);
    printf("check: N64 loop contexts that do not equal the first pass's own output: %d\n", ctxBad);
    if (rep) fclose(rep);
    return bad ? 1 : 0;
}

int main(int argc, char **argv)
{
    if (argc == 4 && !strcmp(argv[1], "build")) return build(argv[2], argv[3]);
    if ((argc == 4 || argc == 5) && !strcmp(argv[1], "check")) return check(argv[2], argv[3], argc == 5 ? argv[4] : NULL);
    fprintf(stderr, "usage: %s build <dumpdir> <out.pak>\n       %s check <dumpdir> <out.pak> [report.tsv]\n", argv[0], argv[0]);
    return 2;
}
