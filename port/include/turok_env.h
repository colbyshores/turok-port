/* turok_env.h -- the environment switches the port reads, behind one table.
 *
 * The table is read once, on the first turokEnv() call. turokEnv() returns the variable's value or
 * NULL when it is unset; an empty value is returned as "". On 3DS no variable is ever set, so every
 * lookup returns NULL. */
#ifndef TUROK_ENV_H
#define TUROK_ENV_H

typedef enum TurokEnvId {
    TENV_TEX_CENSUS,            /* TUROK_TEX_CENSUS: log every texture create with a content sum */
    TENV_NATIVE_MESHLOG,        /* TUROK_NATIVE_MESHLOG: mesh indices to log per draw ("-1" = all) */
    TENV_NATIVE_MESHLOG_FRAME,  /* TUROK_NATIVE_MESHLOG_FRAME: restrict MESHLOG to one native frame */
    TENV_NATIVE_IDBUF,          /* TUROK_NATIVE_IDBUF: paint each native draw with its mesh handle */
    TENV_NATIVE_WATCH,          /* TUROK_NATIVE_WATCH: "x,y" pixel to trace */
    TENV_NATIVE_WATCH_FRAME,    /* TUROK_NATIVE_WATCH_FRAME: frame the watch fires on */
    TENV_NATIVE_WATCH_SIZE,     /* TUROK_NATIVE_WATCH_SIZE: "WxH" capture size of the watch */
    TENV_NATIVE_WATCH_ALL,      /* TUROK_NATIVE_WATCH_ALL: cover-probe every mesh */
    TENV_NATIVE_SKIPMESH,       /* TUROK_NATIVE_SKIPMESH: mesh handles to skip */
    TENV_NATIVE_ONLYMESH,       /* TUROK_NATIVE_ONLYMESH: draw only these mesh handles */
    TENV_NATIVE_DYNLOG,         /* TUROK_NATIVE_DYNLOG: log dynamic draws */
    TENV_NATIVE_DYNFRAME,       /* TUROK_NATIVE_DYNFRAME: "N" or "N-": frame gate of DYNLOG */
    TENV_KILLALL,               /* TUROK_KILLALL: kill every active enemy from frame 100 */
    TENV_REGENLOG,              /* TUROK_REGENLOG: log the TUROK_KILLALL kills */
    TENV_REGENSTATE,            /* TUROK_REGENSTATE: trace a regenerated enemy's combat state */
    TENV_FORCERUN,              /* TUROK_FORCERUN: force the run/walk overlay on */
    TENV_AUDIO_LOCKSTEP,        /* TUROK_AUDIO_LOCKSTEP: PC: N synth frames per presented frame, no audio thread */
    TENV_VOICESTATS,            /* TUROK_VOICESTATS: report voice-engine statistics at exit */
    TENV_VOICE_SOFT,            /* TUROK_VOICE_SOFT: test hook, "auxonly" or "drymute" (soft voice engine) */
    TENV_VOICEPACK,             /* TUROK_VOICEPACK: path of the voice pack (PC; 3DS uses romfs/sdmc) */
    TENV_WAVEDUMP,              /* TUROK_WAVEDUMP: directory to dump decoded voice waves into */
    TENV_DRAWSTATS,             /* TUROK_DRAWSTATS: one [drawstats] line per replayed frame */
    TENV_STAGEHASH,             /* TUROK_STAGEHASH: one [stagehash] line per replayed frame (host) */
    TENV_CAPONCE_CHECK,         /* TUROK_CAPONCE_CHECK: self-check of the cached light publish and MP */
    TENV_RETAIN_CHECK,          /* TUROK_RETAIN_CHECK: 1 = WORLD-RETAIN replay-vs-slow-path check, 2 = counters (host) */
    TENV_SECT_CHECK,            /* TUROK_SECT_CHECK: 1 = SECTION-FAST replay-vs-slow-path check, 2 = counters (host) */
    TENV_NATIVE_RANGE,          /* TUROK_NATIVE_RANGE: "a,b" replays only staged records [a,b) */
    TENV_SELFTEST,              /* TUROK_SELFTEST: comma list of renderer self-tests to run: clip,frame,owner */
    TENV_MEMW,                  /* TUROK_MEMW: N = a [memw] residency line every N frames, plus [memlvl] (host) */
    TENV_P1VERIFY,              /* TUROK_P1VERIFY: re-run the in-stage cull test and report any disagreement
                                 * with the hoisted one (item 1, docs/merge-evidence/p1-hoisted-cull.md) */
    TENV_COUNT
} TurokEnvId;

const char *turokEnv(TurokEnvId id);

/* 1 when `name` is one of the comma-separated words of the variable's value, else 0. */
int turokEnvHasWord(TurokEnvId id, const char *name);

#endif
