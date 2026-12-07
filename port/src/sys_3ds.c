/*
 * sys_3ds.c — Turok 3DS system layer: stack size, the on-device diagnostic log, framebuffer capture.
 *
 * The whole N64 boot (boot() -> mainproc()) runs INLINE on the single 3dsx main thread (the libultra
 * shim's osStartThread is a cooperative no-op), and the deep cart/asset loader chain overflows libctru's
 * default 32 KB stack -> heap free-list corruption / data-abort. Override __stacksize__ to 2 MB (both
 * sibling 3DS ports do this).
 *
 * plat3dsBootLog is THE on-hardware trace channel (a .3dsx has no visible stdout): append+flush to
 * sdmc:/3ds/turok/boot.log every line (so a data-abort can't lose the trail) + svcOutputDebugString
 * (Luma / Mandarine log). It's the equivalent of the PC build's stderr trace; gfx_citro3d.cpp calls it.
 */
#ifdef PLATFORM_3DS
#include <3ds.h>
#include <malloc.h>
#include <reent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "net3ds_log.h"

void plat3dsBootLog(const char *msg);

/* 2 MB; overrides libctru's WEAK 32 KB default. */
unsigned int __stacksize__ = 2 * 1024 * 1024;

/* ★★ HEAP HEADROOM OVERRIDE (weak-override of libctru's __system_allocateHeaps, same mechanism as
 * __stacksize__). THE 3DS-BOOT FIX: libctru's DEFAULT __system_allocateHeaps grabs ALL remaining
 * application FCRAM (main heap = free - 32 MB linear), so Turok's ~16 MB BSS + 75.8 MB main + 32 MB
 * linear = ~124 MB = 100% of the New-3DS application region, ZERO headroom. The very next kernel
 * allocation — svcCreateThread for libctru aptInit's APT event-handler thread (the 2nd thread) needs
 * to map the new thread's TLS page from FCRAM — then has nowhere to go and HANGS pre-main. (Pinned via
 * gdb-on-Mandarine: boot reaches aptInit -> APT_GetLockHandle/Initialize OK -> threadCreate's memalign
 * OK -> svcCreateThread hangs; Perfect Dark, which DOES cap its heaps, creates the same thread and
 * boots.) Fix: leave a fixed FCRAM SAFETY margin unmapped so the kernel can create threads + map the
 * GSP/APT shared memory. Turok's big pools are static BSS, not malloc, so a modest main heap is plenty.
 * 3DS-only; PC is unaffected. */
extern char* fake_heap_start;
extern char* fake_heap_end;
extern u32 __ctru_heap, __ctru_heap_size, __ctru_linear_heap, __ctru_linear_heap_size;

/* ★ BOOT-TIME HEAP-SPLIT TELEMETRY. __system_allocateHeaps runs before any filesystem or socket
 * exists, so it cannot log. It records the split here and gfx_citro3d_init prints it as `[heap] ...`
 * once the log channel is up. This is what found the 3DS boot hang: it printed linBase=0x00000000,
 * i.e. the linear heap had never been mapped at all. Keep it — a wrong split is otherwise invisible
 * until the GPU writes over the code segment. */
u32 g_heapAvail, g_heapUsable, g_heapLinWant, g_heapLin, g_heapLinTries;
u32 g_heapLinBase, g_heapMain, g_heapMainSize, g_heapAppBase;

void __system_allocateHeaps(void)   /* strong -> overrides libctru's weak default */
{
    u32 avail = osGetMemRegionFree(MEMREGION_APPLICATION) & ~0xFFFu;
    /* No osGetMemRegionAddress in this libctru; the address of this very function is the honest
     * proxy for "where the image's .text actually landed". */
    g_heapAppBase = (u32)(uintptr_t)&__system_allocateHeaps;
    g_heapAvail = avail;

    /* FCRAM left UNMAPPED for kernel thread-TLS + shared-mem maps. It used to be a FLAT 16 MB, which
     * is fine on a New 3DS (~124 MB) and ruinous on an Old 3DS: measured on the appliance, `avail`
     * there is ~25 MB after this ~40 MB image, and a flat 16 MB margin tripped the `avail/2` branch
     * below and starved the GPU heap.
     * ★ Clamped, not stepped. An earlier revision used `avail >= 48MB ? 16MB : avail/8`, which is
     * NON-MONOTONIC: at avail=47 MB the margin was ~5.9 MB and at 48 MB it jumped to 16 MB, so the
     * linear heap LOST ~9 MB as the region grew. A tier cliff is the same class of bug as the flat
     * constant that caused this hang, so the margin now rises smoothly and saturates. */
    u32 SAFETY = (avail / 8u) & ~0xFFFu;
    if (SAFETY < (2u << 20)) SAFETY = (2u << 20);
    if (SAFETY > (16u << 20)) SAFETY = (16u << 20);
    /* ★ OG-3DS (regular 64MB) has a much smaller `avail` than a New 3DS (124MB), so its GPU/linear heap is
     * tight even with the lomem 16-bit textures. Trim the main-heap reserve on OG to hand the linear heap
     * more room; main only holds audio banks + misc malloc (~5MB; the big game pools are static BSS), so
     * 10MB is plenty. On a New 3DS the linear heap hits LIN_CAP first, so the larger reserve is unchanged.
     * ★ Ramped, not stepped. The old `avail < 80MB ? 10MB : 16MB` made the linear heap SHRINK as the region
     * grew (avail 79MB -> lin 56MB capped; 80MB -> lin 54MB). Same cliff class as the SAFETY bug below. */
    u32 MAIN_RSV = (avail / 8u) & ~0xFFFu;
    if (MAIN_RSV < (10u * 1024u * 1024u)) MAIN_RSV = (10u * 1024u * 1024u);
    if (MAIN_RSV > (16u * 1024u * 1024u)) MAIN_RSV = (16u * 1024u * 1024u);
    const u32 LIN_CAP  = 56u * 1024u * 1024u;  /* ★ GPU/LINEAR heap = where Citro3D textures live (gfx_citro3d's "scratch ram").
                                                * Was 24 MB (a conservative cap from the boot investigation — but the ACTUAL boot
                                                * fix was the memset override, not heap headroom). 24 MB is too small for a
                                                * texture-heavy area's working set -> C3D_TexInit OOMs -> stale/garbage texture
                                                * slots = the "texture corruption after a while". Give it the lion's share. */

    u32 usable = (avail > SAFETY + (2u << 20)) ? (avail - SAFETY) : (avail / 2u);
    /* Hand the GPU/linear heap everything past a small main-heap reserve, capped at LIN_CAP.
     * ★ The reserve is clamped to half of `usable`, which is what makes this continuous. The old
     * `usable > MAIN_RSV ? usable - MAIN_RSV : usable/2` had a cliff: at usable = 10MB with a 10MB
     * reserve it took the `usable/2` branch and gave lin 5MB, but at usable = 10MB + 4KB it took the
     * other branch and gave lin 4KB — a 1280x drop for one extra page. Reserving at most half keeps
     * the two branches meeting, so `lin` never steps. */
    u32 main_rsv = (MAIN_RSV < usable / 2u) ? MAIN_RSV : (usable / 2u);
    u32 lin = usable - main_rsv;
    if (lin > LIN_CAP) lin = LIN_CAP;
    lin &= ~0xFFFu;
    /* Fail closed on a zero-size linear heap. Without this, a degenerate `avail` could hand
     * svcControlMemory a size of 0, and if that "succeeds" the port boots with a 0-byte GPU heap —
     * the same silent, unexplainable failure this function is now written to refuse. */
    if (lin == 0u) svcBreak(USERBREAK_PANIC);

    /* ★★ THE 3DS BOOT HANG (measured on the Old 3DS appliance, 2026-12-05).
     * The old shape was `while (lin >= 4MB && R_FAILED(svcControlMemory(...)))`. When the computed
     * `lin` came out BELOW 4 MB the body never ran: svcControlMemory was never called,
     * __ctru_linear_heap stayed 0, and libctru initialised the linear pool at VA 0x00000000 with
     * that size. Every linearAlloc then handed back an address inside the program's own image.
     * ★ The arithmetic confirms itself twice, which is what makes this a diagnosis and not a story:
     * citro3d's first allocation is its command buffer, C3D_DEFAULT_CMDBUF_SIZE*4 = 0x40000*4 =
     * 0x100000. From a pool based at 0 that single allocation (a) leaves the next free address at
     * EXACTLY 0x00100000 — which is what the probe returned and what C3D_TexInit was handed — and
     * (b) leaves linearSpaceFree() at 2,695,168 - 1,048,576 = EXACTLY the 1,646,592 the log shows.
     * Two independent numbers predicted, both exact.
     * ★ What is NOT established: that overwriting those 256 bytes hung the CPU specifically. There
     * is no fault handler on this target, so a data abort and a spin are equally silent, and the
     * page at 0x100000 also holds live ABI words and the head of __udivsi3. The write is bracketed
     * to the stop; the mechanism inside it is not pinned.
     * ★ Attribution, stated precisely. TWO changes here each independently remove the base-0 condition,
     * and the logs cannot separate them: raising `lin` above the old 4MB floor (adaptive SAFETY) makes
     * the OLD loop call svcControlMemory on its first pass, and always-attempting the mapping makes the
     * new code call it even at the old 2.69MB size. The after-run log shows tries=0, i.e. the first
     * attempt succeeded, so it proves nothing about which one mattered. What is NOT causal is the
     * tripwire: it catches, it does not fix. What SAFETY alone buys beyond the mapping is a heap big
     * enough to use — 12MB instead of the 2.69MB that always-attempt alone would have mapped. */
    g_heapUsable = usable;
    g_heapLinWant = lin;
    Result linRes = svcControlMemory(&__ctru_linear_heap, 0, 0, lin, MEMOP_ALLOC_LINEAR, MEMPERM_READWRITE);
    /* Halve on retry. This guarantees termination (strictly decreasing, with an explicit no-progress
     * break) and guarantees 1 MiB is reached whenever `lin` starts above 1 MiB. It does NOT guarantee
     * the largest workable size is found: halving assumes success is monotonic in size, so a size
     * between two halvings (e.g. 40MB between 56 and 28) is never tried. That is accepted — the retry
     * is a safety net, not a search. */
    while (R_FAILED(linRes) && lin > (1u << 20)) {
        u32 next = (lin / 2u) & ~0xFFFu;
        if (next < (1u << 20)) next = (1u << 20);
        if (next == lin) break;                       /* no progress possible — do not spin */
        g_heapLinTries++;
        lin = next;
        linRes = svcControlMemory(&__ctru_linear_heap, 0, 0, lin, MEMOP_ALLOC_LINEAR, MEMPERM_READWRITE);
    }
    if (R_FAILED(linRes)) svcBreak(USERBREAK_PANIC);   /* no linear heap => no GPU, do not continue */
    __ctru_linear_heap_size = lin;
    g_heapLin = lin;
    g_heapLinBase = (u32)__ctru_linear_heap;

    /* main (malloc) heap = the rest of `usable` (NOT all of `avail` — that's the whole point) */
    __ctru_heap = OS_HEAP_AREA_BEGIN;
    __ctru_heap_size = (usable - lin) & ~0xFFFu;
    g_heapMain = (u32)__ctru_heap;
    g_heapMainSize = (u32)__ctru_heap_size;
    u32 tmp = 0;
    if (R_FAILED(svcControlMemory(&tmp, __ctru_heap, 0, __ctru_heap_size, MEMOP_ALLOC, MEMPERM_READWRITE)))
        svcBreak(USERBREAK_PANIC);   /* can't run without a main heap */

    fake_heap_start = (char*)__ctru_heap;
    fake_heap_end   = fake_heap_start + __ctru_heap_size;

    /* ★ REQUIRED: an override REPLACES libctru's default, which initialises the mappable VA region;
     * we must too, or mappableAlloc() (gspInit's GSP shared memory, C3D) returns NULL -> abort. */
    mappableInit(OS_MAP_AREA_BEGIN, OS_MAP_AREA_END);
}

/* DIAGNOSTIC __appInit (strong override of libctru's weak one) — pin the pre-main boot hang.
 * Mirrors libctru's exact order (srvInit/aptInit/hidInit/fsInit/archiveMountSdmc) but with clean
 * function boundaries to gdb-breakpoint (no JIT-block imprecision inside libctru), PLUS a throwaway
 * test thread right after srvInit to answer: does svcCreateThread work AT ALL in Turok's process,
 * independent of APT? (svcOutputDebugString is NOT surfaced by Mandarine pre-sdmc, so these traces are
 * for on-HW/Luma + gdb-breakpoint anchors only.) Gated TUROK_DIAG_APPINIT so it's easy to drop. */
#ifdef TUROK_DIAG_APPINIT
extern Result archiveMountSdmc(void);
static void diag_trace(const char *s) { svcOutputDebugString(s, (int)strlen(s)); }
static void diag_testthread(void *arg) { (void)arg; }   /* returns immediately */
volatile Thread g_diag_testthread;   /* volatile so the result isn't optimised away (gdb reads it) */

void __appInit(void)
{
    diag_trace("TUROK_APPINIT:start");
    srvInit();                                   diag_trace("TUROK_APPINIT:srv");
    /* THE KEY TEST: a plain thread, before APT. If this hangs/returns NULL, svcCreateThread is broken
     * for Turok's process (memory/layout), independent of the APT event thread. */
    g_diag_testthread = threadCreate(diag_testthread, 0, 4096, 0x30, -2, true);  /* <-- bp after: read g_diag_testthread.
        FINDING (2026-06-21): this hangs in Mandarine for Turok's process — i.e. svcCreateThread hangs for ANY
        thread, before APT, independent of heap size / BSS size / JIT / core_id. PD does the identical call and
        boots ([New Thread 2]). On real HW/Luma this trace will show whether it's a Mandarine HLE limit or real. */
    diag_trace("TUROK_APPINIT:testthread");
    aptInit();                                   diag_trace("TUROK_APPINIT:apt");
    hidInit();                                   diag_trace("TUROK_APPINIT:hid");
    fsInit();                                    diag_trace("TUROK_APPINIT:fs");
    archiveMountSdmc();                          diag_trace("TUROK_APPINIT:sdmc");
    diag_trace("TUROK_APPINIT:done");
}
#endif /* TUROK_DIAG_APPINIT */

#define TUROK_BOOTLOG_DIR  "sdmc:/3ds/turok"
#define TUROK_BOOTLOG_PATH "sdmc:/3ds/turok/boot.log"

/* ---- MDK-style main-heap probe -------------------------------------------------------------
 * Turok's existing MEM heartbeat mostly describes the GPU/linear heap. It cannot distinguish
 * "bytes free" from "a block large enough for the next allocation is available", which is the
 * distinction that matters when a level/front-end transition fragments the newlib heap. This
 * mirrors ../mdk-sdl's heap_probe_3ds: mallinfo for arena/used/free, a high-water `peak`, a
 * 4 KiB-resolution largest-block bisection, and linearSpaceFree for the GPU heap. Trial blocks
 * are freed immediately under newlib's recursive allocator lock, so other threads cannot race a
 * trial allocation. The probe is gated by the existing diagnostic switches (debug/memlog) and
 * plat3dsBootLog applies its own debug gate as a second guard. */
static unsigned int s_heapPeak;

unsigned int plat3dsHeapLargestFree(void)
{
    struct _reent *r = _REENT;
    unsigned int lo = 0;
    unsigned int hi = (unsigned int) envGetHeapSize();

    if (hi == 0) return 0;
    __malloc_lock(r);
    while (hi - lo > 4096u) {
        unsigned int mid = lo + (hi - lo) / 2u;
        void *trial = _malloc_r(r, mid);
        if (trial) {
            _free_r(r, trial);
            lo = mid;
        } else {
            hi = mid;
        }
    }
    __malloc_unlock(r);
    return lo;
}

void plat3dsHeapProbe(const char *tag)
{
    extern int g_cfg_debug, g_cfg_memlog;
    struct mallinfo mi;
    unsigned int used, big;
    char b[224];

    if (!g_cfg_debug && !g_cfg_memlog) return;
    if (!tag) tag = "?";
    mi = mallinfo();
    used = (unsigned int) mi.uordblks;
    if (used > s_heapPeak) s_heapPeak = used;
    big = plat3dsHeapLargestFree();
    snprintf(b, sizeof b, "mem[%s]: cap=%u arena=%u used=%u free=%u big=%u peak=%u lin=%u",
             tag, (unsigned int) envGetHeapSize(), (unsigned int) mi.arena, used,
             (unsigned int) mi.fordblks, big, s_heapPeak, (unsigned int) linearSpaceFree());
    plat3dsBootLog(b);
}

/* Ensure the SD data directory exists so the save (turok.pak), settings (turok.cfg) and boot.log can be
 * written. On the .3dsx the player creates sdmc:/3ds/turok themselves to drop the ROM in, but the CIA bundles
 * the ROM in RomFS, so a fresh install may never have this folder — and fopen(...,"w"/"wb") does NOT create
 * it, so the first save/settings write would silently fail (the Perfect Dark "eeprom folder not created" bug).
 * mkdir is not recursive, so create both levels; EEXIST is fine (best-effort). Call once early at boot. */
void plat3dsEnsureDataDir(void)
{
    mkdir("sdmc:/3ds", 0777);
    mkdir(TUROK_BOOTLOG_DIR, 0777);
}

/* Batched-SD-handle state (file scope so both the writer and the frame-boundary
 * commit below share one lock and one handle). */
static FILE *s_logf = NULL;
static LightLock s_loglock;
static int s_loginit = 0;
static int s_logstarted = 0;

void plat3dsBootLog(const char *msg)
{
    /* Diagnostics OFF by default — a clean play build writes no boot.log / debug spam. Re-enable the
     * boot + trace logging with turok.cfg `debug 1`. (g_cfg_debug defaults 0; the few BL() lines before
     * turokConfigLoad runs are simply skipped, which is fine.) */
    extern int g_cfg_debug;
    if (!g_cfg_debug) return;
    if (!msg) return;

    /* ★ NET SINK (TUROK_NETLOG — see net3ds_log.h and the shared vault wire contract). When armed the
     * SD is taken OFF this path entirely. That preserves the property the per-line fopen below exists
     * for — the line has LEFT THE PROCESS before we return, so a data abort cannot lose the trail —
     * while removing the ~1-4 ms SD stall per line. That stall is not hypothetical: the sibling
     * Perfect Dark port twice mistook its own logging for a renderer/perf regression, and once for a
     * bake problem, before measuring it.
     *
     * HONEST LIMITATION: this send happens on the CALLING thread, not a drain thread as in PD. A
     * non-blocking sendto is microseconds, so it is a large improvement — but if this port ever logs
     * per-draw the way PD does, adopt PD's async staging buffer + drain thread as well. Batching is
     * what makes that cheap; per-line datagrams are merely cheap-ER.
     *
     * If the socket never armed, or nothing is listening, we fall through to exactly the old SD
     * behaviour. The daemon is never required. */
    if (net3dsNetActive()) {
        char line[288];
        int n = snprintf(line, sizeof(line), "%s\n", msg);
        if (n > 0) net3dsNetText(line, n > (int)sizeof(line) - 1 ? (int)sizeof(line) - 1 : n);
        net3dsNetTick();   /* HELLO/STAT heartbeat + host command pump */
        return;
    }

    svcOutputDebugString(msg, (int)strlen(msg));   /* Luma3DS / Mandarine debug console */
    /* ★ BATCHED SD HANDLE (hw-soak cycle C: 20x fopen+fclose = 4745ms, i.e. ~237ms
     * per line — the standing "~1-4ms" claim was off ~100x, and per-line
     * open/write/close turned the 3DS-6 census (~200 lines/frame) into ~47s of
     * pure logging per frame. The game was never slow; the instrument was.
     * Keep ONE handle open across frames and flush per line: the bytes still
     * leave libc every line (fflush). The CLOSE stays expensive (~237ms SD
     * transaction), so it runs every 30th present, at exit, and on watchdog
     * STALL — closing every frame hid a ~250ms/frame tax in the next frame's
     * game bucket (found via the game-split phase histogram, not the timers).
     * The independent audio-thread watchdog only ever holds the lock across a
     * µs fputs, so a hung main thread can still be reported. UDP-sink semantics
     * unchanged (when armed it still takes the SD entirely off this path). */
    if (!s_loginit) { LightLock_Init(&s_loglock); s_loginit = 1; }
    LightLock_Lock(&s_loglock);
    if (!s_logf) {
        if (!s_logstarted) mkdir(TUROK_BOOTLOG_DIR, 0777);  /* best-effort */
        s_logf = fopen(TUROK_BOOTLOG_PATH, s_logstarted ? "a" : "w");
        if (s_logf) s_logstarted = 1;
    }
    if (s_logf) { fputs(msg, s_logf); fputc('\n', s_logf); fflush(s_logf); }
    LightLock_Unlock(&s_loglock);
}

/* Commit the batched SD handle: flush + close so bytes reach the card, and the
 * next line reopens in append mode. Idempotent; safe from any thread. */
void plat3dsBootLogCommit(void)
{
    if (!s_loginit) return;
    LightLock_Lock(&s_loglock);
    if (s_logf) { fflush(s_logf); fclose(s_logf); s_logf = NULL; }
    LightLock_Unlock(&s_loglock);
}

/* Frame-boundary flush for the batched SD handle above. Flush (cheap: libc ->
 * FS) runs every frame; the CLOSE (one ~237ms SD transaction on this card)
 * runs every 30th present plus at exit (atexit, registered once) — closing
 * every frame turned the close into a ~250ms/frame tax hiding in the next
 * frame's game bucket. A main-thread hang between presents leaves the handle
 * open; the watchdog (audio thread) forces a commit with its STALL line, so
 * a hang is always on the card. Crash window: at most the uncommitted tail
 * (the fault itself is captured separately in turok_crash.log).
 * Called from osViSwapBuffer (os_shim.c) after the present, 3DS only. */
void plat3dsBootLogFrame(void)
{
    extern int g_cfg_debug;
    static unsigned n = 0;
    static int atexit_done = 0;
    if (!g_cfg_debug) return;
    if (!s_loginit) return;
    if (!atexit_done) { atexit(plat3dsBootLogCommit); atexit_done = 1; }
    LightLock_Lock(&s_loglock);
    if (s_logf) fflush(s_logf);
    LightLock_Unlock(&s_loglock);
    if ((++n % 30) == 0) plat3dsBootLogCommit();
}

#ifdef TUROK_HW_HARNESS
/* ============ hardware soak harness (TUROK_HW_HARNESS builds only) ============
 * Runbook: 20-runbooks/3ds-autonomous-hardware-profiling-loop.md (Obsidian vault).
 * Two halves: TUROK_AUTOQUIT (in gfx_3ds.c) takes the normal clean-exit path at
 * the deadline; the atexit handler below writes the run-complete marker and
 * chain-loads the netload stub so the console returns to its listener with no
 * human touching it. NEVER DoApplicationJump (wedged APT on Old 3DS, three
 * hardware runs) — exit(0) IS the transfer. Observability + loop tooling only:
 * nothing here changes what a run measures. Release builds never define
 * TUROK_HW_HARNESS (Makefile release guard). */
#define TUROK_HW_DONE_PATH "sdmc:/3ds/turok/hw_done.txt"

static void plat3dsHarnessDone(void)
{
    /* Marker FIRST (the host polls it over :8080 as the positive loop-closure
     * signal; 404-vs-200 is the discriminator), then chain-load the stub. */
    {   FILE *f = fopen(TUROK_HW_DONE_PATH, "w");
        if (f) {
            fprintf(f, "done tick=%llu\n", (unsigned long long) svcGetSystemTick());
            fflush(f); fclose(f);
        }
    }
    svcOutputDebugString("[hw] done marker written, chain-loading stub", 45);
    /* Game-side exit recipe (hbmenu pattern): SetTarget + FULL argv, then the
     * exit(0) that follows this atexit handler. Best-effort throughout: without
     * Luma's hb:ldr the process simply exits to the menu as usual. */
    {   static char argvbuf[0x400];
        const char *path = "/3ds/netload_stub.3dsx"; /* sdmc-relative, no prefix */
        Handle hbldr;
        u32 pathLen, *cmdbuf;
        Result rc;
        if (R_FAILED(svcConnectToPort(&hbldr, "hb:ldr"))) return;
        pathLen = (u32) strlen(path) + 1;
        cmdbuf = getThreadCommandBuffer();
        cmdbuf[0] = IPC_MakeHeader(2, 0, 2);
        cmdbuf[1] = IPC_Desc_StaticBuffer(pathLen, 0);
        cmdbuf[2] = (u32) path;
        rc = svcSendSyncRequest(hbldr);
        if (R_SUCCEEDED(rc)) rc = (Result) cmdbuf[1];
        if (R_FAILED(rc)) { svcCloseHandle(hbldr); return; }
        ((u32 *) argvbuf)[0] = 1;
        snprintf(argvbuf + 4, sizeof(argvbuf) - 4, "sdmc:%s", path);
        cmdbuf[0] = IPC_MakeHeader(3, 0, 2);
        cmdbuf[1] = IPC_Desc_StaticBuffer(sizeof(argvbuf), 1);
        cmdbuf[2] = (u32) argvbuf;
        rc = svcSendSyncRequest(hbldr);
        if (R_SUCCEEDED(rc)) rc = (Result) cmdbuf[1];
        svcCloseHandle(hbldr);
    }
}

/* Arm the harness at boot: consume any stale marker (a marker from a previous
 * run must not read as this run's completion) and register the exit handler. */
void plat3dsHarnessArm(void)
{
    remove(TUROK_HW_DONE_PATH);
    atexit(plat3dsHarnessDone);
    svcOutputDebugString("[hw] harness armed (autoquit + chainload)", 42);
#ifdef TUROK_HW_SDSELFTEST
    /* ★ SD-COST SELF-TEST (one line, harness only). Cycle B showed ~276ms per
     * boot.log line interval while the code comment claims ~1-4ms per SD line —
     * a 70-270x disagreement about the prime suspect for the ~15s/frame pace.
     * Time 20x (fopen-append + fclose, the exact plat3dsBootLog file pattern)
     * and report the total in ONE line, so the measurement itself costs one line. */
    {   u64 t0 = svcGetSystemTick();
        int i;
        for (i = 0; i < 20; i++) {
            FILE *f = fopen(TUROK_BOOTLOG_PATH, "a");
            if (f) fclose(f);
        }
        {   u64 dt = svcGetSystemTick() - t0;
            char b[96];
            extern int g_cfg_debug; g_cfg_debug = 1;  /* the result must land even if cfg says 0 */
            snprintf(b, sizeof b, "[hwtime] sdselftest 20x fopen(a)+fclose = %llums (%lluticks)",
                     (unsigned long long)(dt / (SYSCLOCK_ARM11 / 1000ULL)),
                     (unsigned long long)dt);
            plat3dsBootLog(b);
        }
    }
#endif
}

/* Present-pace probe (spec P0.2): per-frame macro-phase split, in ms.
 * Marks: last present -> first gfx task (game sim + staging), task -> SwapBuffer
 * entry (frame_open + replay_all: interp + per-draw plan/census/upload/draw),
 * EndFrame entry -> here (buffer submit + staging rewind + census reports +
 * capture check + next-frame open). Called from os_shim.c (task marks gfx,
 * SwapBuffer marks present entry and reports) and turok_gfx.c (EndFrame marks
 * end). Volume is bounded: a slow frame (>=500ms total) always logs, otherwise
 * every 10th present. Harness only. (Shared os_shim.c / turok_gfx.c must not
 * include <3ds.h> — the libultra u32 clash — so the ticks live here and callers
 * only extern the record/report entries, per the sibling-port pattern.) */
static u64 s_hwLast = 0, s_hwGfx = 0, s_hwPresent = 0, s_hwEnd = 0;
static u64 s_hwStage = 0, s_hwDrawP = 0, s_hwDrawS = 0, s_hwTexR = 0, s_hwTexD = 0, s_hwTexDec = 0, s_hwSim = 0, s_hwSimB = 0, s_hwSimT = 0, s_hwSimC = 0, s_hwSimG = 0, s_hwSimR = 0, s_hwSimM = 0;
static u64 s_hwUpd = 0;
static unsigned s_hwN = 0;
u64 plat3dsTick(void) { return svcGetSystemTick(); }
void plat3dsHwStageAdd(u64 dt) { s_hwStage += dt; }
void plat3dsHwDrawPartAdd(u64 dt) { s_hwDrawP += dt; }
void plat3dsHwDrawSectAdd(u64 dt) { s_hwDrawS += dt; }
void plat3dsHwTexReqAdd(u64 dt) { s_hwTexR += dt; }
void plat3dsHwTexDecAdd(u64 dt) { s_hwTexD += dt; }
void plat3dsHwTexDecodeAdd(u64 dt) { s_hwTexDec += dt; }
void plat3dsHwSimAdd(u64 dt) { s_hwSim += dt; }
void plat3dsHwSimTurokAdd(u64 dt) { s_hwSimT += dt; }
void plat3dsHwSimBAdd(u64 dt) { s_hwSimB += dt; }
void plat3dsHwSimCamAdd(u64 dt) { s_hwSimC += dt; }
void plat3dsHwSimGfxAdd(u64 dt) { s_hwSimG += dt; }
void plat3dsHwSimRegAdd(u64 dt) { s_hwSimR += dt; }
void plat3dsHwSimMusAdd(u64 dt) { s_hwSimM += dt; }
void plat3dsHwMarkUpdate(void)
{
    u64 now = svcGetSystemTick();
    if (s_hwUpd == 0 || s_hwUpd < s_hwLast) s_hwUpd = now;
}
void plat3dsHwMarkGfx(void)
{
    if (s_hwGfx == 0 || s_hwGfx < s_hwLast) s_hwGfx = svcGetSystemTick();
}
void plat3dsHwMarkPresent(void) { s_hwPresent = svcGetSystemTick(); }
void plat3dsHwMarkEnd(void) { s_hwEnd = svcGetSystemTick(); }
void plat3dsHwPresentTick(void)
{
    u64 now = svcGetSystemTick();
    u64 hz = SYSCLOCK_ARM11 / 1000ULL;
    unsigned n = ++s_hwN;
    /* Chronology per frame: task(turokGfxRun: open+replay_all) ... SwapBuffer entry
     * [MarkPresent] -> EndFrame entry [MarkEnd] -> VideoSwap/StartFrame -> here.
     * stage = CPU time inside the staging/replay choke points (record fill,
     * plan build, fog sample, expansion, VBO fill, draw submit); game-stage =
     * sim + record fill + texture decode + driver (everything else). */
    if (s_hwLast != 0 && s_hwGfx >= s_hwLast && s_hwPresent >= s_hwGfx && s_hwEnd >= s_hwPresent) {
        u64 game = s_hwGfx - s_hwLast, replay = s_hwPresent - s_hwGfx, end = now - s_hwEnd;
        unsigned tot = (unsigned)((now - s_hwLast) / hz);
        /* pump = PresentTick->UpdateGAME-entry (frame pump + dispatch + UpdateFrameData);
         * upd = UpdateGAME-entry->render-start (UpdateGAME head before SendGraphicsTask). */
        u64 pump = (s_hwUpd >= s_hwLast) ? s_hwUpd - s_hwLast : 0;
        u64 upd = (s_hwGfx >= s_hwUpd && s_hwUpd >= s_hwLast) ? s_hwGfx - s_hwUpd : 0;
        if (tot >= 500 || (n % 10) == 0) {
            char b[448];
            snprintf(b, sizeof b, "[hwtime] present #%u tot=%ums game=%ums replay=%ums end=%ums stage=%ums drawp=%ums draws=%ums texr=%ums texd=%ums texdec=%ums sim=%ums simB=%ums simT=%ums simC=%ums simG=%ums pump=%ums upd=%ums simR=%ums simM=%ums", n, tot,
                     (unsigned)(game / hz), (unsigned)(replay / hz), (unsigned)(end / hz),
                     (unsigned)(s_hwStage / hz), (unsigned)(s_hwDrawP / hz), (unsigned)(s_hwDrawS / hz),
                     (unsigned)(s_hwTexR / hz), (unsigned)(s_hwTexD / hz), (unsigned)(s_hwTexDec / hz),
                     (unsigned)(s_hwSim / hz), (unsigned)(s_hwSimB / hz), (unsigned)(s_hwSimT / hz),
                     (unsigned)(s_hwSimC / hz), (unsigned)(s_hwSimG / hz),
                     (unsigned)(pump / hz), (unsigned)(upd / hz),
                     (unsigned)(s_hwSimR / hz), (unsigned)(s_hwSimM / hz));
            plat3dsBootLog(b);
        }
    }
    s_hwLast = now; s_hwGfx = 0; s_hwPresent = 0; s_hwEnd = 0; s_hwStage = 0; s_hwDrawP = 0; s_hwDrawS = 0; s_hwTexR = 0; s_hwTexD = 0; s_hwTexDec = 0; s_hwSim = 0; s_hwSimB = 0; s_hwSimT = 0; s_hwSimC = 0; s_hwSimG = 0; s_hwSimR = 0; s_hwSimM = 0; s_hwUpd = 0;
}
#endif /* TUROK_HW_HARNESS */

/* Arm the UDP telemetry sink. Call from main() AFTER libctru init and after turokConfigLoad (so the
 * `debug` gate is known). MUST NOT be called earlier: socInit needs the heap and the soc:U service,
 * and on this platform creating anything before the C runtime is up is a documented crash class —
 * PD hit it exactly once, as a prefetch abort with the loader's path string in the program counter.
 * Failure is silent and harmless: net3dsNetActive() stays 0 and the SD path runs as before. */
void plat3dsNetLogInit(void)
{
    extern int g_cfg_debug;
    if (!g_cfg_debug) return;   /* same gate as plat3dsBootLog — a play build opens no socket */
    net3dsNetInit("turok", "sdmc:/3ds/turok/netlog.txt", "built=" __DATE__ " " __TIME__);
}

/* printf-style boot.log trace (debugging). Same `debug 1` gate (via plat3dsBootLog). */
#include <stdarg.h>
void plat3dsLogv(const char *fmt, ...)
{
    char buf[160];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
    plat3dsBootLog(buf);
}


/* Frame-locked top-screen capture (GBI-free 3DS-6). Writes a plain P6 PPM to `path` and logs the
 * dimensions / non-black count. This is deliberately NOT the emulator's wall-clock screenshot: the
 * screenshot is taken at whatever frame the host happens to see, so two Fast3D arms of the same scene
 * differed by mae 2.72 / 3.97 % (iter 124) — a noise floor above the PC gate. Capturing here, at a
 * render-frame index known to both arms, makes `mae` + `bad_pct` mean what they mean on PC.
 *
 * The guest framebuffer is BGR8 (gfxInit(GSP_BGR8_OES,...) in gfx_3ds.c), so swap R/B for a normal PPM.
 * C3D_FrameEnd submits the display transfer; wait one VBlank so the CPU reads the completed image, not a
 * tearing transfer. A failed fopen is logged rather than silently returning: absence must not read as zero.
 * `path` is fixed by turok_gfx.c (`sdmc:/3ds/turok/frame_capture.ppm`); the caller removes it before a run. */
int plat3dsCaptureTopFB(const char *path)
{
    u16 w = 0, h = 0;
    u8 *fb;
    long nonblack = 0, i, n;
    char b[160];
    char tmp[224];
    FILE *f;

    gspWaitForVBlank();
    fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &w, &h);
    if (!fb) {
        plat3dsBootLog("[capture] FAILED: gfxGetFramebuffer returned NULL");
        return -1;
    }
    n = (long)w * h * 3;
    /* Write a sibling temp then rename, so the host harness can never copy a half-written frame:
     * the published path only comes into existence after fclose (a partially written PPM was copied
     * on the first run: 278528 of 288015 bytes, which reads as "the arms differ"). */
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    f = fopen(tmp, "wb");
    if (!f) {
        snprintf(b, sizeof(b), "[capture] FAILED: fopen('%s')", tmp);
        plat3dsBootLog(b);
        return -2;
    }
    fprintf(f, "P6\n%u %u\n255\n", (unsigned)w, (unsigned)h);
    for (i = 0; i + 2 < n; i += 3) {
        unsigned char r = fb[i + 2], g = fb[i + 1], bl = fb[i];
        unsigned char rgb[3] = { r, g, bl };
        fwrite(rgb, 1, 3, f);
        if (r | g | bl) nonblack++;
    }
    fclose(f);
    remove(path);                       /* rename() on FAT is not guaranteed to replace */
    if (rename(tmp, path) != 0) {
        snprintf(b, sizeof(b), "[capture] FAILED: rename('%s' -> '%s')", tmp, path);
        plat3dsBootLog(b);
        return -3;
    }
    snprintf(b, sizeof(b), "[capture] frame-locked top-fb %ux%u nonblack=%ld -> %s",
             (unsigned)w, (unsigned)h, nonblack, path);
    plat3dsBootLog(b);
    return 0;
}

/* Pass the real newlib stderr (a macro here) to the global-symbol shim in stderr_3ds.c — the game's
 * port traces reference a global `stderr` symbol that newlib (macro) doesn't provide. */
void *plat3dsRealStderr(void) { return (void *)stderr; }

/* DIAGNOSTIC __appInit (libctru's EXACT order) + an SD trace AFTER sdmc mounts. This decides where the
 * pre-main hang is, since the SD log is the only readable channel and it needs sdmc:
 *   - "appInit: 5/5 OK" appears + "main: start" appears  -> it BOOTS.
 *   - "appInit: 5/5 OK" appears, "main: start" does NOT  -> hang is in init_array (a C++ global ctor:
 *     gfx_citro3d's std::unordered_map sShaderPool / the libstdc++ EH init) = the RENDERER.
 *   - NEITHER appears                                     -> hang is inside libctru __appInit. */
#endif /* PLATFORM_3DS */
