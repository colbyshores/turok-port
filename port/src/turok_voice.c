/*
 * turok_voice.c - the mode switch and pack access behind the voice interface (turok_voice.h).
 *
 * `audio_voices 1` makes the synthesizer play its voices from the shared DSP-ADPCM pack through a
 * voice backend instead of the software Acmd mixer. This file owns the pack (loaded once, kept for
 * the run) and finds the pack sample for a wave of the game's sound banks.
 */
#include "turok_voice.h"
#include "turok_voicepack.h"

#ifdef TUROK_VOICES

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <limits.h>
#include "turok_audiodiag.h"

extern int g_cfg_audio_voices;

int g_turokVoiceActive = 0;

static TurokVoicePack s_pack;
static long           s_unresolved;     /* starts whose wave the pack lacks (played silent) */

/* The pack file: TUROK_VOICEPACK, else voices.pak beside the executable. */
static int packPath(char *out, size_t cap)
{
    const char *e = getenv("TUROK_VOICEPACK");
    char exe[PATH_MAX];
    ssize_t n;
    char *slash;

    if (e && *e) { snprintf(out, cap, "%s", e); return 1; }
    n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n <= 0) return 0;
    exe[n] = 0;
    slash = strrchr(exe, '/');
    if (!slash) return 0;
    *slash = 0;
    snprintf(out, cap, "%s/voices.pak", exe);
    return 1;
}

static void *readFile(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    void *buf = NULL;
    long len;

    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) == 0 && (len = ftell(f)) > 0 && fseek(f, 0, SEEK_SET) == 0 &&
        (buf = malloc((size_t)len)) != NULL) {
        if (fread(buf, 1, (size_t)len, f) == (size_t)len) *size = (size_t)len;
        else { free(buf); buf = NULL; }
    }
    fclose(f);
    return buf;
}

void turokVoiceSetup(int outputRate)
{
    char path[PATH_MAX + 16];
    void *image;
    size_t size = 0;
    int rc;

    if (!g_cfg_audio_voices || g_turokVoiceActive) return;
    if (!packPath(path, sizeof path) || !(image = readFile(path, &size))) {
        fprintf(stderr, "[voice] audio_voices 1 but no voice pack (TUROK_VOICEPACK or voices.pak beside the binary); using the software mixer\n");
        return;
    }
    if ((rc = turokVoicePackOpen(&s_pack, image, size)) != 0) {
        fprintf(stderr, "[voice] %s: malformed voice pack (%d); using the software mixer\n", path, rc);
        free(image);
        return;
    }
    if (turokVoiceInit(&s_pack, outputRate) != 0) {
        fprintf(stderr, "[voice] backend init failed; using the software mixer\n");
        free(image);
        return;
    }
    g_turokVoiceActive = 1;
    fprintf(stderr, "[voice] %u samples from %s; the synthesizer drives voices through the software backend\n",
            s_pack.count, path);
}

const TurokVoiceSample *turokVoiceResolve(const struct ALWaveTable_s *wave)
{
    TurokWaveInfo w;
    const TurokVoiceSample *s = NULL;

    memset(&w, 0, sizeof w);
    if (turokAudioWaveInfo(wave, &w))
        s = turokVoicePackFind(&s_pack, (uint32_t)w.bank, w.tblOffset, w.nsamples, w.loopStart, w.loopEnd, w.loopCount);
    if (!s && s_unresolved++ < 8)
        fprintf(stderr, "[voice] wave not in the voice pack (bank %d offset 0x%x, %u samples): silent\n",
                w.bank, w.tblOffset, w.nsamples);
    return s;
}

#else  /* no voice backend in this build: the mode can never switch on */

int g_turokVoiceActive = 0;
void turokVoiceSetup(int outputRate) { (void)outputRate; }
void turokVoiceFrame(int nSamples) { (void)nSamples; }   /* never called: g_turokVoiceActive stays 0 */

#endif
