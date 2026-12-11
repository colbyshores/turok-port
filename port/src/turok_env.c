/* turok_env.c -- the table of environment switches (see turok_env.h). The 3DS has no
 * environment, so there turokEnv() is a stub that always returns NULL. */
#include "turok_env.h"

#if !defined(PLATFORM_3DS)

#include <stdlib.h>
#include <string.h>

static const char *const s_names[TENV_COUNT] = {
    [TENV_TEX_CENSUS]           = "TUROK_TEX_CENSUS",
    [TENV_NATIVE_MESHLOG]       = "TUROK_NATIVE_MESHLOG",
    [TENV_NATIVE_MESHLOG_FRAME] = "TUROK_NATIVE_MESHLOG_FRAME",
    [TENV_NATIVE_IDBUF]         = "TUROK_NATIVE_IDBUF",
    [TENV_NATIVE_WATCH]         = "TUROK_NATIVE_WATCH",
    [TENV_NATIVE_WATCH_FRAME]   = "TUROK_NATIVE_WATCH_FRAME",
    [TENV_NATIVE_WATCH_SIZE]    = "TUROK_NATIVE_WATCH_SIZE",
    [TENV_NATIVE_WATCH_ALL]     = "TUROK_NATIVE_WATCH_ALL",
    [TENV_NATIVE_SKIPMESH]      = "TUROK_NATIVE_SKIPMESH",
    [TENV_NATIVE_ONLYMESH]      = "TUROK_NATIVE_ONLYMESH",
    [TENV_NATIVE_DYNLOG]        = "TUROK_NATIVE_DYNLOG",
    [TENV_NATIVE_DYNFRAME]      = "TUROK_NATIVE_DYNFRAME",
    [TENV_KILLALL]              = "TUROK_KILLALL",
    [TENV_REGENLOG]             = "TUROK_REGENLOG",
    [TENV_REGENSTATE]           = "TUROK_REGENSTATE",
    [TENV_FORCERUN]             = "TUROK_FORCERUN",
    [TENV_AUDIO_LOCKSTEP]     = "TUROK_AUDIO_LOCKSTEP",
    [TENV_VOICESTATS]         = "TUROK_VOICESTATS",
    [TENV_VOICE_SOFT]         = "TUROK_VOICE_SOFT",
    [TENV_VOICEPACK]          = "TUROK_VOICEPACK",
    [TENV_WAVEDUMP]           = "TUROK_WAVEDUMP",
    [TENV_DRAWSTATS]          = "TUROK_DRAWSTATS",
    [TENV_STAGEHASH]          = "TUROK_STAGEHASH",
    [TENV_CAPONCE_CHECK]      = "TUROK_CAPONCE_CHECK",
    [TENV_RETAIN_CHECK]       = "TUROK_RETAIN_CHECK",
    [TENV_SECT_CHECK]         = "TUROK_SECT_CHECK",
    [TENV_NATIVE_RANGE]       = "TUROK_NATIVE_RANGE",
    [TENV_SELFTEST]           = "TUROK_SELFTEST",
    [TENV_MEMW]               = "TUROK_MEMW",
    [TENV_P1VERIFY]           = "TUROK_P1VERIFY",
};

static const char *s_value[TENV_COUNT];
static int s_loaded;

const char *turokEnv(TurokEnvId id)
{
    if (!s_loaded) {
        for (int i = 0; i < TENV_COUNT; i++) s_value[i] = getenv(s_names[i]);
        s_loaded = 1;
    }
    return ((unsigned) id < TENV_COUNT) ? s_value[id] : NULL;
}

int turokEnvHasWord(TurokEnvId id, const char *name)
{
    const char *p = turokEnv(id);
    size_t n = strlen(name);
    while (p && *p) {
        const char *e = strchr(p, ',');
        size_t len = e ? (size_t) (e - p) : strlen(p);
        if (len == n && strncmp(p, name, n) == 0) return 1;
        p = e ? e + 1 : NULL;
    }
    return 0;
}

#else
/* No environment on the 3DS: every switch reads as unset, with no libc getenv walk. */
const char *turokEnv(TurokEnvId id)
{
    (void) id;
    return (const char *) 0;
}

int turokEnvHasWord(TurokEnvId id, const char *name)
{
    (void) id; (void) name;
    return 0;
}
#endif
