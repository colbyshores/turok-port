/* turok_env.c -- the table of environment switches (see turok_env.h). Host only: the 3DS has no
 * environment, so the translation unit is empty there and nothing references turokEnv(). */
#include "turok_env.h"

#if !defined(PLATFORM_3DS)

#include <stdlib.h>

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

#else
typedef int turok_env_empty_unit;   /* ISO C forbids an empty translation unit */
#endif
