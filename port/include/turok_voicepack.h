/*
 * turok_voicepack.h - reader for the voice pack: every wave of Turok's two sound banks, pre-encoded
 * as DSP-ADPCM (the 3DS DSP's native codec), found by its identity in the original banks.
 *
 * One pack serves both voice backends (3DS ndsp channels, the PC software voice model), so the PC
 * tests exactly the data the 3DS plays. It is built from the owner's ROM by tools/mkvoicepack.c
 * and is never committed. The file layout below is the contract with that tool.
 *
 * FILE (all integers little-endian; load it into memory aligned to 4 bytes):
 *
 *   header, 32 bytes
 *     char     magic[8]      "TVOICEP1"
 *     u32      version       1
 *     u32      count         number of samples (index entries)
 *     u32      indexOffset   byte offset of the index (32)
 *     u32      dataOffset    byte offset of the sample data (32 + 96 * count, a multiple of 8)
 *     u32      totalSamples  sum of every sample's nsamples
 *     u32      reserved      0
 *
 *   index, `count` entries of 96 bytes, sorted ascending by (bank, tblOffset, nsamples, loopStart,
 *   loopEnd, loopCount) compared as unsigned integers:
 *     u32      bank          TUROK_BANK_SEQ (0) or TUROK_BANK_SFX (1), see turok_audiodiag.h
 *     u32      tblOffset     byte offset of the wave inside its bank's sample table
 *     u32      nsamples      decoded sample count
 *     u32      loopStart, loopEnd, loopCount   the N64 loop, all zero when the wave does not loop
 *     u32      dataOffset    byte offset of this sample's first part, from the start of the file
 *     u32      dataBytes     total bytes of all its parts
 *     s16      coefs[16]     DSP-ADPCM coefficients (8 predictor pairs; the 3DS DSP's ADPCM context)
 *     u32      nparts        1..3
 *     part[3]               { u32 count; s16 hist1; s16 hist2; }  unused parts are zero
 *     u32      reserved      0
 *
 *   data: each sample's parts back to back, each part ceil(count / 14) frames of 8 bytes. A frame
 *   holds 14 samples: byte 0 is the predictor index (high nibble) and scale (low nibble), bytes 1-7 are
 *   fourteen 4-bit signed residuals, high nibble first.
 *
 * A sample is cut into parts at its N64 loop points, because the DSP restarts decoding from a stored
 * context at a buffer boundary and the loop points fall inside ADPCM frames. A part's `hist1` is
 * the decoded sample before its first, `hist2` the one before that: the context to start it with.
 *
 *   no loop (loopCount == 0, or a loop of 16 samples or fewer):  WHOLE [0, nsamples)
 *   loops:  INTRO [0, loopStart)            only if loopStart > 0, history (0, 0)
 *           LOOP  [loopStart, loopEnd)      played again and again; its history is the one it wraps
 *                                           from, so every pass decodes identically whether the DSP
 *                                           restores this context at the wrap or carries its own
 *           TAIL  [loopEnd, nsamples)       only for a finite loopCount (0xFFFFFFFF = forever), after
 *                                           the last pass; history = the loop's wrap history
 *
 * Identity: a wave is found by (bank, tblOffset, nsamples, loop), never by a ROM or host address,
 * and never by byte length alone: different sounds can share one sample with different lengths or loops.
 */
#ifndef TUROK_VOICEPACK_H
#define TUROK_VOICEPACK_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define TUROK_VOICEPACK_MAGIC       "TVOICEP1"
#define TUROK_VOICEPACK_VERSION     1u
#define TUROK_VOICEPACK_HEADER      32u
#define TUROK_VOICEPACK_ENTRY       96u
#define TUROK_VOICEPACK_MAXPARTS    3
#define TUROK_VOICE_FRAME_SAMPLES   14u
#define TUROK_VOICE_FRAME_BYTES     8u
#define TUROK_VOICE_FOREVER         0xFFFFFFFFu

typedef struct { uint32_t count; int16_t hist1, hist2; } TurokVoicePartInfo;

/* One index entry, exactly as stored. */
typedef struct TurokVoiceSample {
    uint32_t bank, tblOffset, nsamples, loopStart, loopEnd, loopCount;
    uint32_t dataOffset, dataBytes;
    int16_t  coefs[16];
    uint32_t nparts;
    TurokVoicePartInfo part[TUROK_VOICEPACK_MAXPARTS];
    uint32_t reserved;
} TurokVoiceSample;
/* The index is read in place (turokVoicePackOpen casts the image), so the struct must be the stored entry
 * byte for byte on every target that reads a pack (host, 3DS ARM EABI). */
_Static_assert(sizeof(TurokVoiceSample) == TUROK_VOICEPACK_ENTRY, "TurokVoiceSample is the 96-byte index entry");
_Static_assert(offsetof(TurokVoiceSample, coefs) == 32 && offsetof(TurokVoiceSample, nparts) == 64
               && offsetof(TurokVoiceSample, part) == 68, "TurokVoiceSample field offsets match the file layout");

typedef struct TurokVoicePack {
    const uint8_t          *image;      /* the whole file */
    size_t                  size;
    const TurokVoiceSample *index;
    uint32_t                count;
} TurokVoicePack;

typedef enum { TUROK_PART_WHOLE, TUROK_PART_INTRO, TUROK_PART_LOOP, TUROK_PART_TAIL } TurokVoicePartKind;

/* One part of a sample, ready to hand to a voice. */
typedef struct {
    TurokVoicePartKind kind;
    uint32_t           firstSample;     /* position in the original wave */
    uint32_t           count;           /* samples in this part */
    const uint8_t     *frames;          /* ceil(count / 14) DSP-ADPCM frames */
    uint32_t           frameBytes;
    int16_t            hist1, hist2;    /* decoder context to start it with */
} TurokVoicePart;

/* Frames holding `samples` samples, computed in 64 bits so no count wraps it (any uint32 count fits the
 * result: at most 306783379). turokVoicePackOpen proves every part of an opened pack lies inside it. */
static inline uint32_t turokVoiceFrames(uint32_t samples)
{
    return (uint32_t)(((uint64_t)samples + TUROK_VOICE_FRAME_SAMPLES - 1) / TUROK_VOICE_FRAME_SAMPLES);
}

/* Does this sample loop (as the pack's part layout sees it)? */
static inline int turokVoiceSampleLoops(const TurokVoiceSample *s)
{
    return s->loopCount != 0 && s->loopEnd > s->loopStart && s->loopEnd - s->loopStart > 16u && s->loopEnd <= s->nsamples;
}

/* How many times the LOOP part plays: 0 = endlessly (loopCount 0xFFFFFFFF), else 1 + loopCount (the N64
 * ADPCM loop plays the loop once and then wraps loopCount times; voice_soft.c's loopsLeft = loopCount is the
 * same count); 1 for a sample that does not loop. */
static inline uint32_t turokVoiceLoopPasses(const TurokVoiceSample *s)
{
    if (!turokVoiceSampleLoops(s)) return 1;
    return s->loopCount == TUROK_VOICE_FOREVER ? 0 : s->loopCount + 1u;
}

/* The wave buffers a voice with `maxBufs` buffers queues for its LOOP part (voice_3ds.c): one looping buffer
 * for an endless loop, else one per pass, leaving a buffer for each other part (intro, tail); a loop with
 * more passes than fit plays the passes that fit. */
static inline uint32_t turokVoiceLoopBuffers(const TurokVoiceSample *s, uint32_t maxBufs)
{
    const uint32_t passes = turokVoiceLoopPasses(s), room = maxBufs - (s->nparts - 1u);
    if (passes == 0) return 1;
    return passes < room ? passes : room;
}

/* Kind and range of part `i` of `s` (i < s->nparts). */
static inline void turokVoicePartLayout(const TurokVoiceSample *s, uint32_t i,
                                        TurokVoicePartKind *kind, uint32_t *first)
{
    if (!turokVoiceSampleLoops(s)) { *kind = TUROK_PART_WHOLE; *first = 0; return; }
    if (s->loopStart > 0 && i == 0) { *kind = TUROK_PART_INTRO; *first = 0; return; }
    if (i == (s->loopStart > 0 ? 1u : 0u)) { *kind = TUROK_PART_LOOP; *first = s->loopStart; return; }
    *kind = TUROK_PART_TAIL; *first = s->loopEnd;
}

/* The number of parts a sample must have, and each part's sample count, from its loop alone. */
static inline uint32_t turokVoicePartCount(const TurokVoiceSample *s)
{
    if (!turokVoiceSampleLoops(s)) return 1;
    return (s->loopStart > 0 ? 1u : 0u) + 1u + ((s->loopCount != TUROK_VOICE_FOREVER && s->nsamples > s->loopEnd) ? 1u : 0u);
}

static inline int turokVoiceKeyCompare(const TurokVoiceSample *a, uint32_t bank, uint32_t tblOffset,
                                       uint32_t nsamples, uint32_t ls, uint32_t le, uint32_t lc)
{
    const uint32_t x[6] = { a->bank, a->tblOffset, a->nsamples, a->loopStart, a->loopEnd, a->loopCount };
    const uint32_t y[6] = { bank, tblOffset, nsamples, ls, le, lc };
    int i;
    for (i = 0; i < 6; i++) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

/* The sample count part `i` of `s` must have, from its loop alone (the layout above). */
static inline uint32_t turokVoicePartExpected(const TurokVoiceSample *s, uint32_t i)
{
    TurokVoicePartKind kind;
    uint32_t first;
    turokVoicePartLayout(s, i, &kind, &first);
    switch (kind) {
    case TUROK_PART_INTRO: return s->loopStart;
    case TUROK_PART_LOOP:  return s->loopEnd - s->loopStart;
    case TUROK_PART_TAIL:  return s->nsamples - s->loopEnd;
    default:               return s->nsamples;
    }
}

/* Check the file and set up `pack` (which borrows `image`). Returns 0, or a negative error:
 * -1 header, -2 index bounds, -3 an entry out of order or duplicated, -4 an entry's parts or data
 * do not match its loop. A malformed pack should not be used at all.
 * Everything a reader later trusts is proved here, in 64-bit arithmetic so no field can wrap a check:
 * each part's count is the one its loop gives (so it is non-zero and within nsamples), the parts'
 * frames add up to exactly dataBytes, every sample's data lies inside the file, after the index,
 * in index order without overlapping the previous sample's, and every frame names one of the 8
 * predictor pairs (coefs[16] holds no more; the decoder indexes it with the frame's predictor). */
static inline int turokVoicePackOpen(TurokVoicePack *pack, const void *image, size_t size)
{
    const uint8_t *b = (const uint8_t *)image;
    uint32_t h[6], i, p;
    uint64_t end, total = 0;

    if (size < TUROK_VOICEPACK_HEADER || ((uintptr_t)image & 3u) || memcmp(b, TUROK_VOICEPACK_MAGIC, 8)) return -1;
    memcpy(h, b + 8, sizeof h);
    if (h[0] != TUROK_VOICEPACK_VERSION || h[2] != TUROK_VOICEPACK_HEADER) return -1;
    if (h[1] > (size - TUROK_VOICEPACK_HEADER) / TUROK_VOICEPACK_ENTRY) return -2;
    if (h[3] != TUROK_VOICEPACK_HEADER + TUROK_VOICEPACK_ENTRY * h[1] || h[3] > size) return -2;
    pack->image = b; pack->size = size; pack->count = h[1];
    pack->index = (const TurokVoiceSample *)(b + h[2]);
    end = h[3];                                     /* where the previous sample's data ended */
    for (i = 0; i < pack->count; i++) {
        const TurokVoiceSample *s = &pack->index[i];
        uint64_t bytes = 0;
        if (i && turokVoiceKeyCompare(&pack->index[i - 1], s->bank, s->tblOffset, s->nsamples,
                                      s->loopStart, s->loopEnd, s->loopCount) >= 0) return -3;
        if (s->nparts != turokVoicePartCount(s)) return -4;
        for (p = 0; p < s->nparts; p++) {
            const uint32_t n = s->part[p].count;
            if (n == 0 || n > s->nsamples || n != turokVoicePartExpected(s, p)) return -4;
            bytes += (uint64_t)turokVoiceFrames(n) * TUROK_VOICE_FRAME_BYTES;
        }
        if (bytes != s->dataBytes || s->dataOffset < end || (uint64_t)s->dataOffset + bytes > size) return -4;
        end = (uint64_t)s->dataOffset + bytes;
        if (end > 0xFFFFFFFFu) return -4;           /* turokVoicePackPart sums part offsets in uint32 */
        for (p = 0; p < bytes; p += TUROK_VOICE_FRAME_BYTES)
            if (b[s->dataOffset + p] >> 4 >= 8) return -4;   /* predictor index past coefs[] */
        total += s->nsamples;
    }
    if (total != h[4]) return -4;
    return 0;
}

/* Binary search by identity; NULL when the pack lacks the wave. */
static inline const TurokVoiceSample *turokVoicePackFind(const TurokVoicePack *pack, uint32_t bank,
        uint32_t tblOffset, uint32_t nsamples, uint32_t loopStart, uint32_t loopEnd, uint32_t loopCount)
{
    uint32_t lo = 0, hi = pack->count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        const int c = turokVoiceKeyCompare(&pack->index[mid], bank, tblOffset, nsamples, loopStart, loopEnd, loopCount);
        if (!c) return &pack->index[mid];
        if (c < 0) lo = mid + 1; else hi = mid;
    }
    return NULL;
}

/* Part `i` (0 <= i < s->nparts) of `s`. */
static inline TurokVoicePart turokVoicePackPart(const TurokVoicePack *pack, const TurokVoiceSample *s, uint32_t i)
{
    TurokVoicePart out;
    uint32_t p, off = s->dataOffset;
    for (p = 0; p < i; p++) off += turokVoiceFrames(s->part[p].count) * TUROK_VOICE_FRAME_BYTES;
    turokVoicePartLayout(s, i, &out.kind, &out.firstSample);
    out.count      = s->part[i].count;
    out.frameBytes = turokVoiceFrames(out.count) * TUROK_VOICE_FRAME_BYTES;
    out.frames     = pack->image + off;
    out.hist1      = s->part[i].hist1;
    out.hist2      = s->part[i].hist2;
    return out;
}

/* The DSP-ADPCM decoder, as the hardware does it (and as the PC software voice must): decode `count`
 * samples of `frames` from the context (h1, h2); returns the end context in *h1, *h2.
 * The sum is formed in 64 bits: any int16 coefficients and history fit (|sum| < 2^32), so no pack, however
 * odd its coefficients, makes it overflow; for in-range sums the result is the 32-bit one. The predictor
 * is masked to the 8 pairs coefs[] holds (turokVoicePackOpen rejects a frame that names another). */
static inline void turokVoiceDecode(const uint8_t *frames, uint32_t count, const int16_t coefs[16],
                                    int16_t *out, int16_t *h1, int16_t *h2)
{
    int a = *h1, b = *h2;
    uint32_t done = 0, f, s;
    for (f = 0; done < count; f++) {
        const uint8_t *fr = frames + (size_t)f * TUROK_VOICE_FRAME_BYTES;
        const int pred = (fr[0] >> 4) & 7, shift = fr[0] & 0xF;
        for (s = 0; s < TUROK_VOICE_FRAME_SAMPLES && done < count; s++) {
            int nib = (s & 1) ? (fr[1 + s / 2] & 0xF) : (fr[1 + s / 2] >> 4);
            int64_t v;
            if (nib >= 8) nib -= 16;
            v = (int64_t)nib * (1 << shift) * 2048 + (int64_t)coefs[2 * pred] * a + (int64_t)coefs[2 * pred + 1] * b;
            v = (v + 1024) >> 11;
            v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
            b = a; a = (int)v; out[done++] = (int16_t)v;
        }
    }
    *h1 = (int16_t)a; *h2 = (int16_t)b;
}

#endif /* TUROK_VOICEPACK_H */
