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
#include "turok_audiodiag.h"

#ifdef PLATFORM_3DS
extern void plat3dsLogv(const char *, ...);
extern const char *turokRomPath(void);          /* mounts romfs: as a side effect */
extern void *linearAlloc(size_t size);          /* the pack must be DSP-visible (linear) memory */
extern void  linearFree(void *p);
#define VLOG(...) plat3dsLogv(__VA_ARGS__)
#else
#include <unistd.h>
#include <limits.h>
#include "turok_env.h"
#define VLOG(...) (fprintf(stderr, __VA_ARGS__), fputc('\n', stderr))
#endif

extern int g_cfg_audio_voices;

int g_turokVoiceActive = 0;

static TurokVoicePack s_pack;
/* Starts whose wave the pack lacks (played silent). turokVoiceResolve runs where the synth runs (the
 * audio thread on the 3DS, where SD I/O must never happen), so it only records the first few;
 * turokVoiceReport() writes them from the main thread. One writer (the synth, under its lock), one reader. */
#define VMISS_LOG 8
static struct { int bank; unsigned tblOffset, nsamples; } s_miss[VMISS_LOG];
static volatile long  s_missN;          /* misses so far; the first VMISS_LOG are in s_miss[] */
static long           s_missReported;   /* main thread: entries of s_miss[] already written */

#ifdef PLATFORM_3DS
/* The pack ships in the RomFS; a dev .3dsx (no RomFS) reads it from the SD card. */
static const char *const k_packPaths[] = { "romfs:/voices.pak", "sdmc:/3ds/turok/voices.pak" };

static void *packAlloc(size_t n) { return linearAlloc(n); }
static void  packFree(void *p) { linearFree(p); }
#else
/* The pack file: TUROK_VOICEPACK, else voices.pak beside the executable. */
static int packPath(char *out, size_t cap)
{
    const char *e = turokEnv(TENV_VOICEPACK);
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

static void *packAlloc(size_t n) { return malloc(n); }
static void  packFree(void *p) { free(p); }
#endif

static void *readFile(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    void *buf = NULL;
    long len;

    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) == 0 && (len = ftell(f)) > 0 && fseek(f, 0, SEEK_SET) == 0 &&
        (buf = packAlloc((size_t)len)) != NULL) {
        if (fread(buf, 1, (size_t)len, f) == (size_t)len) *size = (size_t)len;
        else { packFree(buf); buf = NULL; }
    }
    fclose(f);
    return buf;
}

/* Find and read the pack; returns its image (and the path it came from), or NULL. */
static void *loadPack(char *path, size_t cap, size_t *size)
{
    void *image = NULL;
#ifdef PLATFORM_3DS
    size_t i;

    (void)turokRomPath();       /* mount the RomFS before trying it */
    for (i = 0; i < sizeof k_packPaths / sizeof k_packPaths[0] && !image; i++) {
        snprintf(path, cap, "%s", k_packPaths[i]);
        image = readFile(path, size);
    }
#else
    if (packPath(path, cap)) image = readFile(path, size);
#endif
    return image;
}

/* Runs on the game's main thread (initAudio), before the audio thread may drive the synth. */
void turokVoiceSetup(int outputRate)
{
    char path[512];
    void *image;
    size_t size = 0;
    int rc;

    if (!g_cfg_audio_voices || g_turokVoiceActive) return;
    if (!(image = loadPack(path, sizeof path, &size))) {
        VLOG("[voice] audio_voices 1 but no voice pack (voices.pak); using the software mixer");
        return;
    }
    if ((rc = turokVoicePackOpen(&s_pack, image, size)) != 0) {
        VLOG("[voice] %s: malformed voice pack (%d); using the software mixer", path, rc);
        packFree(image);
        return;
    }
    if (turokVoiceInit(&s_pack, outputRate) != 0) {
        VLOG("[voice] backend init failed; using the software mixer");
        packFree(image);
        return;
    }
    g_turokVoiceActive = 1;
    VLOG("[voice] %u samples (%u KB) from %s; the synthesizer drives voices through the %s backend",
         s_pack.count, (unsigned)(size / 1024), path,
#ifdef PLATFORM_3DS
         "ndsp"
#else
         "software"
#endif
         );
}

const TurokVoiceSample *turokVoiceResolve(const struct ALWaveTable_s *wave)
{
    TurokWaveInfo w;
    const TurokVoiceSample *s = NULL;

    memset(&w, 0, sizeof w);
    if (turokAudioWaveInfo(wave, &w))
        s = turokVoicePackFind(&s_pack, (uint32_t)w.bank, w.tblOffset, w.nsamples, w.loopStart, w.loopEnd, w.loopCount);
    if (!s) {
        const long n = s_missN;
        if (n < VMISS_LOG) {
            s_miss[n].bank = w.bank; s_miss[n].tblOffset = w.tblOffset; s_miss[n].nsamples = w.nsamples;
            __sync_synchronize();               /* the entry before the count that publishes it */
        }
        s_missN = n + 1;
    }
    return s;
}

/* Main thread (once per present): write the misses the synth recorded since the last call. */
void turokVoiceReport(void)
{
    const long n = s_missN;
    __sync_synchronize();
    while (s_missReported < n && s_missReported < VMISS_LOG) {
        const long i = s_missReported++;
        VLOG("[voice] wave not in the voice pack (bank %d offset 0x%x, %u samples): silent%s",
             s_miss[i].bank, s_miss[i].tblOffset, s_miss[i].nsamples,
             i == VMISS_LOG - 1 ? " (later misses are not logged)" : "");
    }
}

#endif /* TUROK_VOICES */
