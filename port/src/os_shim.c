/* os_shim.c — libultra (os*) shims for the Turok host port.
 *
 * Model (same as the Banjo/Perfect-Dark ports): the port is SINGLE-THREADED and
 * COOPERATIVE. osCreateThread/osStartThread record a thread but do not spawn one — the
 * host driver (turok_main.c) calls the game's entry chain directly. OSMesgQueue is a real
 * ring buffer so the game's producer/consumer handshakes resolve synchronously. The RCP
 * is virtual: osSpTaskLoad/osViSwapBuffer feed the Fast3D + present seam (turok_rcp.c, M2);
 * for M1 they just satisfy the handshake so the game boots headless.
 *
 * Includes ONLY <ultra64.h> — no game headers — so the libultra API types match the game.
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

/* PORT: 1 on frames where the game LOGIC should advance, 0 on render-only frames. Read by
 * CEngineApp__UpdateGAME (tengine.c) to force frame_increment=0 when 0, decoupling the logic tick
 * rate from the render/present rate. See the TUROK_TICK_FPS block in osViSwapBuffer below. */
int g_turok_logic_tick = 1;
/* SIMGATE: the present decides whether the NEXT frame is a logic frame (g_turok_logic_tick_next); the main
 * loop takes it over at the start of that frame (turok_logic_tick_begin_frame, after each frame-queue
 * receive), so g_turok_logic_tick holds one value for a whole frame, including the work a frame does after
 * its own present (CEngineApp__PrepareFrame presents before the front-end modes run their logic). */
static int g_turok_logic_tick_next = 1;
void turok_logic_tick_begin_frame(void) { g_turok_logic_tick = g_turok_logic_tick_next; }
/* SIMGATE: make the current frame a logic frame (tengine.c: a reset presents nothing, so it would
 * otherwise keep the flag of the last present), and the frames after it until the next present. */
void turok_force_logic_tick(void) { g_turok_logic_tick = g_turok_logic_tick_next = 1; }
/* PORT: fields the engine stepped since the last present. Each applied step adds its nNextFields
 * (tengine.c: CEngineApp__UpdateGAME and CEngineApp__PrepareFrame, on logic ticks); realstep in
 * osViSwapBuffer reads and clears it (turok_realstep.h). */
unsigned long g_turok_step_fields = 0;
static struct timespec g_tick_last = {0, 0};   /* real time of the last logic tick */
static long g_tick_interval_ns = 0;            /* 1/TICK_FPS in ns; 0 = no logic-rate cap */
static long g_tick_span_ns = 0;                /* wall time from one logic tick to the next: the interval, or the
                                                  last step's hold when longer (turok_hold_span_ns) */

/* PORT: monotonic high-res clock. THE frame pacing + logic-tick gate run off this. On 3DS,
 * clock_gettime(CLOCK_MONOTONIC) on newlib is coarse/unreliable, which makes the 33ms tick gate
 * misfire = the frame-pacing JUDDER. Use the ARM11 system-tick counter directly (the same source
 * gfx_3ds.c uses for its FPS delta): sub-µs resolution, always monotonic, no syscall ambiguity. */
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

/* PORT: nanosecond sleep for the frame-pacing cap. On 3DS use the kernel sleep directly
 * (newlib's nanosleep is not reliably wired); elsewhere nanosleep. */
#ifdef PLATFORM_3DS
extern void svcSleepThread(long long ns);
static void port_sleep_ns(long ns) { if (ns > 0) svcSleepThread((long long)ns); }
#else
static void port_sleep_ns(long ns) { if (ns > 0) { struct timespec d = {0, ns}; nanosleep(&d, NULL); } }
#endif

/* PORT: nanoseconds from `then` to `now`, in 64 bits. A 32-bit `long` (3DS, and the -m32 host) holds
 * only 2.147 s of nanoseconds: a longer gap wrapped negative, so a pacing cap read it as "early" and
 * slept up to 2 s more (a level reload then took exactly 4.33 s), and the tick gate held the logic. */
static long long port_elapsed_ns(const struct timespec *now, const struct timespec *then)
{
    return (long long)(now->tv_sec - then->tv_sec) * 1000000000LL + (now->tv_nsec - then->tv_nsec);
}

/* PORT: render-side interpolation factor (0..1) — how far the current real time is from the last
 * logic tick toward the next. CEngineApp__UpdateGAME renders the player at lerp(prev,cur,alpha) so
 * motion is smooth at the 60fps render rate despite the 30Hz logic. 0 when TUROK_TICK_FPS=0. */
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

/* PORT: the fields one logic step stands for when realstep is off and the tick gate is armed: one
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
        /* BLOCK on empty == "wait for next frame": pace + tick + deliver a retrace.
         * Frame PACING (TUROK_FPS, default 60): the game's intro/attract state machine
         * advances by frame_increment per frame, so with no real timing it cycles the whole
         * sequence instantly and just spins, re-loading the scene every few frames (looks
         * "not responding"). Sleep to cap synthesized retraces to ~60Hz so it runs at real
         * speed. Set TUROK_FPS=0 to disable (fast/unpaced for bounded captures). */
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
/* PORT: remember the SI (controller) event registration so osContStartReadData can
 * post it — simulating the serial read completing — which drives the main loop's
 * CONTROLLER_MSG -> UpdateController -> osContGetReadData (input) path. */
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
/* PORT: the host heap IS physical address space — return the pointer unmasked so audio's
 * malloc'd bank buffers (high addresses) survive (the 0x1FFFFFFF mask would corrupt them).
 * The gfx path never calls this; it masks KSEG0 inline in seg_addr. (-m32: 32-bit ptr.) */
u32 osVirtualToPhysical(void *p) { return (u32)(uintptr_t)p; }

/* ── 3DS freeze WATCHDOG breadcrumbs ─────────────────────────────────────────
 * A spin/GPU-wedge with no crash dump leaves boot.log silent mid-frame, so the
 * trace can't say WHICH subsystem hung. Set a coarse phase marker at each
 * per-frame stage + a monotonic heartbeat; the independent ndsp audio thread
 * (audio_3ds.c) logs the last phase + frame if the heartbeat stops advancing.
 * Harmless on PC (plain globals, never read there). */
volatile const char *g_turok_phase = "boot";
volatile unsigned    g_turok_hb    = 0;

/* ---- SP (graphics/audio task) — virtual RCP: gfx task -> Fast3D ---------- */
extern void turokGfxRun(void *dl);          /* turok_gfx.c -> gfx_run (F3DEX interp) */
void osSpTaskLoad(OSTask *t)        { (void)t; }   /* load is a no-op; we run on StartGo */
void osSpTaskStartGo(OSTask *t)
{
    if (t && t->t.type == M_GFXTASK) {
        g_turok_phase = "gfx_run";              /* watchdog: in the F3DEX interpreter */
        HWI_MARK(gfx, 0);
        turokGfxRun(t->t.data_ptr);             /* interpret this frame's display list */
        g_turok_phase = "gfx_done";
    }
    /* M_AUDTASK is handled by the software mixer (M4); ignored here. */
}
void osSpTaskYield(void)            { }
OSYieldResult osSpTaskYielded(OSTask *t) { (void)t; return 0; }

/* ---- VI (frame present) — wired to the host backend at M2 --------------- */
void osViBlack(u8 b)                                 { (void)b; }
void osViSetMode(OSViMode *m)                        { (void)m; }
void osViSetEvent(OSMesgQueue *mq, OSMesg m, u32 r)  { (void)mq;(void)m;(void)r; }
void osViSetSpecialFeatures(u32 f)                   { (void)f; }
extern void turokVideoSwap(void *frameBuf);          /* driver frame hook (turok_main.c): count+capture+escape */
extern void turokGfxEndFrame(void);                  /* present the rendered frame */
extern void turokGfxStartFrame(void);                /* open the next frame */
void osViSwapBuffer(void *frameBuf)
{
    HWI_MARK(present, 0);
#ifdef PLATFORM_3DS
    /* Present-interval diagnostic (cfg diagperf 1, off by default): a 240-entry ring of
     * wall-clock present intervals (osGetTime is CPU-clock independent), summarised to
     * boot.log every 120 presents. For profiling a retail console where the harness
     * [hwtime] buckets do not exist; one osGetTime + ring write per present. */
    { extern int g_cfg_diagperf;
      if (g_cfg_diagperf) {
          /* Sliding histogram (1 ms buckets, saturating at 511) instead of a
           * per-report sort: O(1) per present, O(512) per report, and the exact
           * window max is tracked separately. The first logger version sorted
           * 240 samples (28K comparisons) and then did a synchronous SD write
           * whose cost landed in the NEXT interval - it manufactured the spike
           * it reported every 120 frames (review L4). The report now also
           * re-reads the clock after writing, so its own cost is excluded from
           * the following interval rather than attributed to the game. */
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
     * fields had passed; a step raised to its call site's minimum past the pacing interval (the min 3 intro
     * cinematics, the min 4 new-game intro and credits) ran 1.5-2x fast without it. Read before the pacing
     * below, cleared every present. */
    extern float refresh_rate;
    static long long s_offer = 0;                                /* realstep's last offer (0: realstep off) */
    const long long consumed = (long long)g_turok_step_fields;   /* fields stepped in the frame just run */
    const long long field_ns = 1000000000LL / ((refresh_rate < 55.0f) ? 50 : 60);   /* one field: PAL 50 / NTSC+MPAL 60 (tengine.c:3887-3889) */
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
        /* 3DS: logic tick rate from turok.cfg `tick`. Default 0 = advance LOGIC every present
         * (no wall-clock gate) — paired with the 30fps present cap below this is a clean locked
         * 30 with NO 30Hz-logic/30Hz-present beat and no interpolation double-cost. Set `tick 30`
         * (with `fps 60`) to drive 30Hz logic + 60Hz interpolated render if a level sustains 60. */
        extern int g_cfg_tick; s_tick = (g_cfg_tick >= 0) ? g_cfg_tick : 0;
#else
        const char *e = getenv("TUROK_TICK_FPS"); s_tick = e ? atoi(e) : 30;
#endif
    }
    hold = turok_hold_fields(consumed, s_realstep ? s_offer : 0);
    /* PORT (headless audio testing): optional present-rate PACING. Headless (EGL) frames are driven
     * HERE (not the osRecvMesg pump), and run UNBOUNDED by default (fast bounded captures). The audio
     * thread renders in REAL TIME, so to capture SFX/music headlessly the game must also run at real
     * time — set TUROK_FPS=<n> to cap the present rate. Default 0 = unbounded (existing render tests
     * unaffected). (The SDL2 path paces in osRecvMesg instead; headless never hits that branch.) */
    {
        static int s_pfps = -2;
        if (s_pfps == -2) {
#ifdef PLATFORM_3DS
            /* 3DS: present-rate cap from turok.cfg `fps`. Default 30 = a deterministic, beat-free
             * lock (the ARM11 single-thread software renderer can't reliably sustain 60, so an
             * uncapped vsync collapses toward ~30 and BEATS against the 30Hz logic tick = the judder).
             * Set `fps 60` in turok.cfg to try for 60 if a level sustains it; `fps 0` = uncapped/vsync. */
            extern int g_cfg_fps; s_pfps = (g_cfg_fps >= 0) ? g_cfg_fps : 30;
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
    /* PORT: decouple the game LOGIC tick rate (TUROK_TICK_FPS, default 30 = Turok's native step — its
     * frame_increment is sized for 30fps) from the render/present rate. This is THE per-frame present;
     * advance the logic only when ~1/TICK_FPS sec has really elapsed (g_turok_logic_tick=1), else the
     * next CEngineApp__UpdateGAME forces frame_increment=0 and the frame just re-presents the same
     * state. Without this the 30fps-sized step was applied at the 60fps render rate -> game ran ~2x too
     * fast. TUROK_TICK_FPS=0 = logic every frame (old behaviour); higher = faster, lower = slower. */
    {
#if defined(PLATFORM_PORT) && !defined(PLATFORM_3DS)
        if (DETTICK_ON()) {
            /* DETTICK: counter-driven tick, see the block comment above turok_render_alpha. */
            extern void turok_statehash_emit(unsigned present);
            int div = dettick_div(), k;
            if (g_turok_logic_tick && g_dettick_n) turok_statehash_emit(g_dettick_n);  /* state after the tick just run */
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
                    /* PHASE-ACCUMULATE: advance the tick time by exactly one span, NOT to 'now'.
                     * Reseeding to 'now' every fire re-randomises the phase, so when the tick interval
                     * equals the v-sync frame time (TICK_FPS == monitor Hz, e.g. 60 on a 60Hz panel) tiny
                     * jitter makes "el >= interval" pass-or-fail unpredictably -> randomly skipped ticks =
                     * a ~30Hz-feeling beat. Advancing by one interval keeps the cadence locked to real time
                     * and self-corrects, so 60Hz logic ticks cleanly against 60Hz v-sync. */
                    g_tick_last.tv_nsec += g_tick_span_ns;
                    while (g_tick_last.tv_nsec >= 1000000000L) { g_tick_last.tv_nsec -= 1000000000L; g_tick_last.tv_sec++; }
                    /* If a slow frame left us a whole interval behind, don't bank a backlog (we run at most
                     * one logic tick per present) — snap forward so we don't fast-forward to "catch up". */
                    { long long beh = port_elapsed_ns(&now, &g_tick_last);
                      if (beh >= g_tick_span_ns) g_tick_last = now; }
                } else g_turok_logic_tick_next = 0;
            }
        } else { g_turok_logic_tick_next = 1; g_tick_interval_ns = 0; }
        }
    }
    /* PORT: N64 FIELD ACCOUNTING (perf/o3ds-60fps). On the N64 the scheduler's RDP-done handler
     * (sched.c:617-620) recorded how many vblank fields each frame actually took (n_fields, with the
     * three previous frames kept), and CEngineApp__UpdateGAME sized the next logic step from them:
     * frame_increment = REFRESHES_TO_FRAME_INC(CALC_FRAMERATE(2), refresh_rate) (tengine.c:3862,
     * ~5145) - the mean of the three smallest of the last four, floored at 2 fields. That is how the
     * original kept real game speed when a scene dropped below 30 fps. The scheduler thread never
     * runs in the port (sched.c:207), so n_fields stayed 0, CALC_FRAMERATE always returned its floor
     * of 2, and every logic step was a fixed 1/30 s: at 20 fps the whole game ran at 2/3 speed (the
     * Old-3DS "slow motion"). Restore it: on every present, offer the engine the whole fields of wall
     * time not yet stepped (turok_realstep_fields: the budget, the debt, the hitch rule; the fields the
     * engine stepped are counted in g_turok_step_fields where each step is applied, UpdateGAME and
     * PrepareFrame; tools/test_realstep.c checks it with CALC_FRAMERATE at every minimum).
     * One 64-bit divide per present; integer only (T2K R2/R4/R11 concern hot loops, not this). */
    if (s_realstep) {   /* every present: render-only frames add owed time, the next logic step takes it */
        extern unsigned long n_fields, n_l_fields, n_ll_fields, n_lll_fields;
        static struct timespec s_flast = {0, 0};
        struct timespec now; port_mono(&now);
        if (s_flast.tv_sec) {
            long long el = port_elapsed_ns(&now, &s_flast);
            static long long s_owed;                             /* wall time not yet stepped, ns (< 0: debt) */
            long long f = turok_realstep_fields(el, field_ns, consumed, &s_owed);
            /* CALC_FRAMERATE (tengine.c) averages the last four counts after dropping the largest,
             * which under uneven frame times loses time: measured 63 % game speed at ~12 fps on the
             * Old 3DS. Filling the history with this offer makes it return max(min, f) exactly. */
            n_fields = n_l_fields = n_ll_fields = n_lll_fields = (unsigned long)f;
            s_offer = f;
        }
        s_flast = now;
    }
    }
#endif
    g_turok_phase = "present";   /* watchdog: in the GPU submit/present (a wedge here = stuck on the GPU) */
    turokGfxEndFrame();          /* finish + present this frame's Fast3D rendering */
    HWI_MARK(tail, 0);           /* the harness `tail` bucket: video swap, start-frame, audio flush */
    turokVideoSwap(frameBuf);    /* frame count; capture PNG if requested; longjmp at max */
    turokGfxStartFrame();        /* open the next frame */
    g_turok_phase = "game";      /* watchdog: about to run the next frame's GAME update (collision/AI/camera) */
    g_turok_hb++;                /* heartbeat: the audio-thread watchdog reads this to detect a stall */
#ifdef PLATFORM_3DS
    { extern void audioFlushReport(void); audioFlushReport(); }   /* audio-thread report, written HERE (never SD I/O on the audio thread) */
#else
    { extern void turokVoiceReport(void); turokVoiceReport(); }   /* voice-pack misses the synth thread recorded */
#endif
    HWI_MARK(frame, 0);
#ifdef PLATFORM_3DS
    { extern void plat3dsBootLogFrame(void); plat3dsBootLogFrame(); }  /* commit batched SD handle */
#endif
}
s32  osDpSetNextBuffer(void *p, u64 sz)              { (void)p;(void)sz; return 0; }

/* ---- AI (audio out) — host DAC replacement (audio.c sink, PD/banjo contract) ---- */
extern void audioSetNextBuffer(const s16 *buf, u32 len);   /* stash; audioEndFrame() pushes */
extern s32  audioGetBytesBuffered(void);

s32 osAiSetNextBuffer(void *buf, u32 sz) { audioSetNextBuffer((const s16 *)buf, sz); return 0; }
u32 osAiGetLength(void)                  { return (u32)audioGetBytesBuffered(); }
u32 osAiGetStatus(void)                  { return 0; }
s32 osAiSetFrequency(u32 f)              { return (s32)f; }   /* device rate is fixed at audioInit (PD model) */

/* ---- controllers — no input at M1 -------------------------------------- */
s32 osContInit(OSMesgQueue *mq, u8 *bitpattern, OSContStatus *st)
{ (void)mq; if (bitpattern) *bitpattern = 1; if (st) memset(st, 0, sizeof(*st)); return 0; }
s32  osContStartReadData(OSMesgQueue *mq)
{
    /* PORT: post the registered SI-event message so the loop reads the controller this frame.
     * SIMGATE: jam it to the FRONT of the queue. On the N64 the SI read completes within the frame, so
     * the CONTROLLER_MSG arrives before the next frame's update and the pad is read every frame. Here the
     * frame queue already holds the next RETRACE+DONE when UpdateGAME requests the read, so an appended
     * message landed after the next update, which then saw cntrlReadInProg still set and skipped its
     * request: at fps == tick the pad was read every OTHER logic step, while at fps > tick the render-only
     * frame let it catch up and it was read every step. Jamming restores one read per logic step at any
     * fps/tick ratio. */
    if (g_si_msg) osJamMesg(g_si_mq ? g_si_mq : mq, g_si_msg, OS_MESG_NOBLOCK);
    return 0;
}
extern s32 inputReadController(s32 idx, void *npad); /* input.c: fill controller 0's pad (PD/banjo contract) */
void osContGetReadData(OSContPad *pad)               { if (pad) inputReadController(0, pad); }

/* ---- Controller Pak (PFS) backed by a FILE ------------------------------
 * No Controller Pak hardware exists on the host targets, so the N64 save system (the save points + the in-game
 * save/load screens, control.c/loadsave.c) is left UNCHANGED and its pak I/O is redirected to a host file: a
 * "virtual pak" — a small directory of fixed-size file slots — persisted verbatim. The game does the exact same
 * osPfsAllocateFile / osPfsReadWriteFile(PFS_WRITE) on save and osPfsReadWriteFile(PFS_READ) on load; it just
 * lands in turok.pak instead of a Controller Pak. PC: $TUROK_PAK or ./turok.pak ; 3DS: sdmc:/3ds/turok/turok.pak. */
/* declare the libc fns we use directly — <string.h> conflicts with os_shim's N64-style bzero/bcmp externs. */
extern void *memcpy(void *, const void *, size_t);
extern void *memset(void *, int, size_t);
extern int   memcmp(const void *, const void *, size_t);
#ifndef PFS_INITIALIZED
#define PFS_INITIALIZED 0x1
#endif
#define VPAK_FILES   8             /* save slots (the N64 pak fits only a few 7KB Turok saves) */
#define VPAK_SLOTSZ  8192          /* max bytes per file — a Turok save is up to PERSISTANT_DATA_MAX_SIZE (7000)
                                      rounded to 256-byte pages = 7168; 8192 (32 pages) gives headroom */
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
/* PC: provide the N64 OSTime clock. On 3DS this name COLLIDES with libctru's own osGetTime, which libctru
 * calls INTERNALLY during __appInit (service-response timeouts) — overriding it with this (different
 * units/epoch) made those waits never complete = a silent pre-main HANG. So on 3DS we DON'T define it;
 * libctru's osGetTime serves both libctru and the game (the game uses it only for coarse/relative timing,
 * and the cooperative frame pump drives real frame timing via clock_gettime, not osGetTime). */
OSTime osGetTime(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    /* N64 counter is ~46.875 MHz; scale host ns to that domain */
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
