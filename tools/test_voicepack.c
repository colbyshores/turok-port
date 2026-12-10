/* Host test for the voice-pack validator: port/include/turok_voicepack.h (turokVoicePackOpen), the
 * only gate between a voices.pak file and the CPU decoder (voice_soft.c) / the 3DS DSP (voice_3ds.c),
 * which read part.count samples from part.frames without further checks.
 * Run: tools/test_voicepack.sh [voices.pak]   (exit 0 = pass).
 *
 * 1. A well-formed synthetic pack (whole, intro+loop, loop+tail samples) opens, and so does the real
 *    pack when one is given.
 * 2. Crafted malformed packs are rejected with the documented code: a part count that wraps the
 *    frame computation, zero data bytes, data past the end of the file (also through uint32 wrap),
 *    overlapping data, a truncated header or index or data, part counts that disagree with the loop.
 *    A frame naming a predictor pair past coefs[] (index 8-15) is rejected.
 * 3. For every pack that opens, every part handed to a voice lies inside the file after the index, and
 *    holds enough frames for its count (what the decoders rely on).
 * 4. turokVoiceDecode does not overflow with extreme int16 coefficients and history (UBSan traps signed
 *    overflow), and on the real pack decodes every part exactly as the 32-bit formula does.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "turok_voicepack.h"

#define MAXS 4
static uint32_t s_buf[(TUROK_VOICEPACK_HEADER + MAXS * TUROK_VOICEPACK_ENTRY + 8192) / 4];
static int s_fail;

typedef struct { uint32_t count; TurokVoiceSample s[MAXS]; uint32_t hdr[6]; size_t size; size_t poke; uint8_t pokeVal; } Pack;

/* A sample with the part counts its loop gives, and data bytes to match. */
static TurokVoiceSample mk(uint32_t tbl, uint32_t n, uint32_t ls, uint32_t le, uint32_t lc)
{
    TurokVoiceSample s;
    uint32_t p;
    memset(&s, 0, sizeof s);
    s.bank = 1; s.tblOffset = tbl; s.nsamples = n; s.loopStart = ls; s.loopEnd = le; s.loopCount = lc;
    /* the layout of the header comment, written out independently of the header's own helpers */
    if (lc == 0 || le <= ls || le - ls <= 16 || le > n) { s.part[s.nparts++].count = n; }
    else {
        if (ls) s.part[s.nparts++].count = ls;
        s.part[s.nparts++].count = le - ls;
        if (lc != TUROK_VOICE_FOREVER && n > le) s.part[s.nparts++].count = n - le;
    }
    for (p = 0; p < s.nparts; p++) s.dataBytes += (s.part[p].count + 13) / 14 * TUROK_VOICE_FRAME_BYTES;
    return s;
}

/* The well-formed base pack; tests mutate a copy, then build() lays it out as the tool does. */
static Pack base(void)
{
    Pack k;
    uint32_t i, pos;
    memset(&k, 0, sizeof k);
    k.count = 3;
    k.s[0] = mk(0x100, 100, 0, 0, 0);                       /* WHOLE */
    k.s[1] = mk(0x200, 200, 50, 180, TUROK_VOICE_FOREVER);  /* INTRO + LOOP */
    k.s[2] = mk(0x300, 300, 0, 200, 2);                     /* LOOP + TAIL */
    pos = TUROK_VOICEPACK_HEADER + TUROK_VOICEPACK_ENTRY * k.count;
    k.hdr[0] = TUROK_VOICEPACK_VERSION; k.hdr[1] = k.count; k.hdr[2] = TUROK_VOICEPACK_HEADER; k.hdr[3] = pos;
    for (i = 0; i < k.count; i++) { k.s[i].dataOffset = pos; pos += k.s[i].dataBytes; k.hdr[4] += k.s[i].nsamples; }
    k.size = pos;
    return k;
}

static const uint8_t *build(const Pack *k)
{
    uint8_t *b = (uint8_t *)s_buf;
    memset(s_buf, 0x35, sizeof s_buf);            /* frames: predictor 3, scale 5 */
    memcpy(b, TUROK_VOICEPACK_MAGIC, 8);
    memcpy(b + 8, k->hdr, sizeof k->hdr);
    memcpy(b + TUROK_VOICEPACK_HEADER, k->s, (size_t)k->count * TUROK_VOICEPACK_ENTRY);
    if (k->poke) b[k->poke] = k->pokeVal;
    return b;
}

/* Every part of every sample of an opened pack is inside the file, after the index, with enough frames. */
static int parts_inside(const TurokVoicePack *pk)
{
    uint32_t i, p;
    const uint8_t *lo = pk->image + TUROK_VOICEPACK_HEADER + (size_t)TUROK_VOICEPACK_ENTRY * pk->count;
    for (i = 0; i < pk->count; i++) {
        const TurokVoiceSample *s = &pk->index[i];
        for (p = 0; p < s->nparts; p++) {
            const TurokVoicePart part = turokVoicePackPart(pk, s, p);
            if (part.frames < lo || part.frames + part.frameBytes > pk->image + pk->size
                || (uint64_t)part.frameBytes / TUROK_VOICE_FRAME_BYTES * TUROK_VOICE_FRAME_SAMPLES < part.count
                || part.count == 0 || part.count > s->nsamples) {
                printf("      sample %u part %u: frames +%ld, %u bytes, count %u: outside the pack\n", i, p,
                       (long)(part.frames - pk->image), part.frameBytes, part.count);
                return 0;
            }
        }
    }
    return 1;
}

static void expect(const char *name, const Pack *k, int want)
{
    TurokVoicePack pk;
    const uint8_t *img = build(k);
    const int rc = turokVoicePackOpen(&pk, img, k->size);
    const int ok = rc == want && (rc != 0 || parts_inside(&pk));
    printf("%-4s %-46s rc=%d (want %d)\n", ok ? "ok" : "FAIL", name, rc, want);
    if (!ok) s_fail++;
}

/* The decoder's formula in 32 bits, as it was before the 64-bit sum: the reference for in-range packs. */
static void decode_ref(const uint8_t *frames, uint32_t count, const int16_t coefs[16], int16_t *out, int16_t *h1, int16_t *h2)
{
    int a = *h1, b = *h2;
    uint32_t done = 0, f, s;
    for (f = 0; done < count; f++) {
        const uint8_t *fr = frames + (size_t)f * TUROK_VOICE_FRAME_BYTES;
        const int pred = fr[0] >> 4, shift = fr[0] & 0xF;
        for (s = 0; s < TUROK_VOICE_FRAME_SAMPLES && done < count; s++) {
            int nib = (s & 1) ? (fr[1 + s / 2] & 0xF) : (fr[1 + s / 2] >> 4), v;
            if (nib >= 8) nib -= 16;
            v = nib * (1 << shift) * 2048 + coefs[2 * pred] * a + coefs[2 * pred + 1] * b;
            v = (v + 1024) >> 11;
            v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
            b = a; a = v; out[done++] = (int16_t)v;
        }
    }
    *h1 = (int16_t)a; *h2 = (int16_t)b;
}

/* Decode every part of an opened pack with the header's decoder and the 32-bit reference. */
static long decode_all(const TurokVoicePack *pk, long *samples)
{
    uint32_t i, p;
    long diff = 0;
    for (i = 0; i < pk->count; i++) {
        const TurokVoiceSample *s = &pk->index[i];
        for (p = 0; p < s->nparts; p++) {
            const TurokVoicePart part = turokVoicePackPart(pk, s, p);
            int16_t *x = malloc(part.count * sizeof(int16_t)), *y = malloc(part.count * sizeof(int16_t));
            int16_t a1 = part.hist1, a2 = part.hist2, b1 = part.hist1, b2 = part.hist2;
            uint32_t k;
            turokVoiceDecode(part.frames, part.count, s->coefs, x, &a1, &a2);
            decode_ref(part.frames, part.count, s->coefs, y, &b1, &b2);
            for (k = 0; k < part.count; k++) diff += x[k] != y[k];
            diff += a1 != b1 || a2 != b2;
            *samples += part.count;
            free(x); free(y);
        }
    }
    return diff;
}

static void real_pack(const char *path)
{
    FILE *f = fopen(path, "rb");
    long n;
    void *img;
    TurokVoicePack pk;
    int rc;
    if (!f) { printf("FAIL real pack %s: cannot open\n", path); s_fail++; return; }
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    img = malloc((size_t)n);                    /* malloc: aligned for the 4-byte image requirement */
    if (!img || fread(img, 1, (size_t)n, f) != (size_t)n) { printf("FAIL real pack %s: cannot read\n", path); s_fail++; fclose(f); free(img); return; }
    fclose(f);
    rc = turokVoicePackOpen(&pk, img, (size_t)n);
    if (rc == 0 && parts_inside(&pk)) printf("ok   real pack %s: %u samples, %ld bytes, rc=0\n", path, pk.count, n);
    else { printf("FAIL real pack %s: rc=%d\n", path, rc); s_fail++; }
    if (rc == 0) {
        long samples = 0, diff = decode_all(&pk, &samples);
        printf("%-4s real pack decode: %ld samples, %ld differ from the 32-bit formula\n", diff ? "FAIL" : "ok", samples, diff);
        if (diff) s_fail++;
    }
    /* the same file cut short anywhere in its data must not open */
    if (rc == 0) {
        rc = turokVoicePackOpen(&pk, img, (size_t)n - 1);
        printf("%-4s real pack minus its last byte                    rc=%d (want -4)\n", rc == -4 ? "ok" : "FAIL", rc);
        if (rc != -4) s_fail++;
    }
    free(img);
}

int main(int argc, char **argv)
{
    Pack k;

    k = base(); expect("well-formed synthetic pack", &k, 0);

    /* the reviewer's case: (count + 13) / 14 wrapped to 0 frames, so dataBytes 0 matched */
    k = base(); k.s[0].nsamples = 0xFFFFFFF3u; k.s[0].part[0].count = 0xFFFFFFF3u; k.s[0].dataBytes = 0;
    k.hdr[4] = k.s[0].nsamples + k.s[1].nsamples + k.s[2].nsamples; k.s[0].tblOffset = 0x100;
    expect("wrap: count 0xFFFFFFF3, dataBytes 0", &k, -4);
    k = base(); k.s[0].part[0].count = 0xFFFFFFFFu; k.s[0].dataBytes = 0;
    expect("wrap: part count 0xFFFFFFFF > nsamples", &k, -4);
    k = base(); k.s[0].part[0].count = 98;                  /* same 8 frames, fewer samples than the wave */
    expect("part count disagrees with nsamples", &k, -4);
    k = base(); k.s[1].part[1].count = 131;                 /* loop part one longer than loopEnd - loopStart */
    expect("loop part count disagrees with loop", &k, -4);
    k = base(); k.s[1].nparts = 1;
    expect("nparts disagrees with loop", &k, -4);

    k = base(); k.s[0].nsamples = 0; k.s[0].part[0].count = 0; k.s[0].dataBytes = 0;
    k.hdr[4] -= 100; k.s[1].dataOffset -= 64; k.s[2].dataOffset -= 64; k.size -= 64;
    expect("zero bytes: empty sample", &k, -4);
    k = base(); k.s[0].dataBytes = 0;
    expect("zero bytes: 100 samples, dataBytes 0", &k, -4);

    k = base(); k.s[2].dataOffset = (uint32_t)k.size;
    expect("offset past end: at the end of the file", &k, -4);
    k = base(); k.s[2].dataOffset += 8;
    expect("offset past end: last sample overruns by 8", &k, -4);
    k = base(); k.s[2].dataOffset = 0xFFFFFFF8u;            /* offset + bytes wraps uint32 to a small value */
    expect("offset past end: offset + bytes wraps uint32", &k, -4);
    k = base(); k.s[0].dataOffset = TUROK_VOICEPACK_HEADER;
    expect("offset inside the index", &k, -4);

    k = base(); k.s[1].dataOffset = k.s[0].dataOffset;
    expect("overlapping: two samples share data", &k, -4);
    k = base(); k.s[2].dataOffset -= 8;
    expect("overlapping: by one frame", &k, -4);

    k = base(); k.size = TUROK_VOICEPACK_HEADER - 1;
    expect("truncated header (31 bytes)", &k, -1);
    k = base(); k.size = TUROK_VOICEPACK_HEADER + TUROK_VOICEPACK_ENTRY * 2;
    expect("truncated index", &k, -2);
    k = base(); k.size -= 1;
    expect("truncated data (one byte short)", &k, -4);
    k = base(); k.hdr[0] = 2;
    expect("wrong version", &k, -1);
    k = base(); k.hdr[3] += 8;
    expect("header dataOffset not after the index", &k, -2);
    k = base(); k.hdr[4] += 1;
    expect("header totalSamples mismatch", &k, -4);

    k = base(); { TurokVoiceSample t = k.s[0]; k.s[0] = k.s[1]; k.s[1] = t; }
    expect("index out of order", &k, -3);

    /* a loop start near UINT32_MAX must not wrap the "loop longer than 16 samples" test */
    k = base(); k.s[0].loopStart = 0xFFFFFFF8u; k.s[0].loopEnd = 10; k.s[0].loopCount = 1;
    expect("loopStart + 16 wraps: still a whole sample", &k, 0);

    k = base(); k.poke = k.s[1].dataOffset + 8; k.pokeVal = 0x83;   /* second frame of sample 1: predictor 8 */
    expect("frame predictor 8 (past coefs[16])", &k, -4);
    k = base(); k.poke = k.s[2].dataOffset + k.s[2].dataBytes - 8; k.pokeVal = 0xF0;
    expect("last frame predictor 15", &k, -4);
    k = base(); k.poke = k.s[0].dataOffset; k.pokeVal = 0x7C;      /* predictor 7: the last valid pair */
    expect("frame predictor 7 (valid)", &k, 0);

    /* extreme coefficients and history: the 32-bit sum would be ~2^31 + 2^30 (signed overflow) */
    {
        static const uint8_t fr[8] = { 0x0F, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77 };   /* pred 0, scale 15, +7 */
        int16_t coefs[16], out[14], h1 = 32767, h2 = 32767;
        int j, ok = 1;
        for (j = 0; j < 16; j++) coefs[j] = 32767;
        turokVoiceDecode(fr, 14, coefs, out, &h1, &h2);
        for (j = 0; j < 14; j++) ok &= out[j] == 32767;
        for (j = 0; j < 16; j++) coefs[j] = -32768;
        h1 = h2 = 32767;
        turokVoiceDecode(fr, 14, coefs, out, &h1, &h2);
        ok &= out[0] == -32768;
        printf("%-4s decode with int16-extreme coefficients and history: no overflow, clamped\n", ok ? "ok" : "FAIL");
        if (!ok) s_fail++;
    }

    /* finite loops: the N64 plays the loop part 1 + loopCount times (voice_soft.c: loopsLeft = loopCount);
     * the 3DS queues one buffer per pass, bounded by its 8 buffers with room left for the other parts */
    {
        static const struct { uint32_t n, ls, le, lc, passes, bufs; } L[] = {
            { 100, 0, 0, 0, 1, 1 },                        /* no loop */
            { 300, 0, 200, TUROK_VOICE_FOREVER, 0, 1 },     /* endless: one looping buffer */
            { 300, 0, 200, 1, 2, 2 },                      /* loop + tail, 1 wrap: 2 passes */
            { 300, 50, 200, 3, 4, 4 },                     /* intro + loop + tail */
            { 300, 0, 200, 100, 101, 7 },                  /* loop + tail: 8 buffers - 1 for the tail */
            { 300, 50, 200, 100, 101, 6 },                 /* intro + loop + tail: 8 - 2 */
            { 200, 0, 200, 0xFFFFFFFEu, 0xFFFFFFFFu, 8 },  /* the largest finite count, loop only */
        };
        unsigned j;
        for (j = 0; j < sizeof L / sizeof L[0]; j++) {
            TurokVoiceSample t = mk(0x400, L[j].n, L[j].ls, L[j].le, L[j].lc);
            const uint32_t passes = turokVoiceLoopPasses(&t), bufs = turokVoiceLoopBuffers(&t, 8);
            const int ok = passes == L[j].passes && bufs == L[j].bufs && bufs + t.nparts - 1 <= 8;
            printf("%-4s loop passes: n=%u loop [%u,%u) count %u -> passes %u, 3DS buffers %u (%u parts)\n",
                   ok ? "ok" : "FAIL", L[j].n, L[j].ls, L[j].le, L[j].lc, passes, bufs, t.nparts);
            if (!ok) s_fail++;
        }
    }

    if (argc > 1) real_pack(argv[1]);
    else printf("(no real pack given: tools/test_voicepack.sh <voices.pak> also checks one)\n");

    if (s_fail) { printf("test_voicepack: FAIL (%d)\n", s_fail); return 1; }
    printf("test_voicepack: PASS\n");
    return 0;
}
