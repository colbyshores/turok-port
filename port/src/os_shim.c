/* os_shim.c — libultra (os*) shims for the Turok host port.
 *
 * The port is single-threaded and cooperative. osCreateThread/osStartThread record a thread but do not
 * spawn one; the host driver (turok_main.c) calls the game's entry chain directly. OSMesgQueue is a real
 * ring buffer, so the game's producer/consumer handshakes resolve synchronously. The RCP is virtual:
 * osSpTaskStartGo replays the frame's staged native draws (turokGfxRun), and osViSwapBuffer paces, steps
 * and presents the frame.
 *
 * Of the game's headers it includes only <ultra64.h>, so the libultra API types match the game.
 */
/* libc first: the vendored libultra include dir shadows some glibc headers, so the
 * standard types (size_t etc.) must be established before <ultra64.h>. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <ultra64.h>
#include "turok_hwinstr.h"
#include "turok_realstep.h"
/* note: no <string.h> — glibc's <strings.h> bcopy/bzero conflict with libultra's
 * os_libc.h declarations. Use __builtin_mem* (no header, no conflict). */
#define memset __builtin_memset

/* romdata seam */
extern void romPiRead(void *dst, u32 devAddr, u32 nbytes);

/* ---- global libultra data the game reads -------------------------------- */
s32       osTvType   = OS_TV_NTSC;          /* drives refresh_rate = 60Hz in CEngineApp__Main */
void     *osRomBase  = (void *)0xB0000000;
OSViMode  osViModeTable[1];                 /* dummy; game configures VI via osViSetMode */

/* ---- threads (cooperative; entries invoked by the driver) --------------- */
void osCreateThread(OSThread *t, OSId id, void (*entry)(void *), void *arg,
                    void *sp, OSPri pri)
{
    if (!t) return;
    t->id = id; t->priority = pri; t->next = 0; t->queue = 0;
    /* stash entry/arg in the context PC/A0 slots so the driver can find them */
    t->context.pc = (u64)(uintptr_t)entry;
    t->context.a0 = (u64)(uintptr_t)arg;
    t->state = OS_STATE_STOPPED;
}
void  osStartThread(OSThread *t)              { if (t) t->state = OS_STATE_RUNNABLE; }
void  osStopThread(OSThread *t)               { if (t) t->state = OS_STATE_STOPPED; }
void  osDestroyThread(OSThread *t)            { (void)t; }
void  osYieldThread(void)                     { }
OSId  osGetThreadId(OSThread *t)              { return t ? t->id : 0; }
OSPri osGetThreadPri(OSThread *t)             { return t ? t->priority : 0; }
void  osSetThreadPri(OSThread *t, OSPri p)    { if (t) t->priority = p; }

/* ---- message queues (real synchronous ring buffer) ---------------------- */
void osCreateMesgQueue(OSMesgQueue *mq, OSMesg *msgBuf, s32 count)
{
    mq->mtqueue = (OSThread *)0;   /* no blocking in the cooperative model */
    mq->fullqueue = (OSThread *)0;
    mq->validCount = 0; mq->first = 0; mq->msgCount = count; mq->msg = msgBuf;
}
s32 osSendMesg(OSMesgQueue *mq, OSMesg msg, s32 flag)
{
    (void)flag;
    if (mq->validCount >= mq->msgCount) return -1;          /* full */
    mq->msg[(mq->first + mq->validCount) % mq->msgCount] = msg;
    mq->validCount++;
    return 0;
}
s32 osJamMesg(OSMesgQueue *mq, OSMesg msg, s32 flag)
{
    (void)flag;
    if (mq->validCount >= mq->msgCount) return -1;
    mq->first = (mq->first + mq->msgCount - 1) % mq->msgCount;
    mq->msg[mq->first] = msg; mq->validCount++;
    return 0;
}
/* Cooperative frame pump: the game's main loop blocks on osRecvMesg(frameQ, BLOCK)
 * waiting for the next vblank (OS_SC_RETRACE_MSG, a GFXMsg whose first short == 1).
 * With no interrupts we synthesize that message at the block point and advance one
 * frame. (OS_SC_RETRACE_MSG = 1; see PR/sched.h.) */
#define OS_SC_RETRACE_MSG 1
static short g_retrace_msg = OS_SC_RETRACE_MSG;

/* 1 on frames where the game logic advances, 0 on render-only frames. CEngineApp__UpdateGAME forces
 * frame_increment = 0 when it is 0, which decouples the logic tick rate from the present rate. See the
 * TUROK_TICK_FPS block in osViSwapBuffer. */
int g_turok_logic_tick = 1;
/* SIMGATE: the present decides whether the next frame is a logic frame (g_turok_logic_tick_next); the main
 * loop takes it over at the start of that frame (turok_logic_tick_begin_frame, after each frame-queue
 * receive), so g_turok_logic_tick holds one value for a whole frame, including the work a frame does after
 * its own present (CEngineApp__PrepareFrame presents before the front-end modes run their logic). */
static int g_turok_logic_tick_next = 1;
void turok_logic_tick_begin_frame(void) { g_turok_logic_tick = g_turok_logic_tick_next; }
/* SIMGATE: make the current frame a logic frame, and the frames after it until the next present. A reset
 * (tengine.c) presents nothing, so it would otherwise keep the flag of the last present. */
void turok_force_logic_tick(void) { g_turok_logic_tick = g_turok_logic_tick_next = 1; }
/* Fields the engine stepped since the last present. Each applied step adds its nNextFields
 * (CEngineApp__UpdateGAME and CEngineApp__PrepareFrame, on logic ticks); osViSwapBuffer reads and clears
 * it (turok_realstep.h). */
unsigned long g_turok_step_fields = 0;
static struct timespec g_tick_last = {0, 0};   /* real time of the last logic tick */
static long g_tick_interval_ns = 0;            /* 1/TICK_FPS in ns; 0 = no logic-rate cap */
static long g_tick_span_ns = 0;                /* wall time from one logic tick to the next: the interval,
                                                  or the last step's hold when longer (turok_hold_span_ns) */

/* Monotonic high-resolution clock; frame pacing and the logic-tick gate run off it. On 3DS, newlib's
 * clock_gettime(CLOCK_MONOTONIC) is too coarse: the 33 ms tick gate misfires and frames judder. The ARM11
 * system tick (also gfx_3ds.c's FPS clock) has sub-µs resolution and is always monotonic. */
#ifdef PLATFORM_3DS
extern unsigned long long svcGetSystemTick(void);
#define PORT_ARM11_HZ 268111856ULL              /* SYSCLOCK_ARM11 */
static void port_mono(struct timespec *ts)
{
    unsigned long long t = svcGetSystemTick();
    ts->tv_sec  = (time_t)(t / PORT_ARM11_HZ);
    ts->tv_nsec = (long)(((t % PORT_ARM11_HZ) * 1000000000ULL) / PORT_ARM11_HZ);
}
#else
static void port_mono(struct timespec *ts) { clock_gettime(CLOCK_MONOTONIC, ts); }
#endif

/* Nanosecond sleep for the frame-pacing cap. On 3DS the kernel sleep, because newlib's nanosleep is not
 * reliably wired; elsewhere nanosleep. */
#ifdef PLATFORM_3DS
extern void svcSleepThread(long long ns);
static void port_sleep_ns(long ns) { if (ns > 0) svcSleepThread((long long)ns); }
#else
static void port_sleep_ns(long ns) { if (ns > 0) { struct timespec d = {0, ns}; nanosleep(&d, NULL); } }
#endif

/* Nanoseconds from `then` to `now`, in 64 bits. A 32-bit `long` (3DS and the -m32 host) holds only
 * 2.147 s of nanoseconds. A longer gap, such as a level load, would wrap negative: a pacing cap would read
 * it as early and sleep up to 2 s more, and the tick gate would hold the logic. */
static long long port_elapsed_ns(const struct timespec *now, const struct timespec *then)
{
    return (long long)(now->tv_sec - then->tv_sec) * 1000000000LL + (now->tv_nsec - then->tv_nsec);
}

#if defined(PLATFORM_PORT) && !defined(PLATFORM_3DS)
/* DETTICK (host only, default off): TUROK_TICK_DIV=N fires the logic tick on every Nth present and
 * feeds the render interpolation k/N for the k-th render-only frame. No wall clock is read anywhere
 * in this mode (no cap sleeps, no tick/field accounting), so a run is a pure function of the build +
 * inputs. It is the bit-identity instrument for render-only-frame work (tools/dettick_ab.sh). */
static int   g_dettick_div   = -1;     /* -1 = env not read yet; 0 = off */
static float g_dettick_alpha = 0.0f;
static unsigned g_dettick_n  = 0;      /* presents seen in this mode */
static float g_dettick_alpha0 = 0.0f;   /* TUROK_TICK_DIV=N,a: alpha offset of every frame (see below) */
static int dettick_div(void)
{
    if (g_dettick_div < 0) {
        const char *e = getenv("TUROK_TICK_DIV"), *c;
        g_dettick_div = (e && atoi(e) > 0) ? atoi(e) : 0;
        if (e && (c = strchr(e, ',')) != 0) g_dettick_alpha0 = (float)atof(c + 1);
    }
    return g_dettick_div;
}
void turok_statehash_print(unsigned p, unsigned gf, unsigned rng, unsigned n, unsigned crc)
{ fprintf(stderr, "[statehash] p=%u gf=%u rng=%08x n=%u crc=%08x\n", p, gf, rng, n, crc); }
#define DETTICK_ON() (dettick_div() > 0)
#else
#define DETTICK_ON() 0
#endif

/* realstep switch, resolved at the first present (osViSwapBuffer): -2 = not yet, 0 = off, 1 = on. */
static int s_realstep = -2;

/* The fields one logic step stands for when realstep is off and the tick gate is armed: one
 * tick interval (2 at TICK 30). With realstep on, n_fields already carries the measured step; with
 * no gate (TICK 0) the step length is unknown and the engine's own floor stands. 0 = no override.
 * CEngineApp__PrepareFrame floors the front-end step with it, so the title menu, whose floor is one
 * 60 Hz field, does not run at half speed when it steps only on 30 Hz ticks. */
int turok_tick_step_fields(void)
{
    extern float refresh_rate;
    long long hz;
    if (s_realstep != 0 || g_tick_interval_ns <= 0 || DETTICK_ON()) return 0;
    hz = (refresh_rate < 55.0f) ? 50 : 60;
    return (int) ((hz * g_tick_interval_ns + 500000000LL) / 1000000000LL);
}

/* Render-side interpolation factor (0..1): how far real time has moved from the last logic tick toward
 * the next. CEngineApp__UpdateGAME renders the player at lerp(prev, cur, alpha), so motion is smooth at a
 * 60 fps present rate with 30 Hz logic. 0 when TUROK_TICK_FPS=0. */
float turok_render_alpha(void)
{
#if defined(PLATFORM_PORT) && !defined(PLATFORM_3DS)
    if (DETTICK_ON()) return g_dettick_alpha;
#endif
    if (g_tick_interval_ns <= 0 || g_tick_last.tv_sec == 0) return 0.0f;
    struct timespec now; port_mono(&now);
    long long el = port_elapsed_ns(&now, &g_tick_last);
    float a = (float)el / (float)g_tick_span_ns;
    return a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a);
}

s32 osRecvMesg(OSMesgQueue *mq, OSMesg *msg, s32 flag)
{
    if (mq->validCount == 0) {
        if (flag != OS_MESG_BLOCK) return -1;          /* NOBLOCK: nothing pending */
        /* BLOCK on empty means "wait for the next frame": pace, then deliver a retrace.
         * Frame pacing (TUROK_FPS, default 60): the intro/attract state machine advances by
         * frame_increment per frame, so with no real timing it runs the whole sequence at once and
         * reloads the scene every few frames. Sleeping caps the synthesized retraces at ~60 Hz, so it
         * runs at real speed. TUROK_FPS=0 disables it (unpaced, for bounded captures). */
        {
            static int s_fps = -1;
            if (s_fps < 0) { const char *e = getenv("TUROK_FPS"); s_fps = e ? atoi(e) : 60; }
            if (s_fps > 0 && !DETTICK_ON()) {
                static struct timespec last = {0, 0};
                struct timespec now; port_mono(&now);
                if (last.tv_sec) {
                    long tgt = 1000000000L / s_fps;
                    long long el = port_elapsed_ns(&now, &last);
                    if (el < tgt) { port_sleep_ns((long)(tgt - el));
                                    port_mono(&now); }
                }
                last = now;
            }
        }
        extern void turokVideoSwap(void *);
        turokVideoSwap((void *)0);
        if (msg) *msg = (OSMesg)&g_retrace_msg;
        return 0;
    }
    if (msg) *msg = mq->msg[mq->first];
    mq->first = (mq->first + 1) % mq->msgCount;
    mq->validCount--;
    return 0;
}
/* Remember the SI (controller) event registration so osContStartReadData can post it, standing in for
 * the serial read completing. That drives the main loop's CONTROLLER_MSG -> UpdateController ->
 * osContGetReadData input path. */
static OSMesgQueue *g_si_mq  = 0;
static OSMesg       g_si_msg = 0;
void osSetEventMesg(OSEvent e, OSMesgQueue *mq, OSMesg msg)
{
    if (e == OS_EVENT_SI) { g_si_mq = mq; g_si_msg = msg; }
}

/* ---- PI / DMA (cartridge reads) → romdata seam -------------------------- */
void osCreatePiManager(OSPri pri, OSMesgQueue *cmdQ, OSMesg *cmdBuf, s32 n)
{ (void)pri;(void)cmdQ;(void)cmdBuf;(void)n; }

s32 osPiStartDma(OSIoMesg *mb, s32 pri, s32 dir, u32 devAddr, void *vAddr,
                 u32 nbytes, OSMesgQueue *mq)
{
    (void)pri; (void)dir;
    romPiRead(vAddr, devAddr, nbytes);
    if (mq) osSendMesg(mq, (OSMesg)mb, OS_MESG_NOBLOCK);   /* signal completion */
    return 0;
}
/* The host heap is the physical address space: return the pointer unmasked, so audio's malloc'd bank
 * buffers (high addresses) survive; the N64's 0x1FFFFFFF mask would corrupt them. Pointers are 32-bit
 * (-m32 host, ARM11). */
u32 osVirtualToPhysical(void *p) { return (u32)(uintptr_t)p; }

/* ── Freeze-watchdog breadcrumbs ───────────────────────────────────────────
 * A spin or GPU wedge with no crash dump leaves boot.log silent mid-frame, so the trace cannot say
 * which subsystem hung. A coarse phase marker is set at each per-frame stage, plus a monotonic
 * heartbeat; on 3DS the ndsp audio thread (audio_3ds.c) logs the last phase and frame when the
 * heartbeat stops. On PC the crash handler (turok_main.c) prints the phase. */
volatile const char *g_turok_phase = "boot";
volatile unsigned    g_turok_hb    = 0;

/* ---- SP (graphics/audio task) — virtual RCP: gfx task -> native replay ---- */
extern void turokGfxRun(void *dl);          /* turok_gfx.c: replay the frame's staged native draws */
void osSpTaskLoad(OSTask *t)        { (void)t; }   /* load is a no-op; we run on StartGo */
void osSpTaskStartGo(OSTask *t)
{
    if (t && t->t.type == M_GFXTASK) {
        g_turok_phase = "gfx_run";              /* watchdog: replaying the staged draws */
        HWI_MARK(gfx, 0);
        turokGfxRun(t->t.data_ptr);
        g_turok_phase = "gfx_done";
    }
    /* M_AUDTASK: the audio thread runs the software mixer; nothing to do here. */
}
void osSpTaskYield(void)            { }
OSYieldResult osSpTaskYielded(OSTask *t) { (void)t; return 0; }

/* ---- VI (frame present) ------------------------------------------------- */
void osViBlack(u8 b)                                 { (void)b; }
void osViSetMode(OSViMode *m)                        { (void)m; }
void osViSetEvent(OSMesgQueue *mq, OSMesg m, u32 r)  { (void)mq;(void)m;(void)r; }
void osViSetSpecialFeatures(u32 f)                   { (void)f; }
extern void turokVideoSwap(void *frameBuf);          /* turok_main.c: frame count, bounded-run escape */
extern void turokGfxEndFrame(void);                  /* present the rendered frame */
extern void turokGfxStartFrame(void);                /* open the next frame */
void osViSwapBuffer(void *frameBuf)
{
    HWI_MARK(present, 0);
#ifdef PLATFORM_3DS
    /* Present-interval diagnostic (cfg diagperf 1): a 240-entry ring of wall-clock present
     * intervals (osGetTime does not depend on the CPU clock), summarised to boot.log every 120
     * presents. It profiles a retail console, where the harness [hwtime] buckets do not exist. */
    { extern int g_cfg_diagperf;
      if (g_cfg_diagperf) {
          /* A sliding histogram (1 ms buckets, saturating at 511) costs O(1) per present and
           * O(512) per report; the window max is tracked separately. The report re-reads the clock
           * after its synchronous SD write, so its own cost is not counted in the next interval:
           * a report whose cost lands in the measured interval produces the spike it reports. */
          static unsigned long long s_last; static unsigned s_ring[240];
          static unsigned s_hist[512]; static int s_n, s_head, s_since; static unsigned s_winmax;
          unsigned long long now = osGetTime();
          if (s_last) {
              unsigned iv = (unsigned)(now - s_last);
              if (s_n == 240) s_hist[s_ring[s_head % 240] > 511 ? 511 : s_ring[s_head % 240]]--;
              else s_n++;
              s_ring[s_head % 240] = iv; s_head++;
              s_hist[iv > 511 ? 511 : iv]++;
              if (iv > s_winmax) s_winmax = iv;
              if (++s_since >= 120) {
                  int i, cum = 0, p50 = 0, p95 = 0, c33 = 0, c50 = 0, c100 = 0;
                  s_since = 0;
                  for (i = 0; i < 512; i++) {
                      cum += (int) s_hist[i];
                      if (i > 33) c33 += (int) s_hist[i];
                      if (i > 50) c50 += (int) s_hist[i];
                      if (i > 100) c100 += (int) s_hist[i];
                      if (!p50 && cum > s_n / 2) p50 = i;
                      if (!p95 && cum > (s_n * 95) / 100) p95 = i;
                  }
                  { FILE *f = fopen("sdmc:/3ds/turok/boot.log", "a");
                    if (f) { fprintf(f, "[diagperf] last%d p50=%dms p95=%dms max=%ums >33ms=%d >50ms=%d >100ms=%d\n",
                                     s_n, p50, p95, s_winmax, c33, c50, c100); fclose(f); } }
                  s_winmax = 0;
                  now = osGetTime();   /* exclude this report's own cost from the next interval */
              }
          }
          s_last = now;
      } }
#endif
#ifdef PLATFORM_PORT
    {
    /* HOLD (turok_realstep.h turok_hold_fields): the fields the engine stepped in the frame being presented
     * and how long that frame must stay on screen. The N64 scheduler kept a frame until m_nPredictFields
     * fields had passed; without the hold, a step raised to its call site's minimum past the pacing
     * interval (the min 3 intro cinematics, the min 4 new-game intro and credits) runs 1.5-2x fast. Read
     * before the pacing below, cleared every present.
     * (vault: turok/findings/intro-cinematics-ran-fast-step-floor-needs-a-present-hold) */
    extern float refresh_rate;
    static long long s_offer = 0;                                /* realstep's last offer (0: realstep off) */
    const long long consumed = (long long)g_turok_step_fields;   /* fields stepped in the frame just run */
    /* one field: PAL 50 Hz, NTSC/MPAL 60 Hz */
    const long long field_ns = 1000000000LL / ((refresh_rate < 55.0f) ? 50 : 60);
    static int s_tick = -1;
    long long hold;
    g_turok_step_fields = 0;
    if (s_realstep == -2) {
        extern int g_cfg_realstep;
#ifdef PLATFORM_3DS
        s_realstep = (g_cfg_realstep >= 0) ? (g_cfg_realstep != 0) : 1;
#else
        s_realstep = (g_cfg_realstep > 0);
#endif
#if defined(PLATFORM_PORT) && !defined(PLATFORM_3DS)
        if (DETTICK_ON()) s_realstep = 0;   /* DETTICK: no wall clock; fixed 1/30 s steps */
#endif
    }
    if (s_tick < 0) {
#ifdef PLATFORM_3DS
        /* 3DS: logic tick rate from turok.cfg `tick`. -1 = platform default, which is 30: after the
         * present rate was unlocked, logic every present would run the game at the display rate.
         * `tick 0` = logic every present (only sensible with a present cap at/under 30). */
        extern int g_cfg_tick; s_tick = (g_cfg_tick >= 0) ? g_cfg_tick : 30;
#else
        const char *e = getenv("TUROK_TICK_FPS"); s_tick = e ? atoi(e) : 30;
#endif
    }
    hold = turok_hold_fields(consumed, s_realstep ? s_offer : 0);
    /* Present-rate pacing. Headless (EGL) frames are driven here, not by the osRecvMesg pump, and run
     * unbounded by default for fast bounded captures. The audio thread renders in real time, so a
     * headless SFX/music capture sets TUROK_FPS=<n> to run the game at real time too. */
    {
        static int s_pfps = -2;
        if (s_pfps == -2) {
#ifdef PLATFORM_3DS
            /* 3DS: present-rate cap from turok.cfg `fps`. -1 = platform default, which is 0
             * (uncapped/vsync): the unlocked build presents as fast as the console sustains, with the
             * logic gate above holding the simulation at 30 Hz. `fps 30` restores the old locked cap
             * (A/B only); `fps 60` caps at 60. Keeping the -1 sentinel uncapped makes a stale config
             * harmless instead of silently re-capping the game. */
            extern int g_cfg_fps; s_pfps = (g_cfg_fps >= 0) ? g_cfg_fps : 0;
#else
            const char *e = getenv("TUROK_FPS"); s_pfps = (e && *e) ? atoi(e) : 0;
#endif
        }
        if (s_pfps > 0 && !DETTICK_ON()) {
            static struct timespec plast = {0, 0};
            struct timespec now; port_mono(&now);
            if (plast.tv_sec) {
                /* HOLD: with logic on every present (tick 0) the present is the step's clock, so it also
                 * waits out the hold. With a tick gate the gate waits instead (below), and the present
                 * keeps its rate for the render-only frames. An unpaced run (fps 0) waits for nothing. */
                long long tgt = 1000000000LL / s_pfps;
                long long el = port_elapsed_ns(&now, &plast);
                if (s_tick <= 0) tgt = turok_hold_span_ns(tgt, hold, field_ns);
                if (el < tgt) {
                    HWI_ZONE_BEGIN(pace);
                    port_sleep_ns((long)(tgt - el));
                    HWI_ZONE_END(pace);
                    port_mono(&now);
                }
            }
            plast = now;
        }
    }
    /* Logic tick gate: decouples the logic tick rate (TUROK_TICK_FPS, default 30 = Turok's native step;
     * frame_increment is sized for 30 fps) from the present rate. Logic advances only when 1/TICK_FPS s
     * has really elapsed; otherwise the next CEngineApp__UpdateGAME forces frame_increment = 0 and the
     * frame re-presents the same state. Without the gate a 30 fps step applies at a 60 fps present rate
     * and the game runs 2x fast. TUROK_TICK_FPS=0 = logic every present. */
    {
#if defined(PLATFORM_PORT) && !defined(PLATFORM_3DS)
        if (DETTICK_ON()) {
            /* DETTICK: counter-driven tick, see the block comment above turok_render_alpha. */
            extern void turok_statehash_emit(unsigned present);
            int div = dettick_div(), k;
            /* state after the tick just run */
            if (g_turok_logic_tick && g_dettick_n) turok_statehash_emit(g_dettick_n);
            k = (int)(g_dettick_n % (unsigned)div);
            g_turok_logic_tick_next = (k == 0);
            /* TUROK_TICK_DIV=N,a (a defaults to 0): every frame's alpha is offset by a, so logic ticks are
             * drawn with alpha a, as under real pacing where the present lags the tick. */
            g_dettick_alpha = g_dettick_alpha0 + (float)k / (float)div;
            if (g_dettick_alpha > 1.0f) g_dettick_alpha = 1.0f;
            g_tick_interval_ns = 1;       /* nonzero: callers treat the tick gate as armed */
            g_dettick_n++;
        } else
#endif
        {
        if (s_tick > 0) {
            g_tick_interval_ns = 1000000000L / s_tick;
            /* HOLD: each logic step sets how long until the next one may run: one tick interval, or the
             * step's hold when that is longer. The phase accumulator and the render alpha use the same
             * span, so the render-only frames between two held steps interpolate across the whole hold. */
            if (consumed > 0 || g_tick_span_ns <= 0)
                g_tick_span_ns = (long)turok_hold_span_ns(g_tick_interval_ns, hold, field_ns);
            struct timespec now; port_mono(&now);
            if (g_tick_last.tv_sec == 0) { g_tick_last = now; g_turok_logic_tick_next = 1; }
            else {
                long long el = port_elapsed_ns(&now, &g_tick_last);
                if (el >= g_tick_span_ns) {
                    g_turok_logic_tick_next = 1;
                    /* Phase accumulate: advance the tick time by exactly one span, not to `now`.
                     * Reseeding to `now` re-randomises the phase: when the tick interval equals the
                     * vsync frame time (TICK_FPS == monitor Hz) jitter makes `el >= span` pass or fail
                     * at random, skipping ticks (a ~30 Hz beat). One span per fire keeps the cadence
                     * locked to real time and self-correcting. */
                    g_tick_last.tv_nsec += g_tick_span_ns;
                    while (g_tick_last.tv_nsec >= 1000000000L) { g_tick_last.tv_nsec -= 1000000000L; g_tick_last.tv_sec++; }
                    /* A slow frame that leaves a whole span behind banks no backlog (at most one logic
                     * tick runs per present): snap forward instead of fast-forwarding to catch up. */
                    { long long beh = port_elapsed_ns(&now, &g_tick_last);
                      if (beh >= g_tick_span_ns) g_tick_last = now; }
                } else g_turok_logic_tick_next = 0;
            }
        } else { g_turok_logic_tick_next = 1; g_tick_interval_ns = 0; }
        }
    }
    /* N64 field accounting (realstep). On the N64 the scheduler's RDP-done handler counted the vblank
     * fields each frame took (n_fields, with the three previous counts kept), and CEngineApp__UpdateGAME
     * sized the next logic step from them: frame_increment = REFRESHES_TO_FRAME_INC(CALC_FRAMERATE(2),
     * refresh_rate), the mean of the three smallest of the last four, floored at 2 fields. That is how
     * the original keeps real game speed below 30 fps. The port never runs the scheduler thread, so
     * without this n_fields stays 0, CALC_FRAMERATE returns its floor, and every step is a fixed 1/30 s:
     * at 20 fps the game runs at 2/3 speed. On every present, offer the engine the whole fields of wall
     * time not yet stepped (turok_realstep_fields: the budget, the debt, the hitch rule). The fields the
     * engine steps are counted in g_turok_step_fields where each step is applied (UpdateGAME,
     * PrepareFrame); tools/test_realstep.c checks it against CALC_FRAMERATE at every minimum.
     * Integer only, one 64-bit divide per present. */
    if (s_realstep) {   /* every present: render-only frames add owed time, the next logic step takes it */
        extern unsigned long n_fields, n_l_fields, n_ll_fields, n_lll_fields;
        static struct timespec s_flast = {0, 0};
        struct timespec now; port_mono(&now);
        if (s_flast.tv_sec) {
            long long el = port_elapsed_ns(&now, &s_flast);
            static long long s_owed;                             /* unstepped wall time, ns (<0: debt) */
            long long f = turok_realstep_fields(el, field_ns, consumed, &s_owed);
            /* CALC_FRAMERATE averages the last four counts after dropping the largest, which loses
             * time under uneven frame times. Filling the history with this offer makes it return
             * max(min, f) exactly.
             * MEASURED 2026-12-08, Old 3DS: unfilled history at ~12 fps ran the game clock at 63 %. */
            n_fields = n_l_fields = n_ll_fields = n_lll_fields = (unsigned long)f;
            s_offer = f;
        }
        s_flast = now;
    }
    }
#endif
    g_turok_phase = "present";   /* watchdog: in the GPU submit/present (a wedge here = stuck on the GPU) */
    turokGfxEndFrame();          /* finish and present this frame */
    HWI_MARK(tail, 0);           /* the harness `tail` bucket: video swap, start-frame, audio flush */
    turokVideoSwap(frameBuf);    /* frame count; capture PNG if requested; longjmp at max */
    turokGfxStartFrame();        /* open the next frame */
    g_turok_phase = "game";      /* watchdog: next is the frame's game update (collision, AI, camera) */
    g_turok_hb++;                /* heartbeat: the audio-thread watchdog reads this to detect a stall */
#ifdef PLATFORM_3DS
    /* the audio thread's report is written here: no SD I/O on the audio thread */
    { extern void audioFlushReport(void); audioFlushReport(); }
#else
    { extern void turokVoiceReport(void); turokVoiceReport(); }   /* voice-pack misses the synth recorded */
#endif
    HWI_MARK(frame, 0);
#ifdef PLATFORM_3DS
    { extern void plat3dsBootLogFrame(void); plat3dsBootLogFrame(); }  /* commit batched SD handle */
#endif
}
s32  osDpSetNextBuffer(void *p, u64 sz)              { (void)p;(void)sz; return 0; }

/* ---- AI (audio out) — host DAC replacement (audio.c sink) ---------------- */
extern void audioSetNextBuffer(const s16 *buf, u32 len);   /* stash; audioEndFrame() pushes */
extern s32  audioGetBytesBuffered(void);

s32 osAiSetNextBuffer(void *buf, u32 sz) { audioSetNextBuffer((const s16 *)buf, sz); return 0; }
u32 osAiGetLength(void)                  { return (u32)audioGetBytesBuffered(); }
u32 osAiGetStatus(void)                  { return 0; }
s32 osAiSetFrequency(u32 f)              { return (s32)f; }   /* the device rate is fixed at audioInit */

/* ---- controllers -------------------------------------------------------- */
s32 osContInit(OSMesgQueue *mq, u8 *bitpattern, OSContStatus *st)
{ (void)mq; if (bitpattern) *bitpattern = 1; if (st) memset(st, 0, sizeof(*st)); return 0; }
s32  osContStartReadData(OSMesgQueue *mq)
{
    /* Post the registered SI-event message so the loop reads the controller this frame.
     * SIMGATE: jam it to the front of the queue. On the N64 the SI read completes within the frame, so
     * CONTROLLER_MSG arrives before the next frame's update and the pad is read every frame. Here the
     * frame queue already holds the next RETRACE and DONE when UpdateGAME requests the read. An appended
     * message would land after the next update, which would see cntrlReadInProg still set and skip its
     * request: at fps == tick the pad would be read every other logic step (at fps > tick a render-only
     * frame lets it catch up). Jamming gives one read per logic step at any fps/tick ratio. */
    if (g_si_msg) osJamMesg(g_si_mq ? g_si_mq : mq, g_si_msg, OS_MESG_NOBLOCK);
    return 0;
}
extern s32 inputReadController(s32 idx, void *npad); /* input.c: fill controller 0's pad */
void osContGetReadData(OSContPad *pad)               { if (pad) inputReadController(0, pad); }

/* ---- Controller Pak (PFS) backed by a file ------------------------------
 * The host targets have no Controller Pak, so the N64 save system (save points and the in-game save/load
 * screens, control.c and loadsave.c) is unchanged and its pak I/O goes to a host file: a "virtual pak", a
 * small directory of fixed-size file slots persisted verbatim. The game makes the same osPfsAllocateFile /
 * osPfsReadWriteFile calls as on the N64; they land in turok.pak.
 * PC: $TUROK_PAK or ./turok.pak ; 3DS: sdmc:/3ds/turok/turok.pak. */
/* The libc functions used directly are declared here: <string.h> conflicts with libultra's bzero/bcmp. */
extern void *memcpy(void *, const void *, size_t);
extern void *memset(void *, int, size_t);
extern int   memcmp(const void *, const void *, size_t);
#ifndef PFS_INITIALIZED
#define PFS_INITIALIZED 0x1
#endif
#define VPAK_FILES   8             /* save slots (the N64 pak fits only a few 7KB Turok saves) */
#define VPAK_SLOTSZ  8192          /* max bytes per file. A Turok save is up to PERSISTANT_DATA_MAX_SIZE
                                    * (7000), 7168 in 256-byte pages; 8192 (32 pages) leaves headroom. */
#define VPAK_MAGIC   0x4B415054u   /* 'TPAK' */
typedef struct { u8 inuse; u16 company; u32 game; u8 name[16]; u8 ext[4]; u32 size; } VPakEnt;
typedef struct { u32 magic; VPakEnt ent[VPAK_FILES]; u8 data[VPAK_FILES][VPAK_SLOTSZ]; } VPak;
static VPak *s_vpak = 0;

static const char *vpak_path(void)
{
#ifdef PLATFORM_3DS
    return "sdmc:/3ds/turok/turok.pak";
#else
    const char *e = getenv("TUROK_PAK");
    return (e && *e) ? e : "turok.pak";
#endif
}
static void vpak_ensure(void)
{
    if (s_vpak) return;
    s_vpak = (VPak *)calloc(1, sizeof(VPak));
    if (!s_vpak) return;
    { FILE *f = fopen(vpak_path(), "rb");
      if (f) { if (fread(s_vpak, sizeof(VPak), 1, f) != 1 || s_vpak->magic != VPAK_MAGIC)
                   memset(s_vpak, 0, sizeof(VPak));
               fclose(f); } }
    s_vpak->magic = VPAK_MAGIC;
}
static void vpak_flush(void)
{
    if (!s_vpak) return;
    { FILE *f = fopen(vpak_path(), "wb");
      if (f) { fwrite(s_vpak, sizeof(VPak), 1, f); fclose(f); } }
}
static int vpak_match(const VPakEnt *en, u16 c, u32 g, const u8 *n, const u8 *e)
{ return en->inuse && en->company == c && en->game == g &&
         memcmp(en->name, n, 16) == 0 && memcmp(en->ext, e, 4) == 0; }

s32 osPfsInitPak(OSMesgQueue *mq, OSPfs *pfs, int ch){ (void)mq;(void)ch; vpak_ensure(); if(pfs) pfs->status = PFS_INITIALIZED; return s_vpak ? 0 : 1; }
s32 osPfsInit(OSMesgQueue *mq, OSPfs *pfs, int ch)   { (void)mq;(void)ch; vpak_ensure(); if(pfs) pfs->status = PFS_INITIALIZED; return s_vpak ? 0 : 1; }
s32 osPfsIsPlug(OSMesgQueue *mq, u8 *p)              { (void)mq; if(p)*p=1; return 0; }   /* controller 0 'has' a pak */
s32 osPfsNumFiles(OSPfs *pfs, s32 *mx, s32 *used)
{ (void)pfs; vpak_ensure(); int u=0; for(int i=0;i<VPAK_FILES;i++) if(s_vpak->ent[i].inuse) u++;
  if(mx)*mx=VPAK_FILES; if(used)*used=u; return 0; }
s32 osPfsFreeBlocks(OSPfs *pfs, s32 *bytes)
{ (void)pfs; vpak_ensure(); int u=0; for(int i=0;i<VPAK_FILES;i++) if(s_vpak->ent[i].inuse) u++;
  if(bytes)*bytes=(VPAK_FILES-u)*VPAK_SLOTSZ; return 0; }
s32 osPfsAllocateFile(OSPfs *pfs, u16 c, u32 g, u8 *n, u8 *e, int sz, s32 *fn)
{ (void)pfs; vpak_ensure();
  if((u32)sz > VPAK_SLOTSZ) return 7;                                 /* PFS_DATA_FULL */
  for(int i=0;i<VPAK_FILES;i++) if(vpak_match(&s_vpak->ent[i],c,g,n,e)) return 9; /* PFS_ERR_EXIST */
  for(int i=0;i<VPAK_FILES;i++) if(!s_vpak->ent[i].inuse){
    VPakEnt *en=&s_vpak->ent[i]; en->inuse=1; en->company=c; en->game=g; en->size=(u32)sz;
    memcpy(en->name,n,16); memcpy(en->ext,e,4); memset(s_vpak->data[i],0,VPAK_SLOTSZ);
    if(fn)*fn=i; vpak_flush(); return 0; }
  return 8; }                                                          /* PFS_DIR_FULL */
s32 osPfsFindFile(OSPfs *pfs, u16 c, u32 g, u8 *n, u8 *e, s32 *fn)
{ (void)pfs; vpak_ensure();
  for(int i=0;i<VPAK_FILES;i++) if(vpak_match(&s_vpak->ent[i],c,g,n,e)){ if(fn)*fn=i; return 0; }
  return 5; }                                                          /* PFS_ERR_INVALID (not found) */
s32 osPfsDeleteFile(OSPfs *pfs, u16 c, u32 g, u8 *n, u8 *e)
{ (void)pfs; vpak_ensure();
  for(int i=0;i<VPAK_FILES;i++) if(vpak_match(&s_vpak->ent[i],c,g,n,e)){ s_vpak->ent[i].inuse=0; vpak_flush(); return 0; }
  return 5; }
s32 osPfsFileState(OSPfs *pfs, s32 fn, OSPfsState *st)
{ (void)pfs; vpak_ensure();
  if(fn<0||fn>=VPAK_FILES||!s_vpak->ent[fn].inuse) return 5;
  if(st){ VPakEnt *en=&s_vpak->ent[fn]; st->file_size=en->size; st->game_code=en->game; st->company_code=en->company;
          memcpy(st->ext_name,en->ext,4); memcpy(st->game_name,en->name,16); }
  return 0; }
s32 osPfsReadWriteFile(OSPfs *pfs, s32 fn, u8 m, int o, int sz, u8 *d)
{ (void)pfs; vpak_ensure();
  if(fn<0||fn>=VPAK_FILES||!s_vpak->ent[fn].inuse) return 5;
  if(o<0||sz<0||(u32)(o+sz)>VPAK_SLOTSZ) return 5;
  if(m==1){ memcpy(&s_vpak->data[fn][o], d, (size_t)sz); vpak_flush(); }   /* PFS_WRITE */
  else    { memcpy(d, &s_vpak->data[fn][o], (size_t)sz); }                  /* PFS_READ  */
  return 0; }

/* ---- timing / system ---------------------------------------------------- */
#ifndef PLATFORM_3DS
/* PC: the N64 OSTime clock. On 3DS this name collides with libctru's own osGetTime, which libctru calls
 * during __appInit (service-response timeouts); a definition here, with other units and epoch, would make
 * those waits never complete, a silent pre-main hang. So 3DS does not define it, and libctru's osGetTime
 * serves both. The game uses it only for coarse relative timing; frame timing runs off port_mono.
 * (vault: 30-architecture/patterns/link-order-symbol-collision-silent-override) */
OSTime osGetTime(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    /* the N64 counter runs at 46.875 MHz; scale host ns to it */
    return (OSTime)ts.tv_sec * 46875000ULL + (OSTime)ts.tv_nsec * 46875ULL / 1000000ULL;
}
#endif
void osInitialize(void)            { }
OSIntMask osSetIntMask(OSIntMask m){ return m; }
void osSyncPrintf(const char *fmt, ...) { (void)fmt; }
void osCreateViManager(OSPri p) { (void)p; }

/* cache ops are no-ops on a coherent host */
void osInvalDCache(void *p, s32 n)      { (void)p;(void)n; }
void osInvalICache(void *p, s32 n)      { (void)p;(void)n; }
void osWritebackDCache(void *p, s32 n)  { (void)p;(void)n; }
void osWritebackDCacheAll(void)         { }
