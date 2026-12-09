/*
 * tgfx_c3d.c — Citro3D (PICA200) backend for the GBI-free HAL (port/include/turok_gfx.h).
 *
 * 3DS only. Lives inside the SAME C3D frame the existing Fast3D/gfx_3ds window manager
 * opens (gfx_3ds owns C3D_FrameBegin/End + RenderTarget), so tgfx_begin_frame/end_frame are
 * no-ops and native draws composite into that frame.
 *
 * ★ SKELETON SCOPE (Phase 1, SPEC §4 step 1). This file lands the full HAL symbol set so
 * the 3DS build links with the native path switchable. The retained-mesh path (linearAlloc
 * VBO + C3D_BufInfo + a native PICA vertex shader for GPU T&L) and the per-combine C3D_TexEnv
 * preset table are intentionally NOT written yet — they are verified incrementally as S1
 * (mesh build) and S2 (material + draw) reach the 3DS target, against the PC GL oracle.
 *
 * Until then, mesh/texture creation store CPU copies (linearAlloc) keyed by content hash, and
 * draw/frame state calls are no-ops that don't touch C3D — so Fast3D keeps rendering unchanged
 * and there is no cross-backend C3D state fight (spec §7 risk row).
 *
 * ★ MATERIAL-KEY AUDIT (2026-11-29) — the checklist for the S2/C3D pass, measured rather than
 * assumed. `tgfx_gl.c` consumes 11 of the 13 `TGFX_MF_*` bits (FOG, LIGHTING, CULL_BACK, TEXGEN,
 * CLAMP_S/T, MIRROR_S/T, ALPHA_MASK, TEX_POINT, NO_MIP). CONSUMED so far (iter 130): FOG, LIGHTING,
 * TEXGEN, CLAMP_S/T, MIRROR_S/T, ALPHA_MASK and (iter 181, behind the `nativepoint` lever) TEX_POINT;
 * STILL UNCONSUMED: CULL_BACK (a CPU-side decision, the GPU is told NONE — see c3d_plan_build) and
 * NO_MIP (consumed only through `plan.mip` when `nativemip 1` builds a chain). Every PICA path below must
 * read the same flags or the 3DS will silently render the GL look minus the feature. The two exceptions are DEPTH_TEST/DEPTH_WRITE, which have no setter anywhere
 * in `src/PR/tengine` — depth arrives via `tgfx_set_depth_state()` (see the note in turok_gfx.h),
 * so do NOT implement them here and assume they are live.
 */
#if defined(PLATFORM_3DS)

#include "turok_gfx.h"
#include "tgfx_hashidx.h"   /* TEXLOOKUP-O1: O(1) content-hash -> slot for tgfx_tex_lookup */
#include "turok_statetrace.h"
/* Phase 5b wiring step 3: the pre-swizzled texture bake's reader + the pending input-identity key
 * (see the header's note — the bake is keyed by the cart bytes, `tgfx_tex_create` is handed the
 * post-decode content hash, so the decode site hands the key over here). */
#include "tgfx_texbake.h"

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <malloc.h>   /* mallinfo: the [memw] malloc-heap columns */

#include <3ds.h>
#include <citro3d.h>

/* ★ NOT included: port/fast3d/gfx_cc.h. Its ColourCombinerKey uses a C++20 `operator<=>` with no
 * `#ifdef __cplusplus` guard, so it is not includable from C. Nothing below needs it either: the
 * native planner classifies the game's RAW G_CCMUX_/G_ACMUX_ selectors straight into PICA sources
 * (C3D_S_* below), where the Fast3D route goes selector -> SHADER_* -> TEV. Same inputs, one fewer
 * mapping, and the S1/S2 measurements (not the enum values) are what keep the two arms aligned. */

/* The game's own G_CCMUX_[x] / G_ACMUX_[x] ids (the raw contents of g_turok_cc_selectors' rows). */
#include "PR/gbi.h"

/* The on-hardware trace channel (sys_3ds.c; gated on turok.cfg `debug 1`). Declared here rather
 * than pulling in the whole 3DS port header — this file only needs the one symbol. */
extern void plat3dsBootLog(const char *msg);

/* The native (retained-mesh) PICA vertex shader, embedded by picasso+bin2s from
 * port/fast3d/shaders/tgfx_native.v.pica (Makefile.3ds). GENERATED — do not edit. */
#include "tgfx_native_shbin.h"
#include "turok_hwinstr.h"   /* INSTR: harness-only sub-bucket brackets; empty macros otherwise */

/* The plan pool slot a draw source used last (see the plan pool): valid while `gen` is the pool's. */
typedef struct { uint32_t gen; uint16_t plan; } C3dPlanMemo;

/* ============================ handle tables ============================ */
typedef struct {
    TGfxVtxN64 *verts; int nv;
    uint16_t  *idx;    int ni;
    float     *exp;    /* resident de-indexed float expansion in the linear heap (VBO-RETAIN), or NULL */
    void      *exp_raw;   /* the linearFree pointer of `exp`; non-NULL exactly when `exp` is */
    uint32_t   exp_first; /* vertex index of `exp` from the linear heap base (valid when exp_raw) */
    uint32_t   exp_use;   /* frame of the last draw from `exp` (the c3d_ret_reclaim age) */
    uint8_t    noretain;  /* morph destination: its expansion is rewritten, so it never lives in the linear heap */
    uint64_t   hash;   int used;
    int        refs;   /* PD-revision 4: owners sharing this content hash (dedup) */
    /* PD-revision 3: object-space AABB for the near-plane straddle test. */
    float      mn[3], mx[3];
    /* 3DS-3: the GPU's view of this mesh. `bi` is built ONCE, at create, and never edited
     * afterwards — vault `citro3d-bufinfo-edits-after-the-first-draw-are-never-sent`: a BufInfo
     * mutated after it has been submitted keeps the OLD configuration on the GPU, silently.
     * Note the current draw does NOT submit `bi`; it expands `verts` on the CPU each frame
     * (tgfx_c3d.c, the draw's per-vertex peek/poke). `verts` is therefore written through by
     * tgfx_mesh_update_verts() for morph destinations, while `bi` stays build-once. If the
     * BufInfo draw is ever revived, that write-through needs a GSPGPU_FlushDataCache (the ARM
     * D-cache is not coherent with PICA DMA; create has the same latent gap today).
     * `bi_ok` being 0 means the linearAlloc failed: the draw then skips this mesh rather than
     * submitting a BufInfo that points at nothing (a silent GPU hang class). */
    C3D_BufInfo bi;
    int        bi_ok;
    C3dPlanMemo pm;    /* the plan of this mesh's previous draw */
} C3dMesh;

/* ============================ VBO-RETAIN ============================
 * A static mesh's de-indexed expansion is allocated in the linear heap, flushed once, and drawn in place
 * (gfx_citro3d_native_queue_retained) instead of being copied into the streaming VBO each frame.
 * Never written after the flush; freed only through the retire list, drained once C3D_FrameBegin(SYNCDRAW)
 * has returned (GPU idle), so a span queued in frame N is never freed or reused while frame N is in flight.
 * The linear heap is the only home of an expansion: a mesh without a resident span (morph destination,
 * budget full, heap reserve reached) is expanded per draw into the shared scratch. No expansion lives in
 * the malloc heap, which on the Old 3DS is 10 MB shared with the audio banks and every registry.
 * The budget follows the drawn set: when a mesh is refused, spans that have gone undrawn for
 * C3D_RET_IDLE_AGE frames are released at the frame boundary (c3d_ret_reclaim). */
#define C3D_RET_RESERVE_KB 4096   /* keep at least this much linear heap free for textures */
#define C3D_RET_BUDGET_KB  2048   /* hard cap on retained expansions: a long session crossing levels retained
                                   * ~6.7 MB and starved texture uploads (objects vanished); the timedemo win
                                   * needs ~0.5 MB. Past the cap a mesh takes the streaming path. */
#define C3D_RET_IDLE_AGE   120u   /* frames undrawn before a span yields to a refused mesh */
extern int g_cfg_debug;
extern int g_cfg_selftest;
extern uint32_t gfx_citro3d_lin_pad(const void *raw);
extern uint32_t gfx_citro3d_lin_first(const void *p);
typedef struct { void *p; uint32_t bytes; } C3dRetire;
static C3dRetire *s_retire; static int s_nretire, s_capretire;
static uint32_t s_ret_live_n, s_ret_live_b, s_ret_peak_b, s_ret_logged_b, s_ret_fail, s_ret_refused;
static int s_ret_want;   /* a mesh was refused a span since the last frame boundary */

static void c3d_ret_log(const char *why) {
    char b[200];
    snprintf(b, sizeof b, "[tgfx3ds] vboretain %s: live=%u meshes %uKB peak=%uKB refused=%u failed=%u linFreeKB=%u",
             why, (unsigned)s_ret_live_n, (unsigned)(s_ret_live_b >> 10), (unsigned)(s_ret_peak_b >> 10),
             (unsigned)s_ret_refused, (unsigned)s_ret_fail, (unsigned)(linearSpaceFree() >> 10));
    plat3dsBootLog(b);
}
static float *c3d_exp_alloc_lin(C3dMesh *m, int ni) {
    size_t bytes = (size_t)ni * 40 + 40;
    uint32_t pad, first; void *raw; float *p;
    if (s_ret_live_b + bytes > ((size_t)C3D_RET_BUDGET_KB << 10) ||
        (size_t)linearSpaceFree() < bytes + ((size_t)C3D_RET_RESERVE_KB << 10)) {
        s_ret_refused++; s_ret_want = 1;
        return NULL;
    }
    raw = linearAlloc(bytes);
    if (!raw) { s_ret_fail++; return NULL; }
    pad = gfx_citro3d_lin_pad(raw);
    p = (float *)((char *)raw + (pad == 0xFFFFFFFFu ? 0 : pad));
    first = (pad == 0xFFFFFFFFu) ? 0xFFFFFFFFu : gfx_citro3d_lin_first(p);
    if (first == 0xFFFFFFFFu) { linearFree(raw); s_ret_fail++; return NULL; }
    m->exp_raw = raw; m->exp_first = first;
    s_ret_live_n++; s_ret_live_b += (uint32_t)bytes;
    if (s_ret_live_b > s_ret_peak_b) s_ret_peak_b = s_ret_live_b;
    if (s_ret_peak_b >= s_ret_logged_b + (512u << 10)) { s_ret_logged_b = s_ret_peak_b; if (g_cfg_debug) c3d_ret_log("grow"); }
    return p;
}
/* Drop a mesh's resident expansion: the span waits on the retire list. */
static void c3d_exp_drop(C3dMesh *m) {
    if (m->exp_raw) {
        if (s_nretire == s_capretire) {
            int nc = s_capretire ? s_capretire * 2 : 256;
            C3dRetire *a = (C3dRetire *)realloc(s_retire, (size_t)nc * sizeof *a);
            if (!a) {
                /* Leak the span rather than free it under the GPU. It will never reach the retire
                 * list, so tgfx_c3d_exp_retire never subtracts it: do it here, or the 2 MB budget
                 * shrinks permanently by every leaked span. The bytes stay leaked; only the live
                 * accounting (budget gate) is corrected. */
                s_ret_fail++;
                s_ret_live_n--; s_ret_live_b -= (uint32_t)m->ni * 40 + 40;
                goto done;
            }
            s_retire = a; s_capretire = nc;
        }
        s_retire[s_nretire].p = m->exp_raw;
        s_retire[s_nretire].bytes = (uint32_t)m->ni * 40 + 40;
        s_nretire++;
    }
done:
    m->exp = NULL; m->exp_raw = NULL; m->exp_first = 0;
}
void tgfx_c3d_exp_retire(void) {
    int i;
    for (i = 0; i < s_nretire; i++) {
        linearFree(s_retire[i].p);
        s_ret_live_n--; s_ret_live_b -= s_retire[i].bytes;
    }
    s_nretire = 0;
}
static void c3d_expand(float *ne, const C3dMesh *me, int ni) {
    int k;
    for (k = 0; k < ni; k++) {
        const TGfxVtxN64 *v = &me->verts[me->idx[k]];
        float *d = &ne[k * 10];
        d[0] = (float) v->x; d[1] = (float) v->y; d[2] = (float) v->z; d[3] = 1.0f;
        d[4] = (float) v->s; d[5] = (float) v->t;
        d[6] = (float) v->cn.rgba[0]; d[7] = (float) v->cn.rgba[1];
        d[8] = (float) v->cn.rgba[2]; d[9] = (float) v->cn.rgba[3];
    }
}
typedef struct {
    int w, h; int fmt; uint64_t hash; int used; int refs;
    /* 3DS-4: the GPU's view of this texture. `ok` = C3D_TexInit succeeded and `tex.data` is a
     * PICA-TILED ABGR8 image; citro3d OWNS that allocation, so it is released with C3D_TexDelete
     * and must never be linearFree'd a second time here (C3D_TexDelete already does it).
     * `pw`/`ph` are the dimensions actually uploaded — PICA tiles are fixed 8x8, so a size that is
     * not a multiple of 8 is rounded UP and `us`/`vs` (= w/pw, h/ph) is the uv correction the
     * sampler applies so the padding is never sampled. */
    C3D_Tex tex;
    int     ok;
    int     perm_fail;   /* unsupported fmt/dimensions: never retry this content */
    /* Residency (docs/RENDER_FEATURES_ROADMAP.md, texture residency architecture). */
    uint8_t  cls;        /* C3D_TEXCLS_PINNED or C3D_TEXCLS_EVICTABLE (the GPU image may be dropped) */
    uint32_t last_use;   /* frame of the last replay that drew it, or will draw it (C3D_TEXPOOL_NEXT) */
    uint32_t held;       /* == s_tex_hold while the frame owner already holds it (c3d_tex_hold) */
    uint32_t bytes;      /* linear-heap bytes of the resident image at its uploaded format, chain included */
    int     pw, ph;
    float   us, vs;
    /* ★ 3DS-6 (iter 135) — THE MIP CHAIN, and the reason it is optional. `hasmips` is set only by the
     * `nativemip 1` upload path (`c3d_mip_build`); `maxlevel` is that chain's last level. The plan's
     * `mip` bit (the reference's `rdp.tex_lod`) is then expressed per draw as the texture's own LOD
     * range: full chain when the material asked for mips AND a chain exists, level 0 otherwise. The
     * texture object is shared by content hash across materials, so — exactly like the wrap pair — this
     * is re-asserted before every bind rather than set once at create (see the bind site).
     * ★ Why a knob and not unconditional: a chain is ~33 % more LINEAR heap per world texture, and the
     * 3DS linear heap is the budget this port has already run out of once (CLAUDE.md`s texture-OOM). */
    int     hasmips;
    int     maxlevel;
    /* ★ Phase 5b wiring step 3/4 — the PRE-SWIZZLED bake's payload format (a TGFX_SWZ_* id), or 0
     * for "this object came from the decode->tile path and `tex.data` is PICA-tiled ABGR8". It is
     * stored because the 3DS-6 texel probe (`c3d_texel_word`) must decode the layout that is
     * actually resident: a probe that assumes 32-bit words over a 16-bit payload would report a
     * confident wrong colour, which is the "an instrument that answers a different question"
     * failure that counter family exists to avoid. */
    int     swzfmt;
} C3dTex;

static C3dMesh *s_meshes; static int s_nmesh, s_capmesh;
static unsigned s_reg_fail;   /* creates refused because the texture or mesh registry could not grow */
extern unsigned int plat3dsHeapLargestFree(void);
/* Textures outrank retained expansions: on a texture-upload OOM, queue every retained span for release
 * (freed after the next C3D_FrameBegin, so nothing in flight is touched). Those meshes fall back to the
 * streaming path on their next draw; the texture retries a few frames later into the freed space. */
extern int turokGfxRenderFrame(void);
static void c3d_ret_shed(void) {
    static int s_shed_rf = -1;
    int i, rf = turokGfxRenderFrame();
    if (rf >= 0) {                       /* at most one sweep per render frame: a repeat finds nothing left to drop */
        if (rf == s_shed_rf) return;
        s_shed_rf = rf;
    }
    for (i = 0; i < s_nmesh; i++)
        if (s_meshes[i].used && s_meshes[i].exp_raw) c3d_exp_drop(&s_meshes[i]);
}
static C3dTex  *s_textures; static int s_ntex, s_captex;
/* TEXLOOKUP-O1: content-hash registry index (tgfx_hashidx.h; 8 KB heads + 13 B/slot, grown with
 * the slot table). Linked at the one create point where a slot becomes used, unlinked at release,
 * reset at shutdown. s_texidx_bad latches on an insert OOM; lookups then fall back to the scan. */
static TGfxHashIdx s_texidx;
static int s_texidx_bad;

/* ============================ texture residency ============================
 * LRU eviction of GPU images under linear-heap pressure. Eviction frees only the image: the slot,
 * handle, hash, owner refs and perm_fail stay, `ok` drops to 0 so tgfx_tex_alive is false, and the
 * texture loader's next create re-uploads into the same slot (the hydrate branch of tgfx_tex_create).
 * Only C3D_TEXCLS_EVICTABLE textures are candidates.
 * Frame order: the frame reset (after C3D_FrameBegin(SYNCDRAW) has drained the GPU), then the game's
 * build phase (texture loader: tgfx_tex_create / tgfx_tex_alive), then the stage that replays and
 * queues the draws, executed in end_frame (see os_shim.c, the present sequence). Build-phase uses stamp C3D_TEXPOOL_NEXT, the replay they
 * feed; staging stamps the current frame. An image unused for C3D_TEXPOOL_MIN_AGE frames has no draw
 * queued and none in flight.
 * (vault: turok/findings/texture-residency-lru-eviction) */
enum { C3D_TEXCLS_PINNED = 0, C3D_TEXCLS_EVICTABLE = 1 };
#define C3D_TEXPOOL_MIN_AGE    2u     /* this frame and last frame are never evicted */
#define C3D_TEXPOOL_IDLE_AGE   120u   /* proactive eviction takes only images unused this many frames */
#define C3D_TEXPOOL_LOW_KB     6144u  /* proactive eviction runs below this much free linear heap... */
#define C3D_TEXPOOL_HIGH_KB    8192u  /* ...and stops once this much is free */
#define C3D_TEXPOOL_FRAME_MAX  32     /* proactive evictions per frame */
#ifdef TUROK_TEXPOOL_STRESS
#define C3D_TEXPOOL_PROOF 1           /* the residency regression build (Makefile.3ds TEXPOOL_STRESS=1) */
#define C3D_TEXPOOL_MEMW_EVERY 30u    /* the proof run reads the eviction count before its capture frame */
#else
#define C3D_TEXPOOL_MEMW_EVERY 600u   /* frames between [memw] lines (debug 1) */
#endif
static uint32_t s_texpool_frame = C3D_TEXPOOL_MIN_AGE;   /* the replaying frame; advanced at frame reset */
#define C3D_TEXPOOL_NEXT (s_texpool_frame + 1u)          /* the replay a build-phase use feeds */
static uint32_t s_texpool_bytes;      /* bytes of every resident texture image */
static unsigned s_texpool_evicted;    /* all evictions */
static unsigned s_texpool_ev_oom;     /* evictions made to admit an upload that did not fit */
static unsigned s_texpool_oom;        /* uploads that failed after eviction ran out of candidates */
static unsigned s_texpool_untex;      /* replayed draws skipped because their texture has no image */
static int *s_texpool_cand; static int s_texpool_ncap;
extern int turokGfxRenderFrame(void);

static uint32_t c3d_texpool_price(int pw, int ph, int bpp, int maxlevel) {
    uint32_t b = 0; int lv;
    for (lv = 0; lv <= maxlevel; lv++) b += (uint32_t) ((pw >> lv) * (ph >> lv) * bpp);
    return b;
}
/* Mark the slot image-less; the caller has freed or retired `t->tex`. */
static void c3d_texpool_drop(C3dTex *t) {
    t->ok = 0; t->swzfmt = 0; t->hasmips = 0; t->maxlevel = 0;
    s_texpool_bytes -= t->bytes; t->bytes = 0;
    s_texpool_evicted++;
    tgfx_c3d_texbind_invalidate();   /* the slot keeps its C3D_Tex address; drop the bind shadow */
}
static void c3d_texpool_evict_one(C3dTex *t) {
    C3D_TexDelete(&t->tex);
    c3d_texpool_drop(t);
}
#ifdef C3D_TEXPOOL_PROOF
/* Proof builds only: while s_texpool_touch_on, drop an evictable image at its first build-phase use of
 * the frame, so every use re-uploads through the hydrate branch. The previous replay may still be
 * reading it on the GPU, so the image is freed at the next frame reset (after FrameBegin(SYNCDRAW)). */
static C3D_Tex *s_texpool_retired; static int s_texpool_nretired, s_texpool_capretired;
static int s_texpool_touch_on;
static void c3d_texpool_stress_touch(C3dTex *t) {
    if (!s_texpool_touch_on) return;
    if (!t->ok || t->cls != C3D_TEXCLS_EVICTABLE || t->last_use == C3D_TEXPOOL_NEXT) return;
    if (s_texpool_nretired == s_texpool_capretired) {
        int nc = s_texpool_capretired ? s_texpool_capretired * 2 : 256;
        C3D_Tex *r = (C3D_Tex *) realloc(s_texpool_retired, (size_t) nc * sizeof *r);
        if (!r) return;
        s_texpool_retired = r; s_texpool_capretired = nc;
    }
    s_texpool_retired[s_texpool_nretired++] = t->tex;
    c3d_texpool_drop(t);
}
static void c3d_texpool_stress_drain(void) {
    int i;
    for (i = 0; i < s_texpool_nretired; i++) C3D_TexDelete(&s_texpool_retired[i]);
    s_texpool_nretired = 0;
}
#endif
/* Frames since the last use; 0 for a texture stamped for the coming replay. */
static uint32_t c3d_texpool_age(const C3dTex *t) {
    int32_t a = (int32_t) (s_texpool_frame - t->last_use);
    return a > 0 ? (uint32_t) a : 0u;
}
static int c3d_texpool_age_cmp(const void *a, const void *b) {
    uint32_t ga = c3d_texpool_age(&s_textures[*(const int *) a]);
    uint32_t gb = c3d_texpool_age(&s_textures[*(const int *) b]);
    return (ga < gb) - (ga > gb);    /* oldest first */
}
/* Fill s_texpool_cand with evictable resident textures unused for >= min_age frames, oldest first. */
static int c3d_texpool_collect(uint32_t min_age) {
    int i, n = 0;
    if (s_texpool_ncap < s_ntex) {
        int *c = (int *) realloc(s_texpool_cand, (size_t) s_captex * sizeof *c);
        if (!c) return 0;
        s_texpool_cand = c; s_texpool_ncap = s_captex;
    }
    for (i = 0; i < s_ntex; i++) {
        const C3dTex *t = &s_textures[i];
        if (t->used && t->ok && t->cls == C3D_TEXCLS_EVICTABLE && c3d_texpool_age(t) >= min_age)
            s_texpool_cand[n++] = i;
    }
    if (n > 1) qsort(s_texpool_cand, (size_t) n, sizeof *s_texpool_cand, c3d_texpool_age_cmp);
    return n;
}
/* C3D_TexInit, evicting least-recently-used images until the allocation succeeds. */
static int c3d_texpool_admit(C3D_Tex *tex, int pw, int ph, GPU_TEXCOLOR fmt, size_t need) {
    int n, k;
    if (C3D_TexInit(tex, (u16) pw, (u16) ph, fmt)) return 1;
    n = c3d_texpool_collect(C3D_TEXPOOL_MIN_AGE);
    for (k = 0; k < n; k++) {
        c3d_texpool_evict_one(&s_textures[s_texpool_cand[k]]);
        s_texpool_ev_oom++;
        if ((size_t) linearSpaceFree() >= need && C3D_TexInit(tex, (u16) pw, (u16) ph, fmt)) return 1;
    }
    return 0;
}
/* The line also watches the malloc heap: its largest free block is what a registry growth or a decode
 * buffer needs, and free bytes alone do not show a heap split into small holes. regFail counts texture
 * and mesh creates refused because their registry could not grow. */
static void c3d_texpool_memw(void) {
    int i, live = 0, gpu = 0, meshes = 0;
    char b[288];
    for (i = 0; i < s_ntex; i++) if (s_textures[i].used) { live++; if (s_textures[i].ok) gpu++; }
    for (i = 0; i < s_nmesh; i++) if (s_meshes[i].used) meshes++;
    snprintf(b, sizeof b, "[memw] f=%d linFreeKB=%u liveTex=%d gpuTex=%d texKB=%u retKB=%u texOOM=%u "
             "evicted=%u evOOM=%u untex=%u liveMesh=%d regFail=%u mainUsedKB=%u mainBigKB=%u",
             turokGfxRenderFrame(), (unsigned) (linearSpaceFree() >> 10),
             live, gpu, (unsigned) (s_texpool_bytes >> 10), (unsigned) (s_ret_live_b >> 10),
             s_texpool_oom, s_texpool_evicted, s_texpool_ev_oom, s_texpool_untex, meshes, s_reg_fail,
             (unsigned) mallinfo().uordblks >> 10, plat3dsHeapLargestFree() >> 10);
    plat3dsBootLog(b);
}
/* Frame boundary (after C3D_FrameBegin(SYNCDRAW): the GPU is idle). Proactive eviction keeps headroom
 * so uploads rarely have to evict mid-frame. TUROK_TEXPOOL_STRESS instead evicts every evictable image
 * not used this frame and re-uploads every used one on its first use: its output must equal a normal
 * build's, which proves rehydration exact. */
static void c3d_texpool_frame(void) {
    extern int g_cfg_debug;
    int n, k;
    s_texpool_frame++;
#ifdef C3D_TEXPOOL_PROOF
    c3d_texpool_stress_drain();
#endif
#ifdef TUROK_TEXPOOL_STRESS
    { static int s_said;
      if (!s_said++) plat3dsBootLog("[texpool] STRESS build: every evictable image evicted each frame"); }
    s_texpool_touch_on = 1;
    n = c3d_texpool_collect(1u);
    for (k = 0; k < n; k++) c3d_texpool_evict_one(&s_textures[s_texpool_cand[k]]);
#else
    if ((size_t) linearSpaceFree() < ((size_t) C3D_TEXPOOL_LOW_KB << 10)) {
        n = c3d_texpool_collect(C3D_TEXPOOL_IDLE_AGE);
        for (k = 0; k < n && k < C3D_TEXPOOL_FRAME_MAX
                    && (size_t) linearSpaceFree() < ((size_t) C3D_TEXPOOL_HIGH_KB << 10); k++)
            c3d_texpool_evict_one(&s_textures[s_texpool_cand[k]]);
    }
#endif
    if (g_cfg_debug && (s_texpool_frame % C3D_TEXPOOL_MEMW_EVERY) == 0) c3d_texpool_memw();
}
/* Frame boundary, after c3d_texpool_frame has advanced the frame. When a mesh was refused a span, release
 * the spans no draw has used for C3D_RET_IDLE_AGE frames, so the budget holds the meshes being drawn and
 * not the ones a previous scene left resident. The spans go through the retire list; the refused mesh
 * takes its span on a later draw, once they are freed. One pass over the mesh table, only after a refusal
 * and at most every C3D_RET_RECLAIM_EVERY frames (a full budget refuses on every frame). */
#define C3D_RET_RECLAIM_EVERY 32u   /* power of two */
static void c3d_ret_reclaim(void) {
    int i;
    if (!s_ret_want || (s_texpool_frame & (C3D_RET_RECLAIM_EVERY - 1u))) return;
    s_ret_want = 0;
    for (i = 0; i < s_nmesh; i++) {
        C3dMesh *m = &s_meshes[i];
        if (m->used && m->exp_raw && (uint32_t) (s_texpool_frame - m->exp_use) >= C3D_RET_IDLE_AGE)
            c3d_exp_drop(m);
    }
}

/* CPU-side transform state (unused until the native C3D draw lands; kept so the HAL
 * transform contract is honoured from day one). */
static float s_proj[16];
static float s_mvstack[32][16];
static int   s_mvdepth;
static int   s_inited;

static void mat_identity(float *m) {
    memset(m, 0, 16 * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

/* ==================== 3DS-1: the native PICA vertex shader ====================
 *
 * One program, four uniform-conditional variants (`ifu texgen_en` / `uv_quant` / `light_en` /
 * `fog_en`) rather than one program per material — see the header block in tgfx_native.v.pica for
 * why: `ifu` is resolved ONCE PER DRAW by the shader unit, so the OFF arms cost a bool test, while
 * four programs would each occupy a shader-cache slot and force a program switch per material
 * change. The PC leg is also a single program (tgfx_gl.c `s_prog`), so this keeps the two arms
 * structurally comparable, which is what makes an A/B meaningful.
 *
 * ★ Init is at tgfx_init(), which the 3DS path reaches lazily AFTER gfx_init() has run
 * gfx_3ds_init()'s C3D_Init() — shaderProgramInit/DVLB_ParseFile need a live C3D context.
 *
 * ★ EVERY location is LOGGED with its raw value and the init bails to "not ready" on any negative
 * one, because a uniform that silently resolves to -1 makes every later C3D_Unif*Set a no-op and
 * the whole native path then reads as "the feature does not work" with no error anywhere. That is
 * PD's §44.384/§44.30 lesson (a probe must be able to fail), and it is cheap here: one boot line.
 *
 * ★ BOOL uniforms resolve to a BOOLEAN-register id in 0x68..0x77 (NOT 0..15) — C3D_BoolUnifSet
 * subtracts 0x68 itself, so the RAW returned id is what it wants. A `< 16` range check rejects
 * every valid value and silently drops every bool write (measured on PD: texgen_en = 104 = b0).
 * The range test below is therefore 0x68..0x77 and the log prints the hex id. */
typedef struct {
    int mvp, uvx, tgv, lights, fogv;              /* float vector register bases */
    int uv_quant, texgen_en, light_en, fog_en;    /* boolean register ids (raw, 0x68..0x77) */
    int shade_white;                              /* 3DS-6 ablation: force shade.rgb = 1 after lighting */
    int fogwinv;                                  /* 3DS-6 (iter 165) lever: the reference's behind-camera
                                                     reciprocal rule in the fog factor (default false) */
    int eye;                                      /* right-eye replay clip-y delta, else zero */
    int eye3d;                                    /* bool: the draw takes the eye delta (false for 2-D) */
} C3dNativeUniforms;

static DVLB_s           *s_nat_dvlb;
static shaderProgram_s   s_nat_prog;
static C3dNativeUniforms s_nat_u;
static int               s_nat_ready;
/* 3DS-3: the native vertex fetch layout, one for the whole program (attributes are fixed by the
 * shader, not by the mesh). Owned here and SET/SAVED-AROUND each native draw because AttrInfo is a
 * single global GPU state block shared with the Fast3D route (gfx_citro3d.cpp `setupPipeline`) — a
 * native draw that left its own layout installed would corrupt every Fast3D draw after it.
 *
 * ★ THREE SEPARATE BUFFERS, NOT ONE PACKED ONE. `BufInfo_Add(bi, base, stride, n, perm)` packs n
 * attributes CONSECUTIVELY from `base`, deriving each attribute's size from its AttrInfo format.
 * TGfxVtxN64 is 16 bytes with the positions at +0 (6 B), a 2-byte `flag` pad at +6, uv at +8 (4 B)
 * and cn at +12 (4 B) — so the packed layout would total 14 B of attributes in a 16 B stride and
 * every attribute after the position would be read 2 bytes early. One BufInfo row per attribute, with
 * the base pointer carrying the element offset (citro3d keeps the low 4 bits of the address as the
 * in-stride offset), expresses the padded layout exactly. */
static C3D_AttrInfo      s_nat_ai;
static int               s_nat_ai_ok;

#define C3D_BOOL_LOC_OK(l) ((l) >= 0x68 && (l) < 0x68 + 16)

static void c3d_native_shader_init(void) {
    if (s_nat_ready) return;
    plat3dsBootLog("[tgfx3ds] sh: enter");
    s_nat_dvlb = DVLB_ParseFile((u32 *) tgfx_native_shbin, tgfx_native_shbin_size);
    plat3dsBootLog("[tgfx3ds] sh: DVLB_ParseFile returned");
    if (!s_nat_dvlb) {
        plat3dsBootLog("[tgfx3ds] native vshader: DVLB_ParseFile FAILED");
        return;
    }
    if (R_FAILED(shaderProgramInit(&s_nat_prog))) {
        plat3dsBootLog("[tgfx3ds] native vshader: shaderProgramInit FAILED");
        return;
    }
    plat3dsBootLog("[tgfx3ds] sh: shaderProgramInit ok");
    shaderProgramSetVsh(&s_nat_prog, &s_nat_dvlb->DVLE[0]);
    plat3dsBootLog("[tgfx3ds] sh: shaderProgramSetVsh ok");
    s_nat_u.mvp       = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "mvp");
    s_nat_u.uvx       = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "uvx");
    s_nat_u.tgv       = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "tgv");
    s_nat_u.lights    = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "lights");
    s_nat_u.fogv      = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "fogv");
    s_nat_u.uv_quant  = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "uv_quant");
    s_nat_u.texgen_en = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "texgen_en");
    s_nat_u.light_en  = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "light_en");
    s_nat_u.fog_en    = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "fog_en");
    s_nat_u.shade_white = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "shade_white");
    s_nat_u.fogwinv   = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "fogwinv");
    s_nat_u.eye       = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "eye");
    s_nat_u.eye3d     = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "eye3d");
    {
        char line[224];
        snprintf(line, sizeof line,
                 "[tgfx3ds] native vshader: shbin=%uB loc mvp=%d uvx=%d tgv=%d lights=%d fogv=%d eye=%d "
                 "bools uv_quant=0x%02x texgen=0x%02x light=0x%02x fog=0x%02x shadew=0x%02x fogwinv=0x%02x "
                 "eye3d=0x%02x",
                 (unsigned) tgfx_native_shbin_size,
                 s_nat_u.mvp, s_nat_u.uvx, s_nat_u.tgv, s_nat_u.lights, s_nat_u.fogv, s_nat_u.eye,
                 (unsigned) (s_nat_u.uv_quant & 0xff), (unsigned) (s_nat_u.texgen_en & 0xff),
                 (unsigned) (s_nat_u.light_en & 0xff), (unsigned) (s_nat_u.fog_en & 0xff),
                 (unsigned) (s_nat_u.shade_white & 0xff), (unsigned) (s_nat_u.fogwinv & 0xff),
                 (unsigned) (s_nat_u.eye3d & 0xff));
        plat3dsBootLog(line);
    }
    if (s_nat_u.mvp < 0 || s_nat_u.uvx < 0 || s_nat_u.tgv < 0 || s_nat_u.lights < 0 || s_nat_u.fogv < 0
        || s_nat_u.eye < 0
        || !C3D_BOOL_LOC_OK(s_nat_u.uv_quant) || !C3D_BOOL_LOC_OK(s_nat_u.texgen_en)
        || !C3D_BOOL_LOC_OK(s_nat_u.light_en) || !C3D_BOOL_LOC_OK(s_nat_u.fog_en)
        || !C3D_BOOL_LOC_OK(s_nat_u.shade_white) || !C3D_BOOL_LOC_OK(s_nat_u.fogwinv)
        || !C3D_BOOL_LOC_OK(s_nat_u.eye3d)) {
        /* A stale/mismatched .pica, or picasso renamed a uniform. Uploading a uniform to a -1
         * location is undefined, so refuse to arm the native path at all — 3DS-3's draw gates on
         * this flag, and until then Fast3D renders the world (spec §7 fail-safe). */
        plat3dsBootLog("[tgfx3ds] native vshader: uniform resolve FAILED - native draw disabled");
        return;
    }
    /* The vertex fetch layout the shader above declares (its ATTRIBUTE FORMATS block):
     *   v0 pos  s16 x3     v1 uv s16 x2     v2 cn  u8 x4
     * PICA does NOT normalise integer attributes (vault
     * `pica200-integer-vertex-attributes-are-not-normalised`), which is why the SHADER — not this
     * block — applies inv255 / inv127; the job here is only to fetch the raw integers. */
    AttrInfo_Init(&s_nat_ai);
    {
        /* ★ Log the RAW return of every loader. citro3d's AttrInfo_AddLoader reports an error as a
         * NEGATIVE value (a probe must be able to fail visibly, not by silence) — the first cut tested
         * `== 0` and so reported a false REJECTED (measured on device, iter 114). */
        int r0 = AttrInfo_AddLoader(&s_nat_ai, 0, GPU_SHORT, 3);
        int r1 = AttrInfo_AddLoader(&s_nat_ai, 1, GPU_SHORT, 2);
        int r2 = AttrInfo_AddLoader(&s_nat_ai, 2, GPU_UNSIGNED_BYTE, 4);
        char line[176];
        s_nat_ai_ok = (r0 >= 0 && r1 >= 0 && r2 >= 0);
        snprintf(line, sizeof line,
                 "[tgfx3ds] native attr layout: AddLoader s16x3=%d s16x2=%d u8x4=%d -> %s",
                 r0, r1, r2, s_nat_ai_ok ? "ok" : "REJECTED");
        plat3dsBootLog(line);
    }
    if (!s_nat_ai_ok) {
        plat3dsBootLog("[tgfx3ds] native attr layout REJECTED by citro3d - native draw disabled");
        return;
    }
    s_nat_ready = 1;
    /* No constant upload ever writes the eye register, so it starts from a defined zero. */
    C3D_FVUnifSet(GPU_VERTEX_SHADER, s_nat_u.eye, 0.0f, 0.0f, 0.0f, 0.0f);
    plat3dsBootLog("[tgfx3ds] native vshader ready (3DS-1); attr layout s16x3/s16x2/u8x4 accepted (3DS-3)");
}

/* Readiness query: 3DS-3's draw must not submit geometry before the program exists. */
int tgfx_c3d_native_shader_ready(void) { return s_nat_ready; }

/* Defined with the 3DS-2 material code below; declared here because tgfx_init calls it. */
void tgfx_c3d_mat_selftest(void);
/* Defined with the 3DS-4 texture code below; declared here for the same reason. */
void tgfx_c3d_tex_selftest(void);
/* Defined with the 3DS-5(a) stereo code below; declared here for the same reason. */
void tgfx_c3d_stereo_selftest(void);
/* Defined with the 3DS-5(c) hardware-oracle code below; declared here for the same reason. */
void tgfx_c3d_hw_selftest(void);

/* ============================ lifecycle ============================ */
const char *tgfx_backend_name(void) { return "Citro3D"; }

void tgfx_init(void) {
    if (s_inited) return;
    s_inited = 1;
    mat_identity(s_proj);
    mat_identity(s_mvstack[0]);
    s_mvdepth = 0;
    /* 3DS-1: parse the native PICA vertex program + resolve every uniform. This is the ONLY
     * 3DS-side consumer of the shader today (the draw lands with 3DS-3); it makes the seam
     * measurable — a shader that failed to assemble, or a renamed uniform, shows up as a boot
     * line here instead of as a silently-unlit frame three phases later. */
    c3d_native_shader_init();
    /* The self-tests are instruments: they run when `debug 1` or the dev key `selftest 1` is set, never on a
     * player's console. */
    if (g_cfg_debug || g_cfg_selftest) {
        /* 3DS-2: measure the TEV budget for every combine the game can produce (no GPU touched). */
        tgfx_c3d_mat_selftest();
        /* 3DS-4: prove the CPU half of the texture upload (tile bijection, pad replicate, channel order)
         * on the device at boot. The GPU half is the textured probe (`nativedrawprobe 2`) — see the note
         * on tgfx_c3d_tex_selftest for why neither measurement alone is the whole answer. */
        tgfx_c3d_tex_selftest();
        /* 3DS-5(a): the per-eye transform arithmetic (mono == the Fast3D transform, the shear is exactly
         * sz*c.z + sw*c.w, and the two eyes are exact mirrors of it). Pure CPU, so it runs in the emulator
         * even though the emulator can never arm the right eye (slider reads 0 there). */
        tgfx_c3d_stereo_selftest();
        /* 3DS-5(c): the two decisions in this file that REAL SILICON makes differently from the emulator
         * they are developed on — the zero-coverage discard and the write-frequency dedup. Both are
         * properties of the plan/apply path, so both are assertions here rather than beliefs. */
        tgfx_c3d_hw_selftest();
    }
}

void tgfx_shutdown(void) {
    for (int i = 0; i < s_nmesh; i++) if (s_meshes[i].used) {
        if (s_meshes[i].verts) linearFree(s_meshes[i].verts);
        if (s_meshes[i].idx) linearFree(s_meshes[i].idx);
        c3d_exp_drop(&s_meshes[i]);   // cached expansion (bb169a2) - shutdown must balance release
        s_meshes[i].exp = NULL;
        s_meshes[i].used = 0;
    }
    tgfx_c3d_exp_retire();
    for (int i = 0; i < s_ntex; i++) if (s_textures[i].used) {
        /* 3DS-4: the tiled image belongs to citro3d — one release path, C3D_TexDelete. */
        if (s_textures[i].ok) C3D_TexDelete(&s_textures[i].tex);
        s_textures[i].used = 0;
    }
    s_texpool_bytes = 0;
    tgfx_hidx_reset(&s_texidx);   /* TEXLOOKUP-O1: every slot is gone */
    if (s_nat_dvlb) {
        if (s_nat_ready) shaderProgramFree(&s_nat_prog);
        DVLB_Free(s_nat_dvlb);
        s_nat_dvlb = NULL;
        s_nat_ready = 0;
    }
    s_inited = 0;
}

/* gfx_3ds owns the C3D frame — those hooks are intentionally inert on 3DS. */
void tgfx_begin_frame(void) { if (!s_inited) tgfx_init(); }
void tgfx_end_frame(void) { }
void tgfx_set_eye(int eye) { (void)eye; }
void tgfx_clear(int color, int depth, const uint8_t rgba[4]) { (void)color; (void)depth; (void)rgba; }
void tgfx_clear_depth_rect(int x0, int y0, int x1, int y1) { (void)x0; (void)y0; (void)x1; (void)y1; }
/* S4 executor — the mid-frame z reset that puts the first-person weapon on top of the world.
 *
 * ★ P5 STEP 4 (iter 306): this is no longer a stub. PICA has no "clear depth only" primitive, so the
 * reference arm realizes Turok's z fill as a full-screen depth-far QUAD recorded into the command stream
 * (`gfx_dp_fill_rectangle`'s `color_image == z_buf` branch → `clear_framebuffer(false,true)` →
 * `gfx_citro3d_clear_framebuffer`), which is the CLAUDE.md §10 weapon-wall-clip mechanism. The HAL cannot
 * reach that from here (record/replay backend, static function), so `gfx_citro3d.cpp` exposes
 * `gfx_citro3d_native_depth_clear()` — one line, the same call — and this executes it.
 *
 * WHY HERE AND NOT AT BUILD TIME: `CEngineApp__ClearZBuffer` runs in the DL-BUILD phase, before
 * `gfx_run` has opened this frame. Recording then would place the quad before the frame exists. The
 * caller (`tengine.c`) therefore STAGES the op (`tgfx_native_stage_depth_clear`) and emits the marker
 * right there; `tgfx_common.c`'s replay calls this at that marker, i.e. from inside `gfx_run` — so the
 * quad is appended to `sCmds` exactly where the fill rect used to sit: after the world's native draws,
 * before the weapon's.
 *
 * The RECT the game passes is deliberately not used, exactly as on GL: the reference clears the WHOLE
 * depth buffer for this op (`gfx_citro3d_clear_framebuffer` records a full-target quad), and matching that
 * — rather than the smaller rect — is what keeps the two arms identical.
 * Inert unless `tgfx_frame_owned()` (i.e. `TUROK_GBI_DL == 0`); a GBI build's fill rect is the clear. */
extern void gfx_citro3d_native_depth_clear(void);   /* gfx_citro3d.cpp — records the depth-far quad */
void tgfx_clear_depth_apply(void) {
    if (!s_inited) tgfx_init();
    if (!tgfx_frame_owned()) return;      /* Fast3D's fill rect is the clear */
    gfx_citro3d_native_depth_clear();
}
/* GBI-free S4: the game-fed backend clip rect. The native draw re-applies it at draw time, same as
 * tgfx_gl.c:2540-2542 — see the `natvp` note in tgfx_draw_mesh_mvp for why (it is the reference
 * implementation of this exact seam, one file over). */
static int s_vp[4];
static int s_sc[4];
void tgfx_set_viewport(int x, int y, int w, int h) { s_vp[0]=x; s_vp[1]=y; s_vp[2]=w; s_vp[3]=h; }
void tgfx_set_scissor(int x, int y, int w, int h) { s_sc[0]=x; s_sc[1]=y; s_sc[2]=w; s_sc[3]=h; }

/* S4: the frame clear, as a REAL clear op. `gfx_3ds` owns the C3D frame (C3D_FrameBegin/End +
 * the render target), so this cannot execute at build time; the intent is recorded by
 * CEngineApp__ClearBuffers and this function is the executor the frame owner will call once the
 * native path owns clear+present (tgfx_frame_owned()). It is deliberately NOT a full-screen
 * quad: on PICA a quad inherits the previous draw's alpha test / TEV / cull and silently renders
 * zero fragments in some scenes (vault
 * 30-architecture/patterns/quad-emulated-clear-inherits-the-raster-pipeline.md, PD §44.312).
 * C3D_Clear ignores raster state, which is why it is the right primitive here; per-band colour
 * fills need the scissor, exactly like the GL backend.
 * ★ P5 STEP 5 (iter 308) — the FULL-SCREEN half is now executed: when the native path owns the frame
 * and the recorded intent's band IS the whole screen (no letterbox), the clear colour is handed to
 * the frame owner's own `C3D_RenderTargetClear` via `gfx_citro3d_native_frame_clear_color` — the same
 * C3D_CLEAR_ALL op the backend already issues, with the fog colour instead of black. The scanline
 * band decomposition is still recorded for the FRAMELOG trace and for the letterbox case, which is
 * the one shape that has NO transport: `C3D_FrameBufClear` was MEASURED to be a `GX_MemoryFill` over
 * the framebuffer's backing memory (`framebuffer.o`, `C3D_FrameBufClear`), so it ignores the scissor
 * and cannot clear a band
 * (docs/gbi-free/findings/p5-the-c3d-depth-reset-has-its-executor-and-the-band-clear-cannot-be-a-
 * scissored-clear.md). A letterboxed frame therefore still clears black here — a KNOWN residual, not
 * a silent one: the FGBI arm draws the fog band, so the two arms differ only in cinematics under
 * `TUROK_GBI_DL=0`.
 * ★ P5 STEP 6 (iter 309) — the letterbox residual is CLOSED: the 2-3 bands are now drawn as opaque
 * screen-space quads through the dynamic transport (c3d_stage_frame_clear_bands, below), staged at
 * frame-open so they land before the world. The full-screen case keeps the C3D_RenderTargetClear path. */
static TGfxClearBand s_fcbands[4];
static int           s_fcbandn;
/* 5551 (GPACK_RGBA5551, the game's own packing) -> RGBA8 (what C3D_RenderTargetClear takes), the
 * SAME 5-bit -> 8-bit expansion the GL backend's band loop does (tgfx_gl.c:717-720), so the two
 * backends' fog washes are the same colour to the LSB. */
static uint32_t c3d_fill5551_to_rgba8(uint32_t f)
{
    uint32_t r5 = (f >> 11) & 0x1f, g5 = (f >> 6) & 0x1f, b5 = (f >> 1) & 0x1f;
    uint32_t r8 = (r5 * 255u + 15u) / 31u, g8 = (g5 * 255u + 15u) / 31u, b8 = (b5 * 255u + 15u) / 31u;
    return (r8 << 24) | (g8 << 16) | (b8 << 8) | 0xffu;
}
extern void gfx_citro3d_native_frame_clear_color(uint32_t rgba8);   /* gfx_citro3d.cpp — the door */
static void c3d_stage_frame_clear_bands(void);   /* defined with the 2-D transport below */
void tgfx_frame_clear_apply(int target_w, int target_h)
{
    TGfxFrameClear c;
    if (!s_inited) tgfx_init();
    s_fcbandn = 0;
    if (!tgfx_frame_clear_read(&c)) return;
    s_fcbandn = tgfx_frame_clear_bands(&c, s_fcbands, 4);
    (void)target_w; (void)target_h;
    if (!tgfx_frame_owned()) return;   /* gfx_3ds / Fast3D own the frame today */
    /* The full-screen case: one band, and it is the fog-colour band. Hand its colour to the frame
     * owner's own clear (`end_frame`'s C3D_RenderTargetClear) — a REAL clear, not a quad, so it
     * cannot inherit a previous draw's TEV/alpha-test/cull (vault
     * 30-architecture/patterns/quad-emulated-clear-inherits-the-raster-pipeline.md). The depth half
     * rides the same C3D_CLEAR_ALL, exactly as the reference arm's clear does. */
    if (s_fcbandn == 1 && s_fcbands[0].x0 == 0 && s_fcbands[0].y0 == 0 &&
        s_fcbands[0].x1 >= TGFX_SCREEN_WD && s_fcbands[0].y1 >= TGFX_SCREEN_HT) {
        gfx_citro3d_native_frame_clear_color(c3d_fill5551_to_rgba8(s_fcbands[0].fill5551));
    } else if (s_fcbandn > 0) {
        /* Letterbox (2-3 bands): `C3D_FrameBufClear` is a backing-memory fill and cannot clear a band,
         * so the bands are drawn as opaque screen-space quads through the dynamic transport (see
         * c3d_stage_frame_clear_bands). The frame owner still clears the whole target black, then the
         * quads paint each band over it in stream order (staged here, at frame-open, before the world). */
        c3d_stage_frame_clear_bands();
    }
}

/* ============================ transforms ============================ */
void tgfx_set_projection(const float m[16]) { memcpy(s_proj, m, sizeof s_proj); }
void tgfx_load_matrix(const float m[16]) { memcpy(s_mvstack[s_mvdepth], m, sizeof s_mvstack[0]); }
void tgfx_mul_matrix(const float m[16]) {
    /* column-major out = M * m */
    float t[16];
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += s_mvstack[s_mvdepth][k * 4 + r] * m[c * 4 + k];
            t[c * 4 + r] = s;
        }
    memcpy(s_mvstack[s_mvdepth], t, sizeof t);
}
void tgfx_push_matrix(void) {
    if (s_mvdepth + 1 < 32) { memcpy(s_mvstack[s_mvdepth + 1], s_mvstack[s_mvdepth], 16 * sizeof(float)); s_mvdepth++; }
}
void tgfx_pop_matrix(void) { if (s_mvdepth > 0) s_mvdepth--; }
static void n64mtx_to_float(const void *mtx, float *out) {
    /* N64 `Mtx`: first 8 int32 words = integer portion, last 8 = fraction portion, two 16-bit
     * elements per word (high half = left element). Mirrors gfx_pc.cpp gfx_sp_matrix; see
     * tgfx_gl.c for the full note. out[i*4+j] == Fast3D matrix[i][j]. */
    const int32_t *addr = (const int32_t *)mtx;
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j += 2) {
            int32_t  int_part  = addr[i * 2 + j / 2];
            uint32_t frac_part = (uint32_t) addr[8 + i * 2 + j / 2];
            int32_t v0 = (int32_t)((uint32_t)(int_part & 0xffff0000) | (frac_part >> 16));
            int32_t v1 = (int32_t)(((uint32_t)int_part << 16) | (frac_part & 0xffff));
            out[i * 4 + j]     = (float) v0 / 65536.0f;
            out[i * 4 + j + 1] = (float) v1 / 65536.0f;
        }
    }
}
void tgfx_load_n64mtx(const void *mtx) { float f[16]; n64mtx_to_float(mtx, f); tgfx_load_matrix(f); }
void tgfx_mul_n64mtx(const void *mtx)  { float f[16]; n64mtx_to_float(mtx, f); tgfx_mul_matrix(f); }
void tgfx_set_projection_n64mtx(const void *mtx) { float f[16]; n64mtx_to_float(mtx, f); tgfx_set_projection(f); }

/* ============================ lighting / fog ============================ */
void tgfx_set_lights(const TGfxLight *l, int n, const uint8_t ambient[3]) { (void)l; (void)n; (void)ambient; }
/* ==================== FOG (cross-cutting box): recorded + planned as a TEV stage ============
 *
 * Turok fogs per fragment from the RAW G_MOVEMEM values; the PC arm reproduces that in the fragment
 * shader from the same two numbers (tgfx_gl.c, from the PC-leg S4/S10 work). On PICA the equivalent
 * is an APPENDED TEV INTERPOLATE stage: out = lerp(PREVIOUS, fogColour, factor) — the mechanism the
 * Fast3D route here already uses for every fogged draw (the perVertexFog/perDrawFog split archived
 * at vault `10-projects/turok/claude-project-memory.md`, driven by the f24 FogLut banding failure
 * documented in the vault note
 * `10-projects/turok/findings/3ds-distance-fog-investigation-foglut-banding.md`). Two things
 * this backend must therefore know, and did not record before now:
 *
 *   o the COLOUR + fm/fo  (tgfx_set_fog)            -> the stage's constant register + the factor,
 *   o WHICH CHANNEL carries the factor              -> the weight operand of that stage.
 *
 * The factor has exactly one per-vertex channel on the PICA (GPU_PRIMARY_COLOR = the shade) and all
 * three texture units are spoken for on this game (unit 2 is the combiner literal source), so the
 * rule is the Fast3D route's, measured there, not a new decision:
 *   - the material's output ALPHA does not depend on the shade  -> weight = PRIMARY.a (per-vertex),
 *   - it does (foliage/decal `texel.a*shade.a`)                 -> weight = CONSTANT.a (per-DRAW),
 *     with the draw's factor in the fog constant's alpha and the combiner's own alpha left intact.
 * `s_fog_*` is recorded state, `c3d_plan_build(..., fog_mode)` is the decision, and the selftest
 * below prints what both modes cost in stages — that is the number the 6-stage ceiling is judged
 * against, and it is measured rather than assumed.
 */
static int     s_fog_valid;                 /* tgfx_set_fog has been called for this draw */
static uint8_t s_fog_rgba[4];               /* the G_FOG colour */
static int     s_fog_mul, s_fog_off;        /* RAW G_MOVEMEM fm/fo (int16, may be negative) */
static int     s_fog_geom, s_fog_draw;      /* the interpreter's two live fog bits */

void tgfx_set_fog(const uint8_t rgba[4], int16_t fm, int16_t fo)
{
    if (rgba) memcpy(s_fog_rgba, rgba, 4);
    s_fog_mul = fm; s_fog_off = fo;
    s_fog_valid = 1;
}
/* The interpreter's live G_FOG bit (see turok_gfx.h). The Citro3D backend still renders world draws
 * on the GBI path, so nothing is gated on it YET; it is recorded because the native draw (3DS-3)
 * must fog from the interpreter's decision, exactly like depth above. */
void tgfx_set_geom_fog(int on) { s_fog_geom = on ? 1 : 0; }
/* The interpreter's live blend-derived fog bit (see turok_gfx.h). Same reasoning: recorded for the
 * native draw, which must not fog a draw the interpreter decided is unfogged. */
void tgfx_set_draw_fog(int on) { s_fog_draw = on ? 1 : 0; }

/* ★ 3DS-3d — THE OTHER THREE PER-DRAW UNIFORM SOURCES. The PICA vertex shader (tgfx_native.v.pica)
 * computes lighting, the reflect-map axes and the fog factor itself; until this seam the C3D backend had
 * nowhere to put their inputs, so a native world draw ran with zeros (unlit, unfogged, texgen off). These
 * record exactly what the interpreter publishes and the GL arm consumes (tgfx_gl.c:869-930), in the SAME
 * units the PICA program's `lights[9]`/`tgv[2]` registers document:
 *   * light coeffs are stored RAW (the shader dots them against n/127, i.e. dot(n,coeff)/127, matching
 *     tgfx_gl.c's `dp3(nrm, u_lcoeff) / 127.0`);
 *   * colours + ambient stay 0..255 (the PICA program's `lights` block is documented in 0..255 units and
 *     the GL arm divides by 255 only because its shader works in 0..1);
 *   * the lookat axes are the interpreter's live transformed axes, already normalized by
 *     `calculate_normal_dir` (gfx_pc.cpp). */
static int   s_light_n;
static float s_lit_coeff[8][3];
static float s_lit_col[8][3];
static float s_lit_amb[3];
static float s_lookat[2][3];
static int   s_lookat_valid;

/* The factor, in the reference's own units: clamp(z/w * fm + fo, 0, 255) / 255. Same expression the
 * Fast3D path's per-vertex fog uses, kept here (not in the shader) so the per-DRAW path and the
 * selftest score the SAME function the per-vertex path bakes into the shade. */
static float c3d_fog_factor(float zw)
{
    float f = (float) s_fog_mul * zw + (float) s_fog_off;
    if (f < 0.0f) f = 0.0f;
    if (f > 255.0f) f = 255.0f;
    return f * (1.0f / 255.0f);
}
/* 3DS-2: the interpreter's live cycle-type decision (rgba.cycle_type == 2) is an INPUT to the TEV
 * plan — a 1-cycle combiner must not emit its (dead) cycle-1 row as a real TEV stage. Recorded, not
 * a no-op, so the plan built at tgfx_bind_material reflects the same cycle count Fast3D uses. */
static int s_cycle_2cyc;
/* ★ WHAT THE DRAW IS ACTUALLY DRAWN WITH — the backend's own published state. The GL backend
 * has the full set; the 3DS backend folds the fog into its own combiner path, so the state the
 * oracle compares there is the fog colour and the cycle type only. */
void tgfx_get_published_state(TGfxStateSnapshot *snap)
{
    if (!snap) return;
    snap->fog_rgba[0] = s_fog_rgba[0];
    snap->fog_rgba[1] = s_fog_rgba[1];
    snap->fog_rgba[2] = s_fog_rgba[2];
    snap->fog_rgba[3] = s_fog_rgba[3];
    snap->cycle_2cyc = s_cycle_2cyc;
}

void tgfx_set_cycle_2cyc(int on) { s_cycle_2cyc = on ? 1 : 0; }
/* The interpreter's live per-draw DEPTH state (see turok_gfx.h). Same reasoning as tgfx_set_geom_fog:
 * the native C3D draw must program depth from the interpreter's decision, not from the render-mode id.
 * Record-only for now — the native C3D draw does not exist (tgfx_native_draw_supported() = 0). */
/* 3DS-2: recorded (not ignored) — these are the ONLY source of depth test/write/compare for the
 * native path (TGFX_MF_DEPTH_TEST/WRITE have no setter, see turok_gfx.h). The TEV plan carries them
 * through to C3D_DepthTest/C3D_DepthMap so the draw programs depth from the interpreter's decision
 * rather than from the render-mode id. `zmode`/`src_prim` select the polygon offset (DEC); the native
 * path has no depth-bias stage yet, so only the sign of the compare is consumed today. */
static int s_dp_test = 1, s_dp_write = 1, s_dp_cmp = 1;   /* default GEQUAL, as the Fast3D path seeds */
static int s_dp_srcprim = 0;
static TGfxZMode s_dp_zmode = TGFX_ZMODE_OPA;
void tgfx_set_depth_state(int test, int update, int compare, int src_prim, TGfxZMode zmode)
{
    s_dp_test = test ? 1 : 0;
    s_dp_write = update ? 1 : 0;
    s_dp_cmp = compare;
    s_dp_srcprim = src_prim ? 1 : 0;
    s_dp_zmode = zmode;
}

/* ============================ textures ============================
 *
 * 3DS-4: N64 texture -> PICA tile upload. Three properties drive this whole block, and each one
 * was measured elsewhere in this project before it was written down here:
 *
 *  ★ PICA stores textures TILED, not linear: 8x8 texel tiles, and inside a tile the 64 texels sit
 *    in MORTON order (the 16 4x4 sub-blocks in a 2x2 arrangement, each 2x2 within). The uploader
 *    must rearrange the texels; the sampler will not. The tile order is identical for every 32-bit
 *    format, which is what makes the OG-3DS 16-bit lomem tier a pure in-place repack later
 *    (CLAUDE.md §"CIA MEMORY MODE": "no re-swizzle needed").
 *  ★ A GPU_RGBA8 texel is ABGR IN MEMORY (byte order A,B,G,R), not RGBA. The source contract here
 *    (textload.c:333) is R,G,B,A, so every texel is reordered on the way in. Same conversion the
 *    Fast3D route's swizzleTexture does (port/fast3d/gfx_citro3d.cpp:920-962). The two helpers
 *    below are a deliberate COPY of that pair, not a link to it: that copy is C++ and static to a
 *    TU this path must not depend on once Fast3D is stripped for the 3DS release (P5).
 *  ★ C3D_TexInit needs POWER-OF-TWO dimensions, not merely multiples of 8: PICA's texture size
 *    register is log2, so a 16x24 upload is REJECTED (measured, iter 116 — the 8x8 self-test image
 *    uploaded and a 12x20 one silently did not, which is the whole reason the self-test exists).
 *    Turok's world textures are already POT (textload.c asserts `1 << shift`) but the HUD/2D set is
 *    not (32x42-style overlays, and the 1x1 white/shadow texels), so a size is rounded UP to the next
 *    power of two — with the edge row/column REPLICATED, not zero-filled, so a bilinear tap that
 *    reaches a pad texel filters the edge rather than bleeding to black — and the excess is absorbed
 *    by a uv scale (us/vs), never by resampling the image. Same `nextPOT` policy the Fast3D route
 *    applies before its own C3D_TexInit (port/fast3d/gfx_citro3d.cpp:964 + :1330).
 */
/* ★ The tile layout itself lives in `port/include/tgfx_pica_tile.h`, not here, because the
 * pre-swizzled bake ships a payload whose tile order is this one and the Python that writes it
 * must be checked against the SHIPPED C rather than against a copy: `c3d_next_pot`,
 * `c3d_tile_order`, `c3d_rgba_to_abgr`, `c3d_tile_rgba8`, `c3d_untile_rgba8` (and, for the
 * 16-bit tier, `c3d_pack16`/`c3d_tile16`) are all defined there. `tools/bake_tile_gate.sh`
 * compiles that header and compares it to the tool, texel for texel (wiring step 5). */
#include "tgfx_pica_tile.h"

/* ★ 3DS-6 (iter 135) — THE MIP CHAIN (`nativemip 1` only; default off = the shipped single-level upload).
 *
 * Why this exists at all: the reference samples the MIP CHAIN for an `MM16RGBA` section and LEVEL 0 for every
 * other texture (`geometry.c:903-906` publishes `TGFX_MF_NO_MIP`, `gfx_pc.cpp:3200` realises it as
 * `min_filters[mipmaps ? MIPMAP_LINEAR : 0]`). This backend has never had a chain — `C3D_TexInit` allocates
 * one level — so *both* classes of draw sampled level 0 and the flag was recorded (iter 135's `C3dMatPlan.mip`)
 * but unopenable. Measured population: 1–24 of 60 world draws per frame ask for the chain (~22 %, one class,
 * `cc=12 flags=0x5` = the world's alpha-textured MM16RGBA sections).
 *
 * The build is Fast3D's own (`gfx_citro3d.cpp`'s `wantMips` arm), deliberately not a second invention: linear
 * POT level 0 with the source WRAPPED into the pad (so GPU_REPEAT is correct past the real dimensions), then a
 * box-filter of level 0 into each level (area average, alpha included), each level tiled through the SAME
 * `c3d_tile_rgba8` bijection the single-level path uses, and `C3D_TexLoadImage` per level.
 *
 * Cost: three level-0-sized scratch buffers on the MAIN heap (CPU side; not LINEAR), capped at 256² so a
 * level's texture set cannot blow the heap: 3 × 256 KB = 768 KB total, allocated on first use. The texture
 * itself costs ~33 % more LINEAR, which is what `linFreeKB` in the upload census is there to report. */
#define C3D_MIP_MAX_TEXELS  (256u * 256u)
#define C3D_MIP_MAX_DIM     256u
static uint32_t *s_mip_l0, *s_mip_l1, *s_mip_tile;
static size_t    s_mip_cap;          /* texels the three scratch buffers hold */
static int       s_nmipchain;        /* textures uploaded WITH a chain (the census reports it) */

static int c3d_mip_scratch(size_t ntexels)
{
    if (s_mip_cap >= ntexels) return 1;
    free(s_mip_l0); free(s_mip_l1); free(s_mip_tile);
    s_mip_l0 = (uint32_t *) malloc(ntexels * sizeof(uint32_t));
    s_mip_l1 = (uint32_t *) malloc(ntexels * sizeof(uint32_t));
    s_mip_tile = (uint32_t *) malloc(ntexels * sizeof(uint32_t));
    s_mip_cap = (s_mip_l0 && s_mip_l1 && s_mip_tile) ? ntexels : 0;
    if (!s_mip_cap) {
        free(s_mip_l0); free(s_mip_l1); free(s_mip_tile);
        s_mip_l0 = s_mip_l1 = s_mip_tile = NULL;
        return 0;
    }
    return 1;
}

static int c3d_mip_build(C3dTex *t, const uint32_t *src, uint32_t pw, uint32_t ph)
{
    const uint32_t w = (uint32_t) t->w, h = (uint32_t) t->h;
    uint32_t x, y;
    int lv, maxlevel = C3D_TexCalcMaxLevel(pw, ph);
    if (!c3d_mip_scratch((size_t) pw * ph)) return 0;
    for (y = 0; y < ph; y++)
        for (x = 0; x < pw; x++)
            s_mip_l0[y * pw + x] = src[(y % h) * w + (x % w)]; /* wrap into the pad, like c3d_tile_rgba8's clamp */
    if (!C3D_TexInitMipmap(&t->tex, (u16) pw, (u16) ph, GPU_RGBA8)) return 0;
    for (lv = 0; lv <= maxlevel; lv++) {
        const uint32_t lw = pw >> lv, lh = ph >> lv, box = 1u << lv, nn = box * box;
        const uint32_t *lin = s_mip_l0;
        if (lv > 0) {
            uint32_t lx, ly, bx, by;
            for (ly = 0; ly < lh; ly++)
                for (lx = 0; lx < lw; lx++) {
                    uint32_t ar = 0, ag = 0, ab = 0, aa = 0;
                    for (by = 0; by < box; by++)
                        for (bx = 0; bx < box; bx++) {
                            uint32_t c = s_mip_l0[(ly * box + by) * pw + (lx * box + bx)];
                            ar += c & 0xffu; ag += (c >> 8) & 0xffu;
                            ab += (c >> 16) & 0xffu; aa += (c >> 24) & 0xffu;
                        }
                    s_mip_l1[ly * lw + lx] = (ar / nn) | ((ag / nn) << 8) | ((ab / nn) << 16) | ((aa / nn) << 24);
                }
            lin = s_mip_l1;
        }
        c3d_tile_rgba8(lin, s_mip_tile, lw, lh, lw, lh);
        C3D_TexLoadImage(&t->tex, s_mip_tile, GPU_TEXFACE_2D, lv);
    }
    C3D_TexFlush(&t->tex);
    t->hasmips = 1; t->maxlevel = maxlevel;
    s_nmipchain++;
    return 1;
}


/* Set for the duration of the 3DS-4 probe's texture create: the probe must be able to upload a
 * texture with NO seam armed, or the probe could never report on a build where nothing consumes a
 * native texture handle yet. */
static int s_tex_upload_force;

/* ★ The GPU upload is gated on a seam that actually CONSUMES a texture handle
 * (TGFX_SEAM_TEXTURE_USERS), NOT on "tgfx_tex_create was called": the cart loader decodes every
 * world texture on every target, and on 3DS that many C3D_TexInit allocations is real FCRAM spent
 * for a handle no draw names yet. Same reasoning as the find-vs-create split in tgfx_gl.c; the
 * mask is boot-constant, so a texture created while unarmed simply has no GPU image (ok = 0) and
 * the draw path skips it instead of sampling garbage. */
/* Upload result: 1 = GPU image ready, 0 = transient failure (allocation/OOM;
 * a later create may retry), -1 = permanent rejection (format/dimensions this
 * backend can never upload; tgfx_tex_create tombstones it). */
static int c3d_tex_upload(C3dTex *t, const uint32_t *src)
{
    static int s_bad_fmt_logged;
    int pw, ph;
    if ((int) t->fmt != (int) TGFX_TF_RGBA32) {
        /* No caller produces these yet (textload.c decodes EVERY N64 format to RGBA8 before it
         * reaches the HAL, and onscrn.c's 16-bit path pre-combines to RGBA8 too), so the decode
         * for them is deliberately not written on speculation — an unexercised decoder is a bug
         * farm. Log ONCE with the format so a future caller is not silently texture-less. */
        if (s_bad_fmt_logged++ == 0) {
            char line[128];
            snprintf(line, sizeof line, "[tgfx3ds] tex: fmt %d has no PICA decode - no GPU image",
                     (int) t->fmt);
            plat3dsBootLog(line);
        }
        return -1;
    }
    pw = (int) c3d_next_pot((uint32_t) t->w); ph = (int) c3d_next_pot((uint32_t) t->h);
    /* PICA's maximum texture dimension is 1024 (log2 size field is 1..1024). A larger source would
     * need a real downscale, which no caller feeds today (textload caps at the cart's texture sets),
     * so refuse loudly instead of uploading a truncated image that samples garbage past 1024. */
    if (pw > 1024 || ph > 1024) {
        static int s_big_logged;
        if (s_big_logged++ == 0) {
            char line[128];
            snprintf(line, sizeof line, "[tgfx3ds] tex: %dx%d exceeds PICA's 1024 max - no GPU image", t->w, t->h);
            plat3dsBootLog(line);
        }
        return -1;
    }
    t->hasmips = 0; t->maxlevel = 0; t->swzfmt = 0;
    /* ★ Phase 5b wiring step 3 — THE PRE-SWIZZLED FAST PATH. `tools/bake_3ds.py --emit-swz` ships the
     * payload already in the exact byte layout `C3D_TexInit` allocates (8x8 Morton blocks, ABGR /
     * 16-bit texels, POT-padded), so a hit here is `C3D_TexInit(fmt)` + one `memcpy` instead of the
     * decode-site RGBA8 -> tile pass — and on the 16-bit tier it also skips the RGBA8->RGB565/RGBA4
     * repack. The row carries `pw ph fmt len`, which is why the metadata is asked for FIRST: the
     * reader's capacity contract is an exact byte equality (bytes vs count is the defect that made
     * the mesh bake fall back silently once), so the consumer must allocate for the row's own three
     * values rather than guess a tier and tear the allocation down again.
     * ☒ NOT the mip path: a baked payload is level 0 only, so `nativemip 1`'s chain is deliberately
     * skipped on a hit and the texture keeps a single level (a chain would have to be rebuilt from
     * the linear image, which is what the bake exists to avoid). */
    {
        unsigned long long bkey = g_tgfx_pending_bake_key;
        g_tgfx_pending_bake_key = 0;
        if (bkey) {
            int bpw, bph, bfmt, blen;
            if (tgfx_bake_textures_swz_info(bkey, &bpw, &bph, &bfmt, &blen) &&
                bpw > 0 && bph > 0 && blen > 0 && bpw <= 1024 && bph <= 1024) {
                GPU_TEXCOLOR gf = (bfmt == TGFX_SWZ_RGBA8)  ? GPU_RGBA8
                                : (bfmt == TGFX_SWZ_RGB565) ? GPU_RGB565
                                                            : GPU_RGBA4;
                if (C3D_TexInit(&t->tex, (u16) bpw, (u16) bph, gf)) {
                    if (tgfx_bake_textures_read_swz(bkey, t->tex.data, blen, 0, 0, 0) == blen) {
                        static int s_swz_logged;
                        t->pw = bpw; t->ph = bph; t->swzfmt = bfmt;
                        if (s_swz_logged++ < 3) {
                            char line[144];
                            snprintf(line, sizeof line,
                                     "[tgfx3ds] texbake: %dx%d swz hit fmt=%d (%d B) - memcpy, no tile",
                                     t->w, t->h, bfmt, blen);
                            plat3dsBootLog(line);
                        }
                    } else {
                        /* The row was announced but its bytes could not be read: drop the
                         * allocation and fall through to the decode->tile path, which is always
                         * correct. Counted, because a silent fallback is how a dead bake hid here
                         * before. */
                        static int s_swzr_logged;
                        C3D_TexDelete(&t->tex);
                        if (s_swzr_logged++ == 0)
                            plat3dsBootLog("[tgfx3ds] texbake: swz row unreadable - fell back to tile");
                    }
                }
            }
        }
    }
    if (t->swzfmt) {
        pw = t->pw; ph = t->ph;
    } else {
        extern int g_cfg_nativemip;
        int built = 0;
        if (g_cfg_nativemip) {
            if (pw < 8 || ph < 8 || (size_t) pw * ph > C3D_MIP_MAX_TEXELS) {
                /* Over the chain cap (or too small to have a level 1 worth building): stay single-level and
                 * say so ONCE, so "the chain did not help" and "the chain was never built here" stay
                 * distinguishable — the vault pattern this port keeps re-learning. */
                static int s_cap_logged;
                if (s_cap_logged++ == 0) {
                    char line[128];
                    snprintf(line, sizeof line, "[tgfx3ds] natmipchain: %dx%d over the %ux%u cap - single level",
                             t->w, t->h, (unsigned) C3D_MIP_MAX_DIM, (unsigned) C3D_MIP_MAX_DIM);
                    plat3dsBootLog(line);
                }
            } else {
                built = c3d_mip_build(t, src, (uint32_t) pw, (uint32_t) ph);
                if (built) {
                    static int s_chain_logged;
                    if (s_chain_logged++ == 0) {
                        char line[128];
                        snprintf(line, sizeof line, "[tgfx3ds] natmipchain: %dx%d -> %dx%d levels 0..%d build OK",
                                 t->w, t->h, pw, ph, t->maxlevel);
                        plat3dsBootLog(line);
                    }
                } else {
                    static int s_cfail_logged;
                    if (s_cfail_logged++ == 0)
                        plat3dsBootLog("[tgfx3ds] natmipchain: C3D_TexInitMipmap FAILED (linear heap) - single level");
                }
            }
        }
        if (!built) {
            if (!c3d_texpool_admit(&t->tex, pw, ph, GPU_RGBA8, (size_t) pw * ph * 4)) {
                /* OOM on the LINEAR heap. The reference for this failure mode is CLAUDE.md's texture-OOM
                 * note (C3D_TexInit failing under FCRAM pressure is a real, observed 3DS state): leave the
                 * handle GPU-less so the draw skips it (an N64 missing texture is a no-show, not garbage). */
                static int s_oom_logged;
                if (s_oom_logged++ == 0) plat3dsBootLog("[tgfx3ds] tex: C3D_TexInit FAILED (linear heap) - draw will skip");
                s_texpool_oom++;
                c3d_ret_shed();
                return 0;
            }
            c3d_tile_rgba8(src, (uint32_t *) t->tex.data, (uint32_t) t->w, (uint32_t) t->h,
                           (uint32_t) pw, (uint32_t) ph);
        }
    }
    /* Sampler policy mirrors the GL arm's default (tgfx_gl.c): bilinear magnification and a
     * repeat wrap. ★ The per-draw G_TF_POINT bit (TGFX_MF_TEX_POINT) is a MATERIAL flag and the
     * sampler is a TEXTURE property, so the value stamped here is only the DEFAULT every draw
     * inherits — the per-draw half is asserted at the bind site (`nativepoint 1`, 3DS-6 iter 181)
     * for the same reason the wrap pair and the LOD ceiling are. It was measured inert at the HUD's
     * 2x magnification (iter 82); the lever exists because MINIFICATION is the regime where the two
     * filters differ by a whole high-pass octave (iter 180 hp ratio 0.611), and the vault's
     * `fast3d-cache-node-default-sampler-is-a-no-op-before-upload` is the hazard being avoided by
     * setting this AFTER C3D_TexInit (before the upload the param block does not exist). */
    C3D_TexSetFilter(&t->tex, GPU_LINEAR, GPU_LINEAR);
    /* ★ 3DS-6 (iter 135) — the MIP FILTER, set at create because the param word must be complete before
     * the first `C3D_TexBind` copies it to the command list. The per-draw half is the LOD RANGE
     * (`tex.maxLevel` at the bind site): this line says "when a chain is sampled, blend between levels
     * bilinearly"; the bind site says "which level is the ceiling for THIS draw". */
    if (t->hasmips) C3D_TexSetFilterMipmap(&t->tex, GPU_LINEAR);
    C3D_TexSetWrap(&t->tex, GPU_REPEAT, GPU_REPEAT);
    t->pw = pw; t->ph = ph;
    t->us = (float) t->w / (float) pw;
    t->vs = (float) t->h / (float) ph;
    t->ok = 1;
    t->bytes = c3d_texpool_price(pw, ph, (t->swzfmt && t->swzfmt != TGFX_SWZ_RGBA8) ? 2 : 4,
                                 t->hasmips ? t->maxlevel : 0);
    s_texpool_bytes += t->bytes;
    /* FCRAM census: the LINEAR heap is where every one of these lives, and the whole reason the
     * upload is gated on a consuming seam is that a level decodes hundreds of them. One line every
     * 128 uploads is enough to answer "what does arming a native texture seam cost" without
     * turning the boot log into a per-texture diary (which is itself the SD-per-line trap). */
    {
        static int s_nup, s_nlog;
        if ((++s_nup % 128) == 0 || s_nlog++ == 0) {
            char line[160];
            snprintf(line, sizeof line, "[tgfx3ds] tex: %d uploaded (%d with a mip chain), last %dx%d -> %dx%d, linFreeKB=%u",
                     s_nup, s_nmipchain, t->w, t->h, pw, ph, (unsigned) (linearSpaceFree() / 1024));
            plat3dsBootLog(line);
        }
    }
    return 1;
}

/* 3DS-4 self-test: prove the CPU half of the upload on the device, at boot, in one boot.log line.
 * What it can and cannot say is the point:
 *   - it CAN say the tile permutation is a bijection (round-trip back to linear == source),
 *   - it CAN say the pad band is the replicated edge (not zeros, not uninitialised FCRAM),
 *   - it CAN say the channel order is the documented ABGR one (a known R,G,B,A texel must appear as
 *     the u32 0xRRGGBBAA-free form 0xAABBGGRR-mapped value checked below),
 *   - it CANNOT say whether PICA agrees. Only a rasterized sample can, which is the textured probe
 *     (`turok.cfg nativedrawprobe 2`). The two together are the measurement; either alone is not. */
void tgfx_c3d_tex_selftest(void)
{
    uint32_t img8[64], imgodd[12 * 20], back[64];
    C3dTex   *t;
    int i, mism = 0, padok = 1;
    TGfxTex  h8, hodd;
    for (i = 0; i < 64; i++) img8[i] = (uint32_t) (i * 2654435761u);
    /* A known texel for the channel assertion: R=1 G=2 B=3 A=4 -> ABGR in memory -> 0x04030201 on
     * a little-endian host. If the upload dropped/rotated a channel this is the line that says so. */
    img8[0] = 0x04030201u;
    for (i = 0; i < 12 * 20; i++) imgodd[i] = (uint32_t) (0x80000000u + (unsigned) i);
    s_tex_upload_force = 1;
    h8   = tgfx_tex_create(8, 8, TGFX_TF_RGBA32, img8, 0x7433530000000001ULL);
    hodd = tgfx_tex_create(12, 20, TGFX_TF_RGBA32, imgodd, 0x7433530000000002ULL);
    s_tex_upload_force = 0;
    t = (h8 > 0 && (int) h8 <= s_ntex) ? &s_textures[(int) h8 - 1] : NULL;
    if (!t || !t->ok) {
        plat3dsBootLog("[tgfx3ds] texselftest: FAILED - no 8x8 GPU image (C3D_TexInit/seam gate)");
    } else {
        c3d_untile_rgba8((const uint32_t *) t->tex.data, back, 8, 8);
        for (i = 0; i < 64; i++) {
            /* `back` is ABGR as stored, so undo that one conversion before comparing to the source. */
            if (c3d_rgba_to_abgr(back[i]) != img8[i]) mism++;
        }
        if (c3d_rgba_to_abgr(back[0]) != 0x04030201u) mism += 1000;  /* channel order, reported apart */
        {
            char line[176];
            snprintf(line, sizeof line,
                     "[tgfx3ds] texselftest: 8x8 tile roundtrip mism=%d ch0=%08x (expect 04030201)",
                     mism, (unsigned) c3d_rgba_to_abgr(back[0]));
            plat3dsBootLog(line);
        }
    }
    t = (hodd > 0 && (int) hodd <= s_ntex) ? &s_textures[(int) hodd - 1] : NULL;
    if (!t || !t->ok) {
        plat3dsBootLog("[tgfx3ds] texselftest: FAILED - no 12x20 GPU image");
    } else {
        /* Padded 12x20 -> 16x32 (POT). The pad band must be a COPY of the last real column/row. */
        {
            int pw = t->pw, ph = t->ph, lw = t->w, lh = t->h;
            uint32_t *lin = (uint32_t *) malloc((size_t) pw * (size_t) ph * sizeof(uint32_t));
            if (lin) {
                c3d_untile_rgba8((const uint32_t *) t->tex.data, lin, (uint32_t) pw, (uint32_t) ph);
                /* Pad columns lw..pw-1 must equal column lw-1 of the SAME clamped source row, and
                 * pad rows lh..ph-1 must equal row lh-1 of the same clamped column — i.e. exactly the
                 * edge replication c3d_tile_rgba8 performs. Compared in SOURCE orientation (undo the
                 * ABGR conversion first) so a channel-order bug cannot hide inside a pad check. */
                for (i = 0; i < ph && padok == 1; i++) {
                    int ry = i < lh ? i : lh - 1;
                    uint32_t ref = c3d_rgba_to_abgr(lin[(uint32_t) ry * pw + (lw - 1)]);
                    for (int k = lw; k < pw; k++)
                        if (c3d_rgba_to_abgr(lin[(uint32_t) i * pw + k]) != ref) { padok = 0; break; }
                }
                for (i = 0; i < pw && padok == 1; i++)
                    for (int k = lh; k < ph; k++)
                        if (c3d_rgba_to_abgr(lin[(uint32_t) k * pw + i])
                            != c3d_rgba_to_abgr(lin[(uint32_t) (lh - 1) * pw + i])) { padok = 0; break; }
                free(lin);
            } else padok = -1;
        }
        {
            char line[176];
            snprintf(line, sizeof line,
                     "[tgfx3ds] texselftest: 12x20 -> %dx%d pad-replicate %s", t->pw, t->ph,
                     padok == 1 ? "ok" : (padok == 0 ? "BROKEN" : "skipped(malloc)"));
            plat3dsBootLog(line);
        }
    }
    if (h8)   tgfx_tex_release(h8);
    if (hodd) tgfx_tex_release(hodd);
}

/* Recent transient upload failures, throttled by render frame. A texture that
 * just failed TexInit under heap pressure should not be re-uploaded on every
 * texture-change event during the same pressure window; 60 frames (~2 s at
 * the 30 Hz tick) is long enough for the owner flush/load to change the heap
 * state, short enough that recovery is prompt. Permanent rejections do not
 * use this table - they tombstone their slot (perm_fail below). */
static struct { uint64_t hash; int frame; } s_tex_retry[16];
static unsigned s_tex_retry_i;

/* Nonzero while `hash` failed a transient upload within the last 60 render frames. */
int tgfx_tex_retry_throttled(uint64_t hash) {
    int rf = turokGfxRenderFrame(), ri;
    if (rf < 0 || hash == 0) return 0;
    for (ri = 0; ri < 16; ri++)
        if (s_tex_retry[ri].hash == hash && rf - s_tex_retry[ri].frame < 60) return 1;
    return 0;
}
static void c3d_tex_retry_note(uint64_t hash) {
    int rf = turokGfxRenderFrame();
    if (rf >= 0 && hash != 0) {
        s_tex_retry[s_tex_retry_i % 16].hash = hash;
        s_tex_retry[s_tex_retry_i % 16].frame = rf;
        s_tex_retry_i++;
    }
}

TGfxTex tgfx_tex_create(int w, int h, TGfxTexFmt fmt, const void *texels, uint64_t content_hash) {
    const int evictable = g_tgfx_tex_evictable;
    g_tgfx_tex_evictable = 0;
    if (!s_inited) tgfx_init();
    TGfxTex h2 = tgfx_tex_lookup(content_hash);
    if (h2 != TGFX_NULL) {
        C3dTex *et = &s_textures[(int) h2 - 1];
        if (!evictable) et->cls = C3D_TEXCLS_PINNED;   /* a caller that keeps the handle pins the image */
#ifdef C3D_TEXPOOL_PROOF
        c3d_texpool_stress_touch(et);
#endif
        et->last_use = C3D_TEXPOOL_NEXT;
        if (et->perm_fail) return TGFX_NULL;   /* permanent rejection: never re-attempt */
        if (!et->ok && texels && w > 0 && h > 0
            && (s_tex_upload_force || (g_turok_native & TGFX_SEAM_TEXTURE_USERS))) {
            /* Hydrate a slot created while the consuming seam was unarmed (or
             * otherwise left GPU-less). Upload into the EXISTING slot: handles
             * already naming it stay valid, unlike a rollback/recreate cycle. */
            int up;
            if (tgfx_tex_retry_throttled(content_hash)) return TGFX_NULL;   /* failed within the last 60 frames */
            up = c3d_tex_upload(et, (const uint32_t *) texels);
            if (up < 0) { et->perm_fail = 1; return TGFX_NULL; }
            if (up == 0) { c3d_tex_retry_note(content_hash); return TGFX_NULL; }   /* transient: retried after the window */
        }
        if (tgfx_owner_adopt(TGFX_RES_TEX, (uint32_t) h2))
            s_textures[(int)h2 - 1].refs++;
        return h2;
    }
    if (tgfx_tex_retry_throttled(content_hash)) return TGFX_NULL;   /* transient failure inside the throttle window */
    {
        int id = -1;
        for (int i = 0; i < s_ntex; i++) if (!s_textures[i].used) { id = i; break; }
        if (id < 0) {
            if (s_ntex == s_captex) {
                int nc = s_captex ? s_captex * 2 : 128;
                C3dTex *nt = (C3dTex *)realloc(s_textures, nc * sizeof(C3dTex));
                if (!nt) { s_reg_fail++; return TGFX_NULL; }
                s_textures = nt; s_captex = nc;
            }
            id = s_ntex++;
        }
        {
            C3dTex *t = &s_textures[id];
            memset(t, 0, sizeof *t);
            t->w = w; t->h = h; t->fmt = (int)fmt;
            t->hash = content_hash; t->used = 1; t->refs = 1;
            t->cls = evictable ? C3D_TEXCLS_EVICTABLE : C3D_TEXCLS_PINNED;
            t->last_use = C3D_TEXPOOL_NEXT;
            /* 3DS-4: decode -> tile -> C3D_TexInit (see c3d_tex_upload above). */
            if (texels && w > 0 && h > 0
                && (s_tex_upload_force || (g_turok_native & TGFX_SEAM_TEXTURE_USERS))) {
                int up = c3d_tex_upload(t, (const uint32_t *) texels);
                if (up < 0) {
                    /* Permanent rejection (format/dimensions): tombstone the slot.
                     * The handle stays published so materials name it, tgfx_tex_alive
                     * stays false, the apply path skips its draws explicitly, and the
                     * lookup above returns TGFX_NULL without ever re-attempting. */
                    t->perm_fail = 1;
                } else if (up == 0) {
                    /* Transient failure (TexInit under heap pressure): roll the slot
                     * back as before, and throttle re-upload of this content for 60
                     * render frames so a sustained-OOM window does not pay a TexInit
                     * attempt on every texture-change event. */
                    static int s_oomlog; static unsigned s_tex_oom;
                    s_tex_oom++;
                    c3d_tex_retry_note(content_hash);
                    if (s_oomlog++ < 4) {
                        char lb[128];
                        snprintf(lb, sizeof lb, "[tgfx3ds] tex create rolled back (no GPU image, oom #%u)", s_tex_oom);
                        plat3dsBootLog(lb);
                    }
                    memset(t, 0, sizeof *t);
                    return TGFX_NULL;
                }
            }
        }
        if (!tgfx_hidx_insert(&s_texidx, id, content_hash)) s_texidx_bad = 1;   /* TEXLOOKUP-O1 */
        tgfx_owner_adopt(TGFX_RES_TEX, (uint32_t)(id + 1));
        return (TGfxTex)(id + 1);
    }
}
/* 3DS-4: the GPU texture behind a HAL handle, for the RECORD/REPLAY queue. Returned as `void *`
 * because this file is C and gfx_citro3d.cpp is C++ (the extern is `const void *` there); the
 * object is a C3D_Tex and only that TU dereferences it. Returns 0 when the handle has no GPU image
 * yet, so the caller can queue an UNTEXTURED cmd instead of binding a texture that does not exist.
 * `us`/`vs` are the padded-dimension uv scale the vertex stage must apply. */
int tgfx_c3d_tex_gpu(TGfxTex h, const void **tex, float *us, float *vs)
{
    int i = (int) h - 1;
    if (tex) *tex = NULL;
    if (i < 0 || i >= s_ntex || !s_textures[i].used || !s_textures[i].ok) return 0;
    if (tex) *tex = &s_textures[i].tex;
    if (us) *us = s_textures[i].us;
    if (vs) *vs = s_textures[i].vs;
    return 1;
}
/* Linear scan; used only after a failed index insert latched s_texidx_bad. */
static TGfxTex tex_lookup_scan_fallback(uint64_t content_hash) {
    for (int i = 0; i < s_ntex; i++)
        if (s_textures[i].used && s_textures[i].hash == content_hash) return (TGfxTex)(i + 1);
    return TGFX_NULL;
}
TGfxTex tgfx_tex_lookup(uint64_t content_hash) {
    static unsigned s_steps;
    TGfxTex r = TGFX_NULL;
    int i;
    if (content_hash == 0) return TGFX_NULL;
    if (s_texidx_bad) {
        r = tex_lookup_scan_fallback(content_hash);
    } else {
        i = tgfx_hidx_find(&s_texidx, content_hash, &s_steps);
        if (i >= 0 && i < s_ntex && s_textures[i].used && s_textures[i].hash == content_hash)
            r = (TGfxTex)(i + 1);
    }
    return r;
}
/* A true answer is a use: the texture loader asks this, then draws with the handle without a create. */
int tgfx_tex_alive(TGfxTex h) {
    int i = (int) h - 1;
    if (i < 0 || i >= s_ntex || !s_textures[i].used) return 0;
#ifdef C3D_TEXPOOL_PROOF
    c3d_texpool_stress_touch(&s_textures[i]);
#endif
    if (!s_textures[i].ok) return 0;
    s_textures[i].last_use = C3D_TEXPOOL_NEXT;
    return 1;
}
uint64_t tgfx_tex_hash(TGfxTex t) {
    int i = (int) t - 1;
    return (i >= 0 && i < s_ntex && s_textures[i].used) ? s_textures[i].hash : 0;
}
uint64_t tgfx_mesh_hash(TGfxMesh m) {
    int i = (int) m - 1;
    return (i >= 0 && i < s_nmesh && s_meshes[i].used) ? s_meshes[i].hash : 0;
}
void tgfx_tex_release(TGfxTex t) {
    int i = (int)t - 1;
    if (i < 0 || i >= s_ntex || !s_textures[i].used) return;
    /* PD-revision 4: refcounted (content-hash dedup shares one object between blocks). */
    if (--s_textures[i].refs > 0) return;
    /* 3DS-4: citro3d owns the tiled allocation — C3D_TexDelete is the ONLY release path. */
    if (s_textures[i].ok) {
        C3D_TexDelete(&s_textures[i].tex); s_textures[i].ok = 0;
        s_texpool_bytes -= s_textures[i].bytes; s_textures[i].bytes = 0;
    }
    tgfx_hidx_remove(&s_texidx, i);   /* TEXLOOKUP-O1: unlink before the slot stops being used */
    s_textures[i].used = 0; s_textures[i].hash = 0; s_textures[i].refs = 0;
}

/* ============================ meshes ============================ */
TGfxMesh tgfx_mesh_create(const TGfxVtxN64 *v, int nv, const uint16_t *idx, int ni, uint64_t content_hash) {
    if (!s_inited) tgfx_init();
    TGfxMesh h = tgfx_mesh_lookup(content_hash);
    if (h != TGFX_NULL) {
        if (tgfx_owner_adopt(TGFX_RES_MESH, (uint32_t) h))
            s_meshes[(int)h - 1].refs++;
        return h;
    }
    {
        /* PD-revision 4: reuse a freed slot so an evict/reload cycle cannot grow this table
         * without bound (the cart cache relocates blocks by design). */
        int id = -1;
        for (int i = 0; i < s_nmesh; i++) if (!s_meshes[i].used) { id = i; break; }
        if (id < 0) {
            if (s_nmesh == s_capmesh) {
                int nc = s_capmesh ? s_capmesh * 2 : 256;
                C3dMesh *nm = (C3dMesh *)realloc(s_meshes, nc * sizeof(C3dMesh));
                if (!nm) { s_reg_fail++; return TGFX_NULL; }
                s_meshes = nm; s_capmesh = nc;
            }
            id = s_nmesh++;
        }
        {
            C3dMesh *m = &s_meshes[id];
            memset(m, 0, sizeof *m);
            /* Store a linearAlloc (GPU-visible) copy, keyed by content hash. The C3D_BufInfo +
             * retained draw land with S1's 3DS verification. */
            if (nv > 0 && v) {
                m->verts = (TGfxVtxN64 *)linearAlloc((size_t)nv * sizeof(TGfxVtxN64));
                if (m->verts) memcpy(m->verts, v, (size_t)nv * sizeof(TGfxVtxN64));
                m->nv = nv;
            }
            if (ni > 0 && idx) {
                m->idx = (uint16_t *)linearAlloc((size_t)ni * sizeof(uint16_t));
                if (m->idx) memcpy(m->idx, idx, (size_t)ni * sizeof(uint16_t));
                m->ni = ni;
            }
            /* Transactional: a failed vertex or index allocation must not publish a
             * half-built mesh - nv was already recorded above, and the AABB build
             * below reads verts[i] unconditionally, so a NULL verts with nv > 0 was
             * a null dereference and a live-but-incomplete mesh. Roll the slot back
             * and report no mesh; staging then skips the draw as it does for a
             * missing handle, and a later create can retry. */
            if ((nv > 0 && v && !m->verts) || (ni > 0 && idx && !m->idx)) {
                static int s_moomlog;
                if (m->verts) linearFree(m->verts);
                if (m->idx) linearFree(m->idx);
                memset(m, 0, sizeof *m);
                if (s_moomlog++ < 4) plat3dsBootLog("[tgfx3ds] mesh create rolled back (linear alloc failed)");
                return TGFX_NULL;
            }
            /* 3DS-3: the retained BufInfo (see the C3dMesh field note). Built here, once. */
            if (m->verts) {
                int b0, b1, b2;
                BufInfo_Init(&m->bi);
                b0 = BufInfo_Add(&m->bi, (const void *)((const char *)m->verts + 0),
                                 (ptrdiff_t)sizeof(TGfxVtxN64), 1, 0);
                b1 = BufInfo_Add(&m->bi, (const void *)((const char *)m->verts + 8),
                                 (ptrdiff_t)sizeof(TGfxVtxN64), 1, 1);
                b2 = BufInfo_Add(&m->bi, (const void *)((const char *)m->verts + 12),
                                 (ptrdiff_t)sizeof(TGfxVtxN64), 1, 2);
                m->bi_ok = (b0 >= 0 && b1 >= 0 && b2 >= 0);
                if (!m->bi_ok) {
                    char line[128];
                    snprintf(line, sizeof line,
                             "[tgfx3ds] mesh BufInfo REJECTED (pos=%d uv=%d cn=%d)", b0, b1, b2);
                    plat3dsBootLog(line);
                }
            }
            m->hash = content_hash;
            m->used = 1;
            m->refs = 1;
            /* PD-revision 3: object-space AABB (bounds the whole vertex array; see tgfx_gl.c). */
            { float mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
              for (int i = 0; i < m->nv; i++) {
                  const float p[3] = { (float)m->verts[i].x, (float)m->verts[i].y, (float)m->verts[i].z };
                  for (int k = 0; k < 3; k++) { if (p[k] < mn[k]) mn[k] = p[k]; if (p[k] > mx[k]) mx[k] = p[k]; }
              }
              for (int k = 0; k < 3; k++) { m->mn[k] = mn[k]; m->mx[k] = mx[k]; } }
        }
        /* ★ 3DS-0 DEVICE INSTRUMENT — prove the S1 seam EXECUTES on ARM and measure what its
         * retained table costs the LINEAR heap (where PICA textures live; the tightest FCRAM slice
         * on an Old 3DS, so this number is the budget 3DS-3's draw and 3DS-5's linear-memory rule
         * are judged against). Free unless `debug 1`. With `native s1` on device the world still
         * renders through Fast3D (the native draw is 3DS-1..3), so this table is the ONLY
         * observable of the gate — and it is exactly the table the C3D draw will consume, so
         * "did the seam arm on hardware?" becomes a measurement instead of an assumption. */
        {   extern int g_cfg_debug; extern void plat3dsBootLog(const char *);
            static unsigned s_creates, s_kb; static int s_logged;
            const unsigned b = (unsigned)((size_t)nv * sizeof(TGfxVtxN64) + (size_t)ni * sizeof(uint16_t));
            s_creates++; s_kb += (b + 1023u) / 1024u;
            if (!s_logged && g_cfg_debug) {
                char line[128];
                s_logged = 1;
                snprintf(line, sizeof line,
                         "[tgfx3ds] seam live: mesh #1 nv=%d ni=%d linear=%uKB total=%uKB",
                         nv, ni, (b + 1023u) / 1024u, s_kb);
                plat3dsBootLog(line);
                (void)s_creates;
            }
        }
        tgfx_owner_adopt(TGFX_RES_MESH, (uint32_t)(id + 1));
        return (TGfxMesh)(id + 1);
    }
}
TGfxMesh tgfx_mesh_lookup(uint64_t content_hash) {
    if (content_hash == 0) return TGFX_NULL;
    for (int i = 0; i < s_nmesh; i++)
        if (s_meshes[i].used && s_meshes[i].hash == content_hash) return (TGfxMesh)(i + 1);
    return TGFX_NULL;
}
/* Morph destination sections (CGeometry__Morph) rewrite the live Vtx array each frame. The retained
 * `verts` copy is exactly what the current draw expands per vertex, so an in-place memcpy is the
 * whole upload; refresh the object-space AABB too. (The retained BufInfo is built once and is not
 * the draw's source today — see the struct comment for the flush a revived BufInfo path would need.) */
void tgfx_mesh_update_verts(TGfxMesh m, const TGfxVtxN64 *v, int nv) {
    int i = (int)m - 1;
    if (!s_inited || i < 0 || i >= s_nmesh || !s_meshes[i].used) return;
    if (!v || nv <= 0 || nv != s_meshes[i].nv || !s_meshes[i].verts) return;
    memcpy(s_meshes[i].verts, v, (size_t)nv * sizeof(TGfxVtxN64));
    s_meshes[i].noretain = 1;   /* rewritten in place: never resident in the linear heap */
    c3d_exp_drop(&s_meshes[i]); /* source verts changed: cached expansion is stale */
    { float mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
      for (int j = 0; j < nv; j++) {
          const float p[3] = { (float)v[j].x, (float)v[j].y, (float)v[j].z };
          for (int k = 0; k < 3; k++) { if (p[k] < mn[k]) mn[k] = p[k]; if (p[k] > mx[k]) mx[k] = p[k]; }
      }
      for (int k = 0; k < 3; k++) { s_meshes[i].mn[k] = mn[k]; s_meshes[i].mx[k] = mx[k]; } }
}
void tgfx_mesh_release(TGfxMesh m) {
    int i = (int)m - 1;
    if (i < 0 || i >= s_nmesh || !s_meshes[i].used) return;
    if (--s_meshes[i].refs > 0) return;
    if (s_meshes[i].verts) linearFree(s_meshes[i].verts);
    if (s_meshes[i].idx) linearFree(s_meshes[i].idx);
    c3d_exp_drop(&s_meshes[i]);
    s_meshes[i].verts = NULL; s_meshes[i].idx = NULL; s_meshes[i].exp = NULL;
    s_meshes[i].used = 0; s_meshes[i].hash = 0; s_meshes[i].refs = 0;
}

/* PD-revision 4 leak probe (TUROK_NATIVE_RESLOG=1): live handle counts. */
void tgfx_resource_stats(int *mesh_live, int *tex_live) {
    int m = 0, t = 0, i;
    for (i = 0; i < s_nmesh; i++) if (s_meshes[i].used) m++;
    for (i = 0; i < s_ntex; i++)  if (s_textures[i].used) t++;
    if (mesh_live) *mesh_live = m;
    if (tex_live)  *tex_live = t;
}

/* PD-revision 3: classify a mesh against the eye plane (see turok_gfx.h). Lives here because the
 * bounds are per-mesh backend state; the clipper itself is shared (tgfx_common.c). */
int tgfx_mesh_near_state(TGfxMesh m, const float *mp) {
    int i = (int)m - 1, nIn = 0, nOut = 0;
    if (mp == NULL || i < 0 || i >= s_nmesh || !s_meshes[i].used) return TGFX_NEAR_IN;
    for (int c = 0; c < 8; c++) {
        const float p[3] = { (c & 1) ? s_meshes[i].mx[0] : s_meshes[i].mn[0],
                             (c & 2) ? s_meshes[i].mx[1] : s_meshes[i].mn[1],
                             (c & 4) ? s_meshes[i].mx[2] : s_meshes[i].mn[2] };
        const float z = p[0]*mp[2] + p[1]*mp[6] + p[2]*mp[10] + mp[14];
        const float w = p[0]*mp[3] + p[1]*mp[7] + p[2]*mp[11] + mp[15];
        if (z + w * (1.0f + TGFX_NEAR_GB) >= 0.0f) nIn++; else nOut++;
    }
    if (nOut == 0) return TGFX_NEAR_IN;
    if (nIn == 0)  return TGFX_NEAR_BEHIND;
    return TGFX_NEAR_STRADDLE;
}

/* ==================== 3DS-2: material key -> TEV / blend / depth ====================
 *
 * The combiner fidelity earned on the PC leg (11/11 scenes, bad_pct 0.0000 %) is expressed in
 * `g_turok_cc_selectors[combine][16]` — the game's OWN G_CCMUX_[x] / G_ACMUX_[x] ids for both cycles —
 * and on PC it is evaluated by a GL fragment shader (tgfx_gl.c). On PICA there is no shader for it:
 * the combiner IS the six fixed-function TEV stages. This block is that translation, and it is
 * STRUCTURALLY the same one the Fast3D route already uses (port/fast3d/gfx_citro3d.cpp:683
 * `buildTevChain` — one N64 cycle per TEV stage, chained through GPU_PREVIOUS), so the two 3DS
 * arms are comparable and a divergence is a bug in one of them, not a design difference.
 *
 * ★ Two things are PLANNED rather than applied directly, because both are measurable without a GPU:
 * (a) the stage chain, so `c3d_mat_selftest()` can walk every TGfxCombine and report how many fit
 *     the 6 PICA stages and how many need the white-texture literal or collide on the single
 *     per-stage constant register; (b) blend/depth/cull/alpha-test, mirrored 1:1 from the GL
 *     backend's ground-truth `apply_render_state` (tgfx_gl.c:1228). The draw (3DS-3) then only
 *     has to call `c3d_mat_apply` and submit vertices.
 *
 * ★ PICA has ONE constant register PER STAGE (per pipe pair). Turok's combiners routinely name TWO
 * per-draw constants in one cycle — `(PRIM-ENV)*TEXEL0+ENV` is G_CC_ROB_SELFILLUM_PSEUDO, used by
 * half the world. That is inexpressible in one stage on PICA. The plan records the collision
 * (`const_collide`) instead of silently dropping one, and first-wins (the Fast3D route's own rule,
 * gfx_citro3d.cpp:621 `recConst`). `c3d_mat_selftest` counts them so the size of the problem is a
 * number, not a guess — the same discipline as the S1 texture-LOD finding. */

/* PICA source operand classification for a raw N64 combiner selector.
 * ★ 3DS-3d adds C3D_S_FOG: the constant of the APPENDED fog stage is neither PRIM nor ENV — it is the
 * G_FOG colour (a different register entirely; `tgfx_set_fog`), and for the per-draw path its alpha is
 * that draw's averaged factor. It cannot be folded from the TGfxMaterial, which is why it needs its own
 * rank rather than reusing C3D_S_CENV (the pre-3DS-3d placeholder: a fogged draw then mixed toward the
 * ENVIRONMENT colour, i.e. toward whatever tint that section used). */
enum { C3D_S_UNSUP = 0, C3D_S_TEX0, C3D_S_TEX1, C3D_S_PRIMARY, C3D_S_PREV,
       C3D_S_CPRIM, C3D_S_CENV, C3D_S_CLIT, C3D_S_CZERO, C3D_S_FOG };

/* Raw G_CCMUX_[x] (rgb plane) -> classification. Case ORDER matters: G_CCMUX_1 == G_CCMUX_CENTER == 6
 * and G_CCMUX_0 == 31, exactly as gfx_pc.cpp's `switch (c[i][0][j])` resolves them (that switch is
 * what the Fast3D route feeds its TEV builder), so the literal wins over the texgen centre — Turok
 * never uses centre/scale in a combiner. */
static int c3d_cls_rgb(unsigned a)
{
    switch (a) {
        case G_CCMUX_COMBINED:      return C3D_S_PREV;
        case G_CCMUX_1:             return C3D_S_CLIT;      /* 6: literal 1 (see above) */
        case G_CCMUX_TEXEL0:        return C3D_S_TEX0;
        case G_CCMUX_TEXEL1:        return C3D_S_TEX1;
        case G_CCMUX_PRIMITIVE:     return C3D_S_CPRIM;
        case G_CCMUX_SHADE:         return C3D_S_PRIMARY;   /* the one per-vertex interpolant */
        case G_CCMUX_ENVIRONMENT:   return C3D_S_CENV;
        case G_CCMUX_TEXEL0_ALPHA:  return C3D_S_TEX0;      /* alpha-as-colour: op SRC_ALPHA */
        case G_CCMUX_TEXEL1_ALPHA:  return C3D_S_TEX1;
        case G_CCMUX_PRIMITIVE_ALPHA: return C3D_S_CPRIM;
        case G_CCMUX_SHADE_ALPHA:   return C3D_S_PRIMARY;
        case G_CCMUX_ENV_ALPHA:     return C3D_S_CENV;
        case G_CCMUX_0:             return C3D_S_CZERO;
        default:                    return C3D_S_UNSUP;     /* NOISE/K4/K5/LOD_FRACTION/PRIM_LOD */
    }
}
/* Raw G_ACMUX_[x] (alpha plane). G_ACMUX_COMBINED == G_ACMUX_LOD_FRACTION == 0 and
 * G_ACMUX_1 == G_ACMUX_PRIM_LOD_FRAC == 6; the COMBINED reading is the one Turok uses (same
 * positional disambiguation gfx_pc.cpp applies). */
static int c3d_cls_a(unsigned a)
{
    switch (a) {
        case G_ACMUX_COMBINED:      return C3D_S_PREV;
        case G_ACMUX_TEXEL0:        return C3D_S_TEX0;
        case G_ACMUX_TEXEL1:        return C3D_S_TEX1;
        case G_ACMUX_PRIMITIVE:     return C3D_S_CPRIM;
        case G_ACMUX_SHADE:         return C3D_S_PRIMARY;
        case G_ACMUX_ENVIRONMENT:   return C3D_S_CENV;
        case G_ACMUX_1:             return C3D_S_CLIT;
        case G_ACMUX_0:             return C3D_S_CZERO;
        default:                    return C3D_S_UNSUP;
    }
}

typedef struct {
    int rgb_func, a_func;            /* GPU_REPLACE / MODULATE / INTERPOLATE */
    int rgb_src[3], a_src[3];        /* GPU_TEVSRC */
    int rgb_op[3],  a_op[3];         /* GPU_TEVOP_RGB_* / GPU_TEVOP_A_* */
    int rgb_const, a_const;          /* C3D_S_CPRIM/CENV/CLIT/CZERO folded here, C3D_S_UNSUP = none */
    int const_collide;               /* two different constants wanted by one pipe in this stage */
    int const_collide_alpha;         /* same, for the alpha pipe (the mix split below splits RGB only) */
    /* ★ 3DS-6 (iter 178) — an OPERAND the classifier could not name was SUBSTITUTED with the shade
     * (the `default:` arm of c3d_plan_stage), which is a different event from a constant collision.
     * `unsupported` has always counted only the collision, so every recorded `unsup=0` reads as "no
     * operand was substituted" when it only ever meant "no constant collided" — the census field was
     * narrower than its name. Counted separately and reported separately so recorded artifacts keep
     * their meaning (iter 177 named this defect and deliberately did not redefine `unsupported`). */
    int substituted;                 /* an unnamed selector was drawn as the shade colour */
} C3dTevStage;

typedef struct {
    int          nstages, over_budget, unsupported;
    int          subst;          /* stages whose operand was substituted (see C3dTevStage.substituted) */
    int          fog;            /* 0 = none, 1 = per-vertex (PRIMARY.a), 2 = per-draw (CONSTANT.a) */
    int          fog_stage;      /* index of the appended fog stage, -1 when fog == 0 */
    /* ★ 3DS-3d — the fog is FROZEN with the plan, like the material. `fog_rgba` is the G_FOG colour
     * that was live when this draw was RECORDED (the appended stage's constant reads it, C3D_S_FOG), and
     * `fog_mul`/`fog_off` are the RAW fm/fo the vertex shader's factor needs. Reading them at replay time
     * would use whichever section was recorded LAST, which is the same class of bug 3DS-3c fixed for the
     * TEV plan. `fog_alpha` is the per-DRAW factor for mode 2 (0..255): the shade alpha is already spoken
     * for on those materials, so the factor rides the fog constant's alpha instead. */
    uint8_t      fog_rgba[4];
    float        fog_mul, fog_off;
    int          fog_alpha;
    C3dTevStage  st[6];
    /* render-mode state, mirrored from tgfx_gl.c apply_render_state */
    int blend, blend_src, blend_dst, depth_test, depth_write, cull;
    /* `at_en` = the cutoff is ON, `at_ref` = its THRESHOLD (0..255). Before iter 160 `at_ref` was a
     * second copy of the enable bit and every test ran at ref 0; see the 3DS-6 note where they are set. */
    int at_en, at_ref;
    /* ★★★ 3DS-6 (iter 130) — THE TEXTURE WRAP, RESOLVED AT PLAN TIME AND RE-ASSERTED PER DRAW.
     * The wrap is a property of the C3D_Tex OBJECT, which this backend shares by CONTENT HASH
     * (`tgfx_tex_lookup`), and the upload stamps it once as GPU_REPEAT/GPU_REPEAT
     * (tgfx_c3d.c, tgfx_c3d_tex_create). So a per-material `G_TX_CLAMP` / `G_TX_MIRROR` request has
     * nowhere to live unless the DRAW re-asserts it — this is the same "a lever written at create time
     * is overwritten per draw" defect class the HUD point sampler, `TGFX_MF_CULL_BACK` and the world
     * sampler each already paid for (CLAUDE.md §10), and the Fast3D 3DS arm solved it the same way:
     * snapshot the draw's wrap per cmd and re-apply it before the bind
     * (gfx_citro3d.cpp:2318-2324 records, :2773-2778 re-asserts). `wrap_s`/`wrap_t` hold
     * GPU_TEXTURE_WRAP_PARAM values so replay is pure playback, like every other plan field. */
    int wrap_s, wrap_t;
    /* ★★★ 3DS-6 ROOT CAUSE (iter 128) — THE DEPTH COMPARE FUNCTION, carried in the plan.
     * `c3d_mat_apply` used to emit `s_dp_cmp ? GPU_GEQUAL : GPU_LEQUAL`, on the comment's claim of
     * "default GEQUAL, as the Fast3D path seeds" (tgfx_c3d.c, the s_dp_* block). MEASURED: that claim is
     * false — GEQUAL appears NOWHERE in the Fast3D 3DS path. It derives `!compare ? GPU_ALWAYS :
     * (decal||inter||src_prim) ? GPU_LEQUAL : GPU_LESS` (gfx_citro3d.cpp:2606-2616), i.e. LESS for opaque
     * geometry, in a window-depth space where the frame clear writes FAR = 1.0
     * (gfx_citro3d.cpp:3667, `C3D_RenderTargetClear(..., 0xFFFFFFFF)`) and the map is `z_ndc + 1`
     * (gfx_citro3d.cpp:2626). Under GEQUAL a fragment is kept only when its depth is >= the buffer's, so
     * against a far-cleared buffer every FIRST-cover fragment is rejected and nothing ever paints. That is
     * the eraser: probe mode 10 (the world's own draws, the shipped plan state, TEV = REPLACE(TEXTURE0))
     * produced a frame pixel-identical to the failing arm (485 colours, one flat fill), while relaxing the
     * depth test alone (mode 9) painted the world's whole 79 % silhouette.
     * `depth_func`/`depth_zoff` are resolved at PLAN time for the same reason every other plan field is:
     * replay must be pure playback. `depth_zoff` is the Fast3D map offset (1.0, and 1.0-0.0015 for a
     * ZMODE_DEC decal's near-bias, gfx_citro3d.cpp:2625) — carried here so the native arm programs the
     * depth MAP it depends on instead of inheriting whatever the last Fast3D draw or the mid-frame clear
     * quad left behind (the clear quad leaves `(0, 1)`, gfx_citro3d.cpp:3088). */
    int depth_func;
    float depth_zoff;
    /* ★ 3DS-5(c) — PICA ZERO-COVERAGE DISCARD: a rule about SILICON, not about the frame.
     * On real PICA200 the SRC_ALPHA / 1-SRC_ALPHA blend intermittently renders alpha==0 fragments as
     * OPAQUE (angle/scene/frame dependent), so an alpha-blended draw with fully transparent texels can
     * flicker its transparent regions to a solid coloured quad. Mandarine's HLE blend always honours
     * alpha 0, so the rule can NEVER be falsified where it is written — it is the same hardware-only
     * class the Fast3D arm's torch-flame "yellow square" turned out to be (CLAUDE.md, commit
     * `4510566`; `port/fast3d/gfx_citro3d.cpp:2616-2633`). `zero_cov` records that this plan carries
     * the discard so `tgfx_c3d_hw_selftest` can assert it is on EVERY blended plan. */
    int zero_cov;
    /* ★ 3DS-6 (iter 135) — THE LOD BIT, CONSUMED. `TGFX_MF_NO_MIP` is the material's mirror of the
     * reference's per-draw `rdp.tex_lod` (turok_gfx.h:229-236): the reference samples the MIP CHAIN for
     * an MM16RGBA section and level 0 for everything else (geometry.c:903-906 + gfx_pc.cpp:3200). It is
     * resolved here for the same reason as the wrap pair (replay must not read live material state) and
     * it is expressed at the bind site as the texture's LOD ceiling (`maxLevel`), because the ceiling is a
     * property of the shared C3D_Tex object and has to be re-asserted per draw. When the upload built no
     * chain (`nativemip 0`, the shipped default) every texture's `maxLevel` is 0 from `C3D_TexInit`, so
     * both classes of draw still sample level 0 and this field is inert — measured behaviour-neutral
     * (iter 135: capture `cmp`-identical to iter 134's). Population it drives: 1–24 of 60 world draws per
     * frame, one class (`cc=12 flags=0x5`, the world's MM16RGBA sections). */
    int mip;            /* 1 = the reference samples mips for this draw (NO_MIP clear) */
} C3dMatPlan;

/* One TEV stage from one N64 cycle: c[4] = {a,b,c,d} raw selectors, `alpha` picks the classifier.
 * Formula is the N64's own (a-b)*c+d, which PICA expresses as INTERPOLATE(a,b,c) when d==b
 * (do_mix), MODULATE(a,c) when b==d==0 (do_multiply), and REPLACE(d) when c==0 (do_single) — the
 * same three specialisations gfx_cc.cpp:50-56 derives and gfx_citro3d.cpp:636 applies. */
/* ★ 3DS-6 (iter 129) — TEXEL1 IS THE SECOND TILE, AND WHEN THERE IS NO SECOND TILE IT IS THE FIRST.
 * The interpreter's combiner reads TEXEL1 from tile 1, and its GL twin collapses the sample explicitly:
 * `t1 = (u_useTex1 == 1) ? texture(u_tex1, v_uv) : t0` (tgfx_gl.c:492) — because a one-tile material
 * that still names TEXEL1 (Turok's `G_CC_TRILERP`, the dominant world combiner, is `TEXEL1, TEXEL0,
 * LOD_FRACTION, TEXEL0`) must reduce to |t0 - t0|*f + t0 = TEXEL0, not to "whatever tile 1 holds".
 * `u_useTex1` is `TGFX_MF_TEX1`, so the plan mirrors it exactly instead of assuming two tiles exist.
 * MEASURED BEFORE THIS RULE (`warp 2000`, arm B): the native frame carried full-height FLAT surfaces at
 * (223,209,158) and (5,7,9) where the reference is a uniform dark wall — a second texture unit that this
 * backend never binds (`C3D_TexBind` is called for unit 0 only).
 * When the material DOES carry TEX1 the selector stays on unit 1, which is the honest mapping until
 * 3DS-4 grows a second tile upload; no native seam sets the flag today (only onscrn.c's HUD does, and
 * S10 is not native on this backend), so this cannot silently substitute one texture for another. */
/* ★ 3DS-6 (iter 169) — THE TWO REGISTER-SOURCE LEVERS (see the block in port/src/config.c). `cyc` is the
 * N64 cycle index; the reference's divergences are cycle-1-specific or alpha-pipe-specific, so the
 * planner has to know which it is building. Both levers mirror the Fast3D 3DS arm's env chain
 * (gfx_citro3d.cpp:662-668 `tevSrc`, :824 `buildTev` first pass) and are inert at 0. */
static void c3d_plan_stage(C3dTevStage *s, const unsigned char c[4], int alpha, int have_tex1, int cyc)
{
    int cls[4], i;
    int do_single, do_multiply, do_mix;
    int func, *fsrc, *fop, *fconst;
    extern int g_cfg_nativeshadeprev, g_cfg_nativeaprimshade;
    /* 1 = this stage's SHADE operand should read the cycle-0 result instead of the interpolant. */
    const int shade_as_prev = (g_cfg_nativeshadeprev && cyc >= 1);
    /* 1 = the alpha pipe's PRIMITIVE operand should read the interpolated shade alpha instead of the
     * PRIM constant (cc=13's opaque-fine / translucent-divergent case). */
    const int aprim_as_shade = (g_cfg_nativeaprimshade && alpha);

    for (i = 0; i < 4; i++) cls[i] = alpha ? c3d_cls_a(c[i]) : c3d_cls_rgb(c[i]);
    /* `cls[i] == C3D_S_CZERO` in the C slot is the do_single form (gfx_cc.cpp: c[..][2]==SHADER_0). */
    do_single   = (cls[2] == C3D_S_CZERO);
    do_multiply = (cls[1] == C3D_S_CZERO && cls[3] == C3D_S_CZERO);
    do_mix      = (cls[1] == cls[3]);

    if (alpha) { func = 0; fsrc = s->a_src; fop = s->a_op; fconst = &s->a_const; }
    else       { func = 0; fsrc = s->rgb_src; fop = s->rgb_op; fconst = &s->rgb_const; }

    if (do_single)        func = GPU_REPLACE;
    else if (do_multiply) func = GPU_MODULATE;
    else if (do_mix)      func = GPU_INTERPOLATE;
    else                  func = GPU_MODULATE;   /* (a-b)*c+d -> MODULATE(a,c); b,d dropped */

    {   int pick[3] = { 0, 0, 0 };
        if (do_single)        pick[0] = 3;
        else if (do_multiply) { pick[0] = 0; pick[1] = 2; }
        else if (do_mix)      { pick[0] = 0; pick[1] = 1; pick[2] = 2; }
        else                  { pick[0] = 0; pick[1] = 2; }
        for (i = 0; i < 3; i++) {
            int k = pick[i], cl = cls[k];
            int srcc = GPU_PRIMARY_COLOR, op = alpha ? GPU_TEVOP_A_SRC_ALPHA : GPU_TEVOP_RGB_SRC_COLOR;
            switch (cl) {
                case C3D_S_TEX0: srcc = GPU_TEXTURE0;
                                 if (!alpha && (c[k] == G_CCMUX_TEXEL0_ALPHA)) op = GPU_TEVOP_RGB_SRC_ALPHA;
                                 break;
                case C3D_S_TEX1: srcc = have_tex1 ? GPU_TEXTURE1 : GPU_TEXTURE0;
                                 if (!alpha && (c[k] == G_CCMUX_TEXEL1_ALPHA)) op = GPU_TEVOP_RGB_SRC_ALPHA;
                                 break;
                case C3D_S_PRIMARY: srcc = shade_as_prev ? GPU_PREVIOUS : GPU_PRIMARY_COLOR; break;
                case C3D_S_PREV:    srcc = GPU_PREVIOUS; break;
                case C3D_S_CPRIM:
                    if (aprim_as_shade) { srcc = GPU_PRIMARY_COLOR; break; }
                    srcc = GPU_CONSTANT;
                    /* fall through to the shared constant folding below */
                    /* FALLTHROUGH */
                case C3D_S_CENV: case C3D_S_CLIT: case C3D_S_CZERO:
                    srcc = GPU_CONSTANT;
                    if (cl == C3D_S_CZERO) op = alpha ? GPU_TEVOP_A_ONE_MINUS_SRC_ALPHA
                                                      : GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR;
                    /* ONE constant register per stage: first-wins, and SAY SO. */
                    if (*fconst == C3D_S_UNSUP) { *fconst = cl; }
                    else if (*fconst != cl) { s->const_collide = 1; if (alpha) s->const_collide_alpha = 1; }
                    break;
                default:
                    /* NOISE/K4/K5/LOD/centre: not modelled. Draw as the shade colour rather than
                     * as black, and SAY SO (`substituted`) instead of letting the constant-collision
                     * counter stand in for it (iter 178 — `unsupported` never counted this). */
                    s->substituted = 1;
                    srcc = GPU_PRIMARY_COLOR; break;
            }
            fsrc[i] = srcc; fop[i] = op;
        }
        for (; i < 3; i++) {
            fsrc[i] = GPU_PRIMARY_COLOR;
            fop[i]  = alpha ? GPU_TEVOP_A_SRC_ALPHA : GPU_TEVOP_RGB_SRC_COLOR;
        }
    }
    if (alpha) s->a_func = func; else s->rgb_func = func;
}

/* Does the material's OUTPUT ALPHA depend on the SHADE (the interpolated per-vertex colour)? That is
 * the one question that picks the fog factor's channel: if it does, PRIMARY.a is already spoken for
 * and the factor must ride the fog constant's alpha (per-draw) instead. Scans the ALPHA pipe of every
 * live cycle — the same `G_ACMUX_SHADE` the classifiers above map to C3D_S_PRIMARY. */
static int c3d_sel_alpha_uses_shade(const unsigned char sel[16], int ncyc)
{
    int cyc, i;
    for (cyc = 0; cyc < ncyc; cyc++)
        for (i = 0; i < 4; i++)
            if (sel[cyc * 8 + 4 + i] == G_ACMUX_SHADE) return 1;
    return 0;
}

/* ★ 3DS-6 (iter 129) — THE CHANNEL DECISION NEEDS TWO MORE FACTS, and without them it sent the whole
 * opaque world through the PER-DRAW constant.
 *
 * `c3d_sel_alpha_uses_shade` above answers "does the ALPHA PIPE read the shade". That is necessary, not
 * sufficient. The fog factor riding PRIMARY.a is safe when the shade alpha's value cannot reach a
 * pixel, which is two independent conditions:
 *
 *   (a) the material's OUTPUT alpha is CONSUMED — a blend reads it as a factor, an alpha test as a
 *       cutoff. An opaque, unblended, untested draw (the world terrain: `blend=0 at=0/0 zc=0` in the
 *       boot log) writes its alpha and never reads it, so a combiner that computes `alpha = SHADE`
 *       (G_CC_MODULATERGB2's cycle 2, which is EVERY `cc=12` section) constrains nothing at all.
 *   (b) the material's RGB pipe does not read the shade ALPHA (`G_CCMUX_SHADE_ALPHA`, 11) — that feeds
 *       the COLOUR, so PRIMARY.a is spoken for whatever the alpha pipe does.
 *
 * MEASURED (`warp 2000`, the first three native draws): `mat 1 cc=12 blend=0 at=0/0 zc=0 fog=2` — the
 * largest draw in the frame carried a per-DRAW average factor where the interpreter applies a per-VERTEX
 * distance gradient (`c3d_nat_fog_alpha` reduces the span to one byte). That is not a rendering bug the
 * mask can hide: it is the difference between "fog" and "a flat tint", and it is exactly the shape of
 * the residual 3DS-6 was measuring. */
static int c3d_plan_alpha_consumed(const C3dMatPlan *p) { return (p->blend || p->at_en) ? 1 : 0; }

/* ★ 3DS-6 (iter 130) — the wrap mapping is the Fast3D 3DS arm's, verbatim (`cmToPica`,
 * gfx_citro3d.cpp:1745-1756), because that is the mapping this game's textures are already rendered
 * with on this hardware:
 *   NOMIRROR|CLAMP -> CLAMP_TO_EDGE     MIRROR|WRAP -> MIRRORED_REPEAT
 *   NOMIRROR|WRAP  -> REPEAT           MIRROR|CLAMP -> MIRRORED_REPEAT  (PICA has no clamp-mirror;
 *                                                                        the reference collapses it too)
 * The GL arm derives the same three states from the same two bits (tgfx_gl.c:1459-1462). */
static int c3d_wrap_of(int mirror, int clamp)
{
    if (mirror) return (int) GPU_MIRRORED_REPEAT;
    return clamp ? (int) GPU_CLAMP_TO_EDGE : (int) GPU_REPEAT;
}

/* The RGB-pipe half of (b): the same `G_ACMUX_SHADE` id space does not apply here — the RGB selectors are
 * G_CCMUX_*, where the shade's alpha is `G_CCMUX_SHADE_ALPHA`. Scans all four slots of every live cycle
 * (slot 3, `d`, is the one the a==b / c==0 normalisation KEEPS, so it must not be skipped). */
static int c3d_sel_rgb_uses_shade_alpha(const unsigned char sel[16], int ncyc)
{
    int cyc, i;
    for (cyc = 0; cyc < ncyc; cyc++)
        for (i = 0; i < 4; i++)
            if (sel[cyc * 8 + i] == G_CCMUX_SHADE_ALPHA) return 1;
    return 0;
}

/* ★ 3DS-6 (iter 173) — THE REFERENCE'S `alphaUsesShade`, MIRRORED LITERALLY. `c3d_sel_alpha_uses_shade`
 * above asks the N64 question ("does the alpha pipe name the SHADE token") and that is the right question for
 * the faithful plan. The reference asks a different one, because gfx_pc.cpp:717-818 numbers each pipe's shared
 * inputs from the SAME starting id `SHADER_INPUT_1`, so its "SHADER_INPUT_1" resolves per PIPE: the shade in a
 * pipe that mentions only the shade, the PRIMITIVE in a pipe that mentions only the primitive. Its test at
 * gfx_citro3d.cpp:2266-2274 is therefore "the alpha pipe names ANY of {PRIMITIVE, SHADE, ENVIRONMENT}" — the
 * three tokens that share that numbering (see the alpha switch at gfx_pc.cpp:805-816) — and this function is
 * that test, including the same (a==b || c==0) reduction the reference itself applies before numbering
 * (gfx_pc.cpp:677-686, mirrored by c3d_plan_build): a reduced quad keeps only `d`, so a reduced `a`/`b`/`c`
 * cannot make the reference see a shared input even though it appeared in the raw selector word. */
static int c3d_sel_alpha_uses_pipe_input(const unsigned char sel[16], int ncyc)
{
    int cyc, i;
    for (cyc = 0; cyc < ncyc; cyc++) {
        unsigned char al[4];
        for (i = 0; i < 4; i++) al[i] = sel[cyc * 8 + 4 + i];
        if (al[0] == al[1] || al[2] == G_ACMUX_0) { al[0] = al[1] = al[2] = G_ACMUX_0; }
        for (i = 0; i < 3; i++)
            if (al[i] == G_ACMUX_PRIMITIVE || al[i] == G_ACMUX_SHADE || al[i] == G_ACMUX_ENVIRONMENT)
                return 1;
        if (al[3] == G_ACMUX_PRIMITIVE || al[3] == G_ACMUX_SHADE || al[3] == G_ACMUX_ENVIRONMENT)
            return 1;
    }
    return 0;
}

/* Append the fog stage (see the FOG block above). PICA INTERPOLATE(a,b,c) = (a-b)*c + b, so
 *   a = the fog COLOUR (the stage constant), b = PREVIOUS, c = the factor.
 * The factor's source is the whole decision: PRIMARY (op SRC_ALPHA) is per-vertex and free, while
 * CONSTANT (op SRC_ALPHA) is per-draw but keeps a shade-alpha combiner's alpha intact — both read
 * alpha, so the RGB function needs op[2] = SRC_ALPHA on whichever source carries it. The alpha pipe
 * passes PREVIOUS through untouched: the fog must not change the material's alpha. */
static void c3d_plan_fog(C3dMatPlan *p, int mode)
{
    C3dTevStage *s;
    if (mode == 0 || p->nstages >= 6) return;
    s = &p->st[p->nstages];
    memset(s, 0, sizeof *s);
    s->rgb_func = GPU_INTERPOLATE;
    s->rgb_src[0] = GPU_CONSTANT;                                  /* the fog colour */
    s->rgb_op[0]  = GPU_TEVOP_RGB_SRC_COLOR;
    s->rgb_src[1] = GPU_PREVIOUS;
    s->rgb_op[1]  = GPU_TEVOP_RGB_SRC_COLOR;
    s->rgb_src[2] = (mode == 2) ? GPU_CONSTANT : GPU_PRIMARY_COLOR; /* the factor */
    s->rgb_op[2]  = GPU_TEVOP_RGB_SRC_ALPHA;
    s->rgb_const  = C3D_S_FOG;             /* the G_FOG colour (frozen in the plan, see C3dMatPlan) */
    s->a_func     = GPU_REPLACE;
    s->a_src[0]   = GPU_PREVIOUS;
    s->a_op[0]    = GPU_TEVOP_A_SRC_ALPHA;
    s->a_src[1]   = GPU_PREVIOUS; s->a_src[2] = GPU_PREVIOUS;
    s->a_op[1]    = GPU_TEVOP_A_SRC_ALPHA; s->a_op[2] = GPU_TEVOP_A_SRC_ALPHA;
    s->a_const    = C3D_S_UNSUP;
    p->fog_stage  = p->nstages++;
    p->fog        = mode;
    if (p->nstages > 6) p->over_budget = 1;
}

/* ★★★ 3DS-6 (iter 140) — WHERE THE FOG GOES: the reference mixes the fog into the TEXEL, before the
 * combiner, and this planner appended it AFTER the combiner. Fast3D does
 * `texel = mix(texel, vFog.rgb, vFog.a)` on the sampled texel0 and then feeds that value to the combiner
 * as its TEXEL0 input (port/fast3d/gfx_opengl.cpp:533-537), for both cycles; its own cycle-0 output is
 * still `COMBINED`/PREVIOUS. So for any combiner that post-multiplies the texel (every LIGHTED_TEXTURE /
 * TRILERP_MODULATERGB / MODULATE variant — TEXEL0*SHADE), the two arms differ by
 *     native - reference = f · C · (1 - shade)
 * i.e. the native over-mixes toward the fog colour by exactly the factor the combiner would have
 * attenuated it with. That is a mix toward a constant whose magnitude depends on the shade — the exact
 * shape measured in findings/3ds6-the-residual-is-a-contrast-loss-in-the-viewmodel-band.md §2 (a lift on
 * the dark/mid band, zero on the flat self-illum sky, which is the one combiner class where both agree).
 *
 * Expressing the reference on PICA: the fog becomes stage 0,
 *     INTERPOLATE(fog colour, TEXEL0, factor)  -> out = (C - t)·f + t = mix(t, C, f)
 * with alpha REPLACE(TEXEL0.a) (the mix must not touch alpha), and every LATER stage's TEXEL0 source reads
 * PREVIOUS instead — because on PICA the fogged texel is what the chain now holds. That is a pure
 * re-expression of the reference, not a new decision: it is the same stage, the same factor channel and
 * the same constant, only placed where the reference places it.
 *
 * KNOWN LIMIT, written down rather than half-solved: a plan whose SECOND cycle re-reads TEXEL0 after the
 * first cycle also consumed it would get the FIRST CYCLE's output there (PREVIOUS is the immediately
 * preceding stage), not the fogged texel the reference would give it. Every combiner Turok publishes
 * reaches its second cycle through COMBINED/PREVIOUS (the `_PASS2` / MODULATE families), so this does not
 * arise in the measured frame; the census counts the draws it is applied to so a future combiner cannot
 * silently rely on it. Levered off by default (`turok.cfg nativefogpre`), because the reference-shaped
 * hypothesis has to be an arm before it is a default. */
static void c3d_plan_fog_first(C3dMatPlan *p)
{
    C3dTevStage fog;
    int i, k, at = -1;
    if (p->fog_stage < 0 || p->fog_stage >= p->nstages) return;
    /* WHERE, exactly: immediately after the first combiner stage that READS the texel. Not before it —
     * that was this function's first form and it REGRESSED the frame (mae 6.05 -> 9.37): a stage that
     * reads TEXEL0 *and* TEXEL1 together (TRILERP / MULTIBIT's texel lerp, which cc=12 is built on)
     * would have had its TEXEL0 operand rewritten to PREVIOUS and lost the second texture entirely. The
     * fog belongs to the texel the combine actually uses, so it goes after the stage that produced it. */
    for (i = 0; i < p->fog_stage && at < 0; i++) {
        for (k = 0; k < 3; k++) {
            if (p->st[i].rgb_src[k] == GPU_TEXTURE0 || p->st[i].a_src[k] == GPU_TEXTURE0) { at = i; break; }
        }
    }
    if (at < 0) return;                        /* no stage reads a texel: leave the stage where it is */
    fog = p->st[p->fog_stage];
    for (i = p->fog_stage; i < p->nstages - 1; i++) p->st[i] = p->st[i + 1];
    p->nstages--;
    for (i = p->nstages; i > at + 1; i--) p->st[i] = p->st[i - 1];
    fog.rgb_src[1] = GPU_PREVIOUS;             /* b = the value the texel stage produced (was PREVIOUS) */
    fog.a_src[0]   = GPU_PREVIOUS;             /* the mix leaves alpha alone: alpha = the texel stage's */
    p->st[at + 1] = fog;
    p->nstages++;
    p->fog_stage = at + 1;
    /* Every stage AFTER the fog now reads the fogged value where it used to read the raw texel. */
    for (i = at + 2; i < p->nstages; i++) {
        for (k = 0; k < 3; k++) {
            if (p->st[i].rgb_src[k] == GPU_TEXTURE0) p->st[i].rgb_src[k] = GPU_PREVIOUS;
            if (p->st[i].a_src[k]   == GPU_TEXTURE0) p->st[i].a_src[k]   = GPU_PREVIOUS;
        }
    }
}

/* Full plan for a material. `sel` = the 16 raw selectors (g_turok_cc_selectors[combine]).
 * `fog_mode`: 0 = no fog stage, 1 = per-vertex factor, 2 = per-draw factor (see c3d_plan_fog).
 * `fog_pre`: place the fog stage before the combiner (see c3d_plan_fog_first). */
static void c3d_plan_build(const TGfxMaterial *m, const unsigned char sel[16], int two_cyc,
                          int dp_test, int dp_write, int dp_cmp, int fog_mode, int fog_pre,
                          int dp_srcprim, TGfxZMode dp_zmode,
                          C3dMatPlan *p)
{
    int cyc, i, ncyc = two_cyc ? 2 : 1;
    int at_ref_019 = 0;   /* S11: this render id's cutout is the REFERENCE's 0.19, not the HW 0xC0 */
    /* ★ The material's own second-tile flag, resolved ONCE (see c3d_plan_stage). */
    const int have_tex1 = (m->key.flags & TGFX_MF_TEX1) ? 1 : 0;

    memset(p, 0, sizeof *p);
    p->fog_stage = -1;
    /* 3DS-3d: freeze the fog STATE with the plan (see C3dMatPlan). Defaults make a fog-less plan harmless:
     * white colour, zero slope, zero factor — a stage that is never appended reads none of them. */
    p->fog_rgba[0] = p->fog_rgba[1] = p->fog_rgba[2] = p->fog_rgba[3] = 255;
    if (fog_mode) {
        memcpy(p->fog_rgba, s_fog_rgba, 4);
        p->fog_rgba[3] = 255;                       /* the fog stage never writes alpha (a_func=REPLACE(PREV)) */
        p->fog_mul = (float) s_fog_mul;
        p->fog_off = (float) s_fog_off;
    }
    p->fog_alpha = -1;
    for (cyc = 0; cyc < ncyc; cyc++) {
        C3dTevStage *s = &p->st[p->nstages++];
        unsigned char rgb[4], al[4];
        for (i = 0; i < 4; i++) { rgb[i] = sel[cyc * 8 + i]; al[i] = sel[cyc * 8 + 4 + i]; }
        s->rgb_const = C3D_S_UNSUP; s->a_const = C3D_S_UNSUP;
        /* Normalisation, mirrored from gfx_pc.cpp gfx_generate_cc:677-686 — (a-b)*c+d with a==b OR
         * c==0 reduces to `d`, so a, b and c are zeroed and **d is kept**.
         * ★ 3DS-3c CORRECTED THIS: the mirror used to zero slot 3 as well, which turns the reduction
         * into REPLACE(0) = BLACK. a==b is the common case, not an edge case — G_CC_PRIMITIVE,
         * G_CC_SHADE, G_CC_DECALRGBA… all write a=b=0 — so EVERY material the planner built came out
         * black, and `c3d_stage_const` folded CZERO (`cval=00000000`). Latent since 3DS-2 because
         * nothing drew through the planner until 3DS-3c's probe; found by that probe reporting the
         * folded constant instead of assuming it. */
        if (rgb[0] == rgb[1] || rgb[2] == G_CCMUX_0) { rgb[0] = rgb[1] = rgb[2] = G_CCMUX_0; }
        if (al[0] == al[1] || al[2] == G_ACMUX_0)    { al[0] = al[1] = al[2] = G_ACMUX_0; }
        c3d_plan_stage(s, rgb, 0, have_tex1, cyc);
        {   const int rgb_collide = s->const_collide;
            c3d_plan_stage(s, al, 1, have_tex1, cyc);
            /* ★ Two-constant mix split. The do_mix form (A-B)*C+B with A and B two DISTINCT
             * material constants (PRIM/ENV) cannot live in one PICA stage: the stage has ONE
             * constant register, first-wins, so it evaluated (A-A)*C+A — measured as the boss
             * bar rendering as flat ENV (193,172,106) instead of its (ENV-PRIM)*TEXEL1+PRIM
             * gradient, while the GL arm (two uniforms) rendered it correctly. Decompose into
             * two stages, each with its own constant: S0 = REPLACE(B) (the cycle's alpha pipe
             * stays here, its constant packing is independent), S1 = INTERPOLATE(A, PREVIOUS,
             * C). Restricted to A,B in {PRIM, ENV} with C non-constant (the CZERO operand
             * uses the ONE_MINUS op trick and keeps the old first-wins behaviour), and to a
             * free stage slot; anything else keeps the counted first-wins fallback. */
            if (rgb_collide && !s->const_collide_alpha && rgb[1] == rgb[3] && p->nstages < 6) {
                const int acls = c3d_cls_rgb(rgb[0]), bcls = c3d_cls_rgb(rgb[1]);
                const int ccls = c3d_cls_rgb(rgb[2]);
                if ((acls == C3D_S_CPRIM || acls == C3D_S_CENV)
                    && (bcls == C3D_S_CPRIM || bcls == C3D_S_CENV) && acls != bcls
                    && ccls != C3D_S_CPRIM && ccls != C3D_S_CENV
                    && ccls != C3D_S_CLIT && ccls != C3D_S_CZERO) {
                    C3dTevStage *s1 = &p->st[p->nstages++];
                    memset(s1, 0, sizeof *s1);
                    /* S1: (A - PREVIOUS) * C + PREVIOUS, constant = A; alpha passes through. */
                    s1->rgb_func = GPU_INTERPOLATE;
                    s1->rgb_src[0] = GPU_CONSTANT;  s1->rgb_op[0] = GPU_TEVOP_RGB_SRC_COLOR;
                    s1->rgb_src[1] = GPU_PREVIOUS;  s1->rgb_op[1] = GPU_TEVOP_RGB_SRC_COLOR;
                    s1->rgb_src[2] = s->rgb_src[2]; s1->rgb_op[2] = s->rgb_op[2];
                    s1->rgb_const  = acls;
                    s1->a_func     = GPU_REPLACE;
                    s1->a_src[0]   = GPU_PREVIOUS;  s1->a_op[0] = GPU_TEVOP_A_SRC_ALPHA;
                    s1->a_src[1]   = GPU_PREVIOUS;  s1->a_op[1] = GPU_TEVOP_A_SRC_ALPHA;
                    s1->a_src[2]   = GPU_PREVIOUS;  s1->a_op[2] = GPU_TEVOP_A_SRC_ALPHA;
                    s1->a_const    = C3D_S_UNSUP;
                    /* S0 becomes REPLACE(B): rgb = the B constant; alpha as already planned. */
                    s->rgb_func = GPU_REPLACE;
                    s->rgb_src[0] = GPU_CONSTANT;  s->rgb_op[0] = GPU_TEVOP_RGB_SRC_COLOR;
                    s->rgb_src[1] = GPU_PREVIOUS;  s->rgb_op[1] = GPU_TEVOP_RGB_SRC_COLOR;
                    s->rgb_src[2] = GPU_PREVIOUS;  s->rgb_op[2] = GPU_TEVOP_RGB_SRC_COLOR;
                    s->rgb_const  = bcls;
                    s->const_collide = 0;
                }
            }
        }
        if (s->const_collide) p->unsupported++;
        if (s->substituted)   p->subst++;
    }
    /* (the fog STAGE is appended after the render-mode block below: whether the factor may ride the
     * shade alpha depends on `blend`/`at_en`, i.e. on state this function resolves a few lines later —
     * see c3d_plan_alpha_consumed.) */

    /* ---- render-mode state: a 1:1 mirror of the GL backend's ground truth (tgfx_gl.c:1228).
     * Two states are deliberately NOT taken from the render id:
     *   depth test/write  <- tgfx_set_depth_state() (the interpreter's live decision), and
     *   the compare func  <- the N64 z-mode, which the port seeds to GEQUAL everywhere.
     * The render id only decides BLEND, depth-WRITE (XLU vs OPA), cull and the alpha-test cutout. ---- */
    switch (m->key.render) {
        case TGFX_RM_FOG_SHADE_A_OPA_DECAL: case TGFX_RM_FOG_SHADE_A_OPA_INTER_AA:
        case TGFX_RM_FOG_SHADE_A_OPA_INTER_RA: case TGFX_RM_FOG_SHADE_A_OPA_SURF_AA:
        case TGFX_RM_FOG_SHADE_A_OPA_SURF_RA:
            p->blend = 0; p->depth_write = 1; break;
        case TGFX_RM_PASS_XLU_SURF: case TGFX_RM_FOG_SHADE_A_XLU_SURF:
        case TGFX_RM_PASS_ZB_XLU_SURF: case TGFX_RM_FOG_SHADE_A_XLU_DECAL:
        case TGFX_RM_FOG_SHADE_A_ZB_XLU_DECAL: case TGFX_RM_XLU_INTER:
        case TGFX_RM_XLU_SURF: case TGFX_RM_ZB_XLU_DECAL: case TGFX_RM_PCL_SURF_BLEND:
        case TGFX_RM_XLU_SURF_NODEPTH:
        case TGFX_RM_PASS_ZB_CLD_SURF: case TGFX_RM_ZB_CLD_SURF: case TGFX_RM_CLD_SURF:
        case TGFX_RM_FOG_SHADE_A_ZB_CLD_SURF:
        case TGFX_RM_PASS_XLU_SURF_2D: case TGFX_RM_PASS_CLD_SURF_2D:
            p->blend = 1; p->depth_write = 0; break;
        case TGFX_RM_FOG_SHADE_A_XLU_SURF_ZUPD:
            p->blend = 1; p->depth_write = 1; break;
        case TGFX_RM_FOG_SHADE_A_TEX_EDGE: case TGFX_RM_TEX_EDGE:
            p->blend = 1; p->depth_write = 1; p->at_en = 1; break;
        case TGFX_RM_TEX_EDGE_NODEPTH:
            p->blend = 1; p->depth_write = 0; p->at_en = 1; break;
        /* ★ S11 (3DS-7d) — the automap's line quads: the reference's texedge rule is a COVERAGE test
         * that leaves the survivors OPAQUE (`alpha > 0.19 -> alpha = 1.0`, so the blend it leaves on
         * multiplies by 1). Two facts stop TEX_EDGE_NODEPTH from being that on this backend: its cutout
         * is the HW-confirmed 0xC0 foliage rule (not 0.19), and it cannot also force the TEV alpha to 1
         * — so a dim map region (map.c authors opac down to 75) would be DISCARDED, i.e. missing.
         * The preset is therefore "cutout at the reference's own 0.19, then write it opaque": blend
         * off + a 0x30 threshold. 0.19*255 = 48.45, so `alpha > 48` is `alpha > 0.19` exactly. */
        case TGFX_RM_TEX_EDGE_OPAQUE_NODEPTH:
            p->blend = 0; p->depth_write = 0; p->at_en = 1; at_ref_019 = 1; break;
        case TGFX_RM_NOOP: case TGFX_RM_VISCVG:
            p->blend = 0; p->depth_write = 0; break;
        default:
            p->blend = 0; p->depth_write = 1; break;
    }
    p->blend_src = GPU_SRC_ALPHA; p->blend_dst = GPU_ONE_MINUS_SRC_ALPHA;
    p->depth_test  = dp_test;
    if (!dp_write) p->depth_write = 0;               /* the interpreter's word wins over the id */
    /* PICA compare is a GL-style LEqual/Gequal; the port's z-mode is GEQUAL everywhere (the depth
     * clamp in tgfx_gl's apply_depth_state), so LEQUAL from N64 LESS is the only flip. */
    /* ★ 3DS-5(c): every alpha-blended plan that is not already a cutout gets the zero-coverage
     * discard (`C3dMatPlan.zero_cov`). It is a MATHEMATICAL NO-OP for a correct blend — an alpha==0
     * fragment contributes src*0 + dst*(1-0) = dst, so discarding it yields the identical pixel — so it
     * cannot harden a soft edge or erase anything that was visible; it only removes the PICA
     * wrong-opaque artifact. The exclusion the Fast3D arm carries (`!cmd->modulate`) has NO analogue
     * here yet, and that is a fact about this planner rather than an omission: every blended material
     * gets SRC_ALPHA/1-SRC_ALPHA above, so the native arm has no destination-multiply blend for the
     * discard to break. `G_MODULATE_EXT` is not in the material key at all (`gfx_pc.cpp:1981` reads it
     * from the geometry mode), so when the native arm learns modulate it must clear `zero_cov` for
     * those draws and teach the selftest assertion the case. */
    p->zero_cov = (p->blend && !p->at_en) ? 1 : 0;
    /* ★★★ 3DS-6 (iter 160) — THE ALPHA CUTOFF IS A NUMBER, and that number is the reference's.
     * `at_ref` used to be a 0/1 FLAG whose only meaning was "enable the test at DEFAULT ref 0", so a
     * `TGFX_RM_TEX_EDGE` draw discarded only `alpha == 0`. The Fast3D arm this path is measured against
     * does something quite different on the same draws
     * (`port/fast3d/gfx_citro3d.cpp:2431`, `:2425`):
     *     cmd->alphaTest = prg->cc.opt_texture_edge || prg->cc.opt_alpha_threshold;
     *     cmd->alphaRef  = prg->cc.opt_texture_edge ? 0xC0 : 0x08;
     * i.e. a texedge draw discards `alpha <= 0xC0` — the project's HW-confirmed foliage anti-rim fix
     * (CLAUDE.md §10, "3DS FOLIAGE BLUE RIM": raise the cutout so the bilinear faded-alpha edge the
     * combiner tints toward ENV/PRIM is dropped instead of blended in). The native arm kept every
     * fragment with `alpha > 0`, i.e. if it ever replaced Fast3D for foliage the faded leaf edge would
     * come back as a rim ON THE CONSOLE — a class Mandarine's HLE blend cannot show, which is why this
     * rule is carried for hardware rather than for the emulator.
     * ★ HONEST SCOPE (iter 160, measured): this was ALSO tried as the explanation of 3DS-6's foliage
     * stripe and it is NOT — the device A/B moved 72 of 96 000 px for `mae` unchanged, and the census
     * shows why (`natatc cut=3 of 32`): the cutoff's population is 3 draws. The change is kept for the
     * hardware rule, not for a parity win. See
     * docs/gbi-free/findings/3ds6-the-texedge-cutoff-is-not-the-stripe-and-its-population-is-three-draws.md.
     * The two inputs the reference branches on map 1:1 onto the two facts this planner already has, so
     * the cutoff is resolved here for the same reason every other plan field is (replay must be pure
     * playback):
     *     TGFX_RM_*_TEX_EDGE / _NODEPTH  (opt_texture_edge)  -> 0xC0
     *     TGFX_MF_ALPHA_MASK             (opt_alpha_threshold)-> 0x08
     *     zero-coverage discard (3DS-5c, no coverage at all)-> 0x00
     * `at_en` is the ENABLE and `at_ref` the threshold, so the dedup keys on both. */
    if (p->at_en)                               p->at_ref = at_ref_019 ? 0x30 : 0xC0;
    else if (p->zero_cov)                       p->at_ref = 0x00;
    else if (m->key.flags & TGFX_MF_ALPHA_MASK) p->at_ref = 0x08;
    else                                        p->at_ref = 0x00;
    if (p->zero_cov || (m->key.flags & TGFX_MF_ALPHA_MASK)) p->at_en = 1;
    /* ★ 3DS-6 (iter 129) — the fog factor's channel, decided with every fact in hand (see
     * c3d_plan_alpha_consumed). Mode 1 (per-vertex, riding PRIMARY.a) is the faithful one: it is the same
     * distance gradient the interpreter interpolates. Mode 2 (per-draw constant alpha) only exists for the
     * draws that genuinely cannot spare the shade alpha. `c3d_plan_alpha_bad_channel` in the selftest
     * counts the plans that would take mode 2 without needing it, so the sweep fails at boot if a future
     * render mode or combiner re-opens this hole. */
    if (fog_mode && (c3d_sel_rgb_uses_shade_alpha(sel, ncyc)
                     || (c3d_plan_alpha_consumed(p) && c3d_sel_alpha_uses_shade(sel, ncyc))))
        fog_mode = 2;
    /* ★ 3DS-6 (iter 173) — `nativefogref 1`: the REFERENCE's lane, applied verbatim (see
     * c3d_sel_alpha_uses_pipe_input for why it is a different predicate, and config.c's block for the
     * measurement that makes it an arm). The reference's `alphaUsed` is `stUseAlpha | opt_texture_edge |
     * opt_alpha_threshold`; its other two terms are read from the material key rather than from `p->at_en`
     * because this planner forces `at_en` for the 3DS-5(c) zero-coverage discard, which the reference does
     * NOT count as alpha consumption — testing `p->at_en` here would put every blended draw on the flat
     * lane and measure the merge of two rules instead of this one. */
    { extern int g_cfg_nativefogref;
      if (g_cfg_nativefogref && fog_mode == 1) {
          const int ref_alpha_used =
              p->blend
              || (m->key.flags & TGFX_MF_ALPHA_MASK)
              || m->key.render == TGFX_RM_TEX_EDGE
              || m->key.render == TGFX_RM_TEX_EDGE_NODEPTH
              || m->key.render == TGFX_RM_FOG_SHADE_A_TEX_EDGE;
          if (ref_alpha_used && c3d_sel_alpha_uses_pipe_input(sel, ncyc)) fog_mode = 2;
      } }
    /* Fog applies to the FINAL combiner RGB in both PC arms - Fast3D's generated
     * shader mixes after the cycles (gfx_opengl.cpp: 'mix(texel.rgb, vFog.rgb,
     * vFog.a)' with texel = the combiner result) and the native GL shader does
     * the same ('c.rgb = mix(c.rgb, u_fogColor.rgb, v_fog)' after cc_cycle,
     * tgfx_gl.c). There is therefore NO TEXEL0 gate here: a fogged solid-color
     * material (e.g. the black blob shadow, RGB = 0) fogs toward the fog colour
     * on every arm. (This block previously gated the stage off for combiners
     * whose RGB omits TEXEL0, on a reading of the Fast3D shader that mistook
     * its output variable for the texture sample; the independent review
     * caught it by reading both PC implementations.) */
    c3d_plan_fog(p, fog_mode);
    if (fog_pre) c3d_plan_fog_first(p);
    if (p->nstages > 6) p->over_budget = 1;
    /* ★ 3DS-6 (iter 130) — the wrap pair, resolved here for the same reason as everything else in this
     * plan: replay must not read live material state (see the C3dMatPlan.wrap_s comment). */
    p->wrap_s = c3d_wrap_of((m->key.flags & TGFX_MF_MIRROR_S) ? 1 : 0,
                            (m->key.flags & TGFX_MF_CLAMP_S)  ? 1 : 0);
    p->wrap_t = c3d_wrap_of((m->key.flags & TGFX_MF_MIRROR_T) ? 1 : 0,
                            (m->key.flags & TGFX_MF_CLAMP_T)  ? 1 : 0);
    /* ★ 3DS-6 (iter 135) — the LOD bit, resolved here for the same reason as the wrap: replay must not
     * read live material state. See the field comment for why this is recorded-only on this backend. */
    p->mip = (m->key.flags & TGFX_MF_NO_MIP) ? 0 : 1;
    /* ★★★ 3DS-6 ROOT CAUSE (iter 128) — THE COMPARE FUNCTION WAS INVERTED. Resolved here so the plan owns
     * it (see the `depth_func` field comment for the measurement). The port's rule is the Fast3D 3DS
     * backend's: no compare → ALWAYS; otherwise LESS, because the depth buffer is cleared to FAR = 1.0 and
     * the map makes near = 0.
     * ★ The LEQUAL branch is now reproduced (it was recorded as the next refinement): the
     * staged record's z-mode/src-prim arrive via tgfx_set_depth_state, and DEC/INTER/src-prim
     * draws take LEQUAL exactly as the Fast3D arm does (gfx_citro3d.cpp:2606-2616). With
     * LESS, a translucent overlay at the same depth as its surface (the key-intro dust
     * over the temple stone) was rejected on the tie and the surface read as a black
     * rectangle; LEQUAL keeps the first fragment, as the reference does. */
    p->depth_func = !dp_cmp ? (int) GPU_ALWAYS
                  : (dp_srcprim || dp_zmode == TGFX_ZMODE_DEC || dp_zmode == TGFX_ZMODE_INTER)
                      ? (int) GPU_LEQUAL : (int) GPU_LESS;
    /* The Fast3D arm's decal near-bias (gfx_citro3d.cpp:2796): a ZMODE_DEC draw gets a
     * 0.0015 window-depth pull so a coplanar decal (blob shadow, blood pool) does not sit at
     * exactly its surface's depth under LEQUAL and flicker per-pixel as the camera moves.
     * This was 1.0 unconditionally before: the bias the field comment above describes was
     * never implemented, so native decals tied with their floor and z-fought while the
     * GBI arm did not. (A constant stored-depth offset is distance-blind - huge in world
     * terms at range, small up close; it is kept because it is the reference arm's own
     * mechanism and therefore the parity-correct one, cf. mdk-sdl ad997c4f, which chose
     * the distance-proportional pull where its oracle offered one.) */
    p->depth_zoff = (dp_zmode == TGFX_ZMODE_DEC) ? 1.0f - 0.0015f : 1.0f;
    /* ★★★ 3DS-6 ROOT CAUSE (iter 128) — THE GPU MUST NOT CULL THE NATIVE WORLD.
     * This used to be `(flags & TGFX_MF_CULL_BACK) ? GPU_CULL_BACK_CCW : GPU_CULL_NONE`, reasoning that
     * "the native mesh is submitted with the game's own winding, so the GPU culls" and that trusting the
     * PC-measured CULL_BACK bit on PICA is "the same decision, not a new one". MEASURED: it is not. Every
     * other draw in this port leaves `C3D_CullFace(GPU_CULL_NONE)` — Fast3D culls in CLIP SPACE on the CPU
     * (`gfx_pc.cpp:1911-1944`, the screen-space cross product) precisely because the 3DS transform does not
     * preserve PICA's winding convention (`gfx_citro3d.cpp:3321`, "Fast3D handles winding"). A GPU cull face
     * on the native arm therefore rejects the world's FRONT faces: probe mode 10 (the world's own draws, the
     * SHIPPED plan state, TEV forced to REPLACE(TEXTURE0)) renders a frame pixel-identical to the failing arm
     * — 485 colours, one flat fill — while the same draws with cull+depth relaxed paint the world's whole
     * 79 % silhouette (mode 9). Culling is the eraser, not the TEV chain.
     * The material's CULL_BACK bit stays recorded (it is the PC arm's ground truth) but is a CPU-side decision
     * for a future native CPU cull stage; until that exists the GPU is told NONE, exactly like every other
     * draw path in this port. */
    /* ★★★ 3DS-6 (iter 133) — THE ATTRIBUTION ABOVE IS UNMEASURED, AND THE ONE MEASUREMENT IT RESTS ON IS
     * CONFOUNDED. Iter 127 read "mode 7 (cull relaxed, depth on) paints nothing / mode 8 (cull AND depth
     * relaxed) paints the world" as "depth is the eraser, cull is innocent" — but iter 128 then found the
     * plan's depth compare was inverted (GEQUAL against a FAR-cleared buffer), under which NOTHING paints
     * whatever cull says. So mode 7's blank frame is fully explained by the compare alone, and the cull has
     * never actually been tested on the shipped (L E S S, colour-writing) plan. The PC arm already decided
     * this question the other way: `tgfx_gl.c:2540-2560` ENABLES GL_CULL_FACE/GL_BACK/GL_CCW from the same
     * `TGFX_MF_CULL_BACK` bit (finding `p1-cull-back-is-published-and-never-consumed.md`), i.e. the reference
     * draws strictly fewer triangles than this arm does. Both windings are therefore ARMS, not guesses:
     * PICA's window space may or may not share GL's post-y-flip convention, so both orientations are ARMS
     * (`GPU_CULL_BACK_CCW` keeps CCW-appearing triangles, `GPU_CULL_FRONT_CCW` keeps CW ones — citro3d has
     * no BACK_CW, it is the same rule spelled the other way) measured against `natcull 0` on the same frame.
     * Whichever keeps the world AND lowers mae is the parity rule; the other is recorded as refuted.
     * Default 0 = byte-identical to the arm every earlier 3DS-6 number was taken on. */
    {   extern int g_cfg_natcull;
        const int want = (m->key.flags & TGFX_MF_CULL_BACK) ? 1 : 0;
        if (!want || g_cfg_natcull == 0)                     p->cull = GPU_CULL_NONE;
        else if (g_cfg_natcull == 1)                          p->cull = (int) GPU_CULL_BACK_CCW;
        else                                                  p->cull = (int) GPU_CULL_FRONT_CCW;
    }
}

/* ★ 3DS-6 probe mode 6 — replace ONLY the TEV chain of the plan that was just applied.
 *
 * Mode 5 (`gfx_citro3d_native_requeue_world`) painted the world's own silhouette (80.3 % of the panel
 * vs the Fast3D arm's 80.9 %) under a probe state that ALSO disabled the plan's depth/blend/alpha —
 * so it exonerated the vertices/transform/viewport/queue and left two things indistinguishable: the
 * plan's STATE + UNIFORM path, and its TEV chain. Mode 6 applies the plan exactly as the world does
 * (`c3d_mat_apply` + the texture bind + the vertex uniforms — i.e. all of `tgfx_c3d_apply_native_draw`)
 * and then overwrites the six TEV stages with REPLACE(CONSTANT)/pass-through, leaving blend, depth,
 * cull and alpha-test exactly as the plan set them. One capture then answers the last split:
 *
 *   red silhouette  -> the plan's state + uniforms are intact, and the TEV chain is what erases it;
 *   still backdrop  -> the plan's state/uniform path itself is the surface.
 *
 * The stage shadow is dropped because these writes deliberately bypass it: `c3d_mat_apply`'s dedup
 * would otherwise believe the GPU still holds the previous plan's stages and skip re-issuing them.
 * ★ Restoring the two 3DS-6 TEMPs in `c3d_plan_build` (depth test, real cull) is what makes this arm
 * interesting: it now carries the SHIPPED plan, so a pass here is a statement about the shipped plan. */
void tgfx_c3d_flat_tev(uint32_t abgr)
{
    int i;
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvColor(env, abgr);
    C3D_TexEnvSrc(env, C3D_Both, GPU_CONSTANT, GPU_CONSTANT, GPU_CONSTANT);
    C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    for (i = 1; i < 6; i++) {
        env = C3D_GetTexEnv(i);
        C3D_TexEnvInit(env);
        C3D_TexEnvSrc(env, C3D_Both, GPU_PREVIOUS, GPU_PREVIOUS, GPU_PREVIOUS);
        C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    }
    tgfx_mat_invalidate();
}

/* ★ 3DS-6 probe mode 10 — REPLACE(TEXTURE0) only (see turok_gfx.h). The one term the eye can read:
 * if the world's texels arrive at the right texcoords this paints the level; if it paints nothing, the
 * sampler/UV path is the surface and no combiner arithmetic above it can matter. The alpha test is
 * dropped because the probe asks whether the texel arrives, not whether the plan's cutout keeps it. */
void tgfx_c3d_tex0_tev(void)
{
    int i;
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc (env, C3D_Both, GPU_TEXTURE0, GPU_TEXTURE0, GPU_TEXTURE0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    for (i = 1; i < 6; i++) {
        env = C3D_GetTexEnv(i);
        C3D_TexEnvInit(env);
        C3D_TexEnvSrc (env, C3D_Both, GPU_PREVIOUS, GPU_PREVIOUS, GPU_PREVIOUS);
        C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    }
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    tgfx_mat_invalidate();
}

/* ★ 3DS-6 probe mode 7 — the ONE-VARIABLE companion to `tgfx_c3d_flat_tev`: drop the plan's cull face
 * and nothing else. `c3d_mat_apply` sets CULL_BACK/CCW from the material's own TGFX_MF_CULL_BACK bit, which
 * is a decision the PC/GL arm validated — but GL's clip->window transform and PICA's framebuffer both flip
 * one axis, so "same winding" is not a free assumption across the two backends. This is the measurement
 * that makes it an observation. The material shadow is dropped because this writes state behind it. */
void tgfx_c3d_relax_cull(void)
{
    C3D_CullFace(GPU_CULL_NONE);
    tgfx_mat_invalidate();
}

/* ★ 3DS-6 probe mode 8 — the other single variable: the plan's DEPTH TEST. Mode 7 eliminated the cull
 * face with the depth test still on, so this is the last fixed-function state that can reject a fragment
 * the flat TEV would otherwise paint solid. It is a real question on this backend and not a formality:
 * PICA's depth compare here is GEQUAL (the port's z-mode everywhere) while the native vertex stage
 * remaps the interpreter's clip z into PICA's [-w,0] range — if the target's depth buffer is cleared to
 * the FAR value, a GEQUAL test against it rejects every native fragment before the TEV runs, and no probe
 * that leaves the depth test enabled can ever paint. Dropping it (and only it) makes that measurable. */
void tgfx_c3d_relax_depth(void)
{
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_ALL);
    tgfx_mat_invalidate();
}

/* ★ 3DS-6 probe mode 11 — the cell the 2x2 was missing. Mode 9 (flat TEV, depth test OFF) paints the
 * world; mode 7 and mode 10 and the shipped arm (depth test ON, compare whatever the plan chose) paint
 * nothing, which leaves TWO readings that a capture alone cannot separate: (a) the COMPARE rejects every
 * fragment, or (b) merely ENABLING the test has an effect that is not rejection (a stale depth MAP, an
 * early-z path against a buffer nothing cleared, a write-mask interaction). This override turns the test
 * ON and the compare into ALWAYS: a fragment can no longer be rejected, and only the enabling changes.
 * Painted ⇒ the compare is the eraser and the depth SPACE is wrong. Still nothing ⇒ the eraser is the
 * enabling itself and the next instrument is the buffer/map, not the compare. */
void tgfx_c3d_depth_always(void)
{
    C3D_DepthTest(true, GPU_ALWAYS, GPU_WRITE_ALL);   /* ALL, not DEPTH: the mask is what mode 11 caught */
    tgfx_mat_invalidate();
}

/* ★ 3DS-6 probe mode 12 — the counterfactual for the compare fix: the shipped plan, with the compare put
 * back to the value the code used before this iteration (GEQUAL) and the write mask left CORRECT (ALL).
 * With mode 11 having proved the mask alone was enough to hide the world, this is the only way to say
 * whether the inverted compare was ALSO fatal or merely wrong-looking: if this frame is the flat backdrop,
 * GEQUAL against a FAR-cleared buffer rejects every fragment and both defects were independent erasers. */
void tgfx_c3d_depth_gequal(void)
{
    C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
    tgfx_mat_invalidate();
}

/* Apply a plan. ★ Per-draw state DEDUP, deliberately: re-issuing the SAME TEV/blend/depth register
 * writes on every draw is the documented PICA200 quirk that intermittently renders alpha==0 fragments
 * OPAQUE (CLAUDE.md "BILLBOARD/PARTICLE OPACITY BUG — redundant per-draw register-write quirk"), and
 * Turok submits long runs of same-material draws. So the last applied value is shadowed and an
 * unchanged one is not re-sent — identical state, fewer writes. `c3d_mat_invalidate()` drops the
 * shadow when anything else touches C3D state (the Fast3D path, a frame boundary). */
static struct { int valid, blend, bsrc, bdst, dtest, dwrite, cull, aten, atref, dfunc; float dzoff; } s_st;
/* Register-write counters. They exist for ONE reason: "the dedup covers the whole apply path" is a
 * claim about a hardware-only hazard (re-issuing identical state provokes the PICA opaque-alpha
 * quirk), so `tgfx_c3d_hw_selftest` measures it — apply the same plan twice, expect zero writes —
 * instead of a reader having to re-derive it from the branches below. */
static int s_wr_tev, s_wr_state;
static int s_applied_nstages = -1;
static uint32_t s_applied_env[6][5];        /* last TEV stage state, for the stage dedup (sig[4] = the constant) */

void tgfx_mat_invalidate(void) { s_st.valid = 0; s_applied_nstages = -1; }

/* Depth-only invalidation. Used where the other backend programmed ONLY depth (the mid-frame
 * viewmodel depth clear: C3D_DepthMap + C3D_DepthTest). `s_st.valid = 0` would also drop blend /
 * cull / alpha AND (via s_applied_nstages) re-issue every TEV stage — the identical-write burst is
 * the PICA opaque-alpha quirk this dedup exists to prevent, and the clear touched no TEV state. So
 * sentinel only the depth blocker: dtest forces the compare/write-mask branch, dzoff the map. Both
 * sentinels are overwritten with the real plan values on the next c3d_mat_apply. */
void tgfx_mat_invalidate_depth(void) { s_st.dtest = -1; s_st.dzoff = -1.0f; }

/* Cull-only invalidation. setupPipeline() sets C3D_CullFace(GPU_CULL_NONE) directly every frame; at the
 * default native plan cull (also NONE) the shadow already matches and this is a no-op in practice, but it
 * is what keeps a `natcull 1/2` build from inheriting NONE while the shadow still says back-face. */
void tgfx_mat_invalidate_cull(void) { s_st.cull = -1; }

/* Alpha-test-only invalidation: the depth-clear quad writes C3D_AlphaTest(false) directly, so the shadow's
 * aten must not still claim the previous plan's GREATER-0 test is live (the PICA alpha==0 quirk fix). */
void tgfx_mat_invalidate_alpha(void) { s_st.aten = -1; }

/* ★ 3DS-3c — THE STAGE CONSTANT IS A COMBINER OPERAND, NOT A PLACEHOLDER. PICA has ONE constant
 * register per TEV stage, and the N64 combiners Turok actually ships name TWO different ones in the
 * same cycle all the time — `(PRIM-ENV)*TEXEL0+ENV` is G_CC_ROB_SELFILLUM_PSEUDO, used by half the
 * world — so `c3d_plan_stage` records the collision (`const_collide`, first-wins: the same rule the
 * Fast3D route applies at gfx_citro3d.cpp:621 `recConst`) and the VALUE here has to be the folded
 * prim/env byte quadruple rather than the white this used to hardcode. With white the whole
 * prim-coloured half of the game renders as its texture alone — visible, but only as "the world looks
 * flat", which is exactly the kind of defect a probe has to be able to name.
 *
 * ABGR8 is C3D_TexEnvColor's order (`GPU_RGBA8` in memory, 0xAABBGGRR as a word: r is the LOW byte).
 * The four classes the planner can fold in are the only constants a combiner can name that are not
 * the per-vertex shade; C3D_S_CLIT is the literal 1.0 and C3D_S_CZERO the literal 0, which the
 * classifier reaches through G_CCMUX_1 / G_CCMUX_0. */
static uint32_t c3d_const_abgr(int cls, const uint8_t *prim, const uint8_t *env)
{
    switch (cls) {
        case C3D_S_CPRIM:
            return ((uint32_t) prim[3] << 24) | ((uint32_t) prim[2] << 16)
                 | ((uint32_t) prim[1] << 8)  |  (uint32_t) prim[0];
        case C3D_S_CENV:
            return ((uint32_t) env[3] << 24) | ((uint32_t) env[2] << 16)
                 | ((uint32_t) env[1] << 8)  |  (uint32_t) env[0];
        case C3D_S_CZERO: return 0xFFFFFFFFu;   /* literal 0: the operand op is ONE_MINUS_*, so the
                                                 * register must hold all-ones (1 - 1 = 0). It folded
                                                 * 0x00000000 before this fix, which made every
                                                 * literal-0 combiner output WHITE (1 - 0 = 1):
                                                 * the blob shadow (ROB_BLACK_PRIMALPHA: RGB = 0,
                                                 * alpha = texel*prim) rendered as a white radial
                                                 * blob. The Fast3D arm spells the same trick as
                                                 * white-texture + ONE_MINUS (gfx_citro3d.cpp:688). */
        case C3D_S_CLIT:  return 0xFFFFFFFFu;   /* GPU_CONSTANT = 1.0 (no other constant-1 source) */
        default:          return 0xFFFFFFFFu;
    }
}
/* The constant a stage's EFFECTIVE state wants. RGB and alpha can name different classes in one stage
 * (that is the collision the plan records); when they do, first-wins gives the RGB pipe its source and
 * the alpha pipe is left with the same register — the documented residual, not a silent drop. */
static uint32_t c3d_stage_const(const C3dMatPlan *p, int idx, const TGfxMaterial *m, int fog_alpha)
{
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    const C3dTevStage *s = &p->st[idx];
    const uint8_t *prim = m ? m->prim : white;
    const uint8_t *env  = m ? m->env  : white;
    int rc = s->rgb_const, ac = s->a_const;
    uint32_t cv, ca;
    if (rc == C3D_S_UNSUP && ac == C3D_S_UNSUP) return 0xFFFFFFFFu;   /* not read by this stage */
    if (rc == C3D_S_FOG || ac == C3D_S_FOG) {
        /* The appended fog stage: RGB = the frozen G_FOG colour; alpha = the per-DRAW factor when the
         * factor rides CONSTANT (mode 2), otherwise the fog colour's own (unused) alpha. */
        const uint8_t *f = p->fog_rgba;
        cv = ((uint32_t) 255 << 24) | ((uint32_t) f[2] << 16) | ((uint32_t) f[1] << 8) | (uint32_t) f[0];
        ca = (p->fog == 2 && fog_alpha >= 0)
               ? (((uint32_t) (fog_alpha & 0xff) << 24) | 0x00FFFFFFu)
               : cv;
        return (cv & 0x00FFFFFFu) | (ca & 0xFF000000u);
    }
    cv = c3d_const_abgr(rc != C3D_S_UNSUP ? rc : ac, prim, env);
    ca = (ac != C3D_S_UNSUP) ? c3d_const_abgr(ac, prim, env) : cv;
    return (cv & 0x00FFFFFFu) | (ca & 0xFF000000u);
}

/* `fog_alpha` is the draw's own factor for a fog-mode-2 plan (0..255, -1 = none): plans are shared
 * between draws, so the factor travels beside the plan, not in it. */
static void c3d_mat_apply(const C3dMatPlan *p, const TGfxMaterial *m, int fog_alpha)
{
    int i, any_stage = 0;
    /* ★ 3DS-6 (iter 143) — STAGE ABLATION. `nativestagepass n` (1..6) replaces the (n-1)-th stage of the
     * chain with its own input (REPLACE(PREVIOUS) on both pipes — the SAME neutralisation the tail
     * pass-through below uses), so "which stage owns this residual" becomes one boot per stage instead of
     * combiner algebra. The override is applied to a COPY of the stage, so the plan, the census and every
     * other arm are untouched; only what is written to the TEV changes. Stage 0's PREVIOUS is the TEV's
     * own seed (the texture), which is exactly what a pass-through of the first stage should yield. */
    extern int g_cfg_nativestagepass;
    const int spass = g_cfg_nativestagepass;
    for (i = 0; i < 6; i++) {
        if (i >= p->nstages) break;
        {   const C3dTevStage *s = &p->st[i];
            C3dTevStage sv;
            uint32_t sig[5];
            uint32_t cval;
            int neutralised = (spass > 0 && spass <= 6 && i == spass - 1);
            if (neutralised) {
                sv = *s;
                sv.rgb_func = sv.a_func = GPU_REPLACE;
                sv.rgb_src[0] = sv.rgb_src[1] = sv.rgb_src[2] = GPU_PREVIOUS;
                sv.a_src[0]   = sv.a_src[1]   = sv.a_src[2]   = GPU_PREVIOUS;
                sv.rgb_op[0] = sv.rgb_op[1] = sv.rgb_op[2] = GPU_TEVOP_RGB_SRC_COLOR;
                sv.a_op[0]   = sv.a_op[1]   = sv.a_op[2]   = GPU_TEVOP_A_SRC_ALPHA;
                sv.rgb_const = sv.a_const = C3D_S_UNSUP;   /* a pass-through reads no constant */
                s = &sv;
            }
            cval = neutralised ? 0xFFFFFFFFu : c3d_stage_const(p, i, m, fog_alpha);

            /* Signature of the stage's EFFECTIVE state (funcs, sources, ops, constant rank). */
            sig[0] = (uint32_t) (s->rgb_func | (s->a_func << 8));
            sig[1] = (uint32_t) (s->rgb_src[0] | (s->rgb_src[1] << 8) | (s->rgb_src[2] << 16));
            sig[2] = (uint32_t) (s->a_src[0] | (s->a_src[1] << 8) | (s->a_src[2] << 16));
            sig[3] = (uint32_t) ((s->rgb_const & 0xff) | ((s->a_const & 0xff) << 8)
                                 | ((s->rgb_op[0] & 0xf) << 16) | ((s->rgb_op[1] & 0xf) << 20)
                                 | ((s->rgb_op[2] & 0xf) << 24) | ((s->a_op[0] & 0xf) << 28));
            /* The CONSTANT is part of the signature: two draws can share a combiner and differ only in
             * PRIM (a lit section next to a tinted one), and a dedup that ignored it would silently keep
             * the previous draw's colour. */
            sig[4] = cval;
            if (i >= s_applied_nstages || memcmp(sig, s_applied_env[i], sizeof sig) != 0) {
                C3D_TexEnv env;
                C3D_TexEnvInit(&env);
#ifdef TUROK_CMDDUMP_PERTURB
                { /* CMDLIST-GATE self-test: flip one TEV constant bit in the Nth env write of the dump frame. */
                  extern int g_turok_cmddump_live; static int n_env;
                  if (!g_turok_cmddump_live) n_env = 0;
                  else if (++n_env == TUROK_CMDDUMP_PERTURB) cval ^= 0x00010000u; }
#endif
                C3D_TexEnvColor(&env, cval);
                C3D_TexEnvFunc(&env, C3D_RGB,   (GPU_COMBINEFUNC) s->rgb_func);
                C3D_TexEnvSrc (&env, C3D_RGB,   (GPU_TEVSRC) s->rgb_src[0],
                                                (GPU_TEVSRC) s->rgb_src[1], (GPU_TEVSRC) s->rgb_src[2]);
                C3D_TexEnvOpRgb(&env, (GPU_TEVOP_RGB) s->rgb_op[0],
                                      (GPU_TEVOP_RGB) s->rgb_op[1], (GPU_TEVOP_RGB) s->rgb_op[2]);
                C3D_TexEnvFunc(&env, C3D_Alpha, (GPU_COMBINEFUNC) s->a_func);
                C3D_TexEnvSrc (&env, C3D_Alpha, (GPU_TEVSRC) s->a_src[0],
                                                (GPU_TEVSRC) s->a_src[1], (GPU_TEVSRC) s->a_src[2]);
                C3D_TexEnvOpAlpha(&env, (GPU_TEVOP_A) s->a_op[0],
                                        (GPU_TEVOP_A) s->a_op[1], (GPU_TEVOP_A) s->a_op[2]);
                C3D_SetTexEnv(i, &env);
                s_wr_tev++;
                memcpy(s_applied_env[i], sig, sizeof sig);
                any_stage = 1;
            }
        }
    }
    /* (s_applied_nstages is deliberately NOT advanced here: the tail pass-through below is decided
     * against the chain the GPU was holding BEFORE this apply, and the final assignment is after it.) */
    /* ★ 3DS-3c — THE STAGES PAST THE PLAN'S LAST ONE ARE NOT "UNUSED", THEY ARE THE NEXT COMBINER.
     * PICA always evaluates all six TEV stages; the chain's end is whatever the LAST issued stage
     * leaves, and citro3d's default stage is MODULATE(TEXTURE0, PREVIOUS) — so a 1-stage plan that
     * writes only stage 0 gets multiplied by whatever unit 0 happened to hold (the scene's last
     * texture) before it reaches the framebuffer. Measured: a REPLACE(prim 64,128,255) quad rendered
     * as the scene's own (80,80,64) fog-ish colour, i.e. the plan's stage was correct and the OUTPUT
     * was not the plan's. The Fast3D arm never sees this because applyCmdState re-issues every stage
     * of its shader; here the plan is the authority, so the tail of the chain is explicitly made a
     * pass-through (REPLACE(PREVIOUS) on both pipes — the same neutralisation nativeProbeState uses).
     * Only re-written when the shadow says the GPU may hold something else. */
    if (i < 6 && (s_applied_nstages < 0 || s_applied_nstages > i)) {
        for (; i < 6; i++) {
            C3D_TexEnv env;
            C3D_TexEnvInit(&env);
            C3D_TexEnvSrc (&env, C3D_Both, GPU_PREVIOUS, GPU_PREVIOUS, GPU_PREVIOUS);
            C3D_TexEnvFunc(&env, C3D_Both, GPU_REPLACE);
            C3D_SetTexEnv(i, &env);
            s_wr_tev++;
        }
    }
    s_applied_nstages = p->nstages;

    if (!s_st.valid || s_st.blend != p->blend || s_st.bsrc != p->blend_src || s_st.bdst != p->blend_dst) {
        if (p->blend) C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD,
                                     (GPU_BLENDFACTOR) p->blend_src, (GPU_BLENDFACTOR) p->blend_dst,
                                     (GPU_BLENDFACTOR) p->blend_src, (GPU_BLENDFACTOR) p->blend_dst);
        else          C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
        s_st.blend = p->blend; s_st.bsrc = p->blend_src; s_st.bdst = p->blend_dst;
        s_wr_state++;
    }
    if (!s_st.valid || s_st.dtest != p->depth_test || s_st.dwrite != p->depth_write || s_st.dfunc != p->depth_func) {
        /* ★★★ 3DS-6 ROOT CAUSE (iter 128) — THE WRITE MASK. `GPU_WRITEMASK` is a BITFIELD over the
         * buffers a fragment may write, not a "depth yes/no" flag: GPU_WRITE_COLOR = 0x0F (RGBA),
         * GPU_WRITE_DEPTH = 0x10 (depth only), GPU_WRITE_ALL = 0x1F (both),
         * `/opt/devkitpro/libctru/include/3ds/gpu/enums.h:227-231`. This used to pass GPU_WRITE_DEPTH when
         * the material wrote depth — which MASKS THE COLOUR OFF, so every depth-writing native draw wrote
         * its depth and not one pixel: the world was fully rasterized, depth-tested and TEV-evaluated, and
         * then discarded at the framebuffer merge. Fast3D passes `depthMask ? GPU_WRITE_ALL :
         * GPU_WRITE_COLOR` (gfx_citro3d.cpp:2614) and that is the rule here too.
         * MEASURED (probe mode 11, which reproduced the bug by accident): flat red TEV, cull off, depth
         * test ON / compare ALWAYS, mask GPU_WRITE_DEPTH produced a frame BIT-IDENTICAL to the failing arm
         * (483 colours, modal 72.48 %) — the compare cannot reject anything there, so the only remaining
         * term was the mask. Mode 9 / `tgfx_c3d_relax_depth` pass GPU_WRITE_ALL and paint 79 %. */
        C3D_DepthTest(p->depth_test ? true : false,
                      (GPU_TESTFUNC) p->depth_func,
                      p->depth_write ? GPU_WRITE_ALL : GPU_WRITE_COLOR);
        s_st.dtest = p->depth_test; s_st.dwrite = p->depth_write; s_st.dfunc = p->depth_func;
        s_wr_state++;
    }
    /* ★ 3DS-6 — program the depth MAP the compare reads. Until this existed the native arm inherited
     * whatever the last Fast3D draw left (normally `(1, 1)` = `z_ndc + 1`, but the mid-frame viewmodel
     * clear quad leaves `(0, 1)` = window depth 1.0 for every fragment, gfx_citro3d.cpp:3088), so the same
     * plan could compare against two different spaces depending on what preceded it. Same dedup discipline
     * as the rest: re-issuing an identical register write is the documented PICA hazard. */
    if (!s_st.valid || s_st.dzoff != p->depth_zoff) {
        C3D_DepthMap(true, 1.0f, p->depth_zoff);
        s_st.dzoff = p->depth_zoff;
        s_wr_state++;
    }
    if (!s_st.valid || s_st.cull != p->cull) {
        C3D_CullFace((GPU_CULLMODE) p->cull);
        s_st.cull = p->cull;
        s_wr_state++;
    }
    if (!s_st.valid || s_st.aten != p->at_en || s_st.atref != p->at_ref) {
        if (p->at_en) C3D_AlphaTest(true, GPU_GREATER, p->at_ref);
        else          C3D_AlphaTest(false, GPU_ALWAYS, 0);
        s_st.aten = p->at_en; s_st.atref = p->at_ref;
        s_wr_state++;
    }
    s_st.valid = 1;
}

/* Is this material fogged RIGHT NOW? The material key says the combiner is a fog-shade one; the
 * interpreter's live geom/blend-derived bits say whether the RDP had fog on for this draw. Both are
 * consulted exactly as the Fast3D path does it — a fog-shade combiner with fog disabled must render
 * UNFOGGED, not fogged-to-the-fog-colour. */
static int c3d_mat_wants_fog(const TGfxMaterial *m)
{
    if (!s_fog_valid) return 0;
    if (!(m->key.flags & TGFX_MF_FOG)) return 0;
    /* Fog GATE, selectable at runtime for on-device A/B (turok.cfg `natfog`). The staged record
     * carries each draw's OWN geom/blend fog bits (tgfx_common.c:1577), so all modes read this
     * draw's bits; the only question is which bits are trustworthy on the 3DS path:
     *   0 = G_FOG only (default) — the stable per-draw enable the old GBI route keyed fog on.
     *   1 = geom || draw — legacy native; fogs unfogged-blend draws -> the blue over-tint.
     *   2 = geom && draw — the GL expression; but on 3DS the blend-derived `draw` bit is unstable
     *       for terrain (near ground flickered fogged/unfogged as sections swapped) and reads 0 for
     *       the shadow decal's blend mode (which turned the black blob white). */
    { extern int g_cfg_natfog;
      if (g_cfg_natfog == 1) return (s_fog_geom || s_fog_draw) ? 1 : 0;
      if (g_cfg_natfog == 2) return (s_fog_geom && s_fog_draw) ? 1 : 0; }
    return s_fog_geom ? 1 : 0;
}

void tgfx_bind_material(const TGfxMaterial *m)
{
    C3dMatPlan p;
    if (!m) return;
    if (m->key.combine >= TGFX_CC_COUNT) return;
    c3d_plan_build(m, g_turok_cc_selectors[m->key.combine], s_cycle_2cyc,
                   s_dp_test, s_dp_write, s_dp_cmp,
                   c3d_mat_wants_fog(m) ? 1 : 0, 0, s_dp_srcprim, s_dp_zmode, &p);
    c3d_mat_apply(&p, m, p.fog_alpha);
}

/* ★ 3DS-2 DEVICE INSTRUMENT — plan every combine the game can produce and report the PICA budget
 * as a NUMBER, with no GPU touched (so it runs at init, before any draw exists). This is the
 * falsifiable claim of this seam: if Turok needed more than 6 stages, or if a large fraction of its
 * combiners collide on the single per-stage constant, the 3DS leg's combiner fidelity has a ceiling
 * that must be designed around — and that is a fact to measure now, not discover on hardware later.
 * Free unless turok.cfg `debug 1`. */
void tgfx_c3d_mat_selftest(void)
{
    extern int g_cfg_debug;
    int comb, maxst = 0, ncoll = 0, nlit = 0, over = 0, two = 0;
    if (!g_cfg_debug) return;
    for (comb = 0; comb < TGFX_CC_COUNT; comb++) {
        for (two = 0; two <= 1; two++) {
            TGfxMaterial m;
            C3dMatPlan p;
            int i, haslit = 0;
            memset(&m, 0, sizeof m);
            m.key.combine = (uint16_t) comb;
            m.key.render = TGFX_RM_FOG_SHADE_A_OPA_SURF_RA;
            c3d_plan_build(&m, g_turok_cc_selectors[comb], two, 1, 1, 1, 0, 0, 0, TGFX_ZMODE_OPA, &p);
            if (p.nstages > maxst) maxst = p.nstages;
            if (p.over_budget) over++;
            if (p.unsupported) ncoll++;
            for (i = 0; i < p.nstages; i++) {
                if (p.st[i].rgb_const == C3D_S_CLIT || p.st[i].rgb_const == C3D_S_CZERO
                    || p.st[i].a_const == C3D_S_CLIT || p.st[i].a_const == C3D_S_CZERO) haslit = 1;
            }
            if (haslit) nlit++;
        }
    }
    {   char line[192];
        snprintf(line, sizeof line,
                 "[tgfx3ds] tev plan: combines=%d (x2 cycle types) maxstages=%d over_budget=%d "
                 "const_collide=%d need_literal=%d",
                 (int) TGFX_CC_COUNT, maxst, over, ncoll, nlit);
        plat3dsBootLog(line);
    }
    /* ★ FOG BOX INSTRUMENT — the same sweep WITH the fog stage appended, over the fog-shade render
     * modes only (the only ones the fog stage can apply to). What this is allowed to claim, and
     * nothing more: (a) does any fogged combiner exceed the 6 stages, (b) how many of them need the
     * per-DRAW factor because their alpha depends on the shade, (c) does c3d_fog_factor() agree with
     * the reference formula the Fast3D per-vertex path bakes. 3DS-2 left the fog path to 3DS-3/4 on
     * the strength of "4 stages are free"; this is that number, stated. */
    {   int fmax = 0, fover = 0, fdraw = 0, fperv = 0, nfog = 0, reclaim = 0, risky = 0;
        int rmx;
        for (rmx = 0; rmx < (int) TGFX_RM_COUNT; rmx++)
        for (comb = 0; comb < TGFX_CC_COUNT; comb++) {
            for (two = 0; two <= 1; two++) {
                TGfxMaterial m;
                C3dMatPlan p;
                memset(&m, 0, sizeof m);
                m.key.combine = (uint16_t) comb;
                /* ★ iter 129: swept over EVERY render mode, not just the opaque one — whether the shade
                 * alpha is SPOKEN FOR depends on whether the material consumes its alpha at all, so an
                 * opaque-only sweep cannot reach the branch it is meant to protect. */
                m.key.render  = (uint16_t) rmx;
                c3d_plan_build(&m, g_turok_cc_selectors[comb], two, 1, 1, 1, 1, 0, 0, TGFX_ZMODE_OPA, &p);
                if (p.fog == 0) continue;
                nfog++;
                if (p.nstages > fmax) fmax = p.nstages;
                if (p.over_budget) fover++;
                if (p.fog == 2) fdraw++; else fperv++;
                /* ★ 3DS-6 (iter 129) — WHAT THE CHANNEL RULE IS WORTH, as a number over the game's
                 * whole (combine x render x cycle) matrix, not as an argument:
                 *   `reclaimed` = plans the OLD rule (alpha pipe reads SHADE, full stop) sent to the
                 *     per-DRAW constant and the new one keeps per-vertex — the fog gradient the
                 *     interpreter interpolates. This is the quantity the fix moves.
                 *   `risky` = a per-VERTEX plan whose RGB pipe reads the shade alpha (G_CCMUX_SHADE_ALPHA),
                 *     i.e. a plan that would paint with a fog factor where the combiner wants a
                 *     coverage alpha. MUST be 0 — that is the direction in which this rule can hurt. */
                if (p.fog == 1 && c3d_sel_alpha_uses_shade(g_turok_cc_selectors[comb], two ? 2 : 1)) reclaim++;
                if (p.fog == 1 && c3d_sel_rgb_uses_shade_alpha(g_turok_cc_selectors[comb], two ? 2 : 1)) risky++;
            }
        }
        {   char line[224];
            /* factor check: zw = 0 -> fo, zw = huge -> 255, and the mid case vs the formula. */
            s_fog_valid = 1; s_fog_mul = 400; s_fog_off = -100;
            snprintf(line, sizeof line,
                     "[tgfx3ds] fog plan: fogged=%d maxstages=%d over_budget=%d perdraw=%d "
                     "pervertex=%d reclaimed=%d risky=%d %s factor(zw=0)=%.3f factor(zw=0.5)=%.3f "
                     "factor(zw=1e9)=%.3f",
                     nfog, fmax, fover, fdraw, fperv, reclaim, risky,
                     risky ? "FAIL" : "PASS",
                     (double) c3d_fog_factor(0.0f), (double) c3d_fog_factor(0.5f),
                     (double) c3d_fog_factor(1e9f));
            plat3dsBootLog(line);
            s_fog_valid = 0; s_fog_mul = 0; s_fog_off = 0;
        }
    }
}

/* ==================== 3DS-5(c): HARDWARE-ONLY RULES, ASSERTED WHERE THEY CAN BE ====================
 *
 * The emulator is not a hardware oracle. This file contains two decisions that REAL PICA silicon makes
 * for itself and that Mandarine cannot disagree with, so neither can be verified where it is developed:
 *
 *  A. ZERO-COVERAGE DISCARD (`C3dMatPlan.zero_cov`). On hardware, an alpha==0 fragment of a
 *     SRC_ALPHA-blended draw intermittently renders OPAQUE; in the emulator it always blends away. The
 *     plan therefore enables the alpha test on every blended draw, and the sweep below is what keeps
 *     that true for the WHOLE game — a new blended render mode added without the discard shows up as
 *     `NO_DISCARD>0` at boot instead of as a flickering quad on a console, months later.
 *  B. WRITE-FREQUENCY DEDUP. The same quirk is provoked by re-ISSUING identical register state, which
 *     is why `c3d_mat_apply` shadows it. That shadow is only worth having if it covers the whole path,
 *     so it is measured: apply one plan, then apply it again, and require ZERO GPU writes.
 *
 * Both are falsifiable without a GPU, which is the entire point of putting them here rather than in a
 * note. What this CANNOT say is that hardware renders correctly — that is a device run, and the class
 * is recorded in the hardware-oracle register (docs/gbi-free/HW_ORACLE.md).
 *
 * Free unless `turok.cfg debug 1` (like every other 3DS-side instrument), because part B issues real
 * register writes and a normal boot should keep its hands off the GPU. */
void tgfx_c3d_hw_selftest(void)
{
    extern int g_cfg_debug;
    int rm, comb, two, nblend = 0, ndisc = 0, ncut = 0, nodisc = 0, dedup_wr = -1;
    if (!g_cfg_debug) return;

    /* ---- A. the sweep: every (render mode x combine x cycle count) the game can produce. */
    for (rm = 0; rm < (int) TGFX_RM_COUNT; rm++) {
        for (comb = 0; comb < TGFX_CC_COUNT; comb++) {
            for (two = 0; two <= 1; two++) {
                TGfxMaterial m;
                C3dMatPlan p;
                memset(&m, 0, sizeof m);
                m.key.combine = (uint16_t) comb;
                m.key.render  = (uint16_t) rm;
                c3d_plan_build(&m, g_turok_cc_selectors[comb], two, 1, 1, 1, 0, 0, 0, TGFX_ZMODE_OPA, &p);
                if (!p.blend) continue;
                nblend++;
                if (p.zero_cov) ndisc++;
                else if (p.at_en) ncut++;
                else nodisc++;
            }
        }
    }

    /* ---- B. the dedup, measured. An XLU material is the case the hardware quirk hit first. */
    {   TGfxMaterial m;
        C3dMatPlan p;
        int w0;
        memset(&m, 0, sizeof m);
        m.key.combine = TGFX_CC_SELFILLUM_PSEUDO_SHADEALPHA_PASS2;   /* id 0: the species/particle combine */
        m.key.render  = TGFX_RM_XLU_SURF;
        c3d_plan_build(&m, g_turok_cc_selectors[TGFX_CC_SELFILLUM_PSEUDO_SHADEALPHA_PASS2], 0, 1, 1, 1, 0, 0, 0, TGFX_ZMODE_OPA, &p);
        tgfx_mat_invalidate();
        c3d_mat_apply(&p, &m, p.fog_alpha);       /* first apply: fills the shadow */
        w0 = s_wr_tev + s_wr_state;
        c3d_mat_apply(&p, &m, p.fog_alpha);       /* identical plan: must write nothing */
        dedup_wr = (s_wr_tev + s_wr_state) - w0;
        tgfx_mat_invalidate();                    /* leave no shadow for the first real frame */
    }

    {   char line[224];
        snprintf(line, sizeof line,
                 "[tgfx3ds] hw oracle: blended=%d discard=%d cutout=%d NO_DISCARD=%d "
                 "dedup_rewrites=%d -> %s",
                 nblend, ndisc, ncut, nodisc, dedup_wr,
                 (nodisc == 0 && dedup_wr == 0) ? "PASS" : "FAIL");
        plat3dsBootLog(line);
    }
    /* The dedup count is also a *witness*: 0 rewrites on a second identical apply means the shadow
     * really covers the TEV stages AND the five state blocks. Raise it here if a future field is added
     * to the plan and applied without a shadow. */
    s_wr_tev = 0; s_wr_state = 0;
}
/* ==================== 3DS-3: the draw ====================
 *
 * The transform contract, and the ONE thing a native draw cannot inherit from the GL arm. On PC the
 * GL vertex shader receives the interpreter's `mp` UNCHANGED (`glUniformMatrix4fv(..., GL_FALSE, mp)`),
 * because GL's clip space is the N64's: y up, z in [-w, +w]. PICA is not: the top panel is rotated
 * and its clip z is [-w, 0]. The Fast3D/3DS route solves that with `buildTransform`
 * (gfx_citro3d.cpp:2432) applied to CPU-transformed clip-space geometry; the native path applies the
 * SAME matrix one stage earlier, composed with mp, so the vertex shader stays a single dp4 per row.
 *
 * `mp` is the interpreter's column-major MP_matrix (gfx_pc.cpp gfx_sp_vertex: out.x = mp[0]*x +
 * mp[4]*y + mp[8]*z + mp[12]*w), i.e. GL row i = (mp[i], mp[4+i], mp[8+i], mp[12+i]).
 *
 * ★★ 3DS-5(a) — THE NATIVE STAGE IS `tf x mp`, AND `tf` IS THE FRAME'S OWN PER-EYE TRANSFORM.
 * The Fast3D arm's vertex shader computes `out_i = dot(tf.r[i], c)` where `c = mp * v` is the GL clip
 * position gfx_pc already produced, and `tf` is buildTransform() (gfx_citro3d.cpp:2461) for THIS eye,
 * THIS frame — panel rotation, the stereo shear, and the warp zoom, all live in its rows. So the native
 * arm is exact by construction when it composes the same matrix one stage earlier:
 *     mvp = tf * G          (G = mp re-read as GL rows; out_i = dot(tf.r[i], c))
 * and NOT a re-derived copy of `tf`'s rows.
 * ★ WHAT THE RE-DERIVED COPY COST (found here, not in the probe): this function used to hardcode
 *     out.x = G.row1, out.y = -G.row0, out.z = (G.row2 - G.row3) * 0.5, out.w = G.row3
 * — a snapshot of buildTransform(eyeSign 0, zoom 1) taken when the native path had no stereo. It had
 * DRIFTED on shear and warp zoom, which it carried no terms for at all, and that is what passing `tf` in
 * removes: there is one definition of the transform, in the file that owns the frame.
 *
 * ★★ 3DS-6 CORRECTION — THE DEPTH TERM IT ALSO DROPPED WAS NOT REDUNDANT, AND THAT COST THE WHOLE WORLD.
 * 3DS-5a removed `0.5*(row2-row3)` on the reasoning that gfx_pc already emits the FINAL pre-perspective
 * `z = (z_orig - w)/2` on the CPU for PLATFORM_3DS (gfx_pc.cpp:2132-2138) and tf.r[2] is a pass-through,
 * so re-applying it would compress native depth twice. That holds for the vertices Fast3D's OWN shader
 * receives — they are the CPU-remapped ones. The native arm receives the opposite input: gfx_citro3d
 * replays a queued native cmd with the RAW object/world-space mesh vertices plus `mp`, and the shader does
 * `dp4 mvp[i], inpos` (tgfx_native.v.pica:97-100), so its `c.z` is GL-range `z_orig` in [-w, +w], NOT
 * PICA-range. Feed that to a pass-through tf and z/w lands in [-1, +1] while PICA's clip volume is [-1, 0]:
 * the hardware depth-clips everything past the mid-plane. At Turok's near=4/far=1024 (the draw-distance
 * slider's 1x setting) the mid-plane is about 8 world units out, so essentially the entire level is clipped
 * away and the native world arm draws nothing — the measured 3DS-6 residual (mae 13.71 / bad_pct 51.09 %,
 * 7396 colours collapsing to 485). The probes did not catch it because a probe quad sits at z = 0, i.e.
 * exactly on the far clip edge, where it still rasterizes.
 *
 * THE FIX IS ONE STAGE EARLIER THAN THE OLD COPY HAD IT: remap the INTERPRETER's clip z to PICA range on the
 * INPUT to `tf`, not on the output. `tf` is not only a rotation — its r[1].z carries the stereo shear
 * coefficient, which multiplies `c.z`, and Fast3D's own shader multiplies it by the ALREADY-remapped z
 * (gfx_citro3d.cpp:2497 `m->r[1].z = eyeSign * sEyeSwap * sShearZ * level`). Remapping after the multiply
 * would shear by the un-remapped depth and desync the two eyes' parallax; remapping `g[2]` before the
 * compose makes the native arm bit-for-bit the Fast3D arm's arithmetic.
 *
 * ★ WHY THIS IS ALSO THE REPLAY-SAFETY ANSWER (3DS-5a, vault
 * `citro3d-display-list-stereo-replay-non-fast3d`): the queued native cmd stores RAW object-space
 * vertices + `mp`, never a baked clip-space result, so re-entering it for the second eye with that eye's
 * `tf` is correct by construction. Had the MVP been baked at RECORD time the right eye would have drawn
 * the left eye's parallax. */
static void c3d_native_mvp(C3D_Mtx *out, const float *mp, const C3D_Mtx *tf)
{
    float g[4][4];   /* g[row][col] = the GL matrix's row `row` */
    int i, j;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) g[i][j] = mp[j * 4 + i];
    /* ★★ 3DS-6: the interpreter's clip z -> PICA clip z, on the INPUT side of `tf` (see the header note).
     * c.z' = (c.z - c.w)/2 is the same expression gfx_pc.cpp:2132-2138 evaluates per vertex for the Fast3D
     * arm; here it folds into row 2 of G, so the vertex shader still costs one dp4 per row. c.w is
     * untouched and rows 0/1 are untouched, which is what keeps the shear term exact. */
    for (j = 0; j < 4; j++) g[2][j] = 0.5f * (g[2][j] - g[3][j]);
    Mtx_Zeros(out);
    /* out = tf * g: out row i, COMPONENT j (the one multiplying v[j]) = sum_m tf.r[i].m * g[m][j].
     * Checked by tgfx_c3d_stereo_selftest — which caught this composition being written the other way
     * round (sum_m tf.r[i].m * g[0][m]): symmetric for the identity `mp` the probes use, wrong for every
     * real matrix, i.e. undetectable by any probe that draws from an identity MVP. */
    {
        for (i = 0; i < 4; i++) {
            C3D_FVec r;
            r.x = tf->r[i].x * g[0][0] + tf->r[i].y * g[1][0] + tf->r[i].z * g[2][0] + tf->r[i].w * g[3][0];
            r.y = tf->r[i].x * g[0][1] + tf->r[i].y * g[1][1] + tf->r[i].z * g[2][1] + tf->r[i].w * g[3][1];
            r.z = tf->r[i].x * g[0][2] + tf->r[i].y * g[1][2] + tf->r[i].z * g[2][2] + tf->r[i].w * g[3][2];
            r.w = tf->r[i].x * g[0][3] + tf->r[i].y * g[1][3] + tf->r[i].z * g[2][3] + tf->r[i].w * g[3][3];
            out->r[i] = r;
        }
    }
}

/* buildTransform(eyeSign 0, level 0, zoom 1) as a constant — gfx_citro3d.cpp:2481 with the two
 * normalised fullscreen remap constants (kGX/kGY = -1..1, so sxf=syf=1 and oxf=oyf=0) folded in.
 * `r[2]` stays a pass-through because the PICA depth remap now happens to the interpreter's clip z on the
 * INPUT side of the compose (see the note above c3d_native_mvp) — so this constant matches the frame's own
 * `tf` row for row, and the two cannot drift.
 * ★ 3DS-3c: the ONLY callers now are `tgfx_c3d_apply_native_draw`'s `tfm == NULL` fallback and the
 * selftest below. The replay path is HANDED the frame's own `tf`, so a drift between this matrix and
 * buildTransform can never reach the GPU on the path that actually renders. */
static void c3d_native_tf_mono(C3D_Mtx *m)
{
    Mtx_Zeros(m);
    m->r[0].y = 1.0f;      /* out.x =  c.y   (270 deg panel rotation) */
    m->r[1].x = -1.0f;     /* out.y = -c.x */
    m->r[2].z = 1.0f;      /* out.z =  c.z   (PICA-range on the way in, see c3d_native_mvp) */
    m->r[3].w = 1.0f;      /* out.w =  c.w                          */
}

/* Upload every per-draw uniform of the native program. Split out so the probe and the world path
 * cannot drift: both call this, and a term added for one is added for both. `uvx` is passed whole
 * (3 vec4s: uv scale/bias, the integer-texel quantizer, the texgen affine) because the shader selects
 * between them with its own `ifu`s — the CPU only has to fill the lanes the material actually uses.
 *
 * ★ C3D_FVec's component MEMORY order is (w,z,y,x) — PICA's own layout (types.h "Matches PICA
 * layout"). Never memset/float-cast a matrix into it: build each row with FVec4_New(x,y,z,w), which
 * places each component in the slot the hardware reads it from.
 *
 * ★ lights[] is NINE vec4s but C3D_Mtx holds four rows, so it is uploaded from a C3D_FVec[9] through
 * the Nx4 form (contiguous C3D_FVecs == the register block the GPU expects); the same for tgv[2].
 *
 * ★★ 3DS-6 — THE FOG UNIFORMS ARE IN THE SHADER'S OWN DEPTH UNITS, NOT THE PLAN'S. `fog_mul`/`fog_off`
 * arrive RAW (the N64's `fm`/`fo`, and the reference expression `clamp(zw*fm + fo, 0, 255)/255` is indexed
 * by the GL/N64-range `zw` in [-1,+1]). Since 3DS-6 the shader's `r0.z/r0.w` is PICA-range [-1,0] — the
 * range the hardware needs. WHICH side carries the compensation depends on the arm: the SHIPPED arm keeps
 * that range in the shader and folds the remap into this pair ((2*fm, fm+fo)), while the `fogwinv` lever
 * un-remaps in the shader to the raw clip z and therefore takes the raw pair (see the branch below). The
 * plan itself always carries the reference's units, so the selftest's CPU model of the reference expression
 * is unchanged. */
/* Uniform-block dedup: this ran 19 float vectors + 5 bool uniforms into the command
 * stream for EVERY native draw, including the 9 light vectors for draws whose plan
 * has lighting off. Consecutive draws overwhelmingly share uvx/tgv (same texture
 * transform), the whole light block (same light set), the fog pair, and the bools;
 * only the MVP genuinely changes per draw. A shadow of the last-uploaded blocks
 * skips the re-emission when the bytes are unchanged. Safety: citro3d keeps a
 * per-program uniform shadow and re-sends it when a program is re-configured, and
 * this function is the only writer of the native program's uniforms - so a skipped
 * upload always leaves citro3d holding exactly the values the draw needs. The
 * shadow is process-global (not per-eye): eye changes flow through the MVP, which
 * is never deduped. */
static float s_upl_uv[5][4];
static float s_upl_lights[9][4];
static float s_upl_fogv[2];
static int   s_upl_bools = -1, s_upl_valid = 0;

static void c3d_native_upload(const C3D_Mtx *mvp, const float uvx[3][4], const float tgv[2][4],
                              const float lights[9][4], float fog_mul, float fog_off,
                              int uv_quant, int texgen_en, int light_en, int fog_en, int eye3d)
{
    C3D_FVec a[9];
    int i;
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, s_nat_u.mvp, mvp);
    if (!s_upl_valid || memcmp(s_upl_uv, uvx, 3 * sizeof(float[4])) != 0
                      || memcmp(s_upl_uv + 3, tgv, 2 * sizeof(float[4])) != 0) {
        float uvall[5][4];
        memcpy(uvall, uvx, 3 * sizeof(float[4]));
        memcpy(uvall + 3, tgv, 2 * sizeof(float[4]));
        for (i = 0; i < 3; i++) a[i] = FVec4_New(uvx[i][0], uvx[i][1], uvx[i][2], uvx[i][3]);
        C3D_FVUnifMtxNx4(GPU_VERTEX_SHADER, s_nat_u.uvx, (const C3D_Mtx *) a, 3);
        for (i = 0; i < 2; i++) a[i] = FVec4_New(tgv[i][0], tgv[i][1], tgv[i][2], tgv[i][3]);
        C3D_FVUnifMtxNx4(GPU_VERTEX_SHADER, s_nat_u.tgv, (const C3D_Mtx *) a, 2);
        memcpy(s_upl_uv, uvall, sizeof s_upl_uv);
    }
    if (!s_upl_valid || memcmp(s_upl_lights, lights, sizeof s_upl_lights) != 0) {
        for (i = 0; i < 9; i++) a[i] = FVec4_New(lights[i][0], lights[i][1], lights[i][2], lights[i][3]);
        C3D_FVUnifMtxNx4(GPU_VERTEX_SHADER, s_nat_u.lights, (const C3D_Mtx *) a, 9);
        memcpy(s_upl_lights, lights, sizeof s_upl_lights);
    }
    /* ★ 3DS-6 (iter 153) — FOG-FACTOR SCALE, folded into the uniform that already carries the factor.
     * Multiplying BOTH terms of the pair by s scales the shader's factor by s whatever the arm, with no
     * shader change and no change to the clamp: s=1 is an exact identity (100 = shipped). */
    { extern int g_cfg_nativefogscale, g_cfg_nativefogwinv;
      const float fs = (float) ((g_cfg_nativefogscale > 0) ? g_cfg_nativefogscale : 100) * 0.01f;
      /* ★ 3DS-6 (iter 165): the pair sent depends on the ARM, because the two arms consume different
       * depth units. Shipped (`fogwinv 0`): the shader keeps the remapped z/w and reads (2*fm, fm+fo) —
       * the fold that makes 2*fm*z'/w + (fm+fo) equal the reference's fm*(z/w) + fo. Lever
       * (`fogwinv 1`): the shader un-remaps to the raw clip z and needs the RAW pair, since its rule is
       * a substitution on the reciprocal (INT16_MAX) that no linear fold can carry. Both carry the same
       * `nativefogscale` factor, so the scale lever stays orthogonal to this one. */
      float f0 = g_cfg_nativefogwinv ? fs * fog_mul : 2.0f * fs * fog_mul;
      float f1 = g_cfg_nativefogwinv ? fs * fog_off : fs * (fog_mul + fog_off);
      int bools = (uv_quant ? 1 : 0) | (texgen_en ? 2 : 0) | (light_en ? 4 : 0)
                | (fog_en ? 8 : 0) | (g_cfg_nativefogwinv ? 16 : 0) | (eye3d ? 32 : 0);
      if (!s_upl_valid || s_upl_fogv[0] != f0 || s_upl_fogv[1] != f1) {
          C3D_FVUnifSet(GPU_VERTEX_SHADER, s_nat_u.fogv, f0, f1, 0.0f, 0.0f);
          s_upl_fogv[0] = f0; s_upl_fogv[1] = f1;
      }
      if (!s_upl_valid || (bools & 15) != (s_upl_bools & 15)) {
          C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_nat_u.uv_quant,  uv_quant  ? true : false);
          C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_nat_u.texgen_en, texgen_en ? true : false);
          C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_nat_u.light_en,  light_en  ? true : false);
          C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_nat_u.fog_en,    fog_en    ? true : false);
      }
      if (!s_upl_valid || (bools & 16) != (s_upl_bools & 16))
          C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_nat_u.fogwinv, g_cfg_nativefogwinv ? true : false);
      if (!s_upl_valid || (bools & 32) != (s_upl_bools & 32))
          C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_nat_u.eye3d, eye3d ? true : false);
      s_upl_bools = bools; }
    /* ★ 3DS-6 (iter 152) SHADE ABLATION — read here, not threaded through the signature, because this
     * function is the ONLY place the native program's uniforms are written: the probe path and the world
     * path therefore cannot disagree about it. OFF (the shipped default) is what a bool uniform already
     * holds at draw time, so a play build's GPU state is unchanged by this line existing. */
    { extern int g_cfg_nativeshade; static int s_shade = -1;
      if (s_shade != (g_cfg_nativeshade ? 1 : 0)) {
          C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_nat_u.shade_white, g_cfg_nativeshade ? true : false);
          s_shade = g_cfg_nativeshade ? 1 : 0;
      } }
    s_upl_valid = 1;
}

/* Set the per-eye clip-y delta the shader adds to 3-D draws: y += dz * z + dw * w. Zero for the left
 * eye and for mono; the right eye's replay of the left eye's command list sets it once. */
void tgfx_c3d_native_eye(float dz, float dw)
{
    if (s_nat_ready) C3D_FVUnifSet(GPU_VERTEX_SHADER, s_nat_u.eye, 0.0f, 0.0f, dz, dw);
}

/* ★ 3DS-3c REMOVED the direct-draw entry that used to live here (`c3d_native_draw_mesh`, which swapped
 * citro3d's GLOBAL AttrInfo/BufInfo mid-frame and drew a retained mesh with DrawElements). Every world
 * draw now goes through tgfx_draw_mesh_mvp -> the replay queue below, so this backend has exactly ONE
 * native draw path and it runs against the single attribute layout gfx_citro3d_init installs once. The
 * retained per-mesh C3D_BufInfo in C3dMesh is now unused by the draw (kept: it is what proved the PICA
 * attribute layout in 3DS-3, and `bi_ok` is still the readiness gate). */

void tgfx_draw_mesh(TGfxMesh m) {
    /* The HAL's mesh-only draw has no MVP, so there is nothing to submit natively: the world path
     * always arrives through tgfx_draw_mesh_mvp. Kept as the identity (a no-op) rather than a
     * half-configured draw. */
    (void)m;
}

/* PD-revision 1: Fast3D ⇄ native shared-GPU-state invalidation. The C3D native draw is still
 * deferred (tgfx_native_draw_supported()==0), so there is no native shadow to drop yet; the
 * symbols are provided now so call sites in gfx_pc.cpp link on this target too. When the C3D
 * native material lands it must mirror tgfx_gl.c: clear the material key + program shadow. */
/* (`tgfx_mat_invalidate` is defined next to the material shadow it drops, see 3DS-2 above.) */
void tgfx_note_pipeline_lost(void) { tgfx_mat_invalidate(); }

/* Native draw capability (S2): 0 on this backend until the LAST native transport exists. The world draw
 * itself is complete as of 3DS-3d (mesh/plan/uniforms/replay), but this single query also gates the sky
 * (S6), particles (S8/S9), the 2-D HUD (S10) and the automap (S11) in the game, and those are still stubs
 * here — so reporting 1 would erase them rather than migrate them. Spec §7: suppression is gated on a
 * backend capability query, not on the S2 bit alone. */
int  tgfx_native_draw_supported(void) { return tgfx_native_seam_supported(TGFX_SEAM_S2); }

/* ★ 3DS-3e — WHICH PATH exists on this backend. The world mesh transport is complete (3DS-1..3d: mesh
 * create, material plan, uniforms, replay-in-stream draw), and so are the two other consumers of the
 * SAME transport: the shadow decal (a static quad mesh staged through the identical path, S7) and the
 * seams that add no GPU transport of their own (S1 mesh build, S3 node transforms, S5 orchestration).
 * Everything that needs a different transport is NOT supported yet, and each is named with the shape
 * that is missing (3DS-7a added the DYNAMIC transport, `tgfx_draw_dyn_mvp`, TRIANGLES, and with it S6;
 * 3DS-7b enables its two other TRIS consumers, S8 and S9 — both stage `TGFX_PRIM_TRIS` lists
 * (`particle.c:3030`, `fx.c:847`), so they needed no transport of their own):
 *   S6  sky        -> tgfx_draw_dyn_mvp, TRIS (3DS-7a)
 *   S8  particles  -> tgfx_draw_dyn_mvp, TRIS (3DS-7b — one staged quad per particle, 6 verts)
 *   S9  fx/swoosh  -> tgfx_draw_dyn_mvp, TRIS (3DS-7b — per-rung matrices baked CPU-side, world-space)
 *   S10 HUD/text   -> tgfx_draw_dyn_mvp, QUADS_NDC (3DS-7c — screen-space, 4 verts -> 6, MONO transform)
 *   S11 automap    -> tgfx_draw_dyn_mvp, LINES (3DS-7d — CPU NDC expansion to quads, then the 2-D submit)
 *   S13 tint       -> tgfx_native_stage_tint_state -> tgfx_draw_dyn_mvp QUADS_NDC (3DS-7e — the tint rides the
 *                     S10 transport; the seam adds only its own material (PRIMITIVE + PASS_CLD_SURF_2D)
 *                     and the requirement that it replay at its DL marker, under the HUD)
 *   S4  frame setup -> no GPU transport of its own: it RECORDS (projection/viewport/scissor/frame clear/
 *                     z-rect) and the applicator is gated on `tgfx_frame_owned()`, which stays 0 while
 *                     Fast3D owns clear+present. The viewport/scissor/projection half is what a native
 *                     draw CONSUMES (`tgfx_draw_mesh_mvp` re-applies it), so without it the native draw
 *                     would inherit the interpreter's lazily-pushed clip rect (PD §43.30). Enabled in the
 *                     3DS-7f sweep after every seam that draws was measured on device.
 *   S12 sun/z-read -> CPU-side (`Sun__NativeOpacity`, a region-graph ray); it needs no GPU transport and
 *                     the sky arm it describes (S6) is native as of 3DS-7a, so the mask can no longer
 *                     create a half-arm. Enabled in the 3DS-7f sweep.
 *   S14 title/attract -> no transport of its own: the title/attract frame is S4 (projection/clear) + S10
 *                     (the 2-D sprite path) + S6 (the backdrop sky), all native above. Nothing in the
 *                     game consults the S14 bit; it is answered here so the announced capability word
 *                     means "every seam a frame can use", which is what a `native all` arm claims.
 * Returning 0 for a path is the FAIL-SAFE: the caller keeps the Fast3D gSPDisplayList. */
int  tgfx_native_seam_supported(uint32_t seam)
{
    switch (seam) {
        case TGFX_SEAM_S1:   /* mesh build     — no GPU transport                */
        case TGFX_SEAM_S2:   /* world section  — tgfx_draw_mesh_mvp              */
        case TGFX_SEAM_S3:   /* node transforms — consumes the S2 transport      */
        case TGFX_SEAM_S4:   /* frame setup    — records; draw-time viewport/scissor/proj (3DS-7f) */
        case TGFX_SEAM_S5:   /* orchestration  — no GPU transport                */
        case TGFX_SEAM_S6:   /* sky           — tgfx_draw_dyn_mvp (TRIS, 3DS-7a)  */
        case TGFX_SEAM_S7:   /* shadow decal   — tgfx_draw_mesh_mvp (static quad) */
        case TGFX_SEAM_S8:   /* particles     — tgfx_draw_dyn_mvp (TRIS, 3DS-7b)  */
        case TGFX_SEAM_S9:   /* fx/swoosh     — tgfx_draw_dyn_mvp (TRIS, 3DS-7b)  */
        case TGFX_SEAM_S10:  /* HUD/text/menus — tgfx_draw_dyn_mvp (QUADS_NDC, 3DS-7c) */
        case TGFX_SEAM_S11:  /* automap lines  — tgfx_draw_dyn_mvp (LINES -> NDC quads, 3DS-7d) */
        case TGFX_SEAM_S12:  /* sun / lens flare — CPU ray (Sun__NativeOpacity), no GPU transport (3DS-7f) */
        case TGFX_SEAM_S13:  /* screen tint    — tgfx_native_stage_tint_state -> tgfx_draw_dyn_mvp QUADS_NDC (3DS-7e) */
        case TGFX_SEAM_S14:  /* title/attract  — S4 + S10 + S6, no transport of its own (3DS-7f) */
            return 1;
        default:
            return 0;
    }
}
/* 3DS-3a: the C3D draw executes. `tgfx_native_draw_supported()` stays 0 for ONE reason, and it is an
 * ordering reason, not a capability one: gfx_citro3d is a RECORD/REPLAY backend, and this function is
 * called at RECORD time (gfx_pc.cpp:3433, inside gfx_run). A draw submitted here would execute BEFORE
 * the recorded Fast3D commands replay, so native world geometry would land under the sky/HUD instead of
 * interleaved with it. Making the world native therefore needs one more thing — the native draw queued
 * into gfx_citro3d's command stream and executed in order during replay — which is 3DS-3b. Everything
 * upstream of that (attribute fetch, BufInfo, MVP compose, program, draw call) is verified on device by
 * the probe below, so 3DS-3b only has to insert a queue entry. */
/* ★ GBI-free 3DS-3c — the backend's queue entry (defined in gfx_citro3d.cpp). `matIdx` names a
 * material this file retained for the frame (`c3d_native_stage_mat`), 0 = a probe with no material.
 * Declared HERE, above its first use, because the world record path below is what fills it. */
extern int gfx_citro3d_native_queue(const float *v, int nverts, const float *mp,
                                   uint32_t color, uint32_t flags, const void *tex, float us, float vs,
                                   int vpX, int vpY, int vpW, int vpH, const int *sc, int matIdx);
/* VBO-RETAIN: same, but the span is already resident at vertex index `first` of the linear heap. */
extern int gfx_citro3d_native_queue_retained(uint32_t first, int nverts, const float *mp,
                                   uint32_t color, uint32_t flags, const void *tex, float us, float vs,
                                   int vpX, int vpY, int vpW, int vpH, const int *sc, int matIdx);

/* ==================== 3DS-3c: THE MATERIAL, RETAINED PER NATIVE CMD ====================
 *
 * Until now the C3D world draw was unreachable for a second, ordering-independent reason: the plan was
 * applied at the ONLY place tgfx_bind_material is called (record time), while the draw executes at
 * REPLAY time, and gfx_citro3d ALSO replays the frame twice per eye. Applying the plan at record time
 * therefore programs state for whatever the LAST record call was, not for the cmd being replayed — and
 * the vertex/uv uniforms cannot be written at record time at all (replayRange uploads the eye's own
 * transform). So the material travels WITH the cmd: `c3d_native_stage_mat` freezes a plan (the plan
 * depends on live per-draw interpreter state — cycle type, depth, fog — which is only valid now) plus a
 * copy of the TGfxMaterial (so the folded PRIM/ENV constant is the one THIS draw was staged with), and
 * `tgfx_c3d_apply_native_draw` applies both at replay time.
 *
 * ★ WHY A COPY OF THE MATERIAL AND NOT JUST ITS PRIM/ENV: the caller's TGfxMaterial lives on the game
 * thread's stack (tgfx_common.c stages one per draw), so retaining a pointer would be a use-after-scope
 * the moment the frame's staging loop advanced. The struct is ~48 B; the array is reset per frame.
 * ★ WHY THE PLAN IS FROZEN AND NOT REBUILT AT REPLAY: rebuilding needs s_cycle_2cyc / s_dp_* / s_fog_*,
 * which the interpreter publishes per DRAW at the marker; by replay time the next frame's values may
 * already be in them (the second eye replays after the whole record phase). Freeze at record = the same
 * decision the Fast3D arm makes, made once.
 * ★ 3DS-3d CLOSED the four uploads this comment used to list as missing: the per-draw UV quantizer and
 * bias, the reflect-map (TEXGEN) axes, the LIGHT set, and the fog uniforms are now recorded
 * (`tgfx_native_set_lights`/`set_lookat`) and uploaded with the material at replay time, in the same
 * units the PICA program documents (see tgfx_c3d_apply_native_draw). That makes `tgfx_native_draw_supported()`
 * a PER-PATH question rather than a per-draw one: this arm can draw a lit, fogged, textured world section,
 * but the 2-D/particle/sky/automap native transports on this backend are still stubs (tgfx_2d_quad,
 * tgfx_draw_dyn_mvp, the map line path) and every one of them is gated on the SAME single capability
 * query in the game (`geometry.c:1528`, `scene.c:3988`, `onscrn.c:3272`, `fx.c:1051`, `map.c:573`).
 * Flipping it to 1 before those exist would drop the sky, the particles and the whole HUD on 3DS — so the
 * flip belongs to the step that makes the last of them native, not to this one. */
/* ★ 3DS-3d — THE PER-DRAW FOG FACTOR (plan fog mode 2). A material whose combiner already spends the
 * shade alpha (foliage `texel.a * shade.a`, the shade-alpha blends) cannot carry the fog factor there, so
 * the factor rides the appended fog stage's CONSTANT alpha instead — the same split the Fast3D route
 * documents (CLAUDE.md's perVertexFog/perDrawFog). A TEV constant is per DRAW, so the backend has to
 * reduce this draw's vertices to one byte ONCE, at RECORD time (replay must stay a pure playback).
 * The transform used is the MONO one, not the pass's eye transform: the factor is a function of z/w, which
 * differs between the eyes only by the shear/depth remap, while the plan (and this byte) are shared by both
 * eyes' replays — averaging with the mono transform is the same approximation a single per-draw constant
 * imposes anyway. Sampling every k-th vertex keeps the cost O(32) for a long strip rather than O(n). */
static int c3d_nat_fog_alpha(const float *v, int n, const float *mp)
{
    C3D_Mtx mvp, mono;
    float sum = 0.0f;
    int i, cnt = 0, step, out;
    if (!v || n <= 0 || !mp) return -1;
    c3d_native_tf_mono(&mono);
    c3d_native_mvp(&mvp, mp, &mono);
    step = (n > 32) ? (n / 32) : 1;
    for (i = 0; i < n; i += step) {
        const float *p = &v[i * 10];
        float x = p[0], y = p[1], z = p[2];
        float cw = mvp.r[3].x * x + mvp.r[3].y * y + mvp.r[3].z * z + mvp.r[3].w;
        float cz = mvp.r[2].x * x + mvp.r[2].y * y + mvp.r[2].z * z + mvp.r[2].w;
        if (cw == 0.0f) continue;
        /* ★ 3DS-6: c3d_native_mvp now yields PICA-range z/w ([-1,0]); c3d_fog_factor is the REFERENCE
         * expression, which indexes fog with the GL/N64-range z/w ([-1,+1], near=-1 far=+1). Convert
         * back so this per-draw reduction scores the same factor the per-vertex Fast3D arm bakes. */
        sum += c3d_fog_factor(2.0f * (cz / cw) + 1.0f) * 255.0f;
        cnt++;
    }
    if (!cnt) return -1;
    out = (int) (sum / (float) cnt + 0.5f);
    if (out < 0) out = 0;
    if (out > 255) out = 255;
    return out;
}

#define MAX_NAT_MATS 256         /* initial record capacity; grows on demand */
#define MAX_NAT_MATS_HARD 16384  /* growth ceiling: the command queue's own (MAX_DRAW_CMDS) */
/* ★★★ 3DS-6 (iter 156) — THE LIGHT SET IS MODELVIEW-DEPENDENT, SO IT MUST BE FROZEN WITH THE DRAW.
 * `tgfx_native_set_lights` publishes `rsp.current_lights_coeffs`, and those coeffs are NOT the light's
 * stored direction: `calculate_normal_dir` transforms `light->dir` by the CURRENT modelview and
 * normalises (gfx_pc.cpp:1435-1440), recomputed whenever a MODELVIEW matrix lands (:1534,
 * `rsp.lights_changed = 1`). So the object-space light direction a draw must be shaded with belongs to
 * THAT draw's transform, and it is published at the record-time marker.
 * The two arms then differ in WHEN they consume it: the GL arm applies the staged draw inline, inside the
 * `gfx_flush()` that follows the marker (tgfx_common.c:902 <- gfx_pc.cpp marker handler), so it reads the
 * coeffs of its own draw; this backend is record/REPLAY, so `tgfx_c3d_apply_native_draw` runs at the end
 * of the frame (gfx_citro3d.cpp:3139) and every native draw would read the LAST marker's coeffs — i.e. one
 * object's rotation applied to every other object. With `thelight` = ambient 0x38 + white 0xFF directional
 * (dlists.c:24), shade is `56 + 255*max(n.l,0)` clamped, so a wrongly-rotated direction does not perturb a
 * lit part by a few levels: it flips it between the ambient-only 0.22 and 1.0 — a ±200-level step whose
 * SIGN depends on which way that part's normals face. That is the measured shape of the `cc=13`
 * (SHADE-using) outliers (findings/3ds6-the-covering-set-is-refuted-...-§4), and it is why the unlit
 * `cc=12` world is not affected at all. Same argument for the reflect-map axes (TEXGEN), which the marker
 * publishes from the same modelview.
 * Frozen at RECORD like the plan, for the same reason the plan is (see the staging comment). */
typedef struct {
    int   n;              /* s_light_n at record (includes the ambient slot at n-1) */
    float dir[4][3];      /* object-space direction coeffs, already /127 + normalised */
    float col[4][3];      /* 0..255 */
    float amb[3];         /* 0..255 */
    int   lk_valid;       /* the reflect-map axes were live at record */
    float lk[2][3];
} C3dLitSet;
/* ---- the plan pool ----
 * A plan is a pure function of the material key and of the draw state c3d_plan_build reads
 * (C3dPlanKey), so it is built once and kept across frames. No draw looks one up: a mesh remembers the
 * pool slot of its previous draw (C3dMesh.pm), the dynamic transport remembers its own (s_dyn_pm), and
 * a draw whose key equals that slot's key uses the slot as it is. Only a draw whose key changed asks
 * the pool (c3d_plan_intern). Records name slots by index: the pool may move when it grows. */
typedef struct {
    uint16_t combine, render;            /* TGfxMaterialKey */
    uint32_t flags;
    int      fogm;                       /* the fog mode asked of the planner, 0 = none */
    uint8_t  cy2, dt, du, dc;            /* 2-cycle; depth test, write, compare */
    uint8_t  dsp, zm;                    /* depth source prim; z mode */
    uint8_t  fog_rgb[3], pad[3];         /* fog colour, then slope and offset: zero unless fogm */
    int16_t  fmul, foff;
} C3dPlanKey;
_Static_assert(sizeof(C3dPlanKey) == 28, "C3dPlanKey is compared and hashed as 7 words, no padding");
typedef struct { C3dPlanKey key; C3dMatPlan plan; } C3dPlanSlot;
#include "tgfx_matreg.h"
#define C3D_PLAN_MAX  512         /* pool ceiling (power of two); a draw that needs slot 513 is rejected */
#define C3D_PLAN_TRIM 256         /* a pool above this is emptied at the frame boundary */
static C3dPlanSlot *s_plans;
static int          s_nplans, s_capplans;
static uint16_t     s_plan_tab[C3D_PLAN_MAX * 2];   /* open addressing over s_plans: slot + 1, 0 = empty */
static uint32_t     s_plan_gen = 1;      /* a memo of another generation is dead */
static uint32_t     s_plan_cfg;          /* the planner's cfg levers the pooled plans were built under */
static C3dPlanMemo  s_dyn_pm;            /* the dynamic transport's previous plan */

static void c3d_plan_pool_reset(void)
{
    s_nplans = 0;
    memset(s_plan_tab, 0, sizeof s_plan_tab);
    s_plan_gen++;
}

/* The fog mode a draw of `m` asks of the planner: cfg `nativefog` (-1 = the material and the draw's
 * fog bits decide). */
static int c3d_plan_fogm(const TGfxMaterial *m)
{
    extern int g_cfg_nativefog;
    int fm = c3d_mat_wants_fog(m) ? 1 : 0;
    if (g_cfg_nativefog >= 0) fm = g_cfg_nativefog;
    return fm;
}

/* c3d_plan_build for a draw of `m` under the state published for it. */
static void c3d_plan_build_now(const TGfxMaterial *m, int fogm, C3dMatPlan *p)
{
    extern int g_cfg_nativefogpre;
    c3d_plan_build(m, g_turok_cc_selectors[m->key.combine], s_cycle_2cyc,
                   s_dp_test, s_dp_write, s_dp_cmp, fogm, g_cfg_nativefogpre ? 1 : 0,
                   s_dp_srcprim, s_dp_zmode, p);
}

/* Find or build the pool slot for `k`. Returns its index, or -1 when the pool is full or the heap
 * refuses. Runs only for a draw whose key differs from its memo's. */
static __attribute__((noinline)) int c3d_plan_intern(const C3dPlanKey *k, const TGfxMaterial *m)
{
    const unsigned mask = C3D_PLAN_MAX * 2 - 1;
    unsigned slot = matreg_finish(matreg_hash_words(MATREG_SEED, k, sizeof *k), 0) & mask;
    C3dPlanSlot *s;
    for (; s_plan_tab[slot]; slot = (slot + 1) & mask)
        if (memcmp(&s_plans[s_plan_tab[slot] - 1].key, k, sizeof *k) == 0) return (int) s_plan_tab[slot] - 1;
    if (s_nplans >= s_capplans) {
        int nc = s_capplans ? s_capplans * 2 : 32;
        C3dPlanSlot *np;
        if (nc > C3D_PLAN_MAX) nc = C3D_PLAN_MAX;
        if (s_nplans >= nc) return -1;
        np = (C3dPlanSlot *) realloc(s_plans, (size_t) nc * sizeof *np);
        if (!np) return -1;
        s_plans = np; s_capplans = nc;
    }
    s = &s_plans[s_nplans];
    memcpy(&s->key, k, sizeof *k);
    c3d_plan_build_now(m, k->fogm, &s->plan);
    s_plan_tab[slot] = (uint16_t) (s_nplans + 1);
    return s_nplans++;
}

/* The pool slot holding the plan for a draw of `m` (the canonical material) under the state published
 * for it, or -1. `pm` is the memo of the draw's source. */
static int c3d_plan_get(C3dPlanMemo *pm, const TGfxMaterial *m)
{
    C3dPlanKey k;
    int pi;
    memset(&k, 0, sizeof k);
    k.combine = m->key.combine; k.render = m->key.render; k.flags = m->key.flags;
    k.fogm = c3d_plan_fogm(m);
    k.cy2 = (uint8_t) (s_cycle_2cyc ? 1 : 0);
    k.dt = (uint8_t) (s_dp_test ? 1 : 0); k.du = (uint8_t) (s_dp_write ? 1 : 0);
    k.dc = (uint8_t) (s_dp_cmp ? 1 : 0);
    k.dsp = (uint8_t) (s_dp_srcprim ? 1 : 0); k.zm = (uint8_t) s_dp_zmode;
    if (k.fogm) {
        k.fog_rgb[0] = s_fog_rgba[0]; k.fog_rgb[1] = s_fog_rgba[1]; k.fog_rgb[2] = s_fog_rgba[2];
        k.fmul = (int16_t) s_fog_mul; k.foff = (int16_t) s_fog_off;
    }
    if (pm->gen == s_plan_gen && memcmp(&s_plans[pm->plan].key, &k, sizeof k) == 0) {
        pi = pm->plan;
    } else {
        pi = c3d_plan_intern(&k, m);
        if (pi < 0) return -1;
        pm->gen = s_plan_gen; pm->plan = (uint16_t) pi;
    }
    return pi;
}

/* One record per queued native draw: the pool slot of its plan, its own fog factor, the canonical
 * material and the light set it was staged with. Nothing is keyed or shared: the apply shadows GPU
 * state by value (c3d_mat_apply, c3d_native_upload), so equal records emit the same commands whether
 * or not they are one record. */
typedef struct {
    uint16_t     plan_i;      /* pool slot of the draw's plan */
    int16_t      fog_alpha;   /* the draw's factor for a fog-mode-2 plan (0..255), else -1 */
    TGfxMaterial mat;         /* canonical */
    C3dLitSet    lit;         /* written for a lit or texgen material */
} C3dNatMat;
#define C3D_NM_PLAN(e) (&s_plans[(e)->plan_i].plan)
/* The table grows geometrically to MAX_NAT_MATS_HARD; beyond that draws are rejected and counted
 * (s_nat_mat_rejects), never silently dropped. */
static C3dNatMat *s_nat_mats;
static int       s_nat_mat_count;
static int       s_nat_mat_cap;
static unsigned  s_nat_mat_rejects;
/* Per-frame ordinal of the staged draw (1-based) and the cap on the "NO PLAN" boot-log line; both
 * are cleared at the frame boundary so a debug line names this frame's draws. */
static int       s_frame_draw;
static int       s_noplan_log;
/* The near-plane leg (see tgfx_draw_mesh_mvp): draws dropped / counted, cleared per frame. */
static int       s_near_skip, s_near_strad;

/* The port's RENDER frame index (port/src/turok_gfx.c) — the index `turok.cfg capture_frame` and the
 * PC `TUROK_CAPTURE_FRAME` are both keyed to, so a per-frame instrument can name the captured frame. */
extern int turokGfxRenderFrame(void);

/* Called by gfx_citro3d.cpp beside `sNatDrawCount = 0`: the material records are per frame. */
/* Frame-scoped texture owner: staged draws adopt their textures under this token so a
 * texture named by a queued draw cannot be freed between staging and execution (the
 * owner flush runs at the end of native replay, before the queued cmds execute in
 * end_frame). The token is released by this reset (it runs in
 * end_frame, after this frame's cmds executed) and the release is only QUEUED; the refs drop at the
 * next owner flush, the end of the following frame's replay, whose staged draws have re-adopted
 * what they still use. */
static const char s_frame_tex_owner_token;
#define C3D_FRAME_TEX_OWNER ((const void *) &s_frame_tex_owner_token)
/* Advanced each time the frame owner is released. The ledger keeps one record per (owner, handle), so
 * once the frame owner holds a texture every further adopt until that release finds the record and
 * changes nothing: a texture stamped with the current value needs no ledger call. A texture slot is
 * zeroed when it is created, and 0 is never the current value. */
static uint32_t s_tex_hold = 1;

/* A queued draw names texture `h`: keep it resident and alive until the frame's cmds have executed.
 * Only a handle naming a live backend slot is held. */
static void c3d_tex_hold(TGfxTex h)
{
    int ti = (int) h - 1;
    C3dTex *t;
    if (ti < 0 || ti >= s_ntex || !s_textures[ti].used) return;
    t = &s_textures[ti];
    t->last_use = s_texpool_frame;      /* a texture a queued draw names is never evicted */
    if (t->held != s_tex_hold) {
        t->held = s_tex_hold;
        if (tgfx_owner_adopt_as(C3D_FRAME_TEX_OWNER, TGFX_RES_TEX, (uint32_t) h)) t->refs++;
    }
}

void tgfx_c3d_native_frame_reset(void)
{
    HWI_CNT(HWC_MATS, s_nat_mat_count);     /* INSTR: distinct materials this frame, read before the clear below */
    HWI_CNT(HWC_BEHIND, s_near_skip);       /* INSTR: meshes dropped wholly behind the eye */
    tgfx_owner_release(C3D_FRAME_TEX_OWNER);
    s_tex_hold++;
    c3d_texpool_frame();
    c3d_ret_reclaim();
    /* A draw refused by the record table or the plan pool (ceiling or heap) is
     * counted in s_nat_mat_rejects and otherwise leaves only a capped NO PLAN line.
     * Report every change in the rejection total at the frame boundary (the
     * boot log itself is debug-gated, so play builds stay silent). */
    { static unsigned s_rej_reported;
      if (s_nat_mat_rejects != s_rej_reported) {
          char lb[160];
          snprintf(lb, sizeof lb, "[tgfx3ds] natmat rejects=%u cap=%d live=%d",
                   s_nat_mat_rejects, s_nat_mat_cap, s_nat_mat_count);
          plat3dsBootLog(lb);
          s_rej_reported = s_nat_mat_rejects;
      } }
    s_nat_mat_count = 0;
    {   /* No record names a pool slot here, so this is where the pool may be emptied: when it has
         * outgrown C3D_PLAN_TRIM (fog fades mint keys every frame), and when a planner cfg lever
         * differs from the value the pooled plans were built under (levers are set when the cfg is
         * loaded at boot, never during a frame). */
        extern int g_cfg_nativefogpre, g_cfg_nativeshadeprev, g_cfg_nativeaprimshade, g_cfg_nativefogref,
                   g_cfg_natcull;
        const uint32_t cfg = (g_cfg_nativefogpre ? 1u : 0u) | (g_cfg_nativeshadeprev ? 2u : 0u)
                           | (g_cfg_nativeaprimshade ? 4u : 0u) | (g_cfg_nativefogref ? 8u : 0u)
                           | ((uint32_t) g_cfg_natcull << 4);
        if (cfg != s_plan_cfg || s_nplans > C3D_PLAN_TRIM) c3d_plan_pool_reset();
        s_plan_cfg = cfg;
    }
    s_near_skip = 0; s_near_strad = 0;
    s_frame_draw = 0; s_noplan_log = 0;
}

/* Grow the record table. Records are addressed by index, so a move is safe at any point of the frame.
 * Returns 0 (and counts the rejection) at the ceiling or when the heap refuses. */
static int c3d_nat_mats_grow(void)
{
    int nc = s_nat_mat_cap ? s_nat_mat_cap * 2 : MAX_NAT_MATS;
    C3dNatMat *nm;
    if (nc > MAX_NAT_MATS_HARD) nc = MAX_NAT_MATS_HARD;
    if (s_nat_mat_count >= nc) { s_nat_mat_rejects++; return 0; }
    nm = (C3dNatMat *) realloc(s_nat_mats, (size_t) nc * sizeof(C3dNatMat));
    if (!nm) { s_nat_mat_rejects++; return 0; }
    s_nat_mats = nm; s_nat_mat_cap = nc;
    { static int s_growlog; if (s_growlog++ < 8) { char lb[128];
        snprintf(lb, sizeof lb, "[tgfx3ds] natmat records grew to %d entries", nc);
        plat3dsBootLog(lb); } }
    return 1;
}

/* Build the material record of a queued native draw. Returns its 1-based index (0 = not stageable),
 * which is what the queued cmd carries. `v`/`n`/`mp` are the draw's expanded vertices and matrix: the
 * per-draw fog factor is a function of them. */
static int c3d_native_stage_mat(C3dPlanMemo *pm, const TGfxMaterial *m, const float *v, int n,
                                const float *mp)
{
    C3dNatMat *e;
    const C3dMatPlan *p;
    int i, pi;
    if (!m || m->key.combine >= TGFX_CC_COUNT) return 0;
    if (s_nat_mat_count >= s_nat_mat_cap && !c3d_nat_mats_grow()) return 0;
    e = &s_nat_mats[s_nat_mat_count];
    /* The canonical material: fields are copied one by one into a zeroed record. Producers build
     * TGfxMaterial on the stack and may leave tex1 and the padding after prim_lod unset; tex1 survives
     * only when TGFX_MF_TEX1 says the combiner samples TEXEL1, so stack residue never becomes an
     * owner-ledger handle or a unit-1 binding. */
    memset(&e->mat, 0, sizeof e->mat);
    e->mat.key = m->key;
    e->mat.tex = m->tex;
    e->mat.tex1 = (m->key.flags & TGFX_MF_TEX1) ? m->tex1 : TGFX_NULL;
    memcpy(e->mat.prim, m->prim, sizeof e->mat.prim);
    memcpy(e->mat.env, m->env, sizeof e->mat.env);
    e->mat.prim_lod = m->prim_lod;
    e->mat.tex_scale_s = m->tex_scale_s;
    e->mat.tex_scale_t = m->tex_scale_t;
    e->mat.tex_q_s = m->tex_q_s;
    e->mat.tex_q_t = m->tex_q_t;
    m = &e->mat;
    pi = c3d_plan_get(pm, m);
    if (pi < 0) { s_nat_mat_rejects++; return 0; }
    e->plan_i = (uint16_t) pi;
    p = &s_plans[pi].plan;
    /* The per-draw fog factor, only for the plan that needs it (fog mode 2). */
    e->fog_alpha = -1;
    if (p->fog == 2) e->fog_alpha = (int16_t) c3d_nat_fog_alpha(v, n, mp);
    /* The light set and the reflect-map axes published for this draw: they depend on its modelview,
     * so they are frozen here (see C3dLitSet). The apply reads them only under these two flags. */
    if (m->key.flags & (TGFX_MF_LIGHTING | TGFX_MF_TEXGEN)) {
        e->lit.n = s_light_n;
        e->lit.amb[0] = s_lit_amb[0]; e->lit.amb[1] = s_lit_amb[1]; e->lit.amb[2] = s_lit_amb[2];
        for (i = 0; i < 4; i++) {
            e->lit.dir[i][0] = s_lit_coeff[i][0]; e->lit.dir[i][1] = s_lit_coeff[i][1];
            e->lit.dir[i][2] = s_lit_coeff[i][2];
            e->lit.col[i][0] = s_lit_col[i][0];   e->lit.col[i][1] = s_lit_col[i][1];
            e->lit.col[i][2] = s_lit_col[i][2];
        }
        e->lit.lk_valid = s_lookat_valid;
        memcpy(e->lit.lk, s_lookat, sizeof e->lit.lk);
    }
    s_nat_mat_count++;
    /* Hold this draw's textures until the queued cmds have executed (see C3D_FRAME_TEX_OWNER): a
     * texture whose creating owner is evicted between staging and execution would otherwise be freed
     * and the draw would sample nothing. */
    if (m->tex > TGFX_NULL) c3d_tex_hold(m->tex);
    if ((m->key.flags & TGFX_MF_TEX1) && m->tex1 > TGFX_NULL) c3d_tex_hold(m->tex1);
    return s_nat_mat_count;
}

/* Apply a retained material and upload this draw's vertex uniforms. Called by replayRange at REPLAY
 * time with the frame's render target bound and this cmd's viewport already set — the same contract as
 * tgfx_c3d_apply_native_uv, which it generalises (that one is now the material-less probe path).
 * `tfm` is the eye transform of the pass being replayed (see tgfx_c3d_apply_native_uv / 3DS-5a). */
/* ★ 3DS-7c — "this replayed draw is 2-D". Set by the replay (gfx_citro3d.cpp) immediately before
 * `tgfx_c3d_apply_native_draw` for a cmd carrying TGFX3DS_NATF_2D, cleared right after. It exists
 * instead of a fourth parameter because the ONE thing it changes inside the material apply is the
 * half-texel centre bias lane, and threading a flag through the (probe-shared) signature for a single
 * `bs = bt = 0` would make every probe caller state a 2-D-ness it does not have. Reset to 0 at the end
 * of every apply, so a later 3-D draw can never inherit it. */
static int s_nd2d;
void tgfx_c3d_native_draw_2d(int on) { s_nd2d = on ? 1 : 0; }

/* Per-draw texture-bind dedup (the Forsaken draw-dedupe pattern, 0b5f1726 there):
 * consecutive native draws that bind the same unit-0 texture with the same
 * wrap/filter/LOD re-assert nothing - the GPU holds the binding, and the wrap/
 * filter values live on the shared texture object, which only the bind site in
 * tgfx_c3d_apply_native_draw writes. The replay drops this shadow wherever a
 * non-native draw may have bound unit 0 (tgfx_c3d_texbind_invalidate, called
 * from gfx_citro3d's replay at pass start and after every Fast3D draw).
 * Measured on the appliance temple scene: staging 358 -> 258 ms (same frame
 * #94 A/B); the saving is the skipped TexBind command traffic plus the
 * unconditional TexSetWrap/TexSetFilter writes this replaces. */
static const void *s_bind0_tex;
static int s_bind0_ws, s_bind0_wt, s_bind0_f, s_bind0_lvl;
void tgfx_c3d_texbind_invalidate(void) { s_bind0_tex = NULL; }

/* Explicit vertex-program ownership, shared by this backend and the replay in
 * gfx_citro3d.cpp. Until now every native apply called C3D_BindProgram
 * unconditionally. Citro3D avoids the shader-code reconfigure for a same-program
 * bind, but still reloads embedded float constants and re-dirties bool uniforms:
 * host measurement with the assembled shaders put a redundant bind at 98 -> 42
 * words, a 224-byte saving per repeated native draw per eye. The replay already
 * keeps the native program selected across consecutive draws; this owner makes
 * the native side obey the same rule. Compatibility selections made by the
 * replay must call the note function so the next native draw re-selects once. */
static int s_prog_native;
void tgfx_c3d_program_bind_native(void)
{
    if (!s_prog_native) {
        C3D_BindProgram(&s_nat_prog);
        s_prog_native = 1;
    }
}
void tgfx_c3d_program_note_compat(void) { s_prog_native = 0; }
int tgfx_c3d_program_is_native(void) { return s_prog_native; }

/* Make the next native draws re-send everything they read: material state, every uniform block and
 * the program. The stereo replay records the left eye's command list once and submits it again for
 * the right eye, so that list must not depend on GPU state written before it. The caller selects the
 * compatibility program next, which leaves a program switch pending whichever program draws first.
 * Returns 0 when the native program is not ready. */
int tgfx_c3d_native_list_begin(void)
{
    if (!s_nat_ready) return 0;
    tgfx_mat_invalidate();
    s_upl_valid = 0;
    C3D_BindProgram(&s_nat_prog);
    s_prog_native = 1;
    return 1;
}

int tgfx_c3d_apply_native_draw(int matIdx, const float *mp, const void *tfm)
{
    C3D_Mtx mvp, mono;
    float uvx[3][4], tgv[2][4], lights[9][4];
    const C3dNatMat *nm;
    const C3dMatPlan *pl;
    const void *gtex = NULL;
    float us = 1.0f, vs = 1.0f, bs = 0.0f, bt = 0.0f;
    float qs, qt, ss, st;
    int uv_quant = 0, texgen_en = 0, light_en = 0, fog_en = 0, ti;
    if (!s_nat_ready || !mp) return 0;
    if (matIdx <= 0 || matIdx > s_nat_mat_count) return 0;
    nm = &s_nat_mats[matIdx - 1];
    pl = C3D_NM_PLAN(nm);
    /* Explicit required-texture policy: a material that names a texture but has
     * no GPU image (permanent rejection, transient OOM, not yet hydrated) must
     * not be drawn against whatever texture happens to remain bound on unit 0.
     * Return 0 before touching GPU state and let the replay skip the draw -
     * the same missing-texture = no-show rule the Fast3D arm states. */
    if (nm->mat.tex > TGFX_NULL) {
        const void *needtex = NULL; float nus = 1.0f, nvs = 1.0f;
        if (!tgfx_c3d_tex_gpu(nm->mat.tex, &needtex, &nus, &nvs) || !needtex) {
            s_nd2d = 0;
            s_texpool_untex++;
            return 0;
        }
    }
    if (!tfm) { c3d_native_tf_mono(&mono); tfm = &mono; }
    /* TEV + blend/depth/cull/alpha from the material's own plan (3DS-2), with the folded constant. */
    c3d_mat_apply(pl, &nm->mat, nm->fog_alpha);
    ti = (int) nm->mat.tex - 1;
    if (nm->mat.tex > TGFX_NULL) tgfx_c3d_tex_gpu(nm->mat.tex, &gtex, &us, &vs);
    if (gtex) {
        /* Bind dedup: same texture + wrap + filter + LOD as the previous native draw means the
         * GPU already holds this binding and the shared texture object already carries these
         * params (only this site writes them) - skip the re-assert and the TexBind entirely. */
        GPU_TEXTURE_FILTER_PARAM fbind = (nm->mat.key.flags & TGFX_MF_TEX_POINT)
                                     ? (GPU_TEXTURE_FILTER_PARAM) GPU_NEAREST
                                     : (GPU_TEXTURE_FILTER_PARAM) GPU_LINEAR;
        int lvlbind = (ti >= 0 && ti < s_ntex && s_textures[ti].hasmips)
                      ? (pl->mip ? s_textures[ti].maxlevel : 0) : -1;
        int bind_stale = (gtex != s_bind0_tex || pl->wrap_s != s_bind0_ws
                          || pl->wrap_t != s_bind0_wt || (int) fbind != s_bind0_f
                          || lvlbind != s_bind0_lvl);
        if (bind_stale) {
        /* ★ 3DS-6 (iter 135) — THE PER-DRAW LOD RANGE (`TGFX_MF_NO_MIP` / `plan.mip`), asserted for the
         * same reason as the wrap pair below and in the same place: the `C3D_Tex` object is shared by
         * content hash across materials, so whichever sampler the LAST create or draw wrote is what this
         * draw would otherwise get. `maxLevel` is the ceiling of the mip pyramid this draw may sample:
         * the full chain when the reference samples mips here (`MM16RGBA` sections, plan.mip==1), level 0
         * when it does not — which is exactly `min_filters[mipmaps ? MIPMAP_LINEAR : 0]` on the GL arm.
         * A texture with no chain keeps `maxLevel == 0` from C3D_TexInit, so the two agree by construction
         * and this block is inert on a build without `nativemip`.
         * ★ BEFORE the bind, not after: `C3D_TexBind` copies the param word into the command list. */
        if (ti >= 0 && ti < s_ntex && s_textures[ti].hasmips) {
            C3dTex *ct = &s_textures[ti];
            ct->tex.maxLevel = (u8) (pl->mip ? ct->maxlevel : 0);
            if (pl->mip) C3D_TexSetFilterMipmap(&ct->tex, GPU_LINEAR);
        }
        /* ★ 3DS-6 (iter 130) — re-assert THIS draw's wrap BEFORE the bind, because the parameter lives on
         * the shared (content-hash keyed) texture object and the previous draw may have left its own
         * there. Unconditional rather than deduped, exactly like the Fast3D arm's replay re-assert
         * (gfx_citro3d.cpp:2775): the shadow would have to be keyed by (texture, wrapS, wrapT) and the
         * mutation is a couple of ALU ops on a word, so a shadow here buys nothing and can go stale. */
        C3D_TexSetWrap((C3D_Tex *) gtex, (GPU_TEXTURE_WRAP_PARAM) pl->wrap_s,
                                        (GPU_TEXTURE_WRAP_PARAM) pl->wrap_t);
        /* ★ 3DS-6 (iter 181) — THE PER-DRAW SAMPLER FILTER (`nativepoint 1`). Same site and same reason
         * as the wrap pair directly above and the LOD ceiling above it: the filter is a property of the
         * shared `C3D_Tex`, so the material's `TGFX_MF_TEX_POINT` cannot live at create time — whichever
         * draw wrote it last would own it. The reference resolves the bit per draw from `other_mode_h`
         * and re-applies it before its own bind (gfx_citro3d.cpp:1809-1814).
         * ★ ARMED ⇒ ASSERTED FOR BOTH STATES: skipping the LINEAR case would leave a point draw's
         * GPU_NEAREST on the texture for the next linear draw — the same shared-object trap the wrap
         * comment names.
         * ★ The flag-driven assert is now UNCONDITIONAL (it was gated on the `nativepoint` cfg
         * lever): both reference arms resolve this bit per draw with no off switch — GL from the
         * material flag at bind (tgfx_gl.c, `TGFX_MF_TEX_POINT` => NEAREST), the GBI Citro3D arm
         * from `other_mode_h` before its bind (gfx_citro3d.cpp:2700) — so a native build that
         * sampled a point material LINEARLY by default could never match either on the HUD/font
         * draws that carry the flag. The lever global is left in config for the boot-log record;
         * it no longer gates the assert. */
        {
            GPU_TEXTURE_FILTER_PARAM f = (nm->mat.key.flags & TGFX_MF_TEX_POINT)
                                         ? (GPU_TEXTURE_FILTER_PARAM) GPU_NEAREST
                                         : (GPU_TEXTURE_FILTER_PARAM) GPU_LINEAR;
            C3D_TexSetFilter((C3D_Tex *) gtex, f, f);
        }
        C3D_TexBind(0, (C3D_Tex *) gtex);
        s_bind0_tex = gtex; s_bind0_ws = pl->wrap_s; s_bind0_wt = pl->wrap_t;
        s_bind0_f = (int) fbind; s_bind0_lvl = lvlbind;
        }
    }
    /* ★ 3DS-7c — UNIT 1, the second TILE. Until now this backend bound unit 0 only, so a material that
     * named `TEXEL1` had to be mapped onto unit 0 (see the `c3d_plan_stage` note at :1349) — correct for
     * the world, whose `G_CC_TRILERP` names a tile it does not have, and WRONG for the one seam that
     * genuinely uses two tiles: the HUD's two-unit glyph combiner (`G_CC_MULTIBIT_ALPHA`, staged by
     * onscrn.c as `TGFX_CC_MULTIBIT_ALPHA_PASS2` + `TGFX_MF_TEX1`). S10 becomes native on this backend in
     * this change, so the bind lands with it — the vertex stage already writes `outtc1` (same uv, exactly
     * as the RDP drives both tiles from one s/t) and `c3d_plan_stage` already resolves a `C3D_S_TEX1`
     * selector to `GPU_TEXTURE1`, so the missing half was this one register write. The per-draw wrap
     * re-assert is unconditional for the same reason as unit 0's: the parameters live on a texture object
     * shared by content hash. A material without `TEX1` leaves unit 1 alone — its plan never reads
     * `GPU_TEXTURE1`, so a stale binding there cannot substitute a texture. */
    if ((nm->mat.key.flags & TGFX_MF_TEX1) && nm->mat.tex1 > TGFX_NULL) {
        const void *gtex1 = NULL;
        float us1 = 1.0f, vs1 = 1.0f;
        tgfx_c3d_tex_gpu(nm->mat.tex1, &gtex1, &us1, &vs1);
        if (gtex1) {
            C3D_TexSetWrap((C3D_Tex *) gtex1, (GPU_TEXTURE_WRAP_PARAM) pl->wrap_s,
                                        (GPU_TEXTURE_WRAP_PARAM) pl->wrap_t);
            /* Same per-draw point/linear assert as unit 0 (the GBI arm asserts filt1 too). */
            {
                GPU_TEXTURE_FILTER_PARAM f = (nm->mat.key.flags & TGFX_MF_TEX_POINT)
                                             ? (GPU_TEXTURE_FILTER_PARAM) GPU_NEAREST
                                             : (GPU_TEXTURE_FILTER_PARAM) GPU_LINEAR;
                C3D_TexSetFilter((C3D_Tex *) gtex1, f, f);
            }
            C3D_TexBind(1, (C3D_Tex *) gtex1);
        }
    }
    memset(uvx, 0, sizeof uvx); memset(tgv, 0, sizeof tgv); memset(lights, 0, sizeof lights);
    /* ---- 3DS-3d: the UV path, transcribed from tgfx_gl.c:1362-1395 so the two arms are ONE function ----
     * scale  = the material's u_texScale (multU/multV folded with the tile SHIFT) x the padded-dimension
     *          correction (us/vs = w/pw, h/ph), exactly as the 3DS-4 probe does it;
     * bias   = the half-TEXEL centre offset the interpreter adds before dividing by the texture size
     *          (gfx_pc.cpp:2072-2079). In padded-normalised texture space 0.5/w x (w/pw) == 0.5/pw, so the
     *          bias lane is 0.5/pw directly and needs no second correction.
     * quant  = Fast3D's integer-texel truncation: floor(s * q) * (tex_scale/q). q == 0 on either axis
     *          means "no quantizer" (the GL arm requires BOTH, so this arm must too). */
    uvx[0][0] = nm->mat.tex_scale_s * us;
    uvx[0][1] = nm->mat.tex_scale_t * vs;
    if (gtex && ti >= 0 && ti < s_ntex) {
        if (s_textures[ti].pw > 0) bs = 0.5f / (float) s_textures[ti].pw;
        if (s_textures[ti].ph > 0) bt = 0.5f / (float) s_textures[ti].ph;
        /* ★ 3DS-6 (iter 167) — THE HALF-TEXEL CENTRE CONVENTION, as a measured lever rather than an
         * assumption. The two backends apply the SAME convention at DIFFERENT points in the pipeline
         * (here: an f32 uniform added to an `s16` 10.5-fixed attribute; on GL: a uniform feeding a float
         * fetch), so a systematic half-texel difference is possible and is invisible to every instrument
         * spent so far (findings/3ds6-the-untouched-band-population-is-scatter-not-a-filter.md §7 — the
         * remaining residual is a mean-preserving per-pixel scatter that SCALES WITH MAGNIFICATION, which
         * is the signature of two samplers reading the same texture at slightly different texel
         * POSITIONS). Value is TENTHS of a texel, added to both bias lanes; the unit is
         * `tenths/10 * (1/pw)` because in this padded-normalised space one texel IS `1/pw`.
         * ★ GATED on != 0 so the shipped arm is byte-identical: no arm that does not ask for this can
         * move a bit (a literal `+= 0.0f` would still be exact in f32, but the guard makes that true by
         * construction instead of by argument). */
        {   extern int g_cfg_nativeuvbias;
            if (g_cfg_nativeuvbias != 0) {
                float dt = (float) g_cfg_nativeuvbias * 0.1f;   /* texels, tenths */
                bs += dt / (float) s_textures[ti].pw;
                bt += dt / (float) s_textures[ti].ph;
            } }
    }
    /* ★ 3DS-7c — the 2-D (texrect twin) convention: NO half-texel centre bias. The interpreter builds a
     * texrect's four verts straight from the U10.2 coordinates and samples the texel corner
     * (gfx_pc.cpp gfx_dp_texture_rectangle; the GL arm zeroes its uvBias for the same draw class at
     * tgfx_gl.c:2785). A 3-D draw keeps the bias — its texcoords are continuous and the half-texel
     * centre is what the reference's `+0.5f` corner->centre correction produces there. */
    if (s_nd2d) { bs = 0.0f; bt = 0.0f; }
    uvx[0][2] = bs;
    uvx[0][3] = bt;
    qs = nm->mat.tex_q_s; qt = nm->mat.tex_q_t;
    if (qs != 0.0f && qt != 0.0f) {
        uv_quant = 1;
        ss = (nm->mat.tex_scale_s / qs) * us;      /* == 1/(32*width) in image space, then padded */
        st = (nm->mat.tex_scale_t / qt) * vs;
        uvx[1][0] = qs; uvx[1][1] = qt;
        uvx[1][2] = ss; uvx[1][3] = st;
    }
    /* ---- TEXGEN: the interpreter's live lookat axes + the material's reflect-map affine ----
     * GL: `(dot(n,axis)/127 + 1) * 0.25 * texScale * 65536 + bias`, and the 65536 is load-bearing (the
     * reflect path has no `>>16` in the interpreter — tgfx_gl.c:349-368). The PICA shader takes Ks/Kt and
     * the intercept as uvx[2].xyz/w, so K already carries the 0.25/65536/scale product and the padded
     * correction, and the intercept is the same half-texel bias as the ordinary path. */
    if ((nm->mat.key.flags & TGFX_MF_TEXGEN) && nm->lit.lk_valid) {
        texgen_en = 1;
        uvx[2][0] = 0.25f * nm->mat.tex_scale_s * 65536.0f * us;
        uvx[2][1] = 0.25f * nm->mat.tex_scale_t * 65536.0f * vs;
        uvx[2][2] = bs;
        uvx[2][3] = bt;
        tgv[0][0] = nm->lit.lk[0][0]; tgv[0][1] = nm->lit.lk[0][1]; tgv[0][2] = nm->lit.lk[0][2];
        tgv[1][0] = nm->lit.lk[1][0]; tgv[1][1] = nm->lit.lk[1][1]; tgv[1][2] = nm->lit.lk[1][2];
    }
    /* ---- LIGHTS: ambient (index 0), then 4 direction/colour pairs, in the shader's 0..255 units ----
     * ★★★ 3DS-6 (iter 156): read from the draw's FROZEN set (`nm->lit`), never the live globals — those
     * hold the last marker's modelview-transformed directions by replay time (see C3dLitSet). */
    if ((nm->mat.key.flags & TGFX_MF_LIGHTING) && nm->lit.n > 1) {
        int i, ndir = nm->lit.n - 1;
        if (ndir > 4) ndir = 4;              /* the program has registers for 4 lights */
        light_en = 1;
        lights[0][0] = nm->lit.amb[0]; lights[0][1] = nm->lit.amb[1]; lights[0][2] = nm->lit.amb[2];
        for (i = 0; i < ndir; i++) {
            lights[1 + i][0] = nm->lit.dir[i][0];
            lights[1 + i][1] = nm->lit.dir[i][1];
            lights[1 + i][2] = nm->lit.dir[i][2];
            lights[5 + i][0] = nm->lit.col[i][0];
            lights[5 + i][1] = nm->lit.col[i][1];
            lights[5 + i][2] = nm->lit.col[i][2];
        }
    }
    /* ---- FOG: the factor the plan chose, with the fm/fo + colour FROZEN with the plan ----
     * mode 1 -> the shader writes the factor into the shade alpha (PRIMARY.a), so fog_en = 1;
     * mode 2 -> the factor is the stage constant's alpha (see c3d_nat_fog_alpha), so the shader must leave
     *           the vertex's own alpha alone (fog_en = 0) or the TEV would read a per-vertex factor from a
     *           channel that material is using for coverage. */
    if (pl->fog == 1) fog_en = 1;
    c3d_native_mvp(&mvp, mp, (const C3D_Mtx *) tfm);
    tgfx_c3d_program_bind_native();
    c3d_native_upload(&mvp, (const float (*)[4]) uvx, (const float (*)[4]) tgv,
                      (const float (*)[4]) lights, pl->fog_mul, pl->fog_off,
                      uv_quant, texgen_en, light_en, fog_en, !s_nd2d);
    s_nd2d = 0;   /* 3DS-7c: the flag is per DRAW — never let the next replayed draw inherit it */
    return 1;
}

/* 3DS-3c record path: expand a retained mesh into the shared streaming-VBO layout and QUEUE it with its
 * material. The mesh keeps the game's own 16-bit index list (3DS-3 drew it with DrawElements), but the
 * queued path is DrawArrays over sVbo — one layout, one global AttrInfo — so the de-indexing happens
 * here, into a CPU scratch that the backend copies from. Measured cost is reported by the boot line
 * below rather than assumed: it is proportional to the section's triangle count, once per draw per frame. */
static float *s_exp;
static int    s_exp_cap;
static int    s_exp_bad;

void tgfx_draw_mesh_mvp(TGfxMesh m, const TGfxMaterial *mat, const float *mp)
{
    int idx = (int)m - 1, mi, ni, k;
    int didx;
    const C3dMesh *me;
    if (!mp || !s_nat_ready) return;
    didx = ++s_frame_draw;   /* iter 157: this draw's ordinal within the frame (0 resets it) */
    if (idx < 0 || idx >= s_nmesh || !s_meshes[idx].used) {
        /* TEMP 3DS-6 diagnostic: a staged draw whose handle is no longer live is exactly the
         * "marker replaced the display list, then nothing drew" failure. Log a few, with the
         * slot state, so the reason is observed instead of inferred. */
        static int s_bad;
        extern int g_cfg_debug;
        if (g_cfg_debug && s_bad < 8) {
            char line[160];
            snprintf(line, sizeof line,
                     "[tgfx3ds] native draw INVALID mesh=%d idx=%d nmesh=%d used=%d",
                     (int)m, idx, s_nmesh,
                     (idx >= 0 && idx < s_nmesh) ? s_meshes[idx].used : -1);
            plat3dsBootLog(line);
            s_bad++;
        }
        return;
    }
    me = &s_meshes[idx];
    ni = me->ni;
    if (ni <= 0 || !me->idx || !me->verts) return;
    /* ★ 3DS-6 (iter 137) — THE NEAR-PLANE LEG THE OTHER NATIVE ARM ALREADY CONSUMES.
     * tgfx_gl's native draw classifies the mesh against the interpreter's eye plane and DROPS
     * `TGFX_NEAR_BEHIND` outright (tgfx_gl.c:2479-2483); this backend stored the same per-mesh AABB
     * "for the near-plane straddle test" (C3dMesh.mn/mx) and never called it, so a section wholly
     * behind the eye was expanded and submitted every frame. The measured size of that class is not
     * a corner case: `findings/pd-revision-3-native-near-clip.md` §census has warp 6000 at
     * **35/126 draws fully behind** (and 12/126 straddling), warp 2000 at 0 behind / 1 straddle.
     *
     * BEHIND is EXACT, not conservative: every one of the 8 AABB corners fails z + w*(1+GB) >= 0, and
     * the predicate is linear over the convex hull, so every triangle inside it is entirely outside
     * the near plane and cannot produce a visible fragment. Dropping it is therefore a pure draw cut,
     * and it is the same predicate (tgfx_mesh_near_state -> tgfx_clip_near_tri, tgfx_common.c) the GL
     * arm takes — one implementation, two consumers.
     *
     * STRADDLE is only COUNTED here. Cutting those triangles on the CPU needs clip-space vertices
     * with interpolated uv/colour (the GL arm's ClipVtx path), which is a different attribute layout
     * from this program's object-space s16 + per-draw mvp, so that leg stays handed over rather than
     * half-implemented; the count makes "this scene has straddlers" a logged fact for the next reader.
     * No behaviour changes on the shipped configuration unless a mesh really is wholly behind. */
    switch (tgfx_mesh_near_state(m, mp)) {
        case TGFX_NEAR_BEHIND:   s_near_skip++;  return;
        case TGFX_NEAR_STRADDLE: s_near_strad++; break;
        default: break;
    }
    /* The expansion is a pure function of the mesh (object-space raw values; the vertex shader does
     * transform/lighting/fog per draw), so a static mesh keeps it resident in the linear heap and is
     * drawn from there. Invalidation happens at the only points the source can change:
     * tgfx_mesh_update_verts (morph destinations rewrite the retained verts through that API),
     * tgfx_mesh_release, and slot reuse (create memsets the record). A mesh without a resident span
     * is expanded into the shared scratch below, which produces the same bytes for this draw. */
    const float *exp = me->exp;
    if (!exp && !me->noretain) {
        C3dMesh *mw = (C3dMesh *) me;
        float *ne = c3d_exp_alloc_lin(mw, ni);
        if (ne) {
            c3d_expand(ne, me, ni);
            GSPGPU_FlushDataCache(ne, (size_t) ni * 40);
            mw->exp = ne; exp = ne;
        }
    }
    if (exp) ((C3dMesh *) me)->exp_use = s_texpool_frame;
    if (!exp) {
        if (ni > s_exp_cap) {
            float *ne = (float *) realloc(s_exp, (size_t) ni * 10 * sizeof(float));
            if (!ne) { if (!s_exp_bad++) plat3dsBootLog("[tgfx3ds] native mesh: expansion alloc FAILED"); return; }
            s_exp = ne; s_exp_cap = ni;
        }
        for (k = 0; k < ni; k++) {
            const TGfxVtxN64 *v = &me->verts[me->idx[k]];
            float *d = &s_exp[k * 10];
            d[0] = (float) v->x; d[1] = (float) v->y; d[2] = (float) v->z; d[3] = 1.0f;
            d[4] = (float) v->s; d[5] = (float) v->t;
            d[6] = (float) v->cn.rgba[0]; d[7] = (float) v->cn.rgba[1];
            d[8] = (float) v->cn.rgba[2]; d[9] = (float) v->cn.rgba[3];
        }
        exp = s_exp;
    }
    /* 3DS-3d: the plan is staged AFTER the expansion because the per-draw fog factor (plan mode 2) is a
     * function of this draw's own vertices and mp — the material alone cannot produce it. */
    { static int s_mplog; extern int g_cfg_debug;
      if (g_cfg_debug && s_mplog < 3) {
          char lb[256];
          snprintf(lb, sizeof(lb),
                   "[tgfx3ds] native mp[%d]: %.3f %.3f %.3f %.3f | %.3f %.3f %.3f %.3f | %.3f %.3f %.3f %.3f | %.3f %.3f %.3f %.3f",
                   s_mplog, mp[0],mp[1],mp[2],mp[3], mp[4],mp[5],mp[6],mp[7],
                   mp[8],mp[9],mp[10],mp[11], mp[12],mp[13],mp[14],mp[15]);
          plat3dsBootLog(lb); s_mplog++;
      } }
    { HWF_BEGIN(_hw_m)
      mi = c3d_native_stage_mat(&((C3dMesh *) me)->pm, mat, exp, ni, mp);
      HWF_END(HWB_MAT, _hw_m); }
    if (!mi) {
        extern int g_cfg_debug;
        if (g_cfg_debug && s_noplan_log < 8) {
            char line[160];
            snprintf(line, sizeof line,
                     "[tgfx3ds] native draw NO PLAN d=%d f=%d combine=%u matcount=%d",
                     didx, turokGfxRenderFrame(), (unsigned) mat->key.combine, s_nat_mat_count);
            plat3dsBootLog(line);
            s_noplan_log++;
        }
        return;
    }
    /* ★★★ 3DS-6 (iter 132) — THE CLIP RECT IS THE GAME'S, NOT THE FULL PANEL.
     * This queued `0,0,0,0` (= applyViewport's full-panel default) while every Fast3D cmd in the same
     * replay pass carried the RDP viewport/scissor — the last named per-draw divergence left in the 3DS-6
     * residual, and its shape (interior exact, border bands 10-20) is what a wrong clip rect looks like.
     * The seam to fix it already existed on BOTH arms and was fed by the game (`camera.c:1160-1166`, S4:
     * `tgfx_set_viewport`/`tgfx_set_scissor` with the interpreter's OWN N64->backend conversion,
     * `gfx_pc.cpp:2524` `turok_gfx_viewport_rect`); `tgfx_gl.c:2540-2542` consumes it at draw time, and
     * `tgfx_c3d.c` stored it and consumed nothing. Now it consumes it, identically — and the 3DS A/B mask
     * has to carry `s4` for the game to publish it at all (a mask without S4 leaves these at zero, which
     * falls back to the previous full-panel behaviour, so the arm cannot change silently). */
    {
        int vpx = s_vp[0], vpy = s_vp[1], vpw = s_vp[2], vph = s_vp[3];
        const int *sc = (s_sc[2] > 0 && s_sc[3] > 0) ? s_sc : NULL;
        if (vpw <= 0 || vph <= 0) { vpx = vpy = vpw = vph = 0; }   /* un-fed mask ⇒ the old default */
        { extern int g_cfg_debug; static int s_vplog;
          if (g_cfg_debug && s_vplog < 1) {
              char lb[160];
              snprintf(lb, sizeof lb, "[tgfx3ds] natvp vp=%d,%d,%d,%d sc=%s%d,%d,%d,%d (S4)",
                       vpx, vpy, vpw, vph, sc ? "" : "none ",
                       sc ? s_sc[0] : 0, sc ? s_sc[1] : 0, sc ? s_sc[2] : 0, sc ? s_sc[3] : 0);
              plat3dsBootLog(lb); s_vplog++;
          } }
        int queued;
        if (me->exp_raw && exp == me->exp) {
            queued = gfx_citro3d_native_queue_retained(me->exp_first, ni, mp, 0xFFFFFFFFu, TGFX3DS_NATF_WORLD, NULL, 1.0f, 1.0f,
                                                       vpx, vpy, vpw, vph, sc, mi);
        } else {
            queued = gfx_citro3d_native_queue(exp, ni, mp, 0xFFFFFFFFu, TGFX3DS_NATF_WORLD, NULL, 1.0f, 1.0f,
                                              vpx, vpy, vpw, vph, sc, mi);
        }
        if (!queued) {
            if (!s_exp_bad++) plat3dsBootLog("[tgfx3ds] native mesh: QUEUE REJECTED (cmd/vbo budget)");
        } else {
            static int s_ok;
            extern int g_cfg_debug;
            if (g_cfg_debug && s_ok < 8) {
                char line[160];
                snprintf(line, sizeof line,
                         "[tgfx3ds] native draw QUEUED mesh=%d nv=%d ni=%d mat=%d",
                         (int) m, me->nv, ni, mi);
                plat3dsBootLog(line);
                s_ok++;
            }
        }
    }
}

/* ==================== 3DS-3 DEVICE PROBE ====================
 *
 * A draw that can FAIL. Everything the world draw needs is exercised here — the native PICA program,
 * the s16/ubyte attribute layout, a retained BufInfo over the real TGfxVtxN64 stride, the MVP compose
 * (panel rotation + PICA depth remap, fed the SAME MP_matrix the interpreter hands the world), a TEV
 * REPLACE stage and the index buffer — but with fixed inputs and a known on-screen result, so
 * "the native draw works" becomes an observation instead of an assumption. It is drawn at the very END
 * of the frame (gfx_citro3d.cpp, before C3D_FrameEnd), i.e. after every replayed Fast3D command, and it
 * restores the shared AttrInfo/BufInfo/… it borrowed.
 *
 * Armed only by `turok.cfg nativedrawprobe 1`, so a normal frame is byte-identical.
 *
 * Screen placement is derived, not tuned: with mp = identity the compose leaves out.x = y_obj and
 * out.y = -x_obj, so a triangle written at x=-0.7..-0.3, y=+0.2..+0.6 lands at NDC x=+0.2..+0.6,
 * y=+0.3..+0.7 — the upper right quadrant, well clear of the HUD corner the game draws. */
extern int g_cfg_nativedrawprobe;   /* turok.cfg `nativedrawprobe`: 0 off, 1 flat 3DS-3 probe, 2 textured 3DS-4 probe */
/* ★ 3DS-6 probe mode 5 (defined in gfx_citro3d.cpp): re-submit EVERY world native draw of this frame with a
 * flat REPLACE fill, reusing each draw's own vertices + mp + viewport. Splits "the material plan erases the
 * world" from "the geometry/queue never reached the GPU" in one capture: if the world's own silhouettes fill
 * the panel in flat green, the transform + vertex stream are good and the plan is the surface; if the panel
 * stays backdrop, the vertices are the surface. Returns the number of draws requeued. */
extern int gfx_citro3d_native_requeue_world(uint32_t abgr);
extern int gfx_citro3d_native_requeue_world_plan(uint32_t abgr, uint32_t extra);

/* ★ THE QUEUED ENTRY POINT (gfx_citro3d.cpp). Appends `nverts` vertices to the backend's streaming VBO
 * in its own 10-float layout (pos4 + uv2 + rgba4) and records a DrawCmd that `replayRange` executes in
 * STREAM ORDER. The vertices in a native range carry RAW object-space attribute values — s16 position,
 * s16 10.5 texcoord, u8 colour as 0..255 floats — because THIS program, unlike Fast3D's, applies mvp /
 * inv255 / uvx itself. `mp` is the interpreter's MP_matrix; the object->PICA-clip compose is applied at
 * replay time (c3d_native_mvp), so the transform contract keeps one definition. */

/* Bind the native program + upload this draw's vertex uniforms. Called by `replayRange` at REPLAY time,
 * i.e. with the frame's render target bound and the cmd's viewport already set — which is the whole point
 * of 3DS-3b: the draw happens where the frame's ordering puts it, not where the record call happens.
 *
 * ★ It touches NOTHING global: no C3D_SetAttrInfo / C3D_SetBufInfo. The queued vertices were written for
 * the single global attribute layout `gfx_citro3d_init` installs once, so the mid-frame state-block swap
 * that 3DS-3a suspected (vault citro3d-bufinfo-edits-after-the-first-draw-are-never-sent) is gone from
 * the path entirely. TEV/blend/depth stay whatever the replay pass set — 3DS-3c will record the material
 * plan per cmd; the probe path sets its own flat fill before calling this.
 *
 * ★ 3DS-5(a): `tfm` is the eye transform the REPLAY PASS is currently using for 3D draws — literally the
 * `tf` argument replayRange received, the same matrix uploaded to the Fast3D arm's `sUniTransform`. It is
 * re-read here, in the same pass, so a native cmd and a Fast3D cmd in one eye cannot disagree about the
 * panel rotation, the stereo shear or the warp zoom. NULL = mono (the non-replay callers). */
void tgfx_c3d_apply_native_uv(const float *mp, float us, float vs, const void *tfm)
{
    C3D_Mtx mvp, mono;
    float uvx[3][4], tgv[2][4], lights[9][4];
    if (!s_nat_ready || !mp) return;
    if (!tfm) { c3d_native_tf_mono(&mono); tfm = &mono; }
    memset(uvx, 0, sizeof uvx); memset(tgv, 0, sizeof tgv); memset(lights, 0, sizeof lights);
    /* 3DS-4: the uv scale is per DRAW (it carries the texture's padded-dimension correction, us/vs =
     * w/pw, h/ph), so it can no longer be the identity constant. A draw whose material names no
     * TEXEL0 still passes 1,1 and never reads these lanes. */
    uvx[0][0] = us; uvx[0][1] = vs;
    c3d_native_mvp(&mvp, mp, (const C3D_Mtx *) tfm);
    tgfx_c3d_program_bind_native();
    c3d_native_upload(&mvp, (const float (*)[4]) uvx, (const float (*)[4]) tgv,
                      (const float (*)[4]) lights, 0.0f, 0.0f, 0, 0, 0, 0, 1);
}

/* ==================== 3DS-5(a): STEREO / REPLAY SELFTEST ====================
 *
 * Pure CPU (no GPU, no draw), run at tgfx_init on device AND in the emulator — like the 3DS-2 and 3DS-4
 * selftests, and for the same reason: it is the only part of the stereo arm the emulator can reach.
 * `gfx_3ds.c:200` arms the right eye only when the 3D slider reports > 0, and Mandarine reports garbage
 * which the port clamps to 0 (measured, not assumed) — so NO emulator run can ever show the stereo arm,
 * no matter which cfg key is set. What remains verifiable off-hardware is the arithmetic, and that is
 * exactly what a per-eye draw gets wrong.
 *
 *  A. MONO IS THE Fast3D TRANSFORM. out == tf(0) * c, explicitly out.z == c.z and out.w == c.w. The
 *     re-derived matrix this replaced got exactly this wrong: it applied the `(z - w)/2` PICA remap a
 *     second time (gfx_pc.cpp:2138 already did it) — invisible to date only because both device probes
 *     ran with the depth test OFF.
 *  B. THE SHEAR IS THE Fast3D SHEAR. Adding buildTransform's two clip-space shear terms to row 1 must move
 *     out.y by exactly `sz*c.z + sw*c.w` (the definition of the shear) and must leave x, z, w alone.
 *  C. EYE ANTISYMMETRY. Negating the shear terms negates the y delta exactly, i.e. the two eyes differ by
 *     the parallax term and nothing else. This is the property that makes a QUEUED native draw
 *     replay-safe: the cmd stores raw object-space vertices + `mp`, so re-entering it for the second eye
 *     with that eye's tf yields the other eye. Baking the MVP at record time would freeze one eye's
 *     parallax into both.
 *
 * One boot line, raw numbers, pass/fail per assertion — a probe that can fail is the whole point. */
static void c3d_fvec_apply(const C3D_Mtx *m, const float *v, float *out)
{
    int i;
    for (i = 0; i < 4; i++)
        out[i] = m->r[i].x * v[0] + m->r[i].y * v[1] + m->r[i].z * v[2] + m->r[i].w * v[3];
}

void tgfx_c3d_stereo_selftest(void)
{
    /* Column-major `mp` (the interpreter's layout) times an off-centre test vertex: every row's
     * contribution is non-zero, c.z stays inside [-c.w, +c.w] like a real in-frustum vertex, and c.w
     * differs from c.z so a row-2/row-3 mix-up cannot pass by symmetry. */
    static const float mp[16] = { 0.90f, 0.00f, 0.00f, 0.00f,
                                  0.00f, 1.20f, 0.00f, 0.00f,
                                  0.00f, 0.00f, 1.05f, 0.10f,
                                  0.00f, 0.00f, -1.00f, 3.00f };
    const float v[4] = { 0.40f, -0.75f, 2.00f, 1.00f };
    const float sz = 0.075f, sw = 0.004f;   /* magnitudes in buildTransform's own units */
    C3D_Mtx tm, ts, tl, mm, ms, ml;
    float c[4], om[4], os[4], ol[4];
    float dA, dB, dC, want;
    int i;

    c3d_native_tf_mono(&tm);
    ts = tm; ts.r[1].z += sz; ts.r[1].w += sw;   /* this eye */
    tl = tm; tl.r[1].z -= sz; tl.r[1].w -= sw;   /* the other eye */
    c3d_native_mvp(&mm, mp, &tm);
    c3d_native_mvp(&ms, mp, &ts);
    c3d_native_mvp(&ml, mp, &tl);
    /* c = mp * v, computed here independently of both transforms. */
    for (i = 0; i < 4; i++) c[i] = mp[0 * 4 + i] * v[0] + mp[1 * 4 + i] * v[1]
                                 + mp[2 * 4 + i] * v[2] + mp[3 * 4 + i] * v[3];
    c3d_fvec_apply(&mm, v, om);
    c3d_fvec_apply(&ms, v, os);
    c3d_fvec_apply(&ml, v, ol);

    /* A — mono: rotation on x/y, the PICA depth remap on z, pass-through on w. The remap is asserted
     * here (3DS-6): the native arm applies `mp` to raw mesh vertices in the shader, so it never sees
     * gfx_pc's CPU-side `z = (z_orig - w)/2`, and without it PICA's [-w, 0] depth clip removes the world. */
    const float czp = 0.5f * (c[2] - c[3]);   /* the interpreter's clip z, in PICA range */
    dA = fabsf(os[0] - om[0]) + fabsf(os[2] - om[2]) + fabsf(os[3] - om[3]);
    dA += fabsf(om[0] - c[1]) + fabsf(om[1] + c[0]) + fabsf(om[2] - czp) + fabsf(om[3] - c[3]);
    /* B — the shear moves out.y by sz*c.z + sw*c.w read from the REMAPPED z (the same lane Fast3D's
     * own shader multiplies), and only out.y. */
    want = sz * czp + sw * c[3];
    dB = fabsf((os[1] - om[1]) - want) + fabsf(os[0] - om[0]) + fabsf(os[2] - om[2])
       + fabsf(os[3] - om[3]);
    /* C — the other eye is the exact mirror of that delta. */
    dC = fabsf((ol[1] - om[1]) + (os[1] - om[1]));
    {
        char line[224];
        const float tol = 1e-4f;
        snprintf(line, sizeof line,
                 "[tgfx3ds] stereo selftest (3DS-5a): mono=%.1e shear dy=%.6f want=%.6f mouth=%.1e "
                 "asym=%.1e -> %s",
                 (double) dA, (double) (os[1] - om[1]), (double) want, (double) dB, (double) dC,
                 (dA <= tol && dB <= tol && dC <= tol) ? "PASS" : "FAIL");
        plat3dsBootLog(line);
    }
}

/* ==================== 3DS-3 DEVICE PROBE — now a QUEUED draw ====================
 *
 * A draw that can FAIL. Everything the world draw needs is exercised — the native PICA program, the
 * attribute layout, the object->PICA-clip compose (fed the SAME identity MP_matrix the world gets), a TEV
 * REPLACE stage, and the vertex stream — but with fixed inputs and a known on-screen result, so "the
 * native draw works" is an observation instead of an assumption.
 *
 * ★ 3DS-3a drew this DIRECTLY from finish_render() and again between the top replay and the bottom pass:
 * the first landed on the BOTTOM screen (65,536 fragments of the tag colour), the second measured ZERO
 * fragments. Two differences were left standing — the render target / frame position, and the mid-frame
 * swap of citro3d's global AttrInfo/BufInfo. 3DS-3b removes BOTH: the probe is RECORDED (end_frame's
 * head, sCmdCount final) so replayRange draws it in stream order against the single global attribute
 * state. What this run therefore separates is exactly the remaining variable: does a native draw executed
 * IN the replay stream land on the top screen?
 *
 * ★ PLACEMENT IS DERIVED AND MEASURED (iter 115), NOT TUNED. With mp = identity the compose leaves
 * out.x = y_obj, out.y = -x_obj, and the viewport remap then applies the 270 degree panel rotation, so the
 * DISPLAY mapping is display_x = 0.5 - 0.5*out.y (+out.y -> LEFT) and display_y = 0.5 - 0.5*out.x
 * (+out.x -> UP). Measured in Mandarine: the quadrant below covers exactly 27,264 px = one quarter of the
 * 427x256 window, lower-left; the triangle 2,181 px, upper-right.
 * ★ A QUADRANT, not a half-screen band: a band is symmetric about one axis and so cannot test the panel
 * ROTATION's direction or the second axis. 3DS-3a's band was derived in GL clip terms only and appeared on the
 * LEFT half, not the top — a derivation that stops at clip space is half a derivation.
 * ★ z_obj = 0 -> z' = -0.5. THAT NUMBER WAS THE BUG in 3DS-3a: with w = 1, PICA's clip volume in OBJECT
 * units is |x|,|y| <= w and z_obj in [-w, +w]; the x/y overshoot is absorbed by the guard band, but z_obj = -1000
 * deleted every vertex before any TEV stage ran — which reads exactly like "program/state/binding wrong".
 * The depth test is off as well: the top target carries the scene's depth buffer.
 *
 * Armed only by `turok.cfg nativedrawprobe 1`, so a normal frame is byte-identical. */
/* ==================== 3DS-4 TEXTURED PROBE ====================
 *
 * `turok.cfg nativedrawprobe 2`. The flat probe below proves the draw reaches the top screen; this one
 * proves what a TEXTURE SAMPLE looks like after decode -> PICA tile -> C3D_TexInit -> C3D_TexBind -> uv.
 * A separate MODE rather than an extra quad, so each artifact answers exactly one question and neither
 * can mask the other.
 *
 * ★ WHY A 2x2 QUADRANT IMAGE AND NOT A CHECKER: a wrong tile order scrambles any image, but a checker
 * scrambles into something that still reads as a checker — a visual near-miss that invites a false pass.
 * A quadrant image scrambles into 8x8 noise inside each quarter, which cannot be mistaken for correct.
 * It also separates the two failure classes: a bad TILE order makes each display quarter noisy, while a
 * bad CHANNEL order (RGBA vs the ABGR memory layout) keeps the 2x2 structure and changes which colour
 * appears in each quarter — magenta/cyan/yellow/white are chosen so that any rotation of the channels
 * lands on a colour that is visibly not one of the four.
 *
 * MEASUREMENT (tools/ralph_emu_check.sh --shot + a quadrant count): four colours, each ~25% of the
 * quadrant, none mixed. Anything else is a defect with a named cause.
 */
static void c3d_probe_texture_queue(void)
{
    static TGfxTex s_probe_tex;
    const void *gtex = NULL;
    uint32_t img[64];
    float us = 1.0f, vs = 1.0f;
    float v[6 * 10];
    float id[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    int i, ok;
    if (!s_probe_tex) {
        /* Source is R,G,B,A in the low->high byte order textload.c hands the HAL. */
        for (i = 0; i < 64; i++) {
            int x = i & 7, y = i >> 3;
            uint32_t left = (x < 4), top = (y < 4);
            img[i] = left ? (top ? 0xFFFF00FFu : 0xFF00FFFFu)      /* magenta / yellow */
                          : (top ? 0xFFFFFF00u : 0xFFFFFFFFu);     /* cyan    / white  */
        }
        s_tex_upload_force = 1;   /* the probe must upload with NO seam armed (see the flag's note) */
        s_probe_tex = tgfx_tex_create(8, 8, TGFX_TF_RGBA32, img, 0x7433530000000010ULL);
        s_tex_upload_force = 0;
        if (!s_probe_tex) { plat3dsBootLog("[tgfx3ds] native texprobe: tex create FAILED"); return; }
    }
    if (!tgfx_c3d_tex_gpu(s_probe_tex, &gtex, &us, &vs) || !gtex) {
        plat3dsBootLog("[tgfx3ds] native texprobe: no GPU image (C3D_TexInit OOM or wrong fmt)");
        return;
    }
    /* A full-screen quad in OBJECT space. With mp = identity the compose leaves display_x = 0.5+0.5*x
     * and display_y = 0.5-0.5*y (derived and measured in 3DS-3b), so +-0.95 covers all but a hairline
     * of the top panel and u runs along display x — a left/right colour split stays left/right. */
    for (i = 0; i < 6; i++) {
        static const int corner[6][2] = { {0,0},{1,0},{1,1}, {0,0},{1,1},{0,1} };
        float *d = &v[i * 10];
        float sx = corner[i][0] ? 0.95f : -0.95f;
        float sy = corner[i][1] ? 0.95f : -0.95f;
        d[0] = sx; d[1] = sy; d[2] = 0.0f; d[3] = 1.0f;
        d[4] = corner[i][0] ? 256.0f : 0.0f;      /* u in 10.5 fixed units, 0..(32*8) = one full texture */
        d[5] = corner[i][1] ? 256.0f : 0.0f;      /* v likewise */
        d[6] = d[7] = d[8] = d[9] = 255.0f;       /* cn unused by REPLACE(TEXTURE0) */
    }
    /* us/vs come from the texture (w/pw, h/ph) and are 1.0 for an 8x8; the 1/256 maps the raw 10.5
     * uv above into 0..1. Passing the product keeps ONE definition of the padding correction. */
    ok = gfx_citro3d_native_queue(v, 6, id, 0xFFFFFFFFu, TGFX3DS_NATF_PROBE_TEXTURE, gtex,
                                  us * (1.0f / 256.0f), vs * (1.0f / 256.0f), 0, 0, 400, 240, NULL, 0);
    if (!ok) { plat3dsBootLog("[tgfx3ds] native texprobe: QUEUE REJECTED (cmd/vbo budget)"); return; }
    {
        static int s_logged;
        if (s_logged++ == 0)
            plat3dsBootLog("[tgfx3ds] native texprobe: queued a full-screen textured quad "
                           "(REPLACE(TEXTURE0); 8x8 quadrant image)");
    }
}

/* ==================== 3DS-3c PROBE (mode 3): THE MATERIAL PATH, NOT A FLAT FILL ====================
 *
 * Modes 1 and 2 set their own TEV state at replay time, so neither touches 3DS-3c's transport. Mode 3
 * runs the REAL world path end to end — `tgfx_mesh_create` -> `tgfx_draw_mesh_mvp` (de-index, retain the
 * plan + material, QUEUE) -> `replayRange` -> `tgfx_c3d_apply_native_draw` (plan + folded constant + argv
 * uniforms) -> draw — with a material whose output is DERIVABLE: `TGFX_CC_PRIMITIVE` is REPLACE(PRIM), so
 * every covered pixel must equal the prim colour EXACTLY. That makes the constant-fold (3DS-3c's real
 * content) falsifiable: with the old hardcoded white the panel would come out white.
 *
 * ★ The colour is deliberately NOT one of the other probes' (magenta/cyan/yellow/white) so a stale
 * mode-2 frame cannot be mistaken for a pass, and a quadrant-shaped artefact would be visible against
 * the full-panel coverage.
 * ★ Depth is switched OFF for the probe through the same `tgfx_set_depth_state` seam the interpreter
 * publishes through, rather than special-cased in the plan: the top target carries the scene's depth
 * buffer, which the world has already written. */
static void c3d_probe_world_queue(void)
{
    static TGfxMesh s_mesh;
    static int s_runs;
    TGfxVtxN64 v[6];
    uint16_t idx[6] = { 0, 1, 2, 3, 4, 5 };
    TGfxMaterial m;
    float id[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    int i;
    if (!s_mesh) {
        /* Object space +-1: with mp = identity the compose is a rotation + the PICA depth remap, so
         * |x|,|y| <= 1 IS the panel — the span the 3DS-3b quadrant probe measured (its +-1 corner quad
         * covered exactly one quarter). s16 positions are integers here, which is why +-1 is the quad
         * and +-0.95 is not expressible in a TGfxVtxN64. */
        for (i = 0; i < 6; i++) {
            static const int corner[6][2] = { {0,0},{1,0},{1,1}, {0,0},{1,1},{0,1} };
            memset(&v[i], 0, sizeof v[i]);
            v[i].x = (int16_t) (corner[i][0] ? 1 : -1);
            v[i].y = (int16_t) (corner[i][1] ? 1 : -1);
            v[i].s = (int16_t) (corner[i][0] ? 256 : 0);
            v[i].t = (int16_t) (corner[i][1] ? 256 : 0);
            v[i].cn.rgba[0] = v[i].cn.rgba[1] = 255;
            v[i].cn.rgba[2] = v[i].cn.rgba[3] = 255;
        }
        s_mesh = tgfx_mesh_create(v, 6, idx, 6, 0x7433530000000020ULL);
        if (!s_mesh) { plat3dsBootLog("[tgfx3ds] matprobe: mesh create FAILED"); return; }
    }
    memset(&m, 0, sizeof m);
    m.key.combine = (uint16_t) TGFX_CC_PRIMITIVE;              /* rgb AND alpha = PRIM */
    m.key.render  = (uint16_t) TGFX_RM_FOG_SHADE_A_OPA_DECAL; /* blend OFF, depth write on */
    m.key.flags   = 0;
    m.tex = m.tex1 = TGFX_NULL;
    m.prim[0] = 64; m.prim[1] = 128; m.prim[2] = 255; m.prim[3] = 255;   /* r,g,b,a */
    m.env[0] = m.env[1] = m.env[2] = m.env[3] = 255;
    m.tex_scale_s = m.tex_scale_t = 1.0f;
    tgfx_set_depth_state(0, 0, 0, 0, TGFX_ZMODE_OPA);   /* probe only; the marker republishes next frame */
    tgfx_draw_mesh_mvp(s_mesh, &m, id);
    if (s_runs++ == 0)
        plat3dsBootLog("[tgfx3ds] matprobe (3DS-3c): queued a full-panel PRIMITIVE quad — expect rgb(64,128,255)");
}

/* ==================== 3DS-3d PROBE (mode 4): THE UNIFORMS, IN ONE EXACT NUMBER ====================
 *
 * Modes 1-3 exercise the geometry, the sampler and the material. None of them can say whether the
 * per-draw UNIFORMS reach the PICA program: with no fog stage, no lights and no texgen the shader's four
 * `ifu` gates are all off, so a wrong uniform is invisible. Mode 4 arms exactly one of them — FOG — with
 * inputs whose output is arithmetic, not taste:
 *
 *   material  TGFX_CC_PRIMITIVE (REPLACE(PRIM)) + TGFX_MF_FOG  ->  stage 0 = PRIM, stage 1 = fog
 *   prim      rgb(0,0,0)        (the darkest end, so the mix can only BRIGHTEN)
 *   fog       rgb(255,255,255), fm=0, fo=128                    -> factor = 128/255
 *   geometry  the same +-1 quad with z_obj = 0                  -> clip z/w = -0.5 with the mono tf
 *                                                                (the 3DS-3d notes derive z' = -0.5)
 *
 * so `factor = clamp(-0.5*0 + 128, 0, 255) = 128` on EVERY vertex and the whole quad must come out
 * rgb(~128,~128,~128). That is one colour over ~108k pixels: a wrong fog uniform (0 -> BLACK, 255 ->
 * WHITE), a fog colour read from the wrong register (-> PRIM/ENV, i.e. black here), or a plan whose fog
 * stage never appended (-> BLACK) are all distinguishable from the pass by the number alone.
 *
 * ★ fm = 0 so the factor does not depend on z/w at all: this probe tests the UNIFORM PATH, not the depth
 * derivation (the golden A/B owns that). It is deliberately the one input that cannot be got wrong by a
 * transform bug, so a failure has exactly one place to look. */
static void c3d_probe_fog_queue(void)
{
    static TGfxMesh s_mesh, s_mesh2;
    TGfxVtxN64 v[6], v2[6];
    uint16_t idx[6] = { 0, 1, 2, 3, 4, 5 };
    TGfxMaterial m;
    uint8_t fog[4] = { 255, 255, 255, 255 };
    float id[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    /* The mode-2 quad is the SAME +-1 mesh under a half-scale mp, because a TGfxVtxN64 position is an
     * integer and +-0.5 is not expressible in it. mp is applied before the panel compose, so halving its
     * xy rows halves the quad in each axis => a quarter of the panel => the two arms' colours can be
     * counted separately in ONE frame. z is untouched (fm = 0 makes the factor independent of it). */
    float half[16] = { 0.5f,0,0,0, 0,0.5f,0,0, 0,0,1,0, 0,0,0,1 };
    int i;
    if (!s_mesh) {
        for (i = 0; i < 6; i++) {
            static const int corner[6][2] = { {0,0},{1,0},{1,1}, {0,0},{1,1},{0,1} };
            memset(&v[i], 0, sizeof v[i]);
            v[i].x = (int16_t) (corner[i][0] ? 1 : -1);
            v[i].y = (int16_t) (corner[i][1] ? 1 : -1);
            v[i].s = (int16_t) (corner[i][0] ? 256 : 0);
            v[i].t = (int16_t) (corner[i][1] ? 256 : 0);
            v[i].cn.rgba[0] = v[i].cn.rgba[1] = v[i].cn.rgba[2] = v[i].cn.rgba[3] = 255;
        }
        s_mesh = tgfx_mesh_create(v, 6, idx, 6, 0x7433530000000021ULL);
        /* Second mesh for the MODE-2 half: the same +-1 (full-panel) quad, drawn under `half` so it covers
         * one quarter, with cn = red so the SHADE combiner's own colour is distinguishable from the fog
         * colour (both quads' prim/env are set per draw below). */
        for (i = 0; i < 6; i++) {
            static const int corner[6][2] = { {0,0},{1,0},{1,1}, {0,0},{1,1},{0,1} };
            memset(&v2[i], 0, sizeof v2[i]);
            v2[i].x = (int16_t) (corner[i][0] ? 1 : -1);      /* +-1 object units: a half-panel in each axis */
            v2[i].y = (int16_t) (corner[i][1] ? 1 : -1);
            v2[i].s = (int16_t) (corner[i][0] ? 256 : 0);
            v2[i].t = (int16_t) (corner[i][1] ? 256 : 0);
            v2[i].cn.rgba[0] = 255;                     /* red: the SHADE colour */
            v2[i].cn.rgba[1] = v2[i].cn.rgba[2] = 0;
            v2[i].cn.rgba[3] = 255;
        }
        s_mesh2 = tgfx_mesh_create(v2, 6, idx, 6, 0x7433530000000022ULL);
        if (!s_mesh || !s_mesh2) { plat3dsBootLog("[tgfx3ds] fogprobe: mesh create FAILED"); return; }
    }
    memset(&m, 0, sizeof m);
    m.key.combine = (uint16_t) TGFX_CC_PRIMITIVE;
    m.key.render  = (uint16_t) TGFX_RM_FOG_SHADE_A_OPA_DECAL;
    m.key.flags   = TGFX_MF_FOG;
    m.tex = m.tex1 = TGFX_NULL;
    m.prim[0] = 0; m.prim[1] = 0; m.prim[2] = 0; m.prim[3] = 255;
    /* ★ ENV is deliberately RED, not white: the pre-3DS-3d plan folded the fog stage's constant from
     * C3D_S_CENV, so an ENV==fog-colour probe could not tell a fixed rank from the bug it replaced. With
     * ENV red, a fog constant still read from ENV shows up as dark red (128,0,0), not grey 128. */
    m.env[0] = 255; m.env[1] = 0; m.env[2] = 0; m.env[3] = 255;
    m.tex_scale_s = m.tex_scale_t = 1.0f;
    tgfx_set_fog(fog, 0, 128);            /* fm = 0 -> z/w cannot influence the factor */
    tgfx_set_geom_fog(1);
    tgfx_set_draw_fog(1);
    tgfx_set_depth_state(0, 0, 0, 0, TGFX_ZMODE_OPA);
    tgfx_draw_mesh_mvp(s_mesh, &m, id);
    /* ---- the SAME probe on the PER-DRAW path ----------------
     * `TGFX_CC_SHADE`'s ALPHA pipe reads the shade, so the plan must route the factor to the fog
     * constant's alpha (mode 2) instead of the shade alpha. Its rgb is the vertex colour (cn = red), so the
     * expected output is mix(red, white, 0.502) = rgb(255,128,128) — distinct from the mode-1 quad's grey
     * AND from the "factor never computed" failure (which leaves alpha 255 -> a pure WHITE quarter). */
    memset(&m, 0, sizeof m);
    m.key.combine = (uint16_t) TGFX_CC_SHADE;
    m.key.render  = (uint16_t) TGFX_RM_FOG_SHADE_A_OPA_DECAL;
    m.key.flags   = TGFX_MF_FOG;
    m.tex = m.tex1 = TGFX_NULL;
    m.prim[0] = m.prim[1] = m.prim[2] = 0; m.prim[3] = 255;
    m.env[0] = 255; m.env[1] = 0; m.env[2] = 0; m.env[3] = 255;
    m.tex_scale_s = m.tex_scale_t = 1.0f;
    tgfx_draw_mesh_mvp(s_mesh2, &m, half);
    {
        static int s_logged;
        if (s_logged++ == 0)
            plat3dsBootLog("[tgfx3ds] fogprobe (3DS-3d): full-panel PRIMITIVE+fog quad (fog=white fm=0 fo=128)"
                           " -> expect rgb(128,128,128) everywhere except a centre quarter;"
                           " that quarter is the SHADE+fog quad -> expect rgb(255,128,128);"
                           " a fog constant read from ENV would be rgb(128,0,0) for both");
    }
}

void tgfx_c3d_probe_queue(void)
{
    static int s_runs, s_ok, s_bad;
    /* 3DS-6 mode 9 = NO probe draw at all: the lever lives in the replay instead, where it can flatten the
     * TEV chain of the WORLD'S OWN draws IN STREAM ORDER (see the NATF_WORLD branch of replayRange). The
     * requeued modes 6-8 append their probe at the END of the frame, where the depth buffer has already been
     * written by the arm's own Fast3D content — mode 8 vs 7 measured exactly that (relaxing the depth test
     * turned a null capture into an 80.3 % silhouette), which makes an end-of-frame probe unable to answer
     * a stream-order question. */
    if (g_cfg_nativedrawprobe >= 9) return;
    /* 3DS-6: mode 6 = the WORLD's own geometry AND its own plan state, TEV chain flattened (see
     * tgfx_c3d_flat_tev + gfx_citro3d_native_requeue_world_plan). Red, so it cannot be confused with
     * mode 5's green or a stale frame. */
    if (g_cfg_nativedrawprobe >= 8) {
        int n = gfx_citro3d_native_requeue_world_plan(0xFFFF0000u,
                    TGFX3DS_NATF_PROBE_NOCULL | TGFX3DS_NATF_PROBE_NODEPTH);   /* ABGR8 blue */
        static int s_logged8;
        if (s_logged8++ == 0) {
            char lb[208];
            if (n > 0)
                snprintf(lb, sizeof lb, "[tgfx3ds] worldprobe (3DS-6) mode8: requeued %d world draws with their own "
                         "plan, flat REPLACE(blue) TEV, CULL+DEPTH relaxed \u2014 is depth the eraser", n);
            else
                snprintf(lb, sizeof lb, "[tgfx3ds] worldprobe (3DS-6) mode8: NO world native draw queued this frame");
            plat3dsBootLog(lb);
        }
        return;
    }
    if (g_cfg_nativedrawprobe >= 7) {
        int n = gfx_citro3d_native_requeue_world_plan(0xFF00FFFFu, TGFX3DS_NATF_PROBE_NOCULL);   /* ABGR8 yellow */
        static int s_logged7;
        if (s_logged7++ == 0) {
            char lb[208];
            if (n > 0)
                snprintf(lb, sizeof lb, "[tgfx3ds] worldprobe (3DS-6) mode7: requeued %d world draws with their own "
                         "plan, flat REPLACE(yellow) TEV, CULL RELAXED \u2014 is cull the eraser", n);
            else
                snprintf(lb, sizeof lb, "[tgfx3ds] worldprobe (3DS-6) mode7: NO world native draw queued this frame");
            plat3dsBootLog(lb);
        }
        return;
    }
    if (g_cfg_nativedrawprobe >= 6) {
        int n = gfx_citro3d_native_requeue_world_plan(0xFF0000FFu, 0);   /* ABGR8 red */
        static int s_logged6;
        if (s_logged6++ == 0) {
            char lb[208];
            if (n > 0)
                snprintf(lb, sizeof lb, "[tgfx3ds] worldprobe (3DS-6) mode6: requeued %d world draws with their own "
                         "plan state + flat REPLACE(red) TEV \u2014 TEV chain vs the state/uniform path", n);
            else
                snprintf(lb, sizeof lb, "[tgfx3ds] worldprobe (3DS-6) mode6: NO world native draw queued this frame");
            plat3dsBootLog(lb);
        }
        return;
    }
    /* 3DS-6: mode 5 = the WORLD's own geometry under a flat fill (see gfx_citro3d_native_requeue_world). */
    if (g_cfg_nativedrawprobe >= 5) {
        int n = gfx_citro3d_native_requeue_world(0xFF00FF00u);   /* ABGR8 green */
        static int s_logged;
        if (s_logged++ == 0) {
            char lb[176];
            if (n > 0)
                snprintf(lb, sizeof lb, "[tgfx3ds] worldprobe (3DS-6) mode5: requeued %d world draws with flat green "
                         "(world verts+mp, plan REPLACE, depth off) \u2014 geometry vs plan", n);
            else
                snprintf(lb, sizeof lb, "[tgfx3ds] worldprobe (3DS-6) mode5: NO world native draw queued this frame");
            plat3dsBootLog(lb);
        }
        return;
    }
    /* 3DS-3d: mode 4 = the fog/lighting uniform probe (see above). */
    if (g_cfg_nativedrawprobe >= 4) { c3d_probe_fog_queue(); return; }
    /* 3DS-3c: mode 3 = the material/world path (see below); 3DS-4: mode 2 = the textured probe;
     * mode 1 = the flat 3DS-3 artifact, unchanged. */
    if (g_cfg_nativedrawprobe >= 3) { c3d_probe_world_queue(); return; }
    if (g_cfg_nativedrawprobe >= 2) { c3d_probe_texture_queue(); return; }
    /* Nine vertices, NO index buffer: the queued path is DrawArrays over the shared VBO (this backend's
     * contract for every draw), so the probe's 2 triangles arrive expanded. */
    /* ★ OBJECT-SPACE UNITS, and this is the trap that cost 3DS-3b a run: with an identity mp the
     * composed mvp is a pure rotation + depth remap, so PICA's clip volume in OBJECT coordinates is
     * |x|,|y| <= w = 1 and z_obj in [-1, +1] (z' = 0.5*(z_obj - w) maps that to PICA's [-w, 0]).
     * The previous probe used +-1024 / z = -1000, i.e. 1000 clip units outside the depth volume: the
     * x/y overshoot is harmless (the guard band clips a huge quad to the viewport, which is how a
     * 2-tri full-screen band works), but the z overshoot puts every vertex outside the depth clip
     * range, and the primitive is rejected before any TEV stage runs. z_obj = 0 -> z' = -0.5. */
    static const float xy[9][3] = {
        { -1.0f, -1.0f, 0.0f }, {  0.0f, -1.0f, 0.0f }, {  0.0f,  0.0f, 0.0f },
        { -1.0f, -1.0f, 0.0f }, {  0.0f,  0.0f, 0.0f }, { -1.0f,  0.0f, 0.0f },
        {  0.2f,  0.6f, 0.0f }, {  0.6f,  0.6f, 0.0f }, {  0.4f,  0.2f, 0.0f },
    };
    float v[9 * 10];
    float id[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    int i, ok;

    if (!g_cfg_nativedrawprobe) return;
    if (!s_nat_ready) {
        if (s_runs++ == 0) plat3dsBootLog("[tgfx3ds] nativedrawprobe: SKIPPED (native program not ready)");
        return;
    }
    for (i = 0; i < 9; i++) {
        float *d = &v[i * 10];
        d[0] = xy[i][0]; d[1] = xy[i][1]; d[2] = xy[i][2];
        d[3] = 1.0f;                                  /* w = 1 (object space; the dp4 folds it in) */
        d[4] = 0.0f; d[5] = 0.0f;                     /* uv — the probe's TEV replaces, so unused */
        d[6] = 255.0f; d[7] = 255.0f;                 /* cn as 0..255 floats: the shader applies inv255 */
        d[8] = 255.0f; d[9] = 255.0f;
    }
    /* Tag colour: ABGR8, so 0xFFFF00FF is magenta. A probe that cannot be found must be able to say why
     * — the first cut passed 0xFF00FFFF (yellow) and a "no magenta" check would have been a false
     * negative on a draw that was working. */
    ok = gfx_citro3d_native_queue(v, 9, id, 0xFFFF00FFu, TGFX3DS_NATF_PROBE_REPLACE, NULL, 1.0f, 1.0f,
                                  0, 0, 400, 240, NULL, 0);
    s_runs++;
    if (!ok) { if (s_bad++ < 1) plat3dsBootLog("[tgfx3ds] nativedrawprobe: QUEUE REJECTED (cmd/vbo budget)"); return; }
    if (s_ok++ == 0)
        plat3dsBootLog("[tgfx3ds] nativedrawprobe: queued 9 verts as a native DrawCmd "
                       "(stream order; global AttrInfo/BufInfo; no state-block swap)");
}

/* The interpreter's live light set (see turok_gfx.h). `n` includes the ambient light at index n-1;
 * 0..n-2 are directional. Stored with the SAME normalisation the GL arm uses so the two arms cannot
 * disagree about a lit section's shade. */
void tgfx_native_set_lights(int n, const float *dir_coeffs, const unsigned char *cols) {
    int i, ndir;
    if (n < 0) n = 0;
    if (n > 8) n = 8;
    s_light_n = n;
    ndir = (n > 0) ? n - 1 : 0;
    for (i = 0; i < ndir; i++) {
        s_lit_coeff[i][0] = dir_coeffs ? dir_coeffs[i * 3 + 0] : 0.0f;
        s_lit_coeff[i][1] = dir_coeffs ? dir_coeffs[i * 3 + 1] : 0.0f;
        s_lit_coeff[i][2] = dir_coeffs ? dir_coeffs[i * 3 + 2] : 0.0f;
        s_lit_col[i][0] = cols ? (float) cols[i * 3 + 0] : 0.0f;
        s_lit_col[i][1] = cols ? (float) cols[i * 3 + 1] : 0.0f;
        s_lit_col[i][2] = cols ? (float) cols[i * 3 + 2] : 0.0f;
    }
    for (; i < 8; i++) {
        s_lit_coeff[i][0] = s_lit_coeff[i][1] = s_lit_coeff[i][2] = 0.0f;
        s_lit_col[i][0] = s_lit_col[i][1] = s_lit_col[i][2] = 0.0f;
    }
    if (n > 0 && cols) {
        int a = (n - 1) * 3;
        s_lit_amb[0] = (float) cols[a + 0];
        s_lit_amb[1] = (float) cols[a + 1];
        s_lit_amb[2] = (float) cols[a + 2];
    } else {
        s_lit_amb[0] = s_lit_amb[1] = s_lit_amb[2] = 0.0f;
    }
}
/* The interpreter's live reflect-map axes (tgfx_gl.c's tgfx_native_set_lookat, same contract). */
void tgfx_native_set_lookat(int enabled, const float coeffs[2][3]) {
    if (!enabled || !coeffs) { s_lookat_valid = 0; return; }
    memcpy(s_lookat, coeffs, sizeof s_lookat);
    s_lookat_valid = 1;
}
/* ★ 3DS-7c — the interpreter's live X aspect operands, published at every native marker
 * (gfx_pc.cpp:3522) with the SAME four values tgfx_gl.c consumes. The 2-D HUD needs them: the reference
 * builds a texrect's NDC with `(ofs*w + x) * scale / ratio` and then the widescreen pillarbox, so a 2-D
 * quad that skipped them would be offset/wider than the arm it is replacing. Stored, not consumed by a
 * CPU pre-projection (the C3D transport hands `mp` to the shader); `tgfx_hud_ndc` is the consumer. */
static float s_ar_ofs, s_ar_scale = 1.0f, s_ar_ratio = 1.0f;
static int   s_ar_fb;
void tgfx_native_set_aspect(float ofs, float scale, float ratio, int fb_active) {
    s_ar_ofs = ofs; s_ar_scale = scale;
    s_ar_ratio = (ratio != 0.0f) ? ratio : 1.0f;   /* the interpreter divides by it; never 0 there */
    s_ar_fb = fb_active ? 1 : 0;
}
/* gfx_pc.cpp:1458-1461 verbatim (a render-to-texture pass skips it). */
static inline float c3d_aspect_adjust_x(float x, float w) {
    if (s_ar_fb) return x;
    return (s_ar_ofs * w + x) * s_ar_scale / s_ar_ratio;
}
/* gfx_pc.cpp:1676-1682 verbatim (`gfx_ws_pillarbox`): scale a clip-space X into the CENTRED 4:3 region so
 * 2-D content stays undistorted on a wide output. The interpreter applies it to every vertex of a 2-D
 * (ortho) projection (`gfx_pc.cpp:1728`), i.e. the HUD texrects, the menu ortho tris and the automap's
 * line endpoints alike — so both of this backend's 2-D consumers share ONE spelling of it here. */
static inline float c3d_ws_pillarbox(float x) {
    extern int g_cfg_widescreen;
    extern float g_turok_aspect;
    if (g_cfg_widescreen && g_turok_aspect > 1.3334f) return x * (4.0f / 3.0f) / g_turok_aspect;
    return x;
}

/* ★ S10 (HUD/2D) — an N64 screen PIXEL -> device NDC, the C3D half of tgfx_gl.c:877. Same three steps the
 * reference's texrect build uses (gfx_pc.cpp gfx_dp_texture_rectangle): `x/160 - 1`, `-(y/120) + 1`, the
 * interpreter's X aspect adjustment, then the widescreen 2-D pillarbox. This function is the game's ONLY
 * source of the staged 2-D quad's coordinates (onscrn.c:3591/3775), so if the two backends disagree here
 * the whole HUD moves — it is not a per-element offset. */
void tgfx_hud_ndc(float px, float py, float *ox, float *oy) {
    /* The divisor is HALF the screen (the interpreter's `x / (4*HALF_SCREEN_WIDTH) - 1` with
     * SCREEN_WIDTH = 320, i.e. `x / 160 - 1`); dividing by 320 would shrink the HUD toward the centre. */
    float x = px * (1.0f / 160.0f) - 1.0f;
    float y = 1.0f - py * (1.0f / 120.0f);
    x = c3d_aspect_adjust_x(x, 1.0f);
    x = c3d_ws_pillarbox(x);
    if (ox) *ox = x;
    if (oy) *oy = y;
}

/* ============================ dynamic geometry ============================ */
/* A retained vertex pool is not needed by this backend: every dynamic consumer stages through
 * `tgfx_native_stage_dyn_state` (which COPIES into the frame pool) and replays through `tgfx_draw_dyn_mvp`.
 * These stay as the documented no-ops the HAL allows (a caller that allocates and then draws through
 * `tgfx_dyn_alloc` is using the PC-only immediate path, which has no C3D arm). */
TGfxVtxDyn *tgfx_dyn_alloc(int nv) { (void)nv; return NULL; }
void tgfx_dyn_draw(const TGfxVtxDyn *v, int nv, int prim) { (void)v; (void)nv; (void)prim; }
/* The shared dynamic submit (3DS-7c) lives below with the transport it belongs to, so the
 * immediate line entry above it can still route through it. */
static void c3d_dyn_submit(const TGfxVtxDyn *v, int nv, const TGfxMaterial *mat,
                           const float *mp, int is2d);

/* ★ 3DS-7d (S11) — the automap's gspL3DEX segments.
 *
 * Turok draws the map with the line microcode: each `gSPLine3D` is rasterised by the RDP as a SCREEN-SPACE
 * segment of width (1.5 + wd/2) N64 pixels, and the interpreter reproduces that by expanding the segment
 * into a quad in NDC (`gfx_sp_line3d`, gfx_pc.cpp:2488-2523). The expansion cannot happen at the emit site
 * — the map's MVP is only live when the NOOP marker replays — so it happens here, in the same place and
 * with the same formula the GL arm uses (`expand_lines_ndc`, tgfx_gl.c:2710). Keeping the formula rather
 * than inventing one is what makes the two native arms agree with the reference: the endpoints are the
 * PROJECTED ones (`x/w`), the perpendicular is taken in screen-PIXEL space so the line has a uniform width
 * in any direction, and the two triangles are the interpreter's own (0,1,2)+(1,3,2).
 *
 * ★ TWO THINGS THIS BACKEND MUST DO THAT THE GL ARM DOES NOT, because the panel is 5:3 and widescreen is
 * on there: the interpreter's X aspect adjustment and its 2-D pillarbox are applied to the CLIP-SPACE x of
 * every vertex of a 2-D projection BEFORE the divide (`gfx_pc.cpp:1724-1728`), so the reference's map lines
 * land in the centred 4:3 band. Skipping them would place the map off-centre and ~25 % wide in device -
 * > reference terms, which is exactly the class of "the transport draws, but not where the reference does"
 * residual the A/B exists to catch.
 *
 * `wd` is 0 at every Turok call site, so the width is the constant 1.5 N64 px scaled with the viewport
 * height exactly like the reference. Returns vertices written (a multiple of 6), 0 = nothing to draw. */
static TGfxVtxDyn *s_lnv; static int s_lncap;
static int c3d_expand_lines(const TGfxVtxDyn *v, int nv, const float *mp, float width_px)
{
    /* The panel, not 320x240: this is the C3D backend, so the fallback (a mask without S4, whose
     * tgfx_set_viewport feed is what supplies s_vp) is the DEVICE resolution the interpreter would use. */
    const float vw = (s_vp[2] > 0) ? (float) s_vp[2] : 400.0f;
    const float vh = (s_vp[3] > 0) ? (float) s_vp[3] : 240.0f;
    const float hw = vw * 0.5f, hh = vh * 0.5f;
    const float n64_px = (width_px > 0.0f) ? width_px : 1.5f;   /* gfx_sp_line3d's (1.5 + wd/2), wd == 0 */
    const float half_px = n64_px * 0.5f * (vh / 240.0f);
    extern int g_turok_proj_is_2d;
    const int is2d = (g_turok_proj_is_2d != 0);
    int i, n = 0;

    if (nv < 2) return 0;
    if (((nv / 2) * 6) > s_lncap) {
        const int nc = (nv / 2) * 6 + 64;
        TGfxVtxDyn *nd = (TGfxVtxDyn *) realloc(s_lnv, (size_t) nc * sizeof(*nd));
        if (!nd) return 0;
        s_lnv = nd; s_lncap = nc;
    }
    for (i = 0; i + 1 < nv; i += 2) {
        const TGfxVtxDyn *ea = &v[i], *eb = &v[i + 1];
        float ax, ay, az, aw, bx, by, bz, bw, dx, dy, len, nx, ny;
        /* The four corners live in their OWN array: the fan-out below writes s_lnv[n..n+5], so an
         * aliased corner would be overwritten before it is read (the S11 "half-width lines" bug
         * tgfx_gl.c documents at its q[4] — same trap, same fix). */
        TGfxVtxDyn q[4];
        static const float sgn[4] = { 1.0f, -1.0f, 1.0f, -1.0f };
        static const int   tri[6] = { 0, 1, 2, 1, 3, 2 };
        int k;

        ax = ea->x*mp[0] + ea->y*mp[4] + ea->z*mp[8]  + mp[12];
        ay = ea->x*mp[1] + ea->y*mp[5] + ea->z*mp[9]  + mp[13];
        az = ea->x*mp[2] + ea->y*mp[6] + ea->z*mp[10] + mp[14];
        aw = ea->x*mp[3] + ea->y*mp[7] + ea->z*mp[11] + mp[15];
        bx = eb->x*mp[0] + eb->y*mp[4] + eb->z*mp[8]  + mp[12];
        by = eb->x*mp[1] + eb->y*mp[5] + eb->z*mp[9]  + mp[13];
        bz = eb->x*mp[2] + eb->y*mp[6] + eb->z*mp[10] + mp[14];
        bw = eb->x*mp[3] + eb->y*mp[7] + eb->z*mp[11] + mp[15];
        if (aw <= 0.0f || bw <= 0.0f) continue;       /* behind the eye (gfx_sp_line3d) */
        /* The interpreter applied these two to the vertex's clip x before projecting it, so the
         * divide must happen AFTER them (see the note above). */
        ax = c3d_aspect_adjust_x(ax, aw); if (is2d) ax = c3d_ws_pillarbox(ax);
        bx = c3d_aspect_adjust_x(bx, bw); if (is2d) bx = c3d_ws_pillarbox(bx);
        ax /= aw; ay /= aw; az /= aw;
        bx /= bw; by /= bw; bz /= bw;

        dx = (bx - ax) * hw; dy = (by - ay) * hh;
        len = sqrtf(dx * dx + dy * dy);
        if (len < 1e-6f) continue;                    /* degenerate segment */
        nx = (-dy / len) * half_px / hw;
        ny = ( dx / len) * half_px / hh;

        for (k = 0; k < 4; k++) {
            const TGfxVtxDyn *src = (k < 2) ? ea : eb;
            const float px = (k < 2) ? ax : bx, py = (k < 2) ? ay : by, pz = (k < 2) ? az : bz;
            q[k] = *src;
            q[k].x = px + sgn[k] * nx;
            q[k].y = py + sgn[k] * ny;
            q[k].z = pz;
        }
        for (k = 0; k < 6; k++) s_lnv[n + k] = q[tri[k]];
        n += 6;
    }
    return n;
}

void tgfx_draw_lines(const TGfxVtxDyn *v, int nv, float width_px)
{
    /* HAL immediate entry. No game caller uses it (the automap stages through
     * tgfx_native_stage_dyn_state so its lines replay at their DL marker, in order); it exists for the HAL
     * contract, so the vertices are taken as already CLIP-SPACE (identity MVP), which is the only space
     * an un-staged caller could be in without a matrix. Colour comes from the per-vertex shade, so the
     * material is the same untextured PRIMITIVE one the map stages — with blend on and depth off, the
     * state an `*_LINE` render mode carries (the map's own G_RM_AA_XLU_LINE). */
    static const float ident[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    TGfxMaterial m;
    int n;
    if (!s_nat_ready || !v || nv < 2) return;
    n = c3d_expand_lines(v, nv, ident, width_px);
    if (n < 3) return;
    memset(&m, 0, sizeof m);
    m.key.combine = (uint16_t) TGFX_CC_PRIMITIVE;
    m.key.render  = (uint16_t) TGFX_RM_PASS_XLU_SURF_2D;   /* blend on, depth off */
    m.tex = TGFX_NULL; m.tex1 = TGFX_NULL;
    m.env[0] = m.env[1] = m.env[2] = m.env[3] = 255;
    m.tex_scale_s = m.tex_scale_t = 1.0f;
    c3d_dyn_submit(s_lnv, n, &m, ident, 1);
}
/* ==================== 3DS-7a: the DYNAMIC transport (S6 sky first) ====================
 *
 * The world path (tgfx_draw_mesh_mvp) draws a RETAINED mesh: positions are s16 object-space ints pulled
 * from an index list. A dynamic draw has neither — the game hands float world-space vertices that change
 * every frame — so the two cannot share a mesh. They CAN share everything downstream of the vertex
 * source, and that is the whole point of this function: expand the caller's TGfxVtxDyn into the SAME
 * 10-float VBO layout the mesh path writes (pos4 + uv2 + rgba4, rgba as 0..255 floats because the native
 * program divides by 255 itself), stage the SAME material plan at the SAME record-time marker, and queue
 * the SAME `NATF_WORLD` cmd. Replay therefore has one code path (tgfx_c3d_apply_native_draw + the shared
 * viewport/clip rect + DrawArrays), so a dynamic draw lands in DL stream order and per-eye exactly like a
 * world section — no second renderer, no second state block.
 *
 * ★ WHAT IS UNITS-IDENTICAL TO THE WORLD PATH, and therefore inherited rather than re-derived: the
 * uv convention. The sky's staged verts carry the RAW 10.5 texcoord the GBI fan puts in its Vtx
 * (`scene.c` sky staging: `pd->u = (float) pv->v.tc[0]`, with the material's tex_scale carrying
 * `mult/65536/32/texW`), which is exactly what a world section's `TGfxVtxN64.s` is. So the same
 * `uvx[0].xy = tex_scale * (w/pw)` + half-texel bias + integer quantiser in `tgfx_c3d_apply_native_draw`
 * serve both, and the 3DS-4 padded-dimension correction applies unchanged.
 *
 * ★ PRIMITIVES: only TGFX_PRIM_TRIS exists so far, and that is sufficient for the seam this lands
 * (S6 sky — `scene.c` expands every sky quad to two triangles before staging, so the staged list is
 * already a triangle list). The other transports are separate units with their own acceptance, and each
 * is gated off in `tgfx_native_seam_supported()` until its shape exists here; drawing them through a
 * TRIANGLES draw would render garbage rather than fail, so a non-TRIS prim is REFUSED (the seam gate is
 * the reason a caller never stages one — this is the belt to that suspenders).
 *
 * ★ NO NEAR-PLANE CLASSIFICATION, deliberately: the world path can drop a section whose AABB is wholly
 * behind the eye because a retained mesh has an AABB (C3dMesh.mn/mx). A per-frame float list has none,
 * and the seams that ride this transport are screen-covering or billboard geometry that the reference
 * also clips per-triangle only. When S11's line expansion and S13's NDC quad arrive they carry their own
 * conventions (see tgfx_draw_lines / the QUADS_NDC branch on GL); they are not this unit. */
/* ★ 3DS-7c — THE SHARED SUBMIT: expand a caller's vertex list into the 10-float VBO layout, stage the
 * material plan, and queue the cmd. Every dynamic consumer (world-space TRIS from S6/S8/S9, the
 * screen-space QUADS_NDC of S10/S13) funnels through here, so there is exactly ONE place that decides the
 * vertex units, the viewport/clip rect and the queue flags — the same discipline the world mesh path
 * follows with `c3d_native_stage_mat` + `gfx_citro3d_native_queue`.
 * `is2d` marks a screen-space draw: its vertices are already clip-space (so `mp` is the identity) and the
 * replay must use the MONO transform, not the eye's (TGFX3DS_NATF_2D). */
static void c3d_dyn_submit(const TGfxVtxDyn *v, int nv, const TGfxMaterial *mat,
                           const float *mp, int is2d)
{
    int mi, k, vpx, vpy, vpw, vph;
    const int *sc;
    if (nv > s_exp_cap) {
        float *ne = (float *) realloc(s_exp, (size_t) nv * 10 * sizeof(float));
        if (!ne) { if (!s_exp_bad++) plat3dsBootLog("[tgfx3ds] native dyn: expansion alloc FAILED"); return; }
        s_exp = ne; s_exp_cap = nv;
    }
    for (k = 0; k < nv; k++) {
        const TGfxVtxDyn *q = &v[k];
        float *d = &s_exp[k * 10];
        d[0] = q->x; d[1] = q->y; d[2] = q->z; d[3] = 1.0f;
        d[4] = q->u; d[5] = q->v;
        d[6] = (float) q->rgba[0]; d[7] = (float) q->rgba[1];
        d[8] = (float) q->rgba[2]; d[9] = (float) q->rgba[3];
    }
    /* Same request as the world path, same reason: the per-draw fog factor (plan mode 2) is a function
     * of THIS draw's vertices and mp, so the plan is staged after the expansion. */
    s_frame_draw++;          /* keep the frame's draw ordinal unique across both transports */
    { HWF_BEGIN(_hw_m)
      mi = c3d_native_stage_mat(&s_dyn_pm, mat, s_exp, nv, mp);
      HWF_END(HWB_MAT, _hw_m); }
    if (!mi) {
        { extern int g_cfg_debug; static int s_nm;
          if (g_cfg_debug && s_nm < 4) {
              char lb[128];
              snprintf(lb, sizeof lb, "[tgfx3ds] native dyn: NO PLAN cc=%u verts=%d",
                       (unsigned) mat->key.combine, nv);
              plat3dsBootLog(lb); s_nm++;
          } }
        return;
    }
    /* The game's own clip rect, identically to the world path (3DS-6 iter 132): a native draw must not
     * fall back to the full panel when the RDP viewport/scissor is narrower. */
    vpx = s_vp[0]; vpy = s_vp[1]; vpw = s_vp[2]; vph = s_vp[3];
    sc = (s_sc[2] > 0 && s_sc[3] > 0) ? s_sc : NULL;
    if (vpw <= 0 || vph <= 0) { vpx = vpy = vpw = vph = 0; }
    if (!gfx_citro3d_native_queue(s_exp, nv, mp, 0xFFFFFFFFu,
                                  TGFX3DS_NATF_WORLD | (is2d ? TGFX3DS_NATF_2D : 0u),
                                  NULL, 1.0f, 1.0f, vpx, vpy, vpw, vph, sc, mi)) {
        if (!s_exp_bad++) plat3dsBootLog("[tgfx3ds] native dyn: QUEUE REJECTED (cmd/vbo budget)");
        return;
    }
    HWI_CNT(HWC_DYN, 1);                    /* INSTR: a dynamic draw reached the queue */
    { extern int g_cfg_debug; static int s_ok;
      if (g_cfg_debug && s_ok < 8) {
          char lb[160];
          snprintf(lb, sizeof lb, "[tgfx3ds] native dyn QUEUED nv=%d mat=%d cc=%u%s",
                   nv, mi, (unsigned) mat->key.combine, is2d ? " 2d" : "");
          plat3dsBootLog(lb); s_ok++;
      } }
}

void tgfx_draw_dyn_mvp(const TGfxVtxDyn *v, int nv, const TGfxMaterial *mat,
                       const float *mp, int prim)
{
    /* ★ 3DS-7d: LINES take PAIRS, so the minimum is 2, not 3. The S11 map stages one vertex per
     * segment ENDPOINT (map.c MAP_LINE appends two), and a scope that happens to carry a single
     * segment (a two-region map) is legal — the shared `nv < 3` guard silently dropped it. Every
     * other primitive below still refuses fewer than 3 at its own branch. */
    if (!s_nat_ready || !v || !mat || !mp || nv < 2) return;
    /* ★★ 3DS-7c (S10/S13) — SCREEN-SPACE QUADS. The caller's 4 verts are ALREADY clip-space
     * (`ul, ll, ur, lr`; the game builds them with `tgfx_hud_ndc`), so the GL arm draws them under an
     * IDENTITY MVP with culling off and no uv bias (tgfx_gl.c:2785-2805). PICA has no quad primitive in
     * this transport — the replay issues GPU_TRIANGLES — so the quad is fanned into the interpreter's own
     * two triangles ((ul,ll,ur) + (ll,lr,ur), gfx_pc.cpp gfx_dp_texture_rectangle) here, at RECORD time,
     * and submitted as a 6-vertex list. The identity `mp` is passed through to the queue so the replay's
     * `c3d_native_mvp` composes `tf x I` = the panel transform alone, exactly like a Fast3D texrect whose
     * verts are handed to buildTransform. */
    if (prim == TGFX_PRIM_QUADS_NDC) {
        static const int tri[6] = { 0, 1, 2, 1, 3, 2 };
        TGfxVtxDyn six[6];
        float id[16];
        int k;
        if (nv < 4) return;
        for (k = 0; k < 6; k++) six[k] = v[tri[k]];
        memset(id, 0, sizeof id);
        id[0] = id[5] = id[10] = id[15] = 1.0f;   /* column-major identity (the same either way up) */
        c3d_dyn_submit(six, 6, mat, id, 1);
        return;
    }
    if (prim == TGFX_PRIM_LINES) {
        /* ★ 3DS-7d (S11) — the automap. Expand the segments to screen-space quads with the
         * interpreter's own formula (c3d_expand_lines), then submit the resulting triangle list as a
         * SCREEN-SPACE (2-D) draw: identity MVP, the MONO transform on replay and no half-texel bias,
         * exactly like the QUADS_NDC branch above — a line quad has no facing and no parallax, and the
         * Fast3D arm flattens the same draws (the map's projection is ortho, gfx_citro3d.cpp:2586). */
        float id[16];
        const int n = c3d_expand_lines(v, nv, mp, 0.0f);   /* wd == 0 at every Turok call site */
        { extern int g_cfg_debug; static int s_ll;
          /* ★ 3DS-7d acceptance — BOTH MATRIX SCOPES. The map stages one LINES batch per scope
           * (map.c:1007 the mMap region/player/enemy batch, :1054 the mIdent compass batch), so a
           * boot with `forcemap 1` must show a PER-FRAME pair of these lines with very different
           * segment counts (hundreds vs six). One number would be a half-transport (the iter-132
           * clip-rect class), so this is the observation the box asks for, not a guess. */
          if (g_cfg_debug && s_ll < 16) {
              char lb[160];
              snprintf(lb, sizeof lb, "[tgfx3ds] native lines QUEUED segs=%d nv=%d quads=%d 2d",
                       nv / 2, nv, n / 6);
              plat3dsBootLog(lb); s_ll++;
          } }
        if (n < 3 || !mat) return;
        memset(id, 0, sizeof id);
        id[0] = id[5] = id[10] = id[15] = 1.0f;
        c3d_dyn_submit(s_lnv, n, mat, id, 1);
        return;
    }
    if (prim != TGFX_PRIM_TRIS) {
        /* Refuse rather than draw a strip/quad/line list as independent triangles (garbage). */
        { extern int g_cfg_debug;
          static int s_pl;
          if (g_cfg_debug && s_pl < 3) {
              char lb[128];
              snprintf(lb, sizeof lb, "[tgfx3ds] native dyn: prim=%d not implemented (draw skipped)", prim);
              plat3dsBootLog(lb); s_pl++;
          } }
        return;
    }
    c3d_dyn_submit(v, nv, mat, mp, 0);
}

/* ============================ 2D ============================ */
/* ★ 3DS-7c — the HAL's immediate 2-D path, mirroring tgfx_gl.c's `tgfx_2d_begin`/`emit_quad`: the caller
 * supplies N64 SCREEN PIXELS under the ortho that `tgfx_2d_begin(w,h)` declares, and the backend turns
 * each rect into the same screen-space quad the staged S10 consumer stages. (The game's HUD does NOT use
 * this path — it stages through `tgfx_native_stage_dyn_state` so its draws replay at their DL marker; these
 * exist for the HAL contract and for `tgfx_fullscreen_tint`.) */
static int s_2d_w = 320, s_2d_h = 240;
void tgfx_2d_begin(int w, int h) { if (w > 0) s_2d_w = w; if (h > 0) s_2d_h = h; }
static void c3d_2d_quad(TGfxTex t, float x, float y, float w, float h,
                        float u0, float v0, float u1, float v1, const uint8_t rgba[4], TGfxRender rm)
{
    TGfxVtxDyn q[4];
    TGfxMaterial m;
    const float x1 = x + w, y1 = y + h;
    const float hw = 0.5f * (float) s_2d_w, hh = 0.5f * (float) s_2d_h;
    /* the tgfx_2d_begin ortho (pixel -> NDC), evaluated on the CPU because the transport's 2-D branch
     * takes clip-space vertices and an identity `mp`. */
    q[0].x = x / hw - 1.0f;  q[0].y = 1.0f - y / hh;   q[0].u = u0; q[0].v = v0; q[0].z = 0.0f;
    q[1].x = x / hw - 1.0f;  q[1].y = 1.0f - y1 / hh;  q[1].u = u0; q[1].v = v1; q[1].z = 0.0f;
    q[2].x = x1 / hw - 1.0f; q[2].y = 1.0f - y / hh;   q[2].u = u1; q[2].v = v0; q[2].z = 0.0f;
    q[3].x = x1 / hw - 1.0f; q[3].y = 1.0f - y1 / hh;  q[3].u = u1; q[3].v = v1; q[3].z = 0.0f;
    memset(&m, 0, sizeof m);
    m.key.render = (uint16_t) rm;
    m.key.combine = (t != TGFX_NULL) ? (uint16_t) TGFX_CC_MODULATERGBA : (uint16_t) TGFX_CC_PRIMITIVE;
    m.key.flags = (t != TGFX_NULL) ? (uint32_t) (TGFX_MF_CLAMP_S | TGFX_MF_CLAMP_T) : 0u;
    m.tex = t;
    m.tex1 = TGFX_NULL;
    memcpy(m.prim, rgba, 4);
    m.env[0] = m.env[1] = m.env[2] = m.env[3] = 255;
    m.prim_lod = 0;
    m.tex_scale_s = 1.0f; m.tex_scale_t = 1.0f;
    m.tex_q_s = 0.0f; m.tex_q_t = 0.0f;
    { int i; for (i = 0; i < 4; i++) memcpy(q[i].rgba, rgba, 4); }
    /* ★ P5 STEP 6 (iter 309) — `tgfx_draw_dyn_mvp` rejects a NULL `mp` (its top guard), so the old
     * `(const float *) 0` here made every tgfx_2d_quad/tgfx_2d_fill a silent NO-OP on C3D. The
     * QUADS_NDC branch never reads `mp` (it uses its own identity), so pass an explicit identity to
     * satisfy the guard. This is what lets the P5 letterbox band clear reuse this fill path. */
    { static const float ident[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
      tgfx_draw_dyn_mvp(q, 4, &m, ident, TGFX_PRIM_QUADS_NDC); }
}
void tgfx_2d_quad(TGfxTex t, float x, float y, float w, float h,
                  float u0, float v0, float u1, float v1, const uint8_t rgba[4], TGfxRender rm) {
    c3d_2d_quad(t, x, y, w, h, u0, v0, u1, v1, rgba, rm);
}
void tgfx_2d_fill(float x, float y, float w, float h, const uint8_t rgba[4], TGfxRender rm) {
    c3d_2d_quad(TGFX_NULL, x, y, w, h, 0.0f, 0.0f, 0.0f, 0.0f, rgba, rm);
}

/* ★★ P5 STEP 6 (iter 309) — the LETTERBOX band transport. `C3D_FrameBufClear` (what
 * C3D_RenderTargetClear inlines) is a `GX_MemoryFill` over the framebuffer's backing memory, so it
 * ignores the scissor and cannot clear a band (measured: findings/p5-the-c3d-depth-reset-has-its-
 * executor-and-the-band-clear-cannot-be-a-scissored-clear.md). For a letterboxed frame the fog wash is
 * 2-3 bands (black bar / fog band / black bar), so draw each band as an OPAQUE screen-space quad through
 * the same dynamic transport S10/S13 use, STAGED at record time (this runs from tgfx_frame_clear_apply at
 * frame-open) so the quads land in sCmds BEFORE the world's first draw — the stream position the reference
 * arm's fill rects occupied. The frame owner still clears the whole target black first; the quads paint the
 * fog band over it. The black bars need no quad (the clear is already black) but are drawn anyway so the
 * native arm matches the reference's clear-all-bands behaviour exactly.
 *
 * ★ The 2-D render modes disable depth on GL (tgfx_gl.c:1317-1320) but `c3d_plan_build` otherwise takes
 * depth from the interpreter's LIVE word (`s_dp_test`), which at frame-open still holds the PREVIOUS
 * frame's last draw — so depth is forced off here and restored. The band is opaque (alpha 255), so even
 * though PASS_CLD_SURF_2D leaves blending on, src_alpha*1 + dst*0 == the band colour exactly (a
 * mathematical no-op, not a coverage compromise). Viewport/scissor are likewise set full-screen/off and
 * restored, because c3d_dyn_submit records the clip rect from the STORED s_vp/s_sc. */
static void c3d_stage_frame_clear_bands(void)
{
    int i;
    int sv_t = s_dp_test, sv_w = s_dp_write, sv_c = s_cycle_2cyc;
    int sv_vp[4], sv_sc[4];
    if (!s_nat_ready || s_fcbandn <= 0) return;
    memcpy(sv_vp, s_vp, sizeof sv_vp);
    memcpy(sv_sc, s_sc, sizeof sv_sc);
    s_dp_test = 0; s_dp_write = 0; s_cycle_2cyc = 0;   /* a fill rect is 1-cycle, like the reference */
    s_vp[0] = 0; s_vp[1] = 0; s_vp[2] = TGFX_SCREEN_WD; s_vp[3] = TGFX_SCREEN_HT;
    s_sc[0] = s_sc[1] = s_sc[2] = s_sc[3] = 0;
    tgfx_2d_begin(TGFX_SCREEN_WD, TGFX_SCREEN_HT);
    for (i = 0; i < s_fcbandn; i++) {
        uint32_t a8 = c3d_fill5551_to_rgba8(s_fcbands[i].fill5551);
        uint8_t rgba[4];
        rgba[0] = (uint8_t) ((a8 >> 24) & 0xff);
        rgba[1] = (uint8_t) ((a8 >> 16) & 0xff);
        rgba[2] = (uint8_t) ((a8 >>  8) & 0xff);
        rgba[3] = 255;
        tgfx_2d_fill((float) s_fcbands[i].x0, (float) s_fcbands[i].y0,
                     (float) (s_fcbands[i].x1 - s_fcbands[i].x0),
                     (float) (s_fcbands[i].y1 - s_fcbands[i].y0),
                     rgba, TGFX_RM_PASS_CLD_SURF_2D);
    }
    s_dp_test = sv_t; s_dp_write = sv_w; s_cycle_2cyc = sv_c;
    memcpy(s_vp, sv_vp, sizeof sv_vp);
    memcpy(s_sc, sv_sc, sizeof sv_sc);
}
void tgfx_2d_end(void) { }
void tgfx_fullscreen_tint(const uint8_t rgba[4]) { (void)rgba; }

/* ============================ render targets / queries ============================ */
TGfxRT tgfx_rt_create(int w, int h) { (void)w; (void)h; return TGFX_NULL; }
void   tgfx_rt_bind(TGfxRT rt) { (void)rt; }
TGfxTex tgfx_rt_texture(TGfxRT rt) { (void)rt; return TGFX_NULL; }
int    tgfx_occlusion_visible(float sx, float sy, float depth) { (void)sx; (void)sy; (void)depth; return 1; }

#endif /* PLATFORM_3DS */
