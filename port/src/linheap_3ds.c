/*
 * linheap_3ds.c — the ONE lock for the 3DS linear (GPU/FCRAM) heap (GBI-free 3DS-5b).
 *
 * WHY THIS FILE EXISTS
 * --------------------
 * libctru's linear allocator — `linearAlloc` / `linearMemAlign` / `linearFree`, and everything built
 * on them (`C3D_TexInit` / `C3D_TexInitMipmap` / `C3D_TexDelete`, `C3D_BufNew`, ndsp wave buffers you
 * allocate yourself) — keeps its free list in a red-black tree and takes NO lock of any kind. Two
 * threads that allocate at the same time corrupt that tree, and the failure surfaces LATER and
 * SOMEWHERE ELSE: a NULL-child data abort inside `rbtree_rotate` under `linearFree`, or a silent
 * infinite walk = a hang with no crash dump. Vault pattern:
 *   30-architecture/patterns/3ds-linearalloc-has-no-lock-every-caller-must-take-the-same-one.md
 *
 * This port has three threads that reach the heap, not one:
 *   1. the MAIN thread — every mesh build/free in `port/src/tgfx_c3d.c`, every native texture decode
 *      (`c3d_tex_upload` -> `C3D_TexInit`), plus the Fast3D arm's own texture uploads in
 *      `port/fast3d/gfx_citro3d.cpp` (`C3D_TexInit`/`C3D_TexInitMipmap`/`C3D_TexDelete`);
 *   2. the FACADE-BAKE WORKER thread (`gfx_citro3d.cpp` `bakeWorkerMain`, armed by `turok.cfg bake 1`)
 *      — it calls `C3D_TexDelete` + `C3D_TexInit(Mipmap)` + `linearFree(job.src)` while the main
 *      thread is doing the same thing for a different slot. That is Perfect Dark's §44.88 crash
 *      (`dfsr=5 far=0x4`, PC in `rbtree_rotate <- rbtree_remove <- linearFree`) reproduced by
 *      construction — Turok inherited the worker when it vendored that backend;
 *   3. the AUDIO thread's init/teardown path (`port/src/audio_3ds.c` `linearAlloc` of the ndsp wave
 *      ring at `audioInit`, `linearFree` at `audioClose`). Both currently run on the main thread, which
 *      is why the race has not been observed there yet, but it is the same allocator.
 *
 * A lock added at the one call site you happen to know about does not protect the next one, so this
 * file takes the STRONG FORM the pattern recommends for new ports: the allocator itself is wrapped at
 * LINK time (`-Wl,--wrap=linearAlloc,--wrap=linearMemAlign,--wrap=linearFree`, see Makefile.3ds), which
 * redirects references from EVERY input object including `libcitro3d.a` — so `C3D_TexInit`'s internal
 * `linearAlloc` is covered without a single call-site edit, and a caller written next year cannot
 * bypass it by forgetting `tgfx_linheap_lock()`.
 *
 * WHY NO INIT CALL. `_LOCK_RECURSIVE_T`'s initializer is all-zero (`sys/lock.h`:
 * `#define __LOCK_INITIALIZER_RECURSIVE ((_LOCK_RECURSIVE_T){0,0,0})`), so this file's static lock is
 * live the moment the image is loaded — including for any allocation that happens before `main` or
 * before a constructor runs. That is deliberate: Perfect Dark's second instance of this bug was an
 * init that ran too late (`gfx_citro3d_lin_lock` was only initialised inside renderer init, so
 * everything allocating before it used an uninitialised lock). There is no init step here that can be
 * ordered wrong.
 *
 * ★ THE TWO-ARM STRESS TEST (`turok.cfg linstress <seconds>`, default 0 = off). A lock nobody has seen
 * fail without is a hope, so this file also carries the falsification harness the pattern asks for: the
 * main thread and one side thread (New 3DS app core 2 / OG syscore 1) both churn
 * `linearAlloc`/`linearFree` of 256 B..16 KB blocks with a tag in each block's first and last word
 * checked before the free, for N seconds, printing a per-second progress line and a verdict. Run it
 * twice: `linlock 1` (the shipped config) must be CLEAN with the free space restored to the byte, and
 * `linlock 0` (wrappers present, lock skipped — the control arm, Perfect Dark's `PD_GPUHEAP_WRAP=0`)
 * must corrupt or die. The only difference between the arms is the lock.
 *
 * ★ WHAT THIS FILE DOES NOT COVER (seen and measured, deliberately out of scope):
 *   - `vramAlloc`/`vramFree` (libctru's VRAM heap, used by `C3D_TexInitVRAM` for render targets). It is
 *     the same kind of unlocked allocator, but every current caller is the main thread at init, so
 *     there is no concurrent caller to protect yet; wrap it the same way the day one appears.
 *   - LIFETIME discipline (the `tgfx_c3d.c` mesh table is allocated at record time with no consumer
 *     yet). Locking says nothing about how much is held; the linear rule for that is 3DS-5's budget
 *     note measured by the `[tgfx3ds] seam live: … linear=…KB total=…KB` instrument.
 */
#if defined(PLATFORM_3DS)

#include <3ds.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

extern void plat3dsBootLog(const char *msg);

/* turok.cfg flags (config.c — shared loader/saver, so PC parses them harmlessly too). */
extern int g_cfg_linlock;     /* 1 = the wrappers take the heap lock (DEFAULT) */
extern int g_cfg_linstress;   /* >0 = run the two-thread churn test for this many seconds at boot */

/* -------------------------------------------------------------------------------------------- */
/* the lock                                                                                      */
/* -------------------------------------------------------------------------------------------- */

/* Static, BSS-zero => already in the `__LOCK_INITIALIZER_RECURSIVE` state (see the header comment).
 * Recursive because libctro3d nests: `C3D_TexInitMipmap` allocates several times per call, and
 * `linearAlloc` itself reaches `linearMemAlign` inside the library. */
static RecursiveLock s_linLock;

void tgfx_linheap_lock(void)
{
    if (g_cfg_linlock) RecursiveLock_Lock(&s_linLock);
}

void tgfx_linheap_unlock(void)
{
    if (g_cfg_linlock) RecursiveLock_Unlock(&s_linLock);
}

/* -------------------------------------------------------------------------------------------- */
/* the link-time wrappers (strong form — covers every caller, incl. libcitro3d.a internals)       */
/* -------------------------------------------------------------------------------------------- */

extern void *__real_linearAlloc(size_t size);
extern void *__real_linearMemAlign(size_t size, size_t alignment);
extern void  __real_linearFree(void *p);

extern u32 __ctru_linear_heap, __ctru_linear_heap_size;

/* ★ TRIPWIRE. libctru's linear pool covers EXACTLY [__ctru_linear_heap, +__ctru_linear_heap_size),
 * so a pointer outside that range is not a small allocation — it is a heap that does not exist.
 * This port shipped exactly that bug: the boot split skipped svcControlMemory, __ctru_linear_heap
 * was 0, and the first texture landed on the program's own .text (0x00100000). Catch it here, at
 * the source, instead of three instructions later as a hang with no dump. */
static void linheap_tripwire(void *p)
{
    if (!p) return;
    /* size 0 means the split has not run yet (crt0 / libc-init callers). There is no declared extent
     * to be inside then and nothing can be broken by it, so there is nothing to catch. */
    if (__ctru_linear_heap_size == 0u) return;
    /* ★ A zero BASE with a non-zero size is the exact shape of the boot bug this guard exists for
     * (lin was never mapped -> pool at VA 0 -> the first texture landed on .text at 0x00100000).
     * Range membership alone CANNOT catch that: 0x100000 is genuinely inside [0, 0x292000). The base
     * has to be rejected on its own, or the guard misses the one bug it was written for. */
    if (__ctru_linear_heap == 0u ||
        (uintptr_t)p < (uintptr_t)__ctru_linear_heap ||
        (uintptr_t)p >= (uintptr_t)__ctru_linear_heap + __ctru_linear_heap_size)
        svcBreak(USERBREAK_PANIC);
}

void *__wrap_linearAlloc(size_t size)
{
    void *p;
    tgfx_linheap_lock();
    p = __real_linearAlloc(size);
    tgfx_linheap_unlock();
    linheap_tripwire(p);
    return p;
}

void *__wrap_linearMemAlign(size_t size, size_t alignment)
{
    void *p;
    tgfx_linheap_lock();
    p = __real_linearMemAlign(size, alignment);
    tgfx_linheap_unlock();
    linheap_tripwire(p);
    return p;
}

void __wrap_linearFree(void *p)
{
    tgfx_linheap_lock();
    __real_linearFree(p);
    tgfx_linheap_unlock();
}

/* -------------------------------------------------------------------------------------------- */
/* the two-arm stress test                                                                       */
/* -------------------------------------------------------------------------------------------- */

#define LS_MIN_BLK   256u
#define LS_MAX_BLK   (16u * 1024u)
#define LS_TAG0      0x54u   /* 'T' — deliberately not a pointer-shaped word */
#define LS_TAG1      0x4Cu   /* 'L' */

static volatile int      s_Stop;
static volatile unsigned s_Corrupt;     /* bit0 free-space not restored, bit1 alloc failed,
                                           bit2 a tag was clobbered, bit3 side thread never ran */
static volatile unsigned s_MainOps, s_SideOps;

/* One alloc/tag/query/free cycle. `seed` carries the PRNG state so each thread walks a different
 * size sequence (identical sequences would make the two threads collide far less often). */
static void ls_once(unsigned *seed)
{
    uint32_t *a, *b;
    size_t sa, sb, i;

    *seed = (*seed) * 1103515245u + 12345u;
    sa = LS_MIN_BLK + (((*seed) >> 8) % 512u) * 32u;          /* 256 .. 16608, 32-byte steps */
    *seed = (*seed) * 1103515245u + 12345u;
    sb = LS_MIN_BLK + (((*seed) >> 8) % 512u) * 32u;

    a = (uint32_t *)linearAlloc(sa);
    b = (uint32_t *)linearAlloc(sb);
    if (!a || !b) {
        /* Either the heap genuinely ran out (the other thread is holding a lot) or an allocation
         * returned a block overlapping one already live. Both are the failure this test hunts. */
        s_Corrupt |= 2u;
        if (a) linearFree(a);
        if (b) linearFree(b);
        return;
    }
    a[0] = LS_TAG0; a[sa / 4u - 1u] = LS_TAG1;
    b[0] = LS_TAG0; b[sb / 4u - 1u] = LS_TAG1;

    (void)linearSpaceFree();                                  /* a free-space tree walk, unlocked */

    if (a[0] != LS_TAG0 || a[sa / 4u - 1u] != LS_TAG1 ||
        b[0] != LS_TAG0 || b[sb / 4u - 1u] != LS_TAG1)
        s_Corrupt |= 4u;

    /* Fill the middle with a pattern that differs per block so a partial overlap is also visible. */
    for (i = 1; i + 1 < sa / 4u; i++) a[i] = (uint32_t)(size_t)a + i;
    for (i = 1; i + 1 < sa / 4u; i++)
        if (a[i] != (uint32_t)(size_t)a + i) { s_Corrupt |= 4u; break; }

    linearFree(b);
    linearFree(a);
}

static void ls_side_main(void *arg)
{
    unsigned seed = 0x1234567u, n = 0;
    (void)arg;
    while (!s_Stop) { ls_once(&seed); n++; s_SideOps = n; }
    s_SideOps = n;
}

void tgfx_linheap_stress(int seconds)
{
    Thread   th;
    unsigned seed = 0x9E3779B9u, n = 0, lastsec = 0;
    u32      free0, free1;
    u64      t0;
    bool     isN3ds = false;
    int      core;
    char     buf[192];
    void    *warm;

    if (seconds <= 0) return;

    s_Stop = 0; s_Corrupt = 0; s_MainOps = s_SideOps = 0;

    /* ★ TWO ACCOUNTING TRAPS this harness hit on its first run, both of which produced a bogus
     * "free space not restored" CORRUPT bit while the churn itself was clean:
     *  (1) the FIRST `linearSpaceFree()` of the process returned 0 — libctru's linear allocator reports
     *      nothing until its first real allocation has initialised it. So force that first allocation
     *      here, before the baseline is taken.
     *  (2) `threadCreate` puts the new thread's stack on the LINEAR heap, so a baseline taken before
     *      the side thread exists is ~16 KB short of the post-join baseline (and the sample read after
     *      `threadFree` is 16 KB high). Take the baseline AFTER the thread exists, and the final sample
     *      after `threadJoin` but BEFORE `threadFree` — same bytes accounted in both. */
    warm = linearAlloc(64);
    if (warm) linearFree(warm);

    APT_CheckNew3DS(&isN3ds);
    core = isN3ds ? 2 : 1;                    /* New 3DS spare app core / OG syscore */
    if (core == 1) APT_SetAppCpuTimeLimit(30);
    th = threadCreate(ls_side_main, NULL, 16 * 1024, 0x30, core, false);
    if (!th) th = threadCreate(ls_side_main, NULL, 16 * 1024, 0x30, -2, false);   /* app core */

    free0 = linearSpaceFree();

    snprintf(buf, sizeof buf,
             "[linstress] start: %ds lock=%d side_core=%d free0=%uB",
             seconds, g_cfg_linlock, th ? core : -2, (unsigned)free0);
    plat3dsBootLog(buf);

    t0 = osGetTime();
    for (;;) {
        u64 el;
        ls_once(&seed);
        n++;
        el = osGetTime() - t0;
        if ((unsigned)(el / 1000u) != lastsec) {
            lastsec = (unsigned)(el / 1000u);
            snprintf(buf, sizeof buf, "[linstress] t=%us main=%u side=%u corrupt=%u free=%uB",
                     lastsec, n, s_SideOps, (unsigned)s_Corrupt, (unsigned)linearSpaceFree());
            plat3dsBootLog(buf);
        }
        if (el >= (u64)seconds * 1000u) break;
    }
    s_Stop = 1;
    s_MainOps = n;
    if (th) threadJoin(th, U64_MAX);
    else    s_Corrupt |= 8u;                 /* no side thread = no contention = no evidence */

    free1 = linearSpaceFree();
    if (th) threadFree(th);                  /* free the stack only AFTER free1 (see the note above) */
    if (free1 != free0) {
        s_Corrupt |= 1u;
        /* A non-restored free space can still be a legitimate OOM bounce; leave the numbers visible
         * rather than guessing which. The verdict line carries both. */
    }
    if (th && s_SideOps == 0) s_Corrupt |= 8u;

    snprintf(buf, sizeof buf,
             "[linstress] %s lock=%d main=%u side=%u free=%u/%u corrupt=0x%x",
             s_Corrupt ? "CORRUPT" : "CLEAN", g_cfg_linlock,
             s_MainOps, s_SideOps, (unsigned)free0, (unsigned)free1, (unsigned)s_Corrupt);
    plat3dsBootLog(buf);
}

#endif /* PLATFORM_3DS */
