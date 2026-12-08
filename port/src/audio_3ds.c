/*
 * audio_3ds.c — Turok 3DS audio OUTPUT sink (ndsp) + the dedicated audio thread.
 *
 * The 3DS sibling of the PC port/src/audio.c: same port/include/audio.h contract, same
 * stash(audioSetNextBuffer)+push(audioEndFrame) sink model, same thread loop driving the real
 * synth (turokAudioManagerFrame) under a recursive synthLock. Only the device (ndsp instead of
 * SDL) and the threading primitive (libctru threadCreate/RecursiveLock instead of pthread) differ.
 *
 * Output rate = 22050 Hz = the retail ROM banks' stored sample rate (the synth plays ratio=1.0
 * native, so the device rate MUST equal the bank's stored rate; see CLAUDE.md). ndsp wave buffers
 * live in linear memory (DSP DMA). If ndspInit fails (no dspfirm dumped) the game still boots,
 * silent.
 */
#ifdef PLATFORM_3DS
#include <3ds.h>
#include <string.h>
#include <PR/ultratypes.h>
#include "audio.h"
#include "turok_audiojob.h"   /* exp/synth-core1: BUILD/MIX split */
#include "turok_voice.h"      /* AUDIO-HW: hardware voices; the report reads their window */

#define OUTPUT_RATE_HZ     22050.0f
/* 8 buffers * the 368-sample (NUM_FIELDS=1) Turok synth frame = ~134ms of ring at 22050 Hz. PD ships 4,
 * but its audio thread isn't competing on a borrowed OG-3DS core (APT 30%); the extra slack keeps the DSP
 * fed across a heavy game frame / scheduling jitter so it doesn't underrun -> click. ringHasFree() paces
 * production to the drain regardless, so more buffers cost only latency, not CPU. */
#define NUM_WAVE_BUFFERS   8
#define WAVE_BUFFER_BYTES  (4 * 1024)         /* one synth frame is 1472 B (368 stereo S16) — 4 KB is plenty */
#define AUDIO_QUEUE_LIMIT  4096               /* secondary cap; ringHasFree() is the real back-pressure */
/* Hardware voices (audio_voices 1): the stream carries only the reverb return, but the DSP plays the dry voices
 * the moment the control pass commits them, so the stream's queue is also how far the reverb lags the dry sound.
 * Keep it to 3 synth frames (~50 ms); the audio thread is cheap now, so it needs no deeper slack. */
#define VOICE_RING_SAMPLES (3 * 368)

extern int  turok_audio_ready;                /* set at end of initAudio — gate before the synth exists */
extern void turokAudioManagerFrame(void);     /* audiomgr.c — synth one frame -> audioSetNextBuffer */

static int          sReady    = 0;            /* ndsp opened OK */
static ndspWaveBuf  sWaveBufs[NUM_WAVE_BUFFERS];
static int          sCurBuf   = 0;

/* stash set by audioSetNextBuffer, pushed by audioEndFrame (the PD/PC model). */
static const s16   *sNext     = 0;
static u32          sNextBytes = 0;

/* --- sink ----------------------------------------------------------------- */

s32 audioGetBytesBuffered(void)
{
    s32 total = 0;
    int i;
    if (!sReady) return 0;
    for (i = 0; i < NUM_WAVE_BUFFERS; i++)
        if (sWaveBufs[i].status == NDSP_WBUF_QUEUED || sWaveBufs[i].status == NDSP_WBUF_PLAYING)
            total += (s32)sWaveBufs[i].nsamples * 4;   /* stereo S16 = 4 bytes/sample */
    return total;
}

s32 audioGetSamplesBuffered(void) { return audioGetBytesBuffered() / 4; }

/* ndsp is open (the voice backend plays on ndsp channels 1..23, beside this file's stream on channel 0) */
int audio3dsNdspReady(void) { return sReady; }

s32 audioInit(void)
{
    int i;
    float mix[12];
    /* ★ AUDIO WORKS (2026-06-26): SFX + music play on the dedicated core-1 thread once the retail banks load
     * (the turokRomPath fix — getenv("TUROK_ROM") was NULL on 3DS so both banks were NULL). Still cfg-gated
     * because ndspInit() BLOCKS instead of erroring when the DSP firmware (dspfirm.cdc) isn't present (the
     * `!= 0` guard only catches a clean failure, which needs real HW / a firmware-equipped emulator). With
     * dspfirm present (real 3DS, or Mandarine + LLE DSP) `audio_3ds 1` gives working audio. */
    { extern int g_cfg_audio_3ds; if (!g_cfg_audio_3ds) return 0; }
    if (ndspInit() != 0) {                      /* no dspfirm.cdc -> run silent, still boot */
        { extern void plat3dsLogv(const char*, ...); plat3dsLogv("[AUD] ndspInit FAILED -> silent"); }
        return 0;
    }

    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspChnReset(0);
    ndspChnSetInterp(0, NDSP_INTERP_LINEAR);
    ndspChnSetRate(0, OUTPUT_RATE_HZ);
    ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
    memset(mix, 0, sizeof(mix));
    mix[0] = mix[1] = 1.0f;
    ndspChnSetMix(0, mix);

    memset(sWaveBufs, 0, sizeof(sWaveBufs));
    for (i = 0; i < NUM_WAVE_BUFFERS; i++) {
        sWaveBufs[i].data_vaddr = linearAlloc(WAVE_BUFFER_BYTES);
        sWaveBufs[i].status     = NDSP_WBUF_DONE;
    }
    sReady = 1;
    { extern void plat3dsLogv(const char*, ...); plat3dsLogv("[AUD] ndspInit OK, sReady=1, rate=%d", (int)OUTPUT_RATE_HZ); }
    return 0;
}

/* Stash the just-synthesized frame; audioEndFrame pushes it. (turokAudioManagerFrame, run on the
 * audio thread, calls this via osAiSetNextBuffer.) */
void audioSetNextBuffer(const s16 *buf, u32 len)
{
    sNext      = buf;
    sNextBytes = len;
}

/* Push the stashed frame into a free ndsp wave buffer. */
void audioEndFrame(void)
{
    ndspWaveBuf *wb;
    u32 n;
    if (!sReady || !sNext || sNextBytes == 0) { sNext = 0; sNextBytes = 0; return; }

    wb = &sWaveBufs[sCurBuf];
    if (wb->status == NDSP_WBUF_QUEUED || wb->status == NDSP_WBUF_PLAYING) {
        sNext = 0; sNextBytes = 0; return;     /* ring saturated — drop (back-pressure) */
    }
    n = sNextBytes;
    if (n > WAVE_BUFFER_BYTES) n = WAVE_BUFFER_BYTES;
    memcpy(wb->data_vaddr, sNext, n);
    DSP_FlushDataCache(wb->data_vaddr, n);
    wb->nsamples = n / 4;
    ndspChnWaveBufAdd(0, wb);
    sCurBuf = (sCurBuf + 1) % NUM_WAVE_BUFFERS;
    sNext = 0; sNextBytes = 0;
}

void audioClose(void)
{
    int i;
    if (!sReady) return;
    ndspChnWaveBufClear(0);
    for (i = 0; i < NUM_WAVE_BUFFERS; i++)
        if (sWaveBufs[i].data_vaddr) { linearFree((void*)sWaveBufs[i].data_vaddr); sWaveBufs[i].data_vaddr = 0; }
    ndspExit();
    sReady = 0;
}

/* --- dedicated audio thread ----------------------------------------------- */

static RecursiveLock sSynthLock;
static volatile int  sActive = 0;
static volatile int  sQuit   = 0;
static Thread        sThread;

/* exp/synth-core1 instrument: what the synth costs and what it costs the game.
 * Ticks are svcGetSystemTick (SYSCLOCK_ARM11). Written by one thread each (game: wait*,
 * audio: the rest); the audio thread reads the game's counters for the report - a torn read
 * skews one 5 s window's line, nothing else. */
static struct {
    u64 t0;                                   /* window start */
    u32 frames, starve;                       /* frames synthesized; wakes that found the DSP ring EMPTY */
    u64 build, mix, buildMax, mixMax, holdMax;
    u64 wait, waitMax; u32 waitN;             /* game thread: time blocked in audioSynthLock */
    u64 awaitMax;                             /* audio thread: time blocked acquiring the lock for BUILD */
    u64 gapMax;                               /* longest time between refill-loop passes, beyond the 2 ms sleep */
    u64 logLast;                              /* how long the PREVIOUS report's SD write took (this thread) */
} sAst;
static int sCore = -1;                        /* the core the audio thread actually runs on */
/* FPSCR of the audio thread, read once at entry. The MIX is integer-only, but BUILD (libaudio's
 * envelope/pitch math, env.c) uses floats on this thread, so flush-to-zero (bit 24) and default-NaN
 * (bit 25) must be on here - the T2K ARM11 contract's R1. libctru's thread entry sets both; this
 * verifies the linked version actually does instead of assuming it. */
static u32 sFpscr;
/* The report is FORMATTED on the audio thread and WRITTEN by the main thread (audioFlushReport, once
 * per present): measured on the Old 3DS, the boot.log SD write took 15-266 ms and the audio thread's
 * longest stall tracked it (152->158, 244->252, 266->274 ms) - the instrument itself drained the DSP
 * ring. A one-slot mailbox: the audio thread drops a line if the previous one was not taken yet. */
static char sRep[3][320];
static volatile int sRepReady[3];
static int sMixUnlocked = 0;                  /* cfg synth_unlock_mix, latched at thread start */
static int sProf = 0;                         /* cfg audio_prof: per-opcode mix profile in the [audio] line */
extern void turokAudioMixerProfile(int on);
extern void turokAudioMixerProfileTake(unsigned long long t[16], unsigned n[16]);

/* Main thread, once per present (os_shim.c): write any report the audio thread left. */
void audioFlushReport(void)
{
    extern void plat3dsLogv(const char*, ...);
    int k;
    for (k = 0; k < 3; k++)
        if (sRepReady[k]) { __sync_synchronize(); plat3dsLogv("%s", sRep[k]); sRepReady[k] = 0; }
}

void audioSynthLock(void)
{
    if (!sActive) return;
    if (RecursiveLock_TryLock(&sSynthLock)) {   /* contended: time the wait */
        u64 t0 = svcGetSystemTick(), dt;
        RecursiveLock_Lock(&sSynthLock);
        dt = svcGetSystemTick() - t0;
        sAst.wait += dt; sAst.waitN++;
        if (dt > sAst.waitMax) sAst.waitMax = dt;
    }
}
void audioSynthUnlock(void)  { if (sActive) RecursiveLock_Unlock(&sSynthLock); }
int  audioThreadActive(void) { return sActive; }

/* The single seam: silence until the synth/banks exist, then the real synth. */
static void audio_synth_frame(void)
{
    if (turok_audio_ready) { turokAudioManagerFrame(); return; }  /* -> audioSetNextBuffer */
    /* not ready: emit nothing (the thread loop's audioEndFrame is a no-op with no stash). */
}

/* True iff the buffer audioEndFrame would next fill (sCurBuf) is free — i.e. the DSP is NOT still
 * reading it. Gate the producer on THIS, exactly like perfect_dark's ringHasFree() and sm64-port's
 * audio_3ds_next_buffer_is_ready(): never synthesize a frame we'd have to DROP.
 *
 * ★ THE STATIC/CHOP BUG (2026-06-26): the old loop gated only on audioGetSamplesBuffered() <
 * AUDIO_QUEUE_LIMIT (2048). But the ndsp ring is just NUM_WAVE_BUFFERS (4) buffers and each Turok synth
 * frame is only frameSize=368 samples (NUM_FIELDS=1), so the ring holds at most 4*368 = 1472 samples —
 * which can NEVER reach 2048. So the gate was always open: the loop produced up to AUDIO_REFILL_GUARD (8)
 * frames per 2ms wake, but only <=4 fit the ring and audioEndFrame SILENTLY DROPPED the rest. The synth
 * timeline raced ~8x ahead of the DSP while ~half its output was discarded -> the DSP got a sparse,
 * discontinuous subset = "cut off on every buffer" + static. The ring (4 buffers) IS the back-pressure;
 * ringHasFree() makes us produce exactly at the DSP drain rate, dropping nothing. */
static int ringHasFree(void)
{
    if (!sReady) return 0;
    if (g_turokVoiceActive && audioGetSamplesBuffered() >= VOICE_RING_SAMPLES) return 0;
    return sWaveBufs[sCurBuf].status == NDSP_WBUF_DONE ||
           sWaveBufs[sCurBuf].status == NDSP_WBUF_FREE;
}

/* FREEZE WATCHDOG (runs on this independent ndsp thread, so a main-thread spin/GPU-wedge can't stop it).
 * The main loop bumps g_turok_hb once per present (os_shim.c) and sets g_turok_phase at each per-frame
 * stage. If the heartbeat stops advancing for ~3s the main thread is hung; log the last phase (gfx_run /
 * present / game) + frame so the next freeze's boot.log NAMES the stuck subsystem. Gated on `debug 1` (via
 * plat3dsBootLog) so a clean play build is silent; logs ONCE per stall. */
static void audioWatchdogTick(void)
{
    extern volatile const char *g_turok_phase;
    extern volatile unsigned    g_turok_hb;
    extern void plat3dsLogv(const char*, ...);
    static unsigned lastHb = 0xFFFFFFFFu;
    static u64      lastChangeTick = 0;
    static int      fired = 0;
    u64 now = svcGetSystemTick();
    unsigned hb = g_turok_hb;
    if (hb != lastHb) { lastHb = hb; lastChangeTick = now; fired = 0; return; }
    if (lastChangeTick == 0) { lastChangeTick = now; return; }
    /* SYSCLOCK_ARM11 ticks ~268MHz; ~3s threshold. Only arm once frames have started (hb advanced). */
    if (!fired && lastHb != 0xFFFFFFFFu && (now - lastChangeTick) > (u64)SYSCLOCK_ARM11 * 3ULL) {
        plat3dsLogv("WATCHDOG STALL: main thread hung in phase=%s after frame hb=%u (~3s no progress)",
                    g_turok_phase ? g_turok_phase : "?", hb);
        { extern void plat3dsBootLogCommit(void); plat3dsBootLogCommit(); }
        fired = 1;
    }
#ifdef TUROK_HW_HARNESS
    /* P0.2 phase histogram (exp/game-split): sample the main-thread phase every
     * audio tick (~2ms) and report the distribution every ~30s. Splits the
     * game bucket (present->task) into sim ("game") vs staging ("stage",
     * DrawPart subtrees) vs the rest — the interleave the tick brackets
     * cannot separate. Volume: ~3 lines per 90s run. */
    {   static unsigned long n_game, n_stage, n_gfx, n_done, n_present, n_other, n_tot;
        static u64 rep0 = 0; static unsigned hb0 = 0;
        const char *ph = g_turok_phase ? g_turok_phase : "?";
        if (ph[0] == 'g' && ph[1] == 'a') n_game++;
        else if (ph[0] == 's' && ph[1] == 't') n_stage++;
        else if (ph[0] == 'g' && ph[1] == 'f' && ph[4] == 'r') n_gfx++;
        else if (ph[0] == 'g' && ph[1] == 'f') n_done++;
        else if (ph[0] == 'p') n_present++;
        else n_other++;
        /* NOTE: this "2ms" tick actually runs a full synth mix per iteration, so
         * ticks land far slower than 2ms on Old 3DS — the report carries its own
         * wall clock (repMs) and present count, which prices the synth itself. */
        if (++n_tot >= 1500) {
            char b[192]; u64 dt = rep0 ? now - rep0 : 0;
            snprintf(b, sizeof b, "[hwphase] ticks=%lu repMs=%llu hb=%u->%u game=%lu stage=%lu gfx=%lu done=%lu present=%lu other=%lu",
                     n_tot, (unsigned long long)(dt / (SYSCLOCK_ARM11 / 1000ULL)), hb0, hb,
                     n_game, n_stage, n_gfx, n_done, n_present, n_other);
            plat3dsLogv("%s", b);
            n_game = n_stage = n_gfx = n_done = n_present = n_other = n_tot = 0;
            rep0 = now; hb0 = hb;
        }
    }
#endif
}

static void audioThreadMain(void *arg)
{
    (void)arg;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(sFpscr));
    while (!sQuit) {
        int n = 0;
        /* Refill every free buffer (paced by the DSP drain), capped at the ring size so one wake can't
         * spin. ringHasFree() is the real back-pressure — never synth a frame the ring can't hold. */
        if (sCore < 0) sCore = svcGetProcessorID();
        while (ringHasFree() && audioGetSamplesBuffered() < AUDIO_QUEUE_LIMIT && n++ < NUM_WAVE_BUFFERS) {
            u64 a, b, c, l0 = svcGetSystemTick();
            RecursiveLock_Lock(&sSynthLock);
            a = svcGetSystemTick();
            if (a - l0 > sAst.awaitMax) sAst.awaitMax = a - l0;
            if (turok_audio_ready) {
                TurokAudioJob job;
                turokAudioManagerBuild(&job);       /* CPU half: game-shared state, needs the lock */
                b = svcGetSystemTick();
                if (sMixUnlocked) RecursiveLock_Unlock(&sSynthLock);
                turokAudioManagerMix(&job);         /* RSP half (-> audioSetNextBuffer) */
                c = svcGetSystemTick();
                /* starve = the DSP had ALREADY drained the ring when this frame arrived (an audible gap).
                 * Checked at the push, not at the wake: under the core-1 time limit the thread is
                 * descheduled INSIDE this loop, so a wake-time check missed drains it later refilled. */
                if (sAst.frames && audioGetSamplesBuffered() == 0) sAst.starve++;
                audioEndFrame();                    /* -> ndsp ring (audio-thread-only state) */
                if (!sMixUnlocked) RecursiveLock_Unlock(&sSynthLock);
                sAst.frames++;
                sAst.build += b - a; if (b - a > sAst.buildMax) sAst.buildMax = b - a;
                sAst.mix   += c - b; if (c - b > sAst.mixMax)   sAst.mixMax   = c - b;
                { u64 hold = sMixUnlocked ? b - a : svcGetSystemTick() - a;
                  if (hold > sAst.holdMax) sAst.holdMax = hold; }
            } else {
                RecursiveLock_Unlock(&sSynthLock);
                break;
            }
        }
        {   u64 now = svcGetSystemTick();
            if (!sAst.t0) sAst.t0 = now;
            else if (now - sAst.t0 >= (u64)SYSCLOCK_ARM11 * 5ULL && sAst.frames) {
                extern void plat3dsLogv(const char*, ...);
                const u64 us = SYSCLOCK_ARM11 / 1000000ULL;
                u64 wall = now - sAst.t0;
                /* realtime%: samples produced vs samples the DSP consumed in the window */
                u32 rt = (u32)(((u64)sAst.frames * 368ULL * 1000ULL * (u64)SYSCLOCK_ARM11) / (wall * 22050ULL));
                u64 lt0 = svcGetSystemTick(), prevLog = sAst.logLast;
                if (!sRepReady[0]) snprintf(sRep[0], sizeof sRep[0], "[audio] core=%d fpscr=%08lx(FZ%d DN%d) unlockMix=%d frames=%u rt=%u.%u%% starve=%u build=%u/%uus mix=%u/%uus holdMax=%uus awaitMax=%uus gapMax=%uus prevFmtMs=%u | game wait n=%u sum=%ums max=%uus",
                            sCore, (unsigned long) sFpscr, (int)((sFpscr >> 24) & 1), (int)((sFpscr >> 25) & 1),
                            sMixUnlocked, sAst.frames, rt / 10, rt % 10, sAst.starve,
                            (unsigned)(sAst.build / sAst.frames / us), (unsigned)(sAst.buildMax / us),
                            (unsigned)(sAst.mix / sAst.frames / us), (unsigned)(sAst.mixMax / us),
                            (unsigned)(sAst.holdMax / us), (unsigned)(sAst.awaitMax / us),
                            (unsigned)(sAst.gapMax / us), (unsigned)(prevLog / (us * 1000ULL)), sAst.waitN,
                            (unsigned)(sAst.wait / (us * 1000ULL)), (unsigned)(sAst.waitMax / us));
                __sync_synchronize(); sRepReady[0] = 1;
                if (g_turokVoiceActive) {   /* hardware voices: how many, what they cost, what was stolen */
                    TurokVoiceWindow w;
                    unsigned f;
                    turokVoiceTakeWindow(&w);
                    f = w.frames ? w.frames : 1;
                    if (!sRepReady[2]) {
                        snprintf(sRep[2], sizeof sRep[2], "[audio] voices frames=%u voices=%u/%u ch=%u/%u steals=%u dropped=%u full=%u aux=%u/%u commit=%u/%uus auxrender=%uus",
                                 w.frames, w.voicesSum / f, w.voicesPeak, w.channelsSum / f, w.channelsPeak,
                                 w.steals, w.dropped, w.full, w.auxSum / f, w.auxPeak,
                                 w.commitUs / f, w.commitMaxUs, w.auxRenderUs / f);
                        __sync_synchronize(); sRepReady[2] = 1;
                    }
                }
                if (sProf) {   /* per-opcode mix cost, us per synthesized frame (A_* numbering: PR/abi.h) */
                    unsigned long long pt[16]; unsigned pn[16]; char b[256]; int k, o = 0;
                    turokAudioMixerProfileTake(pt, pn);
                    for (k = 0; k < 16 && o < (int)sizeof b - 32; k++)
                        if (pn[k]) o += snprintf(b + o, sizeof b - o, " op%d=%uus/%u", k,
                                                 (unsigned)(pt[k] / us / sAst.frames), pn[k] / sAst.frames);
                    if (!sRepReady[1]) { snprintf(sRep[1], sizeof sRep[1], "[audio] mixprof per frame:%s", b);
                                         __sync_synchronize(); sRepReady[1] = 1; }
                }
                {   u64 took = svcGetSystemTick() - lt0;
                    memset(&sAst, 0, sizeof sAst);
                    sAst.logLast = took;
                    sAst.t0 = svcGetSystemTick();
                }
            }
        }
        audioWatchdogTick();             /* freeze detector (logs the hung phase once per stall) */
        {   static u64 sLastPass = 0;
            u64 now = svcGetSystemTick(), gap = sLastPass ? now - sLastPass : 0;
            if (gap > sAst.gapMax) sAst.gapMax = gap;
            svcSleepThread(2 * 1000000LL);   /* 2ms poll pacing — never spin */
            sLastPass = svcGetSystemTick();
        }
    }
}

void audioThreadStart(void)
{
    s32 prio = 0x30;
    bool isN3ds = false;
    int  core;

    if (sActive) return;
    RecursiveLock_Init(&sSynthLock);
    { extern int g_cfg_synth_unlock_mix; sMixUnlocked = g_cfg_synth_unlock_mix ? 1 : 0; }
    { extern int g_cfg_audio_prof; sProf = g_cfg_audio_prof ? 1 : 0; turokAudioMixerProfile(sProf); }
    { extern int g_cfg_amix_selftest; extern void plat3dsLogv(const char*, ...);
      extern int turokAudioMixerSelftest(int frames, unsigned seed);
      if (g_cfg_amix_selftest) {   /* the ARM paths (SSAT) can only be proven on the device */
          int bad = 0, s; u64 t0 = svcGetSystemTick();
          for (s = 1; s <= 8; s++) bad += turokAudioMixerSelftest(400, 0x9E3779B9u * (unsigned) s);
          plat3dsLogv("[amixtest] 8 seeds x 400 frames x 6 voices: %d mismatching frame(s) -> %s (%ums)",
                      bad, bad ? "FAIL" : "PASS", (unsigned)((svcGetSystemTick() - t0) / (SYSCLOCK_ARM11 / 1000)));
      } }
    sQuit = 0;

    APT_CheckNew3DS(&isN3ds);
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    prio -= 1;                       /* slightly above the main thread */
    /* Get the synth OFF the game's core. New-3DS -> spare app core 2; OG-3DS -> system core 1
     * (needs APT_SetAppCpuTimeLimit). Fall back to the app core if the requested core refuses. */
    core = isN3ds ? 2 : 1;
    if (core == 1) {
        extern int g_cfg_audio_core1_pct;
        u32 pct = (g_cfg_audio_core1_pct >= 5 && g_cfg_audio_core1_pct <= 80) ? (u32) g_cfg_audio_core1_pct : 30u;
        Result r = APT_SetAppCpuTimeLimit(pct);
        extern void plat3dsLogv(const char*, ...);
        plat3dsLogv("[audio] APT_SetAppCpuTimeLimit(%lu) rc=0x%08lx", (unsigned long) pct, (unsigned long) r);
    }

    sThread = threadCreate(audioThreadMain, NULL, 256 * 1024, prio, core, false);
    if (!sThread)
        sThread = threadCreate(audioThreadMain, NULL, 256 * 1024, prio, -2, false);  /* app core */
    sActive = (sThread != NULL);
}

void audioThreadStop(void)
{
    if (!sActive) return;
    sQuit = 1;
    threadJoin(sThread, U64_MAX);
    threadFree(sThread);
    sThread = 0;
    sActive = 0;
}
#endif /* PLATFORM_3DS */
