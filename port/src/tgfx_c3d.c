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
    /* 3DS-6 (iter 184): a BYTES-ONLY content hash over the decoded RGBA32 (w,h,then the
     * w*h*4 texel bytes, FNV-1a 64). Unlike `hash` (the textload.c content_hash, which also
     * folds the source FORMAT KEY: m_Format/m_WidthShift/m_HeightShift/nBitmap/nPalette — an
     * identity the reference arm never receives), this one is computable IDENTICALLY on the
     * reference (Fast3D) arm from the rgba32 it decodes, so `natdraw thb=` and the reference's
     * `[gbdraw] thb=` are directly comparable: equal => the two arms BOUND the same decoded
     * content to this draw; unequal => different content (or a different texture entirely).
     * 0 = no texels / no texture bound (the one state the reference also prints as 0). */
    uint64_t bhash;
    /* 3DS-6 (iter 188) - the per-channel byte sums of the SAME decoded RGBA32 `bhash` folds, so the
     * bound content can be PRICED (not merely identified) against the reference arm's upload of its
     * texture: sums within a few LSB = the same image arriving through a different quantiser;
     * materially different sums = a different image reached the draw. uint32 is ample (1024*1024*255 < 2^28). */
    uint32_t cr, cg, cb, ca;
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

/* ★ 3DS-6 (iter 148) — THE SAMPLED TEXEL, READ BACK OUT OF THE UPLOADED IMAGE, THE WAY THE PICA READS IT.
 *
 * iter 147 ended with the band's owners MAGNIFYING at `tpp = 0.85, 0.21` texel per capture pixel and the
 * texcoord transform internally consistent (`sc/q = 1/(32*32)`, `bias = 0.5/32`), which retired the whole
 * fetch-QUALITY family on that rect: at <=1 texel/px every bilinear tap comes from level 0, so no mip level
 * and no filter choice can lose energy there. What that leaves is WHICH texel — a decode/upload question,
 * not a sampling one — and the only instrument that separates them is the texture's own bytes.
 *
 * So this is deliberately NOT "the texel at floor(ts*pw)". The surface is REPEAT-wrapped
 * (`[tgfx3ds] wrapc ... nonrepeat=0 of 60`) and the measured coordinate there is NEGATIVE on both axes
 * (`stp=-0.0439,-0.8148`), so the read has to wrap and filter exactly as the sampler does or it reports a
 * texel the GPU never touches: the first cut of this probe clamped to (0,0) and reported texel 0 of a
 * texture whose sample actually sits at texel (30,5). An instrument that answers a different question is
 * precisely the failure this counter family exists to avoid, so the probe is the sampler's own arithmetic:
 * texel-space centre at `ts*pw - 0.5` (bilinear's half-texel convention), a 2x2 tap set, per-axis wrap by
 * the plan's own mode (`plan.wrap_s/.wrap_t`, the `cmToPica` values), and a bilinear blend in source channel
 * order. That is, to within the PICA's fixed-point weights, the sample the fragment receives.
 *
 * The tile index is `c3d_tile_rgba8`'s term for term (8x8 Morton blocks, 64 texels each, block order
 * row-major over (pw/8, ph/8)) and the stored word is ABGR, so `c3d_rgba_to_abgr` (its own inverse) turns
 * it back into the source orientation, whose low byte is R. `c3d_texel_sample` returns 0 for an ABSENCE
 * (no texture, no GPU image, an unallocated slot) so a missing sample can never be read as black. */
static unsigned c3d_texel_word(const C3dTex *t, int tx, int ty)
{
    int x2 = tx & 7, y2 = ty & 7;
    /* The tile order is IDENTICAL for every PICA format (CLAUDE.md's CIA-memory note, and
     * `tools/bake_3ds.py`'s `tile_tex16` relies on the same fact), so only the texel WIDTH and the
     * channel packing differ between the 32-bit path and the pre-swizzled 16-bit tier. */
    int pos = ((ty >> 3) * (t->pw >> 3) + (tx >> 3)) * 64
            + c3d_tile_order[(x2 & 3) + ((y2 & 3) << 2)] + ((x2 >> 2) << 4) + ((y2 >> 2) << 5);
    if (t->swzfmt == TGFX_SWZ_RGB565 || t->swzfmt == TGFX_SWZ_RGBA4) {
        /* 16-bit tier: little-endian u16 words, R in the HIGH bits — the packing
         * `tools/bake_3ds.py`'s `_pack16` writes and `gfx_citro3d.cpp:1115-1121`'s
         * `pica8_to_rgb565`/`pica8_to_rgba4` produce. Expanded to 8 bits per channel, R low byte,
         * which is the orientation `c3d_texel_sample` reads. */
        unsigned v = ((const uint16_t *) t->tex.data)[pos];
        unsigned r, g, b;
        if (t->swzfmt == TGFX_SWZ_RGB565) {
            r = ((v >> 11) & 0x1Fu) * 255u / 31u;
            g = ((v >>  5) & 0x3Fu) * 255u / 63u;
            b = ( v        & 0x1Fu) * 255u / 31u;
        } else {
            r = ((v >> 12) & 0xFu) * 17u;
            g = ((v >>  8) & 0xFu) * 17u;
            b = ((v >>  4) & 0xFu) * 17u;
        }
        return (r & 0xFFu) | ((g & 0xFFu) << 8) | ((b & 0xFFu) << 16);
    }
    return c3d_rgba_to_abgr(((const uint32_t *) t->tex.data)[pos]);
}

/* One axis of wrap, in TEXEL space, in the plan's GPU wrap mode. */
static int c3d_wrap_texel(int i, int n, int mode)
{
    if (n <= 0) return 0;
    if (mode == (int) GPU_REPEAT) {
        int m = i % n; if (m < 0) m += n; return m;
    }
    if (mode == (int) GPU_MIRRORED_REPEAT) {
        int m = i % (2 * n); if (m < 0) m += 2 * n;
        return (m >= n) ? (2 * n - 1 - m) : m;
    }
    if (i < 0) return 0;
    if (i > n - 1) return n - 1;
    return i;
}

static int c3d_texel_sample(TGfxTex h, float ts, float tt, int ws, int wt,
                            unsigned *rgb, int *otx, int *oty)
{
    C3dTex *t;
    float fx, fy, ax, ay;
    int i0, j0, dx, dy;
    unsigned tap[2][2];
    double acc[3] = { 0.0, 0.0, 0.0 };
    if (h <= TGFX_NULL || (int) h > s_ntex) return 0;
    t = &s_textures[(int) h - 1];
    if (!t->used || !t->ok || !t->tex.data || t->pw <= 0 || t->ph <= 0) return 0;
    fx = ts * (float) t->pw - 0.5f;
    fy = tt * (float) t->ph - 0.5f;
    i0 = (int) floorf(fx); j0 = (int) floorf(fy);
    ax = fx - (float) i0;  ay = fy - (float) j0;
    if (ax < 0.0f) ax = 0.0f; if (ax > 1.0f) ax = 1.0f;
    if (ay < 0.0f) ay = 0.0f; if (ay > 1.0f) ay = 1.0f;
    for (dy = 0; dy < 2; dy++)
        for (dx = 0; dx < 2; dx++)
            tap[dy][dx] = c3d_texel_word(t, c3d_wrap_texel(i0 + dx, t->pw, ws),
                                            c3d_wrap_texel(j0 + dy, t->ph, wt));
    for (dy = 0; dy < 2; dy++) {
        double wy = (dy ? ay : 1.0f - ay);
        for (dx = 0; dx < 2; dx++) {
            double wgt = wy * (double) (dx ? ax : 1.0f - ax);
            acc[0] += wgt * (double) (tap[dy][dx] & 0xFFu);
            acc[1] += wgt * (double) ((tap[dy][dx] >> 8) & 0xFFu);
            acc[2] += wgt * (double) ((tap[dy][dx] >> 16) & 0xFFu);
        }
    }
    if (rgb) {
        unsigned r = (unsigned) (acc[0] + 0.5), g = (unsigned) (acc[1] + 0.5), b = (unsigned) (acc[2] + 0.5);
        if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255;
        *rgb = (r << 16) | (g << 8) | b;
    }
    if (otx) *otx = c3d_wrap_texel(i0, t->pw, ws);
    if (oty) *oty = c3d_wrap_texel(j0, t->ph, wt);
    return 1;
}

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

/* 3DS-6 (iter 184): FNV-1a 64 over (w,h, the w*h*4 decoded RGBA32 bytes). Same function the
 * reference arm applies to `rgba32` at upload (gfx_citro3d_upload_texture) so the two per-draw
 * identity fields (`natdraw thb=` / `[gbdraw] thb=`) share one definition. Returns 0 for a
 * missing/empty texture so "absent" and "content hash 0" cannot be confused for a real match. */
static uint64_t c3d_bytes_hash(int w, int h, const void *texels) {
    if (!texels || w <= 0 || h <= 0) return 0;
    const unsigned char *bp = (const unsigned char *) texels;
    uint64_t x = 1469598103934665603ULL;              /* FNV offset basis */
    x ^= (uint64_t)(uint32_t) w;      x *= 1099511628211ULL;
    x ^= (uint64_t)(uint32_t) h;      x *= 1099511628211ULL;
    long n = (long) w * h * 4;
    for (long k = 0; k < n; k++) { x ^= bp[k]; x *= 1099511628211ULL; }
    return x;
}

/* 3DS-6 (iter 188): per-channel byte sums of the decoded RGBA32 - the SAME quantity the reference arm
 * already prints as `[gbitx] r= g= b= a=`, so the two arms' bound content can be priced, not just hashed. */
static void c3d_bytes_sums(int w, int h, const void *texels, uint32_t *r, uint32_t *g, uint32_t *b, uint32_t *a) {
    *r = *g = *b = *a = 0;
    if (!texels || w <= 0 || h <= 0) return;
    const unsigned char *bp = (const unsigned char *) texels;
    unsigned long long sr = 0, sg = 0, sb = 0, sa = 0;
    long n = (long) w * h;
    for (long k = 0; k < n; k++) { sr += bp[4*k+0]; sg += bp[4*k+1]; sb += bp[4*k+2]; sa += bp[4*k+3]; }
    *r = (uint32_t) sr; *g = (uint32_t) sg; *b = (uint32_t) sb; *a = (uint32_t) sa;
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
    /* 3DS-6 census (iter 170): per-channel byte sums of the DECODED RGBA32 the native arm uploads,
     * keyed by content hash, so the reference arm's [gbitx] line for the same texture can be diffed
     * offline. Gated on `debug 1` (the on-device instrument channel) and reached only for NEW
     * textures (the dedup hit above returns early), so a level's distinct texture set appears once. */
    {   extern int g_cfg_debug;
        static int s_txn = 0;
        if (g_cfg_debug && texels && w > 0 && h > 0 && s_txn < 200) {
            const unsigned char *bp = (const unsigned char *) texels;
            unsigned long long r = 0, g = 0, b = 0, a = 0;
            int k, n = w * h;
            char line[176];
            for (k = 0; k < n; k++) {
                r += bp[4*k+0]; g += bp[4*k+1]; b += bp[4*k+2]; a += bp[4*k+3];
            }
            s_txn++;
            snprintf(line, sizeof line,
                     "[nattx] w=%d h=%d hsh=%016llx n=%d r=%llu g=%llu b=%llu a=%llu",
                     w, h, (unsigned long long) content_hash, n, r, g, b, a);
            plat3dsBootLog(line);
        }
    }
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
            /* The bytes hash + channel sums feed only the debug census ([nattx]/natdraw
             * thb lines, themselves debug-gated); computing them per texture in play
             * builds was pure diagnostic tax on every create. */
            { extern int g_cfg_debug;
              if (g_cfg_debug) {
                  t->bhash = c3d_bytes_hash(w, h, texels);
                  c3d_bytes_sums(w, h, texels, &t->cr, &t->cg, &t->cb, &t->ca);
              } }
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

/* ★ 3DS-6 (iter 178) — WHICH OF THE REFERENCE'S THREE TEV CHAINS WOULD THIS COMBINER SELECT?
 *
 * The Citro3D reference builds three chains (`env`/`envC`/`envS`, gfx_citro3d.cpp:833/:836/:839) and
 * picks one per DRAW (:2170 `chainSel`), because PICA interpolates exactly ONE colour. The native
 * planner has no such choice: it always sends the shade to `GPU_PRIMARY_COLOR` (interpolated) and the
 * constants to `GPU_CONSTANT`. Iter 177 showed the two rule SETS agree on every operand the band
 * owners read, but the chain SELECTION is a state fact those rules cannot express — so it is measured
 * here, from the same two inputs the reference uses:
 *
 *   cyc1UsesI2  = cycle 1 names the shade (Turok's combiners put the shade at INPUT_2 when it is there:
 *                 cc=12 rgb names LOD_FRACTION at INPUT_1 and SHADE at INPUT_2; cc=13 never names it)
 *   i2Varies    = does that lane vary across this batch
 *
 * `envC` (flat INPUT_2 folded to a constant) is only reachable when `i2Varies` is false, so it can
 * only fire on a batch where the lane is uniform — where interpolating a constant and folding it agree
 * bit-for-bit. This field therefore BOUNDS the chain question instead of assuming it: `ref=1` (envC)
 * is a draw the reference flattens and the native arm interpolates with provably equal value; `ref=2`
 * (envS) is a draw both arms interpolate. `lit` qualifies the evidence: on a lit draw this file's
 * `cn` lane is an int8 NORMAL, and the shade is a function of it alone (frozen light set, iter 156),
 * so a CONSTANT normal proves a constant shade (sound); a varying normal is only a bound in the other
 * direction, and is reported as `envS` — the reading that can be wrong in the direction that matters.
 * ★ 3DS-6 (iter 141)'s `c3d_census_shade` walks the same lane with the shading formula; this is the
 * cheap per-draw bound the chain question needs, not a second shading model. */
static int c3d_ref_chain(const unsigned char sel[16], int two_cyc, const float *v, int n)
{
    int i, uses_i2 = 0, lane_const = 1;
    /* ★ `two_cyc` is the FLAG the planner itself takes (`s_cycle_2cyc`, 0/1), not a cycle count — the
     * first cut of this field declared it as a count and compared `ncyc < 2`, which is TRUE for a
     * 0/1 flag and made every draw report `ref=0`. Caught by printing the field at STAGING time
     * (`refstage i=1 cc=12 ref=0 n=24 ncyc=2 sz=772`) beside the raw selector row
     * (`selr row=2,1,13,1,2,1,0,1,0,31,4,31,7,7,7,4`): the row contains SHADE and the plan was built
     * with two cycles, so a 0 could only be the guard. */
    if (!two_cyc) return 0;                       /* a one-cycle combiner has no cycle-1 INPUT_2 */
    for (i = 0; i < 4; i++)
        if (sel[8 + i] == G_CCMUX_SHADE || sel[12 + i] == G_ACMUX_SHADE) { uses_i2 = 1; break; }
    if (!uses_i2) return 0;                       /* 'env' — the reference's stable normal-geometry path */
    for (i = 1; i < n && lane_const; i++)
        if (v[i * 10 + 6] != v[6] || v[i * 10 + 7] != v[7] ||
            v[i * 10 + 8] != v[8] || v[i * 10 + 9] != v[9]) lane_const = 0;
    return lane_const ? 1 : 2;                    /* 1 = envC (flat lane), 2 = envS (varying lane) */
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
static uint32_t c3d_stage_const(const C3dMatPlan *p, int idx, const TGfxMaterial *m)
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
        ca = (p->fog == 2 && p->fog_alpha >= 0)
               ? (((uint32_t) (p->fog_alpha & 0xff) << 24) | 0x00FFFFFFu)
               : cv;
        return (cv & 0x00FFFFFFu) | (ca & 0xFF000000u);
    }
    cv = c3d_const_abgr(rc != C3D_S_UNSUP ? rc : ac, prim, env);
    ca = (ac != C3D_S_UNSUP) ? c3d_const_abgr(ac, prim, env) : cv;
    return (cv & 0x00FFFFFFu) | (ca & 0xFF000000u);
}

static void c3d_mat_apply(const C3dMatPlan *p, const TGfxMaterial *m)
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
            cval = neutralised ? 0xFFFFFFFFu : c3d_stage_const(p, i, m);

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
    c3d_mat_apply(&p, m);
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
        c3d_mat_apply(&p, &m);                    /* first apply: fills the shadow */
        w0 = s_wr_tev + s_wr_state;
        c3d_mat_apply(&p, &m);                    /* identical plan: must write nothing */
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
/* ★ 3DS-6 (iter 161) — what the Fast3D arm decided for ITS OWN draws this frame (port/fast3d/
 * gfx_citro3d.cpp, counted where `cmd->perDrawFog`/`perVertexFog` are set). Read by the census
 * (`natfogref`, beside `natfogc`) and cleared from the same frame boundary, so the two answer the same
 * question about one frame. */
extern void gfx_citro3d_fog_population(int *pd, int *pv, int *hw, int *en, int *n);
extern void gfx_citro3d_fog_population_reset(void);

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
static int c3d_nat_fog_alpha(const float *v, int n, const float *mp, int *spread_out)
{
    C3D_Mtx mvp, mono;
    float sum = 0.0f, fmin = 1e30f, fmax = -1e30f;
    int i, cnt = 0, step, out;
    if (spread_out) *spread_out = -1;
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
        {
            float ff = c3d_fog_factor(2.0f * (cz / cw) + 1.0f) * 255.0f;
            sum += ff;
            /* ★ 3DS-6 (iter 174): the per-draw factor is ONE byte for the whole draw, so the amount of
             * gradient it discards is exactly max(f)-min(f) over the same sampled vertices the average
             * is taken over. Returned to the caller for the frame census; the reduction itself is
             * unchanged, so an armed spread census cannot move a pixel. */
            if (ff < fmin) fmin = ff;
            if (ff > fmax) fmax = ff;
        }
        cnt++;
    }
    if (!cnt) return -1;
    if (spread_out && fmax >= fmin) *spread_out = (int) (fmax - fmin + 0.5f);
    out = (int) (sum / (float) cnt + 0.5f);
    if (out < 0) out = 0;
    if (out > 255) out = 255;
    return out;
}

/* ★ 3DS-6 (iter 147) — THE UV-PLACEMENT RECORD, per material.
 *
 * iter 146 left the residual as "textured draws lose 20-60 % of their pooled high-pass energy, flat draws
 * score 1.00". Identity on flat draws plus a proportional loss on textured ones is a SAMPLING statement, and
 * the one sampling input neither arm had ever printed for a given draw is its texcoord transform: the scale
 * (which already carries the padded-dimension correction `us`/`vs`), the half-texel bias, the integer-texel
 * quantiser, and the texture's own uploaded vs real dimensions. A scale that is off by any factor smears
 * texels — flat surfaces stay identical (nothing to smear) while textured ones lose exactly the detail energy
 * the table measured. So the lanes are recorded here, at the one place they are resolved, and printed beside
 * the owner table by c3d_census_report: one boot then says whether the native arm's texcoord transform is the
 * reference's, and if not, by which of the five numbers. */
typedef struct {
    float sc_s, sc_t;      /* uvx[0].xy as uploaded == tex_scale * (w/pw, h/ph) */
    float bi_s, bi_t;      /* uvx[0].zw == the half-texel centre offset, 0.5/pw, 0.5/ph */
    float q_s, q_t;        /* uvx[1].xy == the integer-texel quantiser (0,0 = no quantiser) */
    float us, vs;          /* the pad correction, printed apart from sc so a factor is readable */
    int   w, h, pw, ph;    /* real x padded texel dimensions */
    int   mip, point;      /* plan.mip (may sample a chain) / TEX_POINT (sampler should be NEAREST) */
} C3dUvDbg;

#define MAX_NAT_MATS 256        /* initial registry capacity; grows on demand (below) */
#define MAX_NAT_MATS_HARD 4096  /* growth ceiling: ~760B/entry, so ~3MB of main heap worst case */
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
/* hash/ref_chain lead the struct so a probe that only needs the prefilter touches the entry's first cache
 * line. item 3 (MATREG-LOOKUP): `hash` is the 32-bit word hash (tgfx_matreg.h), not the old FNV-64. */
typedef struct { uint32_t hash; int ref_chain; C3dMatPlan plan; TGfxMaterial mat; C3dUvDbg uv; C3dLitSet lit; } C3dNatMat;
#include "tgfx_matreg.h"
/* item 3: per-frame open-addressing index over s_nat_mats (slot = (hash>>16)<<16 | (idx+1), 0 = empty).
 * Sized 2x the registry capacity (power of two) so the load stays <= 0.5; NULL = fall back to the scan. */
static uint32_t *s_matreg_tab;
static unsigned  s_matreg_mask;       /* table size - 1 */
static int       s_matreg_last = -1;  /* registry index the previous draw resolved to */
/* The registry grows geometrically instead of dropping draws at a fixed cap.
 * The old static 256-entry cap silently omitted every draw whose frozen state
 * was the 257th distinct one in a frame (the temple logs' 'NO PLAN matcount=256'
 * class): effect-heavy frames with per-draw fog/alpha/light variants reach it.
 * Growth is bounded by MAX_NAT_MATS_HARD; beyond that, draws are rejected and
 * counted (s_nat_mat_rejects) rather than silently dropped. */
static C3dNatMat *s_nat_mats;
static int       s_nat_mat_count;
static int       s_nat_mat_cap;
static unsigned  s_nat_mat_rejects;
/* ★ 3DS-6 (iter 157) — THE INSTRUMENT'S OWN CLOCK, SO A LINE SET BELONGS TO ONE FRAME.
 * Measured defect (iter 156 §4/§5): the `vmd`/`bandd`/`NO PLAN` lines were capped by function-local
 * `static int` counters that nothing ever reset, so their eight lines were the FIRST eight qualifying draws
 * of the whole process — arbitrarily far from the `capture_frame` the census and the PPM are keyed to —
 * and the resulting "four materials appear twice" reading could not be told from one draw per frame
 * repeated across frames. A per-frame ordinal (this draw is the N-th staged draw of frame F) plus a
 * per-frame cap reset makes the reading a fact: the same ordinal twice in one frame is two draws.
 * `s_cen_report_calls` is the other half of the check — 2 means the duplication was the report running
 * twice over one list, 1 means the list itself holds both. */
static int       s_cen_frame_draw;      /* 1-based ordinal of the staged draw within this frame */
static int       s_cen_report_calls;    /* c3d_census_report invocations for the frame being reported */
static int       s_cen_blog;            /* per-frame line caps: bandd / vmd / NO PLAN */
static int       s_cen_vmlog;
static int       s_cen_nomat;
static int       s_cen_slog;            /* iter 175: the striped (stripe-owner) line cap */
/* ★ 3DS-6 (iter 130) — how many staged plans this frame asked for a non-REPEAT wrap. Printed by the
 * per-frame census; it is the number that says whether the wrap rule can move any pixel at all. */
static int       s_wrap_nr;
/* ★ 3DS-6 (iter 133) — how many staged plans asked PICA to cull this frame, and which mode asked.
 * An arm that changes a GPU state without a number attached cannot be told apart from an arm that did
 * not run at all (the 3DS-6 instrument rule). */
static int       s_cull_nr;
/* ★ 3DS-6 (iter 137) — the near-plane leg (see tgfx_draw_mesh_mvp): draws dropped / counted. */
static int       s_near_skip, s_near_strad;
/* ★ 3DS-6 (iter 135) — how many staged plans this frame ask for a MIP-CHAIN sample (NO_MIP clear,
 * i.e. an MM16RGBA section). The population is the whole question: the native sampler cannot express a
 * level-0-vs-mip-level difference for a texture that owns no chain, so if this number is 0 the residual
 * cannot be a mip disagreement and the next lever is elsewhere; if it is a large share of the draws then
 * a chain is worth building. Printed by the per-frame census beside `wrapc`. */
static int       s_mip_nr;
/* ★ 3DS-6 (iter 160) — the ALPHA-CUTOFF population, by threshold. `at_ref` is a number now (it was a
 * 0/1 enable flag), so the frames where this matters can be counted instead of assumed: `cut` =
 * texedge cutouts (0xC0, the reference's own value), `zc` = zero-coverage discards (0x00), `mask` =
 * the MATERIAL_MASK threshold (0x08), `off` = no test. Printed beside `natmipc`; it exists because
 * iter 160 predicted the stripe's residual was the texedge cutoff and the only honest way to read the
 * resulting A/B (72 px of 96 000 moved) was to know how many draws carry the cutoff at all. */
static int       s_nat_cut, s_nat_zc, s_nat_mask, s_nat_atoff;
/* ★ 3DS-6 (iter 139) — which fog CHANNEL each staged plan ended up with (0 = no fog stage, 1 =
 * per-vertex factor on PRIMARY.a, 2 = per-DRAW factor in the stage constant). The residual measured in
 * findings/3ds6-the-residual-is-a-contrast-loss-in-the-viewmodel-band.md is a mix toward a constant at a
 * per-draw fraction, which is what mode 2 produces, so the population is the falsifiable half: if the
 * band's draws are all mode 1 the fog channel is not the residual. Printed by the per-frame census. */
static int       s_nfog_pv, s_nfog_pd, s_nfog_off;   /* NOT s_fog_*: those are the interpreter's fog
                                                        * offset/shadow (tgfx_set_fog) — a duplicate
                                                        * tentative `static int` name silently shares the
                                                        * object in C, which zeroed the fog offset. */
/* ★ 3DS-6 (iter 140) — how many staged plans place the fog stage BEFORE the combiner (the
 * reference's position, see c3d_plan_fog_first). Levered by `turok.cfg nativefogpre`; printed beside
 * `pervertex`/`perdraw` so "the arm moved no pixel" can be told from "the arm was never taken". */
static int       s_nfog_pre;
/* ★ 3DS-6 (iter 174) — THE PER-DRAW FOG FACTOR'S SPREAD, the unit iter 173 named as its falsifiable next.
 * iter 173 measured that mirroring the reference's fog-lane rule (`nativefogref 1`) engages on the four
 * cc=13 translucent draws and moves the frame by +0.0136 luma. That null has two possible readings and the
 * spread separates them: (a) those draws span almost no fog distance, so the flat factor equals the
 * gradient it replaced and the lane is value-neutral on this frame — the draws land in the sub-1/255
 * bucket; (b) the draws DO carry a wide factor and the flat lane really discards it, so the residual in
 * those pixels is the texel value, not the fog. Buckets are in 1/255 units of the factor, from the same
 * reduction `c3d_nat_fog_alpha` already performs (added `spread_out`), so an armed census is inert. */
static int       s_nfog_pd_sp_le1, s_nfog_pd_sp_le4, s_nfog_pd_sp_le16, s_nfog_pd_sp_le32,
                 s_nfog_pd_sp_gt32, s_nfog_pd_sp_max;
/* per-frame cap for the per-draw mode-2 lines (`natfogd`), so the census stays one frame's worth */
static int       s_nfog_pd_log;

/* (defined with the 3DS-6 owner-lattice instrument, below the census) */
static void c3d_owner_dump(void);
static void c3d_census_report(void);
/* ★ 3DS-6 (iter 172) — `natfogref`, split out of `c3d_census_report` and called from the FRAME BOUNDARY
 * instead. Why: `c3d_census_report` opens with `if (!s_cen.draws) return;`, so in arm A (`native 0`,
 * every draw through Fast3D) it never ran — which is why `natfogref` has only ever been read in arm B,
 * where the reference is left with the handful of cmds the mask does not claim and therefore describes
 * *not the world* (ab/AB-3DS.md, iter 161). The reference's own world fog split is the datum the banner
 * pair exists to compare, and it is only observable on the arm the census refused to print for. */
static void c3d_fogref_report(void);
static void c3d_census_patch_reset(void);
static void c3d_census_frame_clear(void);
static int  s_own_frames;
static int  s_natcen_plog, s_natcen_plog12, s_natcen_plog13, s_natcen_want;
/* iter 211: the shade-input census's per-frame line cap (see `s_shd2`). Declared here because the frame
 * boundary that re-arms it (tgfx_c3d_native_frame_reset) sits above the census's own definitions. */
static int  s_shdin_log;

/* The port's RENDER frame index (port/src/turok_gfx.c) — the index `turok.cfg capture_frame` and the
 * PC `TUROK_CAPTURE_FRAME` are both keyed to, so a per-frame instrument can name the captured frame. */
extern int turokGfxRenderFrame(void);

/* Called by gfx_citro3d.cpp end_frame beside `sNatDrawCount = 0`: the retained plans are per FRAME. */
/* Frame-scoped texture owner: staged draws adopt their textures under this token so a
 * texture named by a queued draw cannot be freed between staging and execution (the
 * owner flush runs at the end of native replay, before the queued cmds execute in
 * end_frame). The token is released by this reset (it runs in
 * end_frame, after this frame's cmds executed) and the release is only QUEUED; the refs drop at the
 * next owner flush, the end of the following frame's replay, whose staged draws have re-adopted
 * what they still use. */
static const char s_frame_tex_owner_token;
#define C3D_FRAME_TEX_OWNER ((const void *) &s_frame_tex_owner_token)

void tgfx_c3d_native_frame_reset(void)
{
    HWI_CNT(HWC_MATS, s_nat_mat_count);     /* INSTR: distinct materials this frame, read before the clear below */
    HWI_CNT(HWC_BEHIND, s_near_skip);       /* INSTR: meshes dropped wholly behind the eye */
    tgfx_owner_release(C3D_FRAME_TEX_OWNER);
    c3d_texpool_frame();
    c3d_ret_reclaim();
    /* ★ 3DS-6 (iter 150) — THE CENSUS IS NOW A FRAME CENSUS, AND IT DESCRIBES THE CAPTURED FRAME.
     *
     * Two defects, both measured on the shipped instrument rather than guessed:
     *  (a) `c3d_census_report` ran at the end of every native draw but printed once per 60 CALLS, and
     *      `s_cen` was only cleared after a print — so what the `census`/`bandc`/`natshade` lines
     *      described was "the last 60 draws", while `wrapc`/`natnear`/`natmipc`/`natfogc` are cleared
     *      per FRAME (below). The line set mixed two different accumulation windows;
     *  (b) the report's index `f` was its own call counter, not the render frame, so no census line could
     *      be matched to the PPM the parity harness captured at `capture_frame` — every 3DS-6 attribution
     *      had to assume the scene was stationary for the ~1 s between them.
     * Both are fixed by one move: report at the FRAME BOUNDARY (here, where the frame's draws have all
     * been staged and replayed) and select the frame explicitly. With `turok.cfg capture_frame N` set, the
     * census prints for exactly frame N — the frame `turokGfxEndFrame` writes to `frame_capture.ppm` — so
     * the population and the pixels describe the same image. Without a capture_frame the old ~1 s cadence
     * is kept as a diagnostic, but now per frame. `debug 1` only; a play build logs nothing. */
    { extern int g_cfg_capture_frame; extern int g_cfg_debug; extern int g_cfg_nocensus;
      int rf = turokGfxRenderFrame();
      int locked = g_cfg_capture_frame >= 0;
      int want = locked ? (rf == g_cfg_capture_frame) : 1;
      /* iter 172: the reference's census is NOT native-only — it is read before `c3d_census_report`'s
       * `!s_cen.draws` guard so an all-Fast3D arm (arm A) still prints it. See its own declaration. */
      if (g_cfg_debug && !g_cfg_nocensus && want) { c3d_fogref_report(); c3d_census_report(); }
      if (g_cfg_debug && !g_cfg_nocensus && (locked ? want : (s_own_frames % 300 == 0))) c3d_owner_dump();
      /* iter 185: re-arm the native binding census for THIS frame (see s_natcen_want's declaration). */
      s_natcen_want = (g_cfg_debug && (locked ? want : (s_own_frames % 300 == 0))) ? 1 : 0;
      s_natcen_plog = s_natcen_plog12 = s_natcen_plog13 = 0;
      /* iter 211: same cadence for the shade-input lines — one captured frame's worth. */
      s_shdin_log = 0;
    }
    /* Registry ceiling/OOM rejections were a counter with no reader: a draw at
     * the 4097th distinct state vanished with only a debug-capped NO PLAN line.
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
    s_own_frames++;
    /* The census grids (~30 KB of s_pat/s_own*) and s_cen/s_shd are written ONLY under
     * `g_cfg_debug && !g_cfg_nocensus` (c3d_census_draw/_shade/_patch/_owner call sites) and read only by
     * the report under the same gate, so clearing them when no census can run is dead work. */
    { extern int g_cfg_debug, g_cfg_nocensus;
      if (g_cfg_debug && !g_cfg_nocensus) {
          c3d_census_patch_reset();
          /* the per-frame half of the census now shares the frame boundary with the per-frame counters below */
          c3d_census_frame_clear();
      } }
    s_nat_mat_count = 0; s_wrap_nr = 0; s_cull_nr = 0; s_mip_nr = 0;
    if (s_matreg_tab) memset(s_matreg_tab, 0, (size_t) (s_matreg_mask + 1) * sizeof(uint32_t));
    s_matreg_last = -1;
    s_nat_cut = s_nat_zc = s_nat_mask = s_nat_atoff = 0;
    s_near_skip = 0; s_near_strad = 0;
    /* iter 157: the instrument's own clock/caps share the frame boundary with everything above, so the
     * lines it prints name THIS frame's draws (see the block comment at s_cen_frame_draw). The report
     * call counter is cleared after the report (above) has already read it. */
    s_cen_frame_draw = 0; s_cen_report_calls = 0;
    s_cen_blog = 0; s_cen_vmlog = 0; s_cen_nomat = 0; s_cen_slog = 0;
    s_nfog_pv = s_nfog_pd = s_nfog_off = 0; s_nfog_pre = 0;
    s_nfog_pd_sp_le1 = s_nfog_pd_sp_le4 = s_nfog_pd_sp_le16 = s_nfog_pd_sp_le32 = 0;
    s_nfog_pd_sp_gt32 = 0; s_nfog_pd_sp_max = 0; s_nfog_pd_log = 0;
    /* iter 161: the Fast3D arm's own fog tally is zeroed here too, so `natfogc` and `natfogref` always
     * describe one frame (both are read by the report at the top of this function). */
    gfx_citro3d_fog_population_reset();
}

/* ---- item 3 (MATREG-LOOKUP): confirm / fallback scan / table maintenance ---- */
_Static_assert((sizeof(C3dMatPlan) & 3) == 0 && (sizeof(TGfxMaterial) & 3) == 0 && (sizeof(C3dLitSet) & 3) == 0,
               "matreg hash walks 32-bit words");
static int c3d_matreg_slot = -1;   /* empty slot the probe ended on (valid only until the next insert/grow) */
static int c3d_matreg_confirm(const C3dNatMat *o, const C3dNatMat *c)
{
    return o->hash == c->hash && o->ref_chain == c->ref_chain
        && memcmp(&o->plan, &c->plan, sizeof c->plan) == 0
        && memcmp(&o->mat, &c->mat, sizeof c->mat) == 0
        && memcmp(&o->lit, &c->lit, sizeof c->lit) == 0;
}
/* Linear first-match scan; used only when the lookup table could not be allocated. */
static int c3d_matreg_scan_fallback(const C3dNatMat *c)
{
    int i;
    for (i = 0; i < s_nat_mat_count; i++)
        if (c3d_matreg_confirm(&s_nat_mats[i], c)) return i;
    return -1;
}
static void c3d_matreg_insert(int idx, uint32_t hash, int slot)
{
    if (!s_matreg_tab) return;
    if (slot < 0) {
        slot = (int) (hash & s_matreg_mask);
        while (s_matreg_tab[slot]) slot = (int) (((unsigned) slot + 1) & s_matreg_mask);
    }
    s_matreg_tab[slot] = (hash & 0xFFFF0000u) | (uint32_t) (idx + 1);
}
/* Size the table to >= 2x the registry capacity and re-index the live entries. */
static void c3d_matreg_rebuild(int cap)
{
    unsigned sz = 16;
    uint32_t *nt;
    int i;
    while (sz < (unsigned) cap * 2u) sz <<= 1;
    nt = (uint32_t *) realloc(s_matreg_tab, (size_t) sz * sizeof(uint32_t));
    if (!nt) { free(s_matreg_tab); s_matreg_tab = NULL; return; }   /* scan fallback */
    s_matreg_tab = nt; s_matreg_mask = sz - 1;
    memset(nt, 0, (size_t) sz * sizeof(uint32_t));
    for (i = 0; i < s_nat_mat_count; i++) c3d_matreg_insert(i, s_nat_mats[i].hash, -1);
}

/* Build + retain the plan for a queued native draw. Returns a 1-based index (0 = not stageable), which
 * is what the queued cmd carries — the array is the backend's, so the cmd only has to name an entry. */
static int c3d_native_stage_mat(const TGfxMaterial *m, const float *v, int n, const float *mp)
{
    C3dMatPlan p;
    C3dNatMat *e;
    TGfxMaterial cm;
    if (!m || m->key.combine >= TGFX_CC_COUNT) return 0;
    /* Canonicalize the semantic material at the backend boundary. Some producers
     * build TGfxMaterial on the stack and historically left tex1 and the padding
     * after prim_lod unset. Those bytes must not become registry state, a hash
     * input, an owner-ledger handle, or a unit-1 binding. Fields are copied one by
     * one into a zeroed record; tex1 survives only when TGFX_MF_TEX1 says the
     * combiner actually samples TEXEL1. This makes identical semantic draws share
     * one registry entry regardless of caller stack residue. */
    memset(&cm, 0, sizeof cm);
    cm.key = m->key;
    cm.tex = m->tex;
    cm.tex1 = (m->key.flags & TGFX_MF_TEX1) ? m->tex1 : TGFX_NULL;
    memcpy(cm.prim, m->prim, sizeof cm.prim);
    memcpy(cm.env, m->env, sizeof cm.env);
    cm.prim_lod = m->prim_lod;
    cm.tex_scale_s = m->tex_scale_s;
    cm.tex_scale_t = m->tex_scale_t;
    cm.tex_q_s = m->tex_q_s;
    cm.tex_q_t = m->tex_q_t;
    m = &cm;
    /* (no early cap return: a full registry can still serve a dedup hit below) */
    {   /* turok.cfg `nativefog` (-1 = the plan decides). 
         * 3DS-6 (iter 139) — this exists because the residual measured in
         * findings/3ds6-the-residual-is-a-contrast-loss-in-the-viewmodel-band.md is a MIX TOWARD A
         * CONSTANT at a per-draw fraction (residual crosses zero at luma ~56, vanishes on the flat sky
         * patch at mae 0.15) while the band's local gradient energy is HALF the reference's. A per-DRAW
         * fog factor is exactly that operator: one average per section replaces the gradient. Making the
         * fog stage switchable turns that from a hypothesis into an arm. */
        extern int g_cfg_nativefog, g_cfg_nativefogpre;
        int fm = c3d_mat_wants_fog(m) ? 1 : 0;
        if (g_cfg_nativefog >= 0) fm = g_cfg_nativefog;
        /* ★ 3DS-6 (iter 140): the reference mixes the fog into the TEXEL, this planner appended it after
         * the combiner (see c3d_plan_fog_first). `nativefogpre 1` is the reference-shaped arm. */
        c3d_plan_build(m, g_turok_cc_selectors[m->key.combine], s_cycle_2cyc,
                       s_dp_test, s_dp_write, s_dp_cmp, fm, g_cfg_nativefogpre ? 1 : 0,
                       s_dp_srcprim, s_dp_zmode, &p);
    }
    /* 3DS-3d: the per-draw factor, only for the plan that needs it (mode 2). iter 174: the same call now
     * also hands back the factor's spread over the sampled vertices, tallied for the frame census. */
    if (p.fog == 2) {
        int sp = -1;
        p.fog_alpha = c3d_nat_fog_alpha(v, n, mp, &sp);
        if (sp >= 0) {
            if (sp <= 1)       s_nfog_pd_sp_le1++;
            else if (sp <= 4)  s_nfog_pd_sp_le4++;
            else if (sp <= 16) s_nfog_pd_sp_le16++;
            else if (sp <= 32) s_nfog_pd_sp_le32++;
            else               s_nfog_pd_sp_gt32++;
            if (sp > s_nfog_pd_sp_max) s_nfog_pd_sp_max = sp;
        }
        /* The histogram says a draw carries a factor ramp; only the MEAN says how much fog that ramp is
         * a ramp OF. A draw whose factor averages 0 has no fog to lose, so both numbers are printed
         * together or the bucket cannot be read (iter 174). Debug-only lines: "debug 1", capped per frame. */
        { extern int g_cfg_debug, g_cfg_capture_frame;
          int rf = turokGfxRenderFrame();
          /* Same frame selection the census uses: the captured frame when one is locked, else the
           * diagnostic cadence. Without this the line would print for every one of the 300 frames the
           * harness runs and the per-line SD log write would dominate the boot (and bury the frame). */
          int want = (g_cfg_capture_frame < 0) ? (s_own_frames % 300 == 0)
                                                : (rf == g_cfg_capture_frame);
          if (g_cfg_debug && want && s_nfog_pd_log < 8 && p.fog_alpha >= 0) {
              char ln[160];
              s_nfog_pd_log++;
              snprintf(ln, sizeof ln, "[tgfx3ds] natfogd ord=%d alpha=%d spread=%d nv=%d",
                       s_nat_mat_count + 1, p.fog_alpha, sp, n);
              plat3dsBootLog(ln);
          }
        }
    }
    /* ★ Dedup by frozen state. The registry was append-only per frame: every draw took a
     * fresh slot even when its plan, material, light set and chain were identical to the
     * previous draw's, so a frame staging more than MAX_NAT_MATS draws (the key-temple
     * cinematic stages ~380) silently dropped every draw past the cap — geometry missing
     * in rectangles (the temple black rectangle / pop-in class). Identical frozen state
     * replays identically, so share the slot; the cap remains as a backstop for genuinely
     * distinct state. Compared field-group-wise (plan is memset at build; the material is
     * compared whole — a padding mismatch only costs a missed share, never a wrong one). */
    {
        C3dNatMat cand;
        int i, hit = -1;
        memset(&cand, 0, sizeof cand);
        cand.plan = p;
        /* Field-wise, not struct assignment: C does not promise that assignment
         * canonicalizes representation padding, and cand was zeroed above. */
        cand.mat.key = m->key;
        cand.mat.tex = m->tex;
        cand.mat.tex1 = m->tex1;
        memcpy(cand.mat.prim, m->prim, sizeof cand.mat.prim);
        memcpy(cand.mat.env, m->env, sizeof cand.mat.env);
        cand.mat.prim_lod = m->prim_lod;
        cand.mat.tex_scale_s = m->tex_scale_s;
        cand.mat.tex_scale_t = m->tex_scale_t;
        cand.mat.tex_q_s = m->tex_q_s;
        cand.mat.tex_q_t = m->tex_q_t;
        cand.ref_chain = c3d_ref_chain(g_turok_cc_selectors[m->key.combine], s_cycle_2cyc, v, n);
        cand.lit.n = s_light_n;
        cand.lit.amb[0] = s_lit_amb[0]; cand.lit.amb[1] = s_lit_amb[1]; cand.lit.amb[2] = s_lit_amb[2];
        for (i = 0; i < 4; i++) {
            cand.lit.dir[i][0] = s_lit_coeff[i][0]; cand.lit.dir[i][1] = s_lit_coeff[i][1];
            cand.lit.dir[i][2] = s_lit_coeff[i][2];
            cand.lit.col[i][0] = s_lit_col[i][0];   cand.lit.col[i][1] = s_lit_col[i][1];
            cand.lit.col[i][2] = s_lit_col[i][2];
        }
        cand.lit.lk_valid = s_lookat_valid;
        memcpy(cand.lit.lk, s_lookat, sizeof cand.lit.lk);
        /* Hash first: the linear scan with four struct memcmps per entry was ~95% of
         * material staging time in dense frames (measured with sub-timers around
         * c3d_native_stage_mat on the temple cinematic: per 512 draws, plan build
         * ~2.3K ticks, fog walks ~0.2K, dedup scan ~59K). The hash covers exactly
         * the bytes the memcmps compare; full compares run only on a hash hit, so
         * sharing stays exact - a hash difference only ever costs a missed share
         * (a wasted registry slot), never a wrong one. */
        {
            /* item 3: 32-bit word hash, one 32-bit multiply per word (R1/R11: no 64-bit mul, no byte loop).
             * Prefilter only; the memcmp confirms below decide. */
            uint32_t hh = MATREG_SEED;
            hh = matreg_hash_words(hh, &cand.plan, sizeof cand.plan);
            hh = matreg_hash_words(hh, &cand.mat, sizeof cand.mat);
            hh = matreg_hash_words(hh, &cand.lit, sizeof cand.lit);
            cand.hash = matreg_finish(hh, (uint32_t) cand.ref_chain);
        }
        {
            unsigned slot = 0, tag = cand.hash >> 16;
            int found_empty = 0;
            /* 1. the entry the previous draw resolved to */
            if (s_matreg_last >= 0 && s_matreg_last < s_nat_mat_count
                && c3d_matreg_confirm(&s_nat_mats[s_matreg_last], &cand))
                hit = s_matreg_last;
            /* 2. the table */
            else if (s_matreg_tab) {
                slot = cand.hash & s_matreg_mask;
                for (;;) {
                    uint32_t sv = s_matreg_tab[slot];
                    if (!sv) { found_empty = 1; break; }
                    if ((sv >> 16) == tag) {
                        int ci = (int) (sv & 0xFFFFu) - 1;
                        if (c3d_matreg_confirm(&s_nat_mats[ci], &cand)) { hit = ci; break; }
                    }
                    slot = (slot + 1) & s_matreg_mask;
                }
            } else
                hit = c3d_matreg_scan_fallback(&cand);
            c3d_matreg_slot = found_empty ? (int) slot : -1;
        }
        if (hit >= 0) {
            e = &s_nat_mats[hit];
        } else {
            if (s_nat_mat_count >= s_nat_mat_cap) {
                int nc = s_nat_mat_cap ? s_nat_mat_cap * 2 : MAX_NAT_MATS;
                C3dNatMat *nm;
                if (nc > MAX_NAT_MATS_HARD) nc = MAX_NAT_MATS_HARD;
                if (s_nat_mat_count >= nc) { s_nat_mat_rejects++; return 0; }
                nm = (C3dNatMat *) realloc(s_nat_mats, (size_t) nc * sizeof(C3dNatMat));
                if (!nm) { s_nat_mat_rejects++; return 0; }
                s_nat_mats = nm; s_nat_mat_cap = nc;
                c3d_matreg_rebuild(nc);
                c3d_matreg_slot = -1;
                { static int s_growlog; if (s_growlog++ < 8) { char lb[128];
                    snprintf(lb, sizeof lb, "[tgfx3ds] natmat registry grew to %d entries", nc);
                    plat3dsBootLog(lb); } }
            }
            e = &s_nat_mats[s_nat_mat_count];
            *e = cand;
            s_nat_mat_count++;
            c3d_matreg_insert(s_nat_mat_count - 1, cand.hash, c3d_matreg_slot);
            hit = s_nat_mat_count - 1;
        }
        s_matreg_last = hit;
        if (p.fog == 2) s_nfog_pd++; else if (p.fog == 1) s_nfog_pv++; else s_nfog_off++;
        /* Hold this draw's textures until after the queued cmds execute (see
         * C3D_FRAME_TEX_OWNER): without it, a texture whose creating owner is evicted
         * can be freed between staging and execution and the draw samples nothing —
         * the key-intro black-rectangle class (ownmat dim=0x0 on a live handle). */
        /* Adopt only handles naming a live backend slot. Testing positivity first
         * would let an arbitrary positive integer (historically, uninitialized
         * tex1 bytes) retain an unrelated texture in the owner ledger. tex1 is
         * additionally inert unless TGFX_MF_TEX1 survived canonicalization. */
        /* The same test stamps the texture's last use: a texture a queued draw names is never evicted. */
        if (m->tex > TGFX_NULL) {
            int ti = (int) m->tex - 1;
            if (ti >= 0 && ti < s_ntex && s_textures[ti].used) {
                s_textures[ti].last_use = s_texpool_frame;
                if (tgfx_owner_adopt_as(C3D_FRAME_TEX_OWNER, TGFX_RES_TEX, (uint32_t) m->tex))
                    s_textures[ti].refs++;
            }
        }
        if ((m->key.flags & TGFX_MF_TEX1) && m->tex1 > TGFX_NULL) {
            int ti = (int) m->tex1 - 1;
            if (ti >= 0 && ti < s_ntex && s_textures[ti].used) {
                s_textures[ti].last_use = s_texpool_frame;
                if (tgfx_owner_adopt_as(C3D_FRAME_TEX_OWNER, TGFX_RES_TEX, (uint32_t) m->tex1))
                    s_textures[ti].refs++;
            }
        }
    }
    /* 3DS-6 (iter 160): the alpha-cutoff population, by class (see s_nat_cut). */
    if (!p.at_en)                 s_nat_atoff++;
    else if (p.at_ref == 0xC0)    s_nat_cut++;
    else if (p.at_ref == 0x08)    s_nat_mask++;
    else                          s_nat_zc++;
    if (p.fog && p.fog_stage > 0) s_nfog_pre++;   /* moved off the appended end (nativefogpre) */
    /* ★ 3DS-6 (iter 130) — NAME the first world materials that ask for a non-repeat wrap. This is the
     * falsifiable half of the change: if NO world material carries CLAMP/MIRROR then the wrap rule can
     * move no pixel, and that has to be an observation in the boot log rather than an inference from
     * "the flags exist". `s_wrap_nr` counts every non-repeat plan staged (the tally is printed with the
     * per-frame census below), so "how much of the world is wrapped non-repeat" is a number. */
    /* ★ 3DS-6 (iter 133): the cull arm's own tally + a one-shot announce, so "natcull 1/2 changed no
     * pixel" can be distinguished from "no plan ever asked for a cull". */
    if (p.cull != (int) GPU_CULL_NONE) {
        extern int g_cfg_natcull, g_cfg_debug;
        static int s_cl;
        s_cull_nr++;
        if (g_cfg_debug && s_cl < 3) {
            char lb[160];
            snprintf(lb, sizeof lb, "[tgfx3ds] natcull cc=%u mode=%d cull=%d (BACK face culled)",
                     (unsigned) m->key.combine, g_cfg_natcull, p.cull);
            plat3dsBootLog(lb);
            s_cl++;
        }
    }
    /* ★ 3DS-6 (iter 135) — the mip population, with a one-shot name for the first mip-asking draws so
     * "which materials actually want a chain" is an observation and not an inference from geometry.c. */
    if (p.mip) {
        extern int g_cfg_debug;
        static int s_ml;
        s_mip_nr++;
        if (g_cfg_debug && s_ml < 3) {
            char lb[160];
            snprintf(lb, sizeof lb, "[tgfx3ds] natmip cc=%u flags=%08x tex=%d (reference samples mips here)",
                     (unsigned) m->key.combine, (unsigned) m->key.flags, (int) m->tex);
            plat3dsBootLog(lb);
            s_ml++;
        }
    }
    if (p.wrap_s != (int) GPU_REPEAT || p.wrap_t != (int) GPU_REPEAT) {
        extern int g_cfg_debug;
        static int s_wl;
        s_wrap_nr++;
        if (g_cfg_debug && s_wl < 3) {
            char lb[160];
            snprintf(lb, sizeof lb,
                     "[tgfx3ds] natwrap cc=%u wr=%d/%d flags=%08x (non-repeat wrap staged)",
                     (unsigned) m->key.combine, p.wrap_s, p.wrap_t, (unsigned) m->key.flags);
            plat3dsBootLog(lb);
            s_wl++;
        }
    }
    return (int) (e - s_nat_mats) + 1;
}

/* ★★★ 3DS-6 (iter 185) — THE NATIVE BINDING CENSUS IS PER FRAME NOW, NOT ONCE AT BOOT.
 *
 * iter 184 gave the native `natdraw` line a bytes-only `thb=` content hash and the reference's
 * `[gbdraw]` line the same hash, so a per-draw diff of `thb` was finally possible. But the native
 * sample's counters were FUNCTION statics inside `tgfx_c3d_apply_native_draw`, never reset — so the
 * sample fired only on the FIRST render frame (boot), reached its caps (3 + 6 cc12 + 6 cc13) and was
 * silent forever after. A frame-locked capture at `capture_frame 300` therefore carried the reference's
 * per-frame `[gbdraw]` rows (its cap IS reset each frame) but no native rows at all — the two arms
 * could not be compared at the captured frame. (`boot.log` for arm B confirms it: 594 `[gbdraw]` rows,
 * 15 `natdraw` rows, all 15 inside the boot span.)
 *
 * Lifting the counters to file scope and resetting them here — at the same frame boundary that resets
 * the reference's `sGbDrawLog` (`gfx_citro3d.cpp` `start_frame`) — makes the native sample describe the
 * captured frame exactly, so a frame-locked A/B logs both arms' bound content for the same frame.
 * `s_natcen_want` gates the sample so it fires for the capture frame when a capture is locked, and on
 * the old ~300-frame diagnostic cadence otherwise (mirroring the `c3d_owner_dump` cadence above). */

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
    const void *gtex = NULL;
    float us = 1.0f, vs = 1.0f, bs = 0.0f, bt = 0.0f;
    float qs, qt, ss, st;
    int uv_quant = 0, texgen_en = 0, light_en = 0, fog_en = 0, ti;
    if (!s_nat_ready || !mp) return 0;
    if (matIdx <= 0 || matIdx > s_nat_mat_count) return 0;
    nm = &s_nat_mats[matIdx - 1];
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
    c3d_mat_apply(&nm->plan, &nm->mat);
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
                      ? (nm->plan.mip ? s_textures[ti].maxlevel : 0) : -1;
        int bind_stale = (gtex != s_bind0_tex || nm->plan.wrap_s != s_bind0_ws
                          || nm->plan.wrap_t != s_bind0_wt || (int) fbind != s_bind0_f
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
            ct->tex.maxLevel = (u8) (nm->plan.mip ? ct->maxlevel : 0);
            if (nm->plan.mip) C3D_TexSetFilterMipmap(&ct->tex, GPU_LINEAR);
        }
        /* ★ 3DS-6 (iter 130) — re-assert THIS draw's wrap BEFORE the bind, because the parameter lives on
         * the shared (content-hash keyed) texture object and the previous draw may have left its own
         * there. Unconditional rather than deduped, exactly like the Fast3D arm's replay re-assert
         * (gfx_citro3d.cpp:2775): the shadow would have to be keyed by (texture, wrapS, wrapT) and the
         * mutation is a couple of ALU ops on a word, so a shadow here buys nothing and can go stale. */
        C3D_TexSetWrap((C3D_Tex *) gtex, (GPU_TEXTURE_WRAP_PARAM) nm->plan.wrap_s,
                                        (GPU_TEXTURE_WRAP_PARAM) nm->plan.wrap_t);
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
        s_bind0_tex = gtex; s_bind0_ws = nm->plan.wrap_s; s_bind0_wt = nm->plan.wrap_t;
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
            C3D_TexSetWrap((C3D_Tex *) gtex1, (GPU_TEXTURE_WRAP_PARAM) nm->plan.wrap_s,
                                        (GPU_TEXTURE_WRAP_PARAM) nm->plan.wrap_t);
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
    /* ★ 3DS-6: NAME the resolved plan for the first few world draws. The remaining 3DS-6 surface is
     * "state" (depth map / alpha pipe / blend), and a claim about state that cannot be read back out of
     * a boot log is not a measurement \u2014 the next finding refused to guess. One line per draw for the
     * first three: what the plan resolved to (combiner id, stage count, unsupported/over-budget,
     * blend src/dst, depth test/write, cull, alpha-test ref, zero-coverage, fog mode) and whether its
     * texture resolved to a GPU image (`tex`). A plan that is unsupported, over-budget, or alpha-tested
     * to nothing is then a named cause instead of an inference. */
    { extern int g_cfg_debug, g_cfg_nocensus;
      /* ★★★ 3DS-6 (iter 156) — THE `cc=13` OWNERS' OWN PLAN. The first-three-draws sample never contains
       * one of them (iter 155 §5), and the four largest residuals in the owner table are exactly the four
       * draws whose combiner reads SHADE (`cc=13` = `TUROK_CC(G_CC_ROB_LIGHTED_TEXTURE, G_CC_FXMODE_NONE)`,
       * geometry.c:248, geometry.h:128 + :48). The same resolved-state dump is therefore emitted for those
       * draws as well, which turns iter 155 §5's question (does cycle 1's `(0,0,0,COMBINED)` fold a
       * constant the reference does not?) into numbers in the log instead of algebra on paper.
       * ★ iter 178 — and for the first six `cc=12` draws, which is the OTHER band-owner class
       * (finding 3ds6-the-bands-owners-sample-at-most-one-texel-per-pixel). `sub` is the new
       * operand-substitution count and `ref` the reference's chain choice for this draw's batch. */
      /* ★ 3DS-6 (iter 186) — EXHAUSTIVE BINDING CENSUS on the captured frame. iter 185 §5 found the
       * 3+6+6 draw cap left the native sample at 15 of 32 draws, so a reference-only hash could
       * simply live on an unsampled native draw — the multiset diff was a population observation,
       * not a per-draw verdict. The `natdraw` binding line now prints for EVERY draw of the captured
       * frame (`matIdx` is 1-based; ≤64 covers a full scene), while the noisy per-stage TEV dump and
       * its three counters stay on the small sample (gated by `det` below). */
      if (g_cfg_debug && !g_cfg_nocensus && s_natcen_want && matIdx <= 64) {
          char lb[400];
          int det = (s_natcen_plog < 3 ||
                     (nm->mat.key.combine == 12 && s_natcen_plog12 < 6) ||
                     (nm->mat.key.combine == 13 && s_natcen_plog13 < 6));
          /* ★ 3DS-6 (iter 172) — `au`/`as` name the SAME two predicates the reference's `[gbreffog]` line
           * prints (`alphaUsed`, `alphaUsesShade`), evaluated by the native gate's own helpers, so a lane
           * disagreement between the arms is a pair of lines rather than an inference from two counts. */
          {   const unsigned char *sel = g_turok_cc_selectors[nm->mat.key.combine];
              int ncyc = s_cycle_2cyc ? 2 : 1;
              int au = c3d_plan_alpha_consumed(&nm->plan);
              int as = c3d_sel_alpha_uses_shade(sel, ncyc) || c3d_sel_rgb_uses_shade_alpha(sel, ncyc);
          /* ★ 3DS-6 (iter 183) — THE BINDING CENSUS'S NATIVE HALF. iter 182 §3 promoted "which
           * texel did each arm fetch for draw N" and observed that three iterations of census work
           * compared uploaded CONTENTS (iter 170) and engine texture-change EVENTS (iter 171) but never
           * the per-DRAW BINDING. The native draw knows the TGfxTex handle (`nm->mat.tex`, 1-based into
           * `s_textures`) and every `C3dTex` carries its content hash, so the sampled draws can now
           * print `th=<content-hash>`: the exact identity the reference's `[gbiwatch]`/`[gbitex]` pair
           * is diffed against. `th=0` means "a draw the reference's own sample would agree has no
           * texture" — the two states an absent instrument cannot tell apart (vault:
           * absence-must-not-read-as-zero). Guarded because `mat.tex` is `TGFX_NULL` on untextured draws. */
          unsigned long long th = 0, thb = 0;
          if (nm->mat.tex > TGFX_NULL && ti >= 0 && ti < s_ntex && s_textures[ti].used) {
              th  = s_textures[ti].hash;
              thb = s_textures[ti].bhash;
          }
          snprintf(lb, sizeof lb,
                   "[tgfx3ds] natdraw mat=%d cc=%u th=%016llx thb=%016llx nst=%d unsup=%d sub=%d oob=%d blend=%d %d/%d dep=%d/%d cull=%d "
                   "at=%d/%d zc=%d fog=%d tex=%d au=%d as=%d ref=%d lit=%d",
                   matIdx, (unsigned) nm->mat.key.combine, th, thb, nm->plan.nstages, nm->plan.unsupported,
                   nm->plan.subst,
                   nm->plan.over_budget, nm->plan.blend, nm->plan.blend_src, nm->plan.blend_dst,
                   nm->plan.depth_test, nm->plan.depth_write, nm->plan.cull, nm->plan.at_en,
                   nm->plan.at_ref, nm->plan.zero_cov, nm->plan.fog, gtex ? 1 : 0, au, as,
                   nm->ref_chain, (nm->mat.key.flags & TGFX_MF_LIGHTING) ? 1 : 0);
          plat3dsBootLog(lb);
          }
          if (det) {
          /* ★ 3DS-6 — THE RESOLVED PER-STAGE STATE, not just the decision summary. iter 127 proved
           * the TEV chain (and nothing else) is what erases the world, and the three candidate
           * mechanisms are ALL statements about what these stages contain — so the next unit prints
           * them instead of inferring them: each stage's func + 3 sources + 3 ops + folded constant
           * class for both pipes, the `C3D_TexEnvColor` WORD `c3d_stage_const` folds (the exact value
           * that goes into the hardware constant register), and the material's PRIM/ENV + the frozen
           * fog colour / per-draw factor. A stage that ends up mixing toward a constant, or a CLIT/
           * CZERO fold landing in the wrong lane, is then a named number in the boot log. */
          {   int i;
              snprintf(lb, sizeof lb,
                       "[tgfx3ds]  mat prim=%02x%02x%02x%02x env=%02x%02x%02x%02x fog=%02x%02x%02x "
                       "fa=%d cyc2=%d lit=%d texgen=%d",
                       nm->mat.prim[0], nm->mat.prim[1], nm->mat.prim[2], nm->mat.prim[3],
                       nm->mat.env[0], nm->mat.env[1], nm->mat.env[2], nm->mat.env[3],
                       nm->plan.fog_rgba[0], nm->plan.fog_rgba[1], nm->plan.fog_rgba[2],
                       nm->plan.fog_alpha, s_cycle_2cyc,
                       (nm->mat.key.flags & TGFX_MF_LIGHTING) ? 1 : 0,
                       (nm->mat.key.flags & TGFX_MF_TEXGEN) ? 1 : 0);
              plat3dsBootLog(lb);
              for (i = 0; i < nm->plan.nstages && i < 6; i++) {
                  const C3dTevStage *s = &nm->plan.st[i];
                  snprintf(lb, sizeof lb,
                           "[tgfx3ds]   st%d rgb f=%d s=%d,%d,%d o=%d,%d,%d c=%d a f=%d s=%d,%d,%d "
                           "o=%d,%d,%d c=%d cv=%08x",
                           i, s->rgb_func, s->rgb_src[0], s->rgb_src[1], s->rgb_src[2],
                           s->rgb_op[0], s->rgb_op[1], s->rgb_op[2], s->rgb_const,
                           s->a_func, s->a_src[0], s->a_src[1], s->a_src[2],
                           s->a_op[0], s->a_op[1], s->a_op[2], s->a_const,
                           (unsigned) c3d_stage_const(&nm->plan, i, &nm->mat));
                  plat3dsBootLog(lb);
              }
          }
          if (s_natcen_plog < 3)                              s_natcen_plog++;
          else if (nm->mat.key.combine == 13)                 s_natcen_plog13++;
          else                                                s_natcen_plog12++;
          }
      } }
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
    /* ★ 3DS-6 (iter 147) — record the resolved texcoord transform for this material (see C3dUvDbg).
     * Recorded unconditionally: it is a dozen float stores per draw and the alternative is a value that
     * only exists inside this function and can therefore only be inferred, never measured. */
    {
        C3dUvDbg *ud = &s_nat_mats[matIdx - 1].uv;
        ud->sc_s = uvx[0][0]; ud->sc_t = uvx[0][1];
        ud->bi_s = uvx[0][2]; ud->bi_t = uvx[0][3];
        ud->q_s  = uvx[1][0]; ud->q_t  = uvx[1][1];
        ud->us = us; ud->vs = vs;
        ud->w = ud->h = ud->pw = ud->ph = 0;
        if (ti >= 0 && ti < s_ntex && s_textures[ti].used) {
            ud->w = s_textures[ti].w;   ud->h = s_textures[ti].h;
            ud->pw = s_textures[ti].pw; ud->ph = s_textures[ti].ph;
        }
        ud->mip = nm->plan.mip;
        ud->point = (nm->mat.key.flags & TGFX_MF_TEX_POINT) ? 1 : 0;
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
    if (nm->plan.fog == 1) fog_en = 1;
    c3d_native_mvp(&mvp, mp, (const C3D_Mtx *) tfm);
    tgfx_c3d_program_bind_native();
    c3d_native_upload(&mvp, (const float (*)[4]) uvx, (const float (*)[4]) tgv,
                      (const float (*)[4]) lights, nm->plan.fog_mul, nm->plan.fog_off,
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

/* ==================== 3DS-6 CLIP-SPACE CENSUS ====================
 *
 * The device's native world arm draws nothing the eye can see (findings/3ds6-native-world-emits-no-visible-
 * fragments.md), and the only question that matters is WHICH side of the rasterizer the vertices die on.
 * This scores that on the CPU, with the SAME compose the shader executes (`c3d_native_mvp` with the mono
 * eye transform), so one boot splits "transform/clip" from "depth/cull/material":
 *
 *   * `w<=0`      — behind the eye: the clipper removes the triangle regardless of anything else.
 *   * `|x/w|>1`  — outside the panel horizontally; `|y/w|>1` vertically.
 *   * `z/w` not in [-1, 0] — outside PICA's depth volume. This is the term 3DS-6 just fixed: the native arm
 *     computes `mp` in the shader, so unlike the Fast3D arm it never receives gfx_pc's CPU-side
 *     `z = (z_orig - w)/2`. The census reports z BEFORE and AFTER that remap so the two are separable in a
 *     single run.
 *
 * Per-frame counters are printed once a second (60 frames) so a long run reports the steady state instead of
 * the first, possibly-empty, frame. `debug 1` only: a play build computes nothing. */
static struct {
    int draws, fully_out, partial, verts, wneg, xout, yout, znear, zfar, znear_raw, zfar_raw, band, vm, stripe;
} s_cen;

/* ★ 3DS-6 (iter 134) — THE EDGE BAND. The residual is not uniform: iter 134 measured it as ONE band,
 * the outer 32 rows of the panel's short (240) axis, full width, native **+6…+11 luma brighter and
 * with half the local gradient energy** of the reference, on top of a per-pixel decorrelation of the
 * same magnitude as the signal everywhere else. A band at the very edge of the view is exactly what a
 * projection/clip divergence or one covering draw looks like, and those two are told apart by ONE
 * number: how many of the frame's draws reach that band. `BAND_NY` is 1 - 2*32/240 = 0.7333 (the
 * measured band's inner edge). ★ iter 149: the predicate now tests the VIEW-VERTICAL component (local `nx`
 * = +N_y), because that is the axis capture_x carries — the old test read local `ny` = -N_x, i.e. it counted
 * draws reaching the view's LEFT/RIGHT edges and called them "the band". Both poles are still counted, so an
 * arm that lands on the wrong one is still visible as a population rather than as a null. */
#define C3D_BAND_NY 0.72f

/* ★ 3DS-6 (iter 142) — THE VIEWMODEL RECT, in CAPTURE pixels, plus the NDC->capture map it rests on.
 *
 * iter 141 solved the viewmodel cells' residual form: `B = 0.23*A + 44.4`, a MIX toward C = 57.6, and
 * 57.6/255 = 0.227 is the ambient shade — so the surviving hypothesis is "this draw's shade is the ambient
 * ALONE" (findings/3ds6-the-viewmodel-residual-is-a-mix-to-the-shade-constant.md §1). The frame-wide
 * `natshade` mean cannot confirm or refute that for one draw: it read `shade=0.551 amb=0.242 dir=0.348`,
 * i.e. the shading is live *somewhere* in the frame — which is why iter 141 §5.2 asked for this rect.
 *
 * ★★ THE TWO HALVES OF THIS MAP WERE CROSSED FROM THE DAY IT WAS WRITTEN, AND ITER 148 MIRRORED THE WRONG
 * ONE. Corrected iter 149. It is now
 *   capture_x = (0.5 + 0.5*N_y)*240      capture_y = (0.5 + 0.5*N_x)*400
 * where (N_x, N_y) are the VIEW's NDC after `mp` — i.e. capture_x carries the view's VERTICAL component and
 * capture_y its HORIZONTAL one. Four facts, three of them measured on this iteration's artifacts:
 *
 *  (i) AXIS PAIRING IS FORCED BY LENGTHS. The capture is 240 px wide x 400 px tall; the game's landscape
 *      image is 400 x 240. So the 240-wide capture axis can only be the game's 240-ROW axis. Measured: per
 *      capture-x mean luma of the reference runs 53,55,52,56,66,77,77,77,76,76,75,72 over 20-px buckets —
 *      a monotone climb to the fog colour `0x505040` (80,80,64) and then flat. That is ground -> horizon ->
 *      sky going with capture_x, i.e. the game's VERTICAL sweep. The 400 axis is the horizontal one (its
 *      per-bucket means are flat, 63-72, as a horizontal sweep is).
 *  (ii) SIGN OF capture_x, measured: capture_x = 0 is the NEAR FIELD and capture_x = 239 the sky/fog. The
 *      view's bottom is N_y = -1, so the map must be `+0.5*N_y`, not `-0.5*N_y`. (iter 148's flip would put
 *      N_y = +1 — the sky — at capture_x = 0, which the pixels refute.)
 * (iii) SIGN OF capture_y, measured: Turok's first-person weapon is the only saturated content in the frame
 *      (750 px with max-min > 60 and max > 120, 636 of them in one 40x40 cell) and it sits at capture_y
 *      280..320, i.e. the >200 half. A weapon is at the view's RIGHT (N_x > 0), so capture_y must carry
 *      `+0.5*N_x`.
 * (iv) THE CROSSING in the code is why no `pred` ever landed: the census's local `nx` is `mvp.r[0]` =
 *      `out.x` = `+N_y` (the mono transform is `out.x = +c.y, out.y = -c.x`, :2232-2233, composed as
 *      `out = tf*g`, :2205-2217) and its local `ny` is `mvp.r[1]` = `-N_x`. The old code scaled capture_x
 *      from local `ny` (= -N_x, the HORIZONTAL component) and capture_y from local `nx` (= +N_y, the
 *      VERTICAL one) — the transpose of the truth.
 *
 * ★ THE CONSEQUENCE, and why iter 148's "artefact" evidence was self-confirming: with the crossing plus
 * iter 148's mirror, the patch centre that the census *tested* was the ANTIPODE of the rect it reported.
 * Its measured owners (`mat 10/11`, unlit, neutral `txl=0x484b39`, `fogc=0x505040`, 64 % fogged) describe the
 * SKY, and `pred = (77,78,61)` therefore "matched" the pixel at `(218,300)` (`A 81,80,64`) — because that is
 * where the census was pointing. `(22,300)` reads `A 185,142,91`, which is not a fogged surface at all: it is
 * the near field, at the bottom of the view, right of centre — i.e. THE VIEWMODEL, exactly the cells iter 141
 * conditioned and iter 142 named. The vertical *positional* of the heavy residual (`capture x < 60`, worst at
 * `0,280,44,320`) is unaffected by any of this; only its ATTRIBUTION moves back to the viewmodel.
 * The owner line still prints the px bbox it measured, so a crossed map reads as a `vm=0` population with
 * the owners' px on the wrong axis — absence stays distinguishable from zero. */
#define C3D_CAP_W 240.0f
#define C3D_CAP_H 400.0f
#define C3D_VMRECT_X0 0.0f      /* the cells iter 141 conditioned, in CAPTURE px, untouched here */
#define C3D_VMRECT_X1 48.0f
#define C3D_VMRECT_Y0 280.0f
#define C3D_VMRECT_Y1 344.0f

/* ★ 3DS-6 (iter 175) — THE STRIPE OWNER CENSUS. iter 174 §5 named the one named region that has never had
 * its owner draws enumerated: the partition's `stripe` (`x 0..96, y 40..280` in CAPTURE px, `mae 8.06`, the
 * largest residual region after the two edge bands). `bandc`/`bandd` select on the NDC view-vertical
 * component with a 0.72 threshold, which reaches only capture_x < 33.6 — the extreme edge — so the wide
 * `[33.6, 96)` part of the stripe has no owner line at all. This test is the SAME bbox-overlap form
 * `vmrect` uses, in the SAME capture-px space the partition lives in (iter 149's corrected map:
 * capture_x = (0.5 + 0.5*nx)*240 with nx = +N_y the view-vertical), so the population is exactly the
 * partition's stripe and no NDC axis can be crossed. A stripe owner that is the `cc=12/13` family makes
 * stripe + top + bottom ONE draw family (one mechanism, one lever); an empty list means the stripe is not
 * 3-D shading at all (2-D path / clear / viewport remap) and the shading refutations do not apply to it. */
#define C3D_STRIPE_PX0 0.0f
#define C3D_STRIPE_PX1 96.0f
#define C3D_STRIPE_PY0 40.0f
#define C3D_STRIPE_PY1 280.0f

/* ★ 3DS-6 (iter 145) — THE PATCH'S DEPTH WINNER, made readable instead of inferred.
 *
 * iter 144 §4 localised the residual's worst corner to capture rect `0,280,44,320` (11 % of the band's
 * pixels carrying 21.66 of its 8.17 mae, `sd` 33.6 vs 28.5 with the two arms' means agreeing to
 * 0.1-0.5/channel) and then had to leave the OWNER open: the `vmrect`/`vmd` censuses only say a draw's
 * projected BBOX reaches the rect, and five materials' boxes all do, so "which surface won the depth test
 * at those pixels" was inferred from `lit`/`cc`, not measured. This census measures it.
 *
 * The vertices the census already walks are the EXPANDED per-index array (`s_exp`, stride 10) — i.e. every
 * triangle's three corners are consecutive — so barycentrics of the patch's CENTRE against each triangle
 * are available with no new state, and `z_ndc` (which the hardware interpolates linearly in window space,
 * GL spec) decides the depth winner exactly as the PICA will. The four nearest covering materials are kept
 * (a co-planar tie is a real answer here, not a noise floor), each with the per-draw shade the SAME draw's
 * `c3d_census_shade` call just computed, so the follow-up branch named in iter 144 §5 is decidable from one
 * boot: `lit=1` ⇒ the lit path's amplitude; `lit=0` ⇒ the sampled texel.
 *
 * Cost: `debug 1` only, ~ni/3 point-in-triangle tests per draw — the same order as the vertex loop the
 * census already runs. A play build computes nothing (no call site). */
#define C3D_PATCH_X0 0.0f       /* capture px — the rect iter 144 §4 isolated, grown to iter 158 §3's cluster */
#define C3D_PATCH_X1 48.0f
#define C3D_PATCH_Y0 280.0f
#define C3D_PATCH_Y1 324.0f
#define C3D_PATCH_MAX 4
/* ★ 3DS-6 (iter 159) — THE PROBE LATTICE. One centre probe cannot describe a cluster: iter 158 §3 put 92 %
 * of the band's `A >= 120` pixels inside this rect, and a single point in it is a coin flip — and an offline
 * pass over the EXISTING pair (before spending a boot) found the reference's bright blob centred near
 * capture (20,303) while the native arm's bright region sits near (8,316): a patch match of the blob scores
 * mse 419 at offset (-5,+9) against 1797 at identity, i.e. 4.3x better, so the highlight deficit is a
 * DISPLACED feature and not (only) a photometric one. Which draw owns each of those places is the one
 * question pixels cannot answer, so the census walks a 6 x 4 lattice over the rect and keeps four covering
 * materials PER PROBE. If one material owns both blobs the displacement is a transform/clip fact; if two do,
 * it is a covering-set fact. */
#define C3D_PATCH_NX 6
#define C3D_PATCH_NY 4
#define C3D_PATCH_NP (C3D_PATCH_NX * C3D_PATCH_NY)
#define C3D_PATCH_PX(p) (4.0f + 8.0f * (float) ((p) % C3D_PATCH_NX))
#define C3D_PATCH_PY(p) (284.0f + 12.0f * (float) ((p) / C3D_PATCH_NX))

typedef struct {
    int mat, lit; unsigned cc;
    float z, shade;
    /* ★ 3DS-6 (iter 146) — the FOG COLUMN, at the rect's centre pixel, for THIS draw.
     * `zw`  = the perspective-corrected z/w under the NATIVE compose (what the shader's factor is a
     *         function of; `z` above is the depth, which the hardware interpolates linearly in window
     *         space — a different quantity, and the one thing this pair exists to keep apart).
     * `fa`  = the factor the native arm's varying yields there (the per-vertex factors interpolated the
     *         way the PICA interpolates PRIMARY.a), i.e. THE VALUE THE TEV MIXES WITH.
     * `fc`  = the same pixel scored by the interpreter's own expression on the same `mp`
     *         (`gfx_pc.cpp:1754-1767`: clamp(z/w*fog_mul+fog_offset) or the fog colour's alpha when
     *         G_FOG is off) — the reference the residual is measured against.
     * `fg`  = the interpreter's G_FOG bit for this draw, so a `fc` that came from the constant lane can
     *         never be misread as a formula disagreement. `fa < 0` = this draw applies no vertex fog
     *         (plan fog mode 0/2), so the column is an ABSENCE, not a zero. */
    float zw, fa, fc;
    int fg;
    /* ★ 3DS-6 (iter 147) — THE UV COLUMN, at the rect's centre pixel, for THIS draw.
     * `ts`/`tt` are the texcoord the SHADER passes to the sampler (padded-normalised 0..1, the same formula
     * tgfx_native.v.pica runs, interpolated the perspective-correct way the PICA interpolates a varying);
     * `txi`/`tiy` are the level-0 texel that lands on — the texel this draw actually reads, which is the
     * quantity a detail deficit lives in. `tpp_u`/`tpp_v` are the triangle's texel-per-capture-pixel
     * footprint, i.e. how far this pixel moves through the texture: the minification factor. `-1` in `txi`
     * marks a draw with no texture (an absence, not texel 0). */
    float ts, tt, tpp_u, tpp_v;
    int txi, tiy;
    /* ★ 3DS-6 (iter 148) — THE TEXEL COLUMN, at the rect's centre pixel, for THIS draw.
     * `txl` is the SAMPLE the fragment receives there (`c3d_texel_sample`: 4 taps, level 0, the plan's wrap)
     * read back out of the UPLOADED image — the exact bytes the GPU sees, after the tiling permutation and
     * the ABGR channel order — and `txlx,txly` the base texel it started from. `txl_ok` keeps an ABSENCE
     * (no texture / no GPU image) distinguishable from a black sample.
     * `cn0..cn2` are the interpolated shade lane (the EXPANDED per-vertex `cn` bytes 0..255, which for an
     * UNLIT material ARE the vertex colour) at the same pixel and `fogc` is `plan.fog_rgba` as 0xRRGGBB —
     * what the appended fog stage mixes toward (iter 139 named that quantity and nothing has printed it).
     * `pred` is the CPU prediction of the pixel: sample x shade, then mixed toward `fogc` by `fa` — the
     * cc=12 unlit pair's actual arithmetic. Comparing it with arm B's pixel at the same capture coordinate
     * tests the whole native chain at one point (upload bytes, uv transform, filter, shade, fog) without
     * leaning on the reference arm; it is only an exact model for that one material pair, which the log says. */
    unsigned txl; int txl_ok; int txlx, txly;
    float cn0, cn1, cn2;
    unsigned fogc;
    unsigned pred;
} C3dPatchEnt;
static struct {
    int cov[C3D_PATCH_NP];      /* draws with at least one triangle covering probe p */
    int pn[C3D_PATCH_NP];       /* entries filled for probe p, nearest z first */
    C3dPatchEnt e[C3D_PATCH_MAX * C3D_PATCH_NP];   /* probe p's entries live in e[p*MAX .. p*MAX+pn[p]) */
} s_pat;

/* ★ 3DS-6 (iter 141) — THE SHADE CENSUS, and the arithmetic that put it here.
 *
 * The residual's bright end is a *mix toward a constant*, not a darkening: in the viewmodel cells the two
 * arms agree at reference luma ~57 and diverge monotonically to either side (+13 luma at ref 45, -48 at
 * ref 120, -67 at ref 145), and the native arm's CEILING in those cells is 124-125 where the reference
 * reaches 146-157 (findings/3ds6-the-viewmodel-residual-is-a-mix-to-the-shade-constant.md). Solving the
 * two-point form `B = A + f*(C - A)` gives `C = 57.6`, `f = 0.77` — i.e. `B = 0.23*A + 44.4`.
 *
 * That is the shape of a `(PRIM-ENV)*TEXEL0 + ENV` combiner with **shade = 0.23 and ENV = 58**, and 0.227 is
 * `ambient/255` for ambient 58: the native arm's SHADE for those draws looks like the AMBIENT ALONE, with
 * the directional lights contributing nothing. The shader's lighting block is faithful term-for-term
 * (iter 138 checked it), so what is in doubt is its INPUT — whether `s_lit_coeff[]`/`s_lit_col[]` are the
 * lights this draw actually has.
 *
 * This scores that on the CPU, from the same recorded state the shader is handed, for every native draw:
 * the mean SHADE the program computes, the mean AMBIENT-ONLY shade, and the mean best `n.l` — three
 * numbers that separate "no directional light reached this draw" (shade == amb, best n.l > 0 still) from
 * "the normals are wrong" (best n.l ~ 0) from "the shade is right and the residual is elsewhere".
 * `debug 1` only; a play build computes nothing. */
static struct { int draws, lit; double s_shade, s_amb, s_dir; } s_shd;
/* iter 142: the LAST call's per-draw means, so an owner line can name ITS shade rather than the frame mean. */
static float s_shd_dr_shade, s_shd_dr_amb, s_shd_dr_dir; static int s_shd_dr_lit;

/* ★★★ 3DS-6 (iter 211) — THE SHADE *INPUT* CENSUS (`natshade2`), i.e. the last split of the shade lane.
 *
 * iter 194 measured the band's AC with the shade lane forced white and concluded the lane OWNS the band's
 * contrast (native 0.76x against the reference's 0.89x) while retracting iter 193's frame-wide reading. Its
 * §Next named one instrument that decides the remaining fork, and this is it: the same per-vertex INPUTS fed
 * to BOTH formulas, printed with both formulas' outputs.
 *
 * Why a two-formula print is the discriminator, and not merely "print the inputs": the two arms do NOT run
 * the same arithmetic on those inputs. The interpreter accumulates the shade in an **int** and truncates
 * every light's contribution toward zero as it lands (`r += intensity * col`, [`../port/fast3d/gfx_pc.cpp:1760`]);
 * the native shader accumulates in **float** and clamps once ([`shaders/tgfx_native.v.pica:181-203`]). Up to
 * `ndir` LSB per channel of the residual is therefore EXPLAINED before any boot — so the boot's job is to
 * price it, not to assume it: `dmax` <= 1 and `ndiff` ~ 0 means the arithmetic is gone as a suspect and the
 * band's 0.76x is a *normal/input* fact (or not the shade at all); `dmax` of 3+ on the band's draws means the
 * lane's own arithmetic is the mechanism and the reference's truncation is the thing to port.
 *
 * The INPUTS are printed for the same reason iter 194 could not finish: "same inputs, different result" and
 * "different normals" are only distinguishable if the normals are on the line. `nrm` is the mean DECODED
 * normal (-1..1, the shader's own int8 reinterpretation), `i0` the mean `n.l` of directional light 0, and
 * `amb`/`L0C`/`L0K` the ambient and light-0 direction/colour the draw was frozen with. A band draw whose
 * `nrm` is degenerate (all vertices the same component, or |nrm| far from 1) is a MESH-DECODE fact and the
 * shader formula is not implicated at all.
 * `debug 1` only; a play build computes and prints none of it. */
static struct {
    int n;                  /* vertices scored for THIS draw */
    int band;               /* the draw reaches the edge band (set by the caller, not the census) */
    double ref, shd;        /* mean shade of the reference (int-truncating) / shader (float) formula, 0..1 */
    double dmax;            /* max |ref - shader| over channels and vertices, 0..255 units */
    int ndiff;              /* vertices with at least one channel off by >= 1 */
    double nrm[3];          /* mean decoded normal, -1..1 */
    double i0;              /* mean n.l of directional light 0 (pre-clamp) */
    double amb[3];          /* ambient, 0..255 */
    double c0[3], k0[3];    /* directional light 0: direction coeffs, colour */
} s_shd2;

/* Returns 1 when the draw reaches the edge band, and fills `bb` with {nxLo,nxHi,nyLo,nyHi} in NDC so
 * the caller (which is the only place that knows the material and its resolved plan) can name it.
 * ★ 3DS-6 (iter 187) — bit 3 (8) is `IN_PANEL`: at least one projected vertex of the draw lands inside
 * the clip cube, i.e. this draw can actually put a fragment on the panel. The census already computed it
 * (`s_cen.partial` / `s_cen.fully_out`); it was just never handed to the caller, so the binding census
 * could not tell an off-panel binding from an on-screen one (iter 186 §3.2). */
static int c3d_census_draw(const float *v, int n, const float *mp, float *bb, float *px)
{
    C3D_Mtx mvp, mono;
    int in_panel = 0, i, step, nv = 0, band = 0, vm = 0;
    float xlo = 1e9f, xhi = -1e9f, ylo = 1e9f, yhi = -1e9f;
    float pxlo = 1e9f, pxhi = -1e9f, pylo = 1e9f, pyhi = -1e9f;
    if (bb) { bb[0] = bb[1] = bb[2] = bb[3] = 0.0f; }
    if (px) { px[0] = px[1] = px[2] = px[3] = 0.0f; }
    if (!v || n <= 0 || !mp) return 0;
    c3d_native_tf_mono(&mono);
    c3d_native_mvp(&mvp, mp, &mono);
    if (n > 512) { step = n / 512; } else { step = 1; }
    for (i = 0; i < n; i += step) {
        const float *p = &v[i * 10];
        float x = p[0], y = p[1], z = p[2];
        float cw = mvp.r[3].x * x + mvp.r[3].y * y + mvp.r[3].z * z + mvp.r[3].w;
        float cz = mvp.r[2].x * x + mvp.r[2].y * y + mvp.r[2].z * z + mvp.r[2].w;
        /* the raw (un-remapped) clip z, i.e. what this arm would have produced before 3DS-6 */
        float raw = 2.0f * cz + cw;      /* inverse of z' = (z - w)/2  ->  z = 2z' + w */
        nv++;
        s_cen.verts++;
        if (cw <= 0.0f) { s_cen.wneg++; continue; }
        {
            float nx = (mvp.r[0].x * x + mvp.r[0].y * y + mvp.r[0].z * z + mvp.r[0].w) / cw;
            float ny = (mvp.r[1].x * x + mvp.r[1].y * y + mvp.r[1].z * z + mvp.r[1].w) / cw;
            float nz = cz / cw;
            int ok = 1;
            if (nx < -1.0f || nx > 1.0f) { s_cen.xout++; ok = 0; }
            if (ny < -1.0f || ny > 1.0f) { s_cen.yout++; ok = 0; }
            if (nz < -1.0f) { s_cen.znear++; ok = 0; }
            else if (nz > 0.0f) { s_cen.zfar++; ok = 0; }
            {   float rz = raw / cw;
                if (rz < -1.0f) s_cen.znear_raw++;
                else if (rz > 0.0f) s_cen.zfar_raw++; }
            if (ok) in_panel = 1;
            if (nx < xlo) xlo = nx; if (nx > xhi) xhi = nx;
            if (ny < ylo) ylo = ny; if (ny > yhi) yhi = ny;
            if (nx <= -C3D_BAND_NY || nx >= C3D_BAND_NY) band = 1;   /* iter 149: the VIEW-VERTICAL axis */
            /* iter 142: the same projected vertex in CAPTURE px (the space iter 141's cells live in) */
            {   /* iter 149: capture_x <- the view's VERTICAL component (local nx = +N_y), capture_y <- the
                 * horizontal one (local ny = -N_x). See C3D_VMRECT_X0's block comment for the four facts. */
                float cx = (0.5f + 0.5f * nx) * C3D_CAP_W;
                float cy = (0.5f - 0.5f * ny) * C3D_CAP_H;
                if (cx < pxlo) pxlo = cx; if (cx > pxhi) pxhi = cx;
                if (cy < pylo) pylo = cy; if (cy > pyhi) pyhi = cy;
            }
        }
    }
    s_cen.draws++;
    if (in_panel) s_cen.partial++; else s_cen.fully_out++;
    if (band) s_cen.band++;
    if (bb && xhi >= xlo) { bb[0] = xlo; bb[1] = xhi; bb[2] = ylo; bb[3] = yhi; }
    if (px && pxhi >= pxlo) { px[0] = pxlo; px[1] = pxhi; px[2] = pylo; px[3] = pyhi; }
    if (px && pxhi >= pxlo && pxlo <= C3D_VMRECT_X1 && pxhi >= C3D_VMRECT_X0 &&
        pylo <= C3D_VMRECT_Y1 && pyhi >= C3D_VMRECT_Y0) { vm = 1; s_cen.vm++; }
    {   /* iter 175: the stripe owner test, in capture px (see C3D_STRIPE_PX0) */
        int stripe = 0;
        if (px && pxhi >= pxlo && pxlo <= C3D_STRIPE_PX1 && pxhi >= C3D_STRIPE_PX0 &&
            pylo <= C3D_STRIPE_PY1 && pyhi >= C3D_STRIPE_PY0) { stripe = 1; s_cen.stripe++; }
        return band | (vm ? 2 : 0) | (stripe ? 4 : 0) | (in_panel ? 8 : 0);
    }
}

static void c3d_census_shade(const float *v, int n, unsigned matflags, int ndir, int step_in)
{
    int i, j, step;
    /* `lit` counts the draws the program will actually light: the material says LIGHTING *and* at least
     * one directional light is recorded (`s_light_n` includes the ambient slot). A draw that fails either
     * gate runs the shader's unlit arm, where cn is a COLOUR — so its shade is whatever the model baked in. */
    s_shd.draws++;
    s_shd_dr_shade = s_shd_dr_amb = s_shd_dr_dir = 0.0f;
    s_shd_dr_lit = 0;
    s_shd2.n = 0;                     /* "the census did not score this draw" — never read as a zero shade */
    s_shd2.band = 0;
    if (!(matflags & TGFX_MF_LIGHTING) || ndir <= 0) return;
    s_shd_dr_lit = 1;
    s_shd.lit++;
    if (ndir > 4) ndir = 4;
    step = step_in > 0 ? step_in : 1;
    {
        double acc_lit = 0.0, acc_amb = 0.0, acc_dir = 0.0;
        double acc_ref = 0.0, acc_dmax = 0.0, acc_nrm[3] = { 0, 0, 0 }, acc_i0 = 0.0;
        int cnt = 0, cnt_diff = 0;
        for (i = 0; i + step <= n; i += step) {
            const float *p = &v[i * 10];
            /* the shader's own int8 reinterpretation: 0..255 byte -> -128..127, then /127 */
            float nx = p[6], ny = p[7], nz = p[8], best = 0.0f, r[3];
            /* iter 211: the REFERENCE formula on the SAME inputs — an int accumulator that truncates each
             * light's contribution, exactly `r += intensity * col` at gfx_pc.cpp:1760-1766. */
            int fr[3];
            float d0 = 0.0f;
            int j2;
            if (nx >= 128.0f) nx -= 256.0f;
            if (ny >= 128.0f) ny -= 256.0f;
            if (nz >= 128.0f) nz -= 256.0f;
            nx *= (1.0f / 127.0f); ny *= (1.0f / 127.0f); nz *= (1.0f / 127.0f);
            r[0] = s_lit_amb[0]; r[1] = s_lit_amb[1]; r[2] = s_lit_amb[2];
            fr[0] = (int) s_lit_amb[0]; fr[1] = (int) s_lit_amb[1]; fr[2] = (int) s_lit_amb[2];
            for (j = 0; j < ndir; j++) {
                float d = nx * s_lit_coeff[j][0] + ny * s_lit_coeff[j][1] + nz * s_lit_coeff[j][2];
                if (j == 0) d0 = d;
                if (d < 0.0f) continue;          /* the reference's `if (intensity > 0.0f)` */
                if (d > best) best = d;
                r[0] += d * s_lit_col[j][0];
                r[1] += d * s_lit_col[j][1];
                r[2] += d * s_lit_col[j][2];
                /* truncation toward zero of the SUM, which is what C's `int += float` does */
                fr[0] = (int) ((float) fr[0] + d * s_lit_col[j][0]);
                fr[1] = (int) ((float) fr[1] + d * s_lit_col[j][1]);
                fr[2] = (int) ((float) fr[2] + d * s_lit_col[j][2]);
            }
            for (j = 0; j < 3; j++) { if (r[j] > 255.0f) r[j] = 255.0f; }
            for (j2 = 0; j2 < 3; j2++) { if (fr[j2] > 255) fr[j2] = 255; if (fr[j2] < 0) fr[j2] = 0; }
            {
                int diff = 0;
                for (j2 = 0; j2 < 3; j2++) {
                    double dd = (double) r[j2] - (double) fr[j2];
                    if (dd < 0) dd = -dd;
                    if (dd > acc_dmax) acc_dmax = dd;
                    if (dd >= 1.0) diff = 1;
                }
                if (diff) cnt_diff++;
            }
            acc_lit += (r[0] + r[1] + r[2]) * (1.0f / 765.0f);
            acc_ref += ((double) fr[0] + (double) fr[1] + (double) fr[2]) * (1.0 / 765.0);
            acc_amb += (s_lit_amb[0] + s_lit_amb[1] + s_lit_amb[2]) * (1.0f / 765.0f);
            acc_dir += best;
            acc_nrm[0] += (double) nx; acc_nrm[1] += (double) ny; acc_nrm[2] += (double) nz;
            acc_i0 += (double) d0;
            cnt++;
        }
        if (cnt) {
            s_shd_dr_shade = (float) (acc_lit / cnt);
            s_shd_dr_amb   = (float) (acc_amb / cnt);
            s_shd_dr_dir   = (float) (acc_dir / cnt);
            s_shd.s_shade += acc_lit / cnt;
            s_shd.s_amb   += acc_amb / cnt;
            s_shd.s_dir   += acc_dir / cnt;
            s_shd2.n = cnt;
            s_shd2.ref = acc_ref / cnt; s_shd2.shd = acc_lit / cnt;
            s_shd2.dmax = acc_dmax; s_shd2.ndiff = cnt_diff;
            s_shd2.nrm[0] = acc_nrm[0] / cnt; s_shd2.nrm[1] = acc_nrm[1] / cnt; s_shd2.nrm[2] = acc_nrm[2] / cnt;
            s_shd2.i0 = acc_i0 / cnt;
            s_shd2.amb[0] = s_lit_amb[0]; s_shd2.amb[1] = s_lit_amb[1]; s_shd2.amb[2] = s_lit_amb[2];
            s_shd2.c0[0] = s_lit_coeff[0][0]; s_shd2.c0[1] = s_lit_coeff[0][1]; s_shd2.c0[2] = s_lit_coeff[0][2];
            s_shd2.k0[0] = s_lit_col[0][0]; s_shd2.k0[1] = s_lit_col[0][1]; s_shd2.k0[2] = s_lit_col[0][2];
        }
    }
}

/* Insert `(mat,z)` into s_pat.e keeping the four nearest, one entry per material (a material with many
 * covering triangles contributes its NEAREST one — the one that can win).
 * ★ iter 147: the uv column travels as six scalars rather than a struct so the "nearest triangle wins"
 * update below stays one copy per field like the fog column's. */
static void c3d_patch_note(int probe, int mat, unsigned cc, float z, float zw, float fa, float fc, int fg,
                           float ts, float tt, float tpp_u, float tpp_v, int txi, int tiy,
                           unsigned txl, int txl_ok, int txlx, int txly,
                           float cn0, float cn1, float cn2, unsigned fogc, unsigned pred)
{
    int i, slot = -1, n;
    C3dPatchEnt *e;
    if (probe < 0 || probe >= C3D_PATCH_NP) return;
    e = &s_pat.e[probe * C3D_PATCH_MAX];
    n = s_pat.pn[probe];
    s_pat.cov[probe]++;
    for (i = 0; i < n; i++) {
        if (e[i].mat == mat) {
            if (z < e[i].z) {                         /* keep the NEAREST of this material's triangles */
                e[i].z = z; e[i].zw = zw; e[i].fa = fa; e[i].fc = fc;
                e[i].fg = fg;
                e[i].ts = ts; e[i].tt = tt;
                e[i].tpp_u = tpp_u; e[i].tpp_v = tpp_v;
                e[i].txi = txi; e[i].tiy = tiy;
                e[i].txl = txl; e[i].txl_ok = txl_ok;
                e[i].txlx = txlx; e[i].txly = txly;
                e[i].cn0 = cn0; e[i].cn1 = cn1; e[i].cn2 = cn2;
                e[i].fogc = fogc; e[i].pred = pred;
            }
            slot = i;
            goto sort;
        }
    }
    if (n < C3D_PATCH_MAX) {
        slot = n;
        s_pat.pn[probe] = n + 1;
    } else if (z < e[C3D_PATCH_MAX - 1].z) {
        slot = C3D_PATCH_MAX - 1;                    /* displaces the farthest of the four */
    } else {
        return;                                      /* this material cannot win here */
    }
    e[slot].mat = mat; e[slot].cc = cc; e[slot].z = z;
    e[slot].zw = zw; e[slot].fa = fa; e[slot].fc = fc; e[slot].fg = fg;
    e[slot].ts = ts; e[slot].tt = tt;
    e[slot].tpp_u = tpp_u; e[slot].tpp_v = tpp_v;
    e[slot].txi = txi; e[slot].tiy = tiy;
    e[slot].txl = txl; e[slot].txl_ok = txl_ok;
    e[slot].txlx = txlx; e[slot].txly = txly;
    e[slot].cn0 = cn0; e[slot].cn1 = cn1; e[slot].cn2 = cn2;
    e[slot].fogc = fogc; e[slot].pred = pred;
    e[slot].lit = s_shd_dr_lit; e[slot].shade = s_shd_dr_shade;
sort:
    n = s_pat.pn[probe];
    for (i = 1; i < n; i++) {                /* insertion sort ascending by z: e[0] is the depth winner */
        int j = i;
        while (j > 0 && e[j].z < e[j - 1].z) {
            C3dPatchEnt tmp = e[j];
            e[j] = e[j - 1]; e[j - 1] = tmp; j--;
        }
    }
}

/* Project this draw's triangles and note every material whose triangle covers the patch centre.
 * Returns the covering-triangle count (0 = this draw cannot own the patch). */
/* The interpreter's own per-vertex fog INPUT for one object-space vertex: `z * winv` in the GL clip space
 * the FAST3D arm transforms into, computed from the same `mp` the native draw receives
 * (gfx_pc.cpp:1751-1760: `fog = clamp(z*winv * fog_mul + fog_offset, 0, 255)`). Recomputing it here rather
 * than reading a stored byte is the point of the probe: the reference side of the comparison must be
 * produced by the SAME expression the reference arm runs, on the same matrix, at the same vertex.
 *
 * ★ 3DS-6 (iter 165) — THIS MODEL WAS MISSING THE BEHIND-CAMERA RULE, and it is the instrument that
 * scored every census/owner claim up to iter 164. The reference does NOT divide by a floored w: it
 * takes `winv = 1/w`, and if that is NEGATIVE it substitutes INT16_MAX (gfx_pc.cpp:1754-1757). So a
 * vertex BEHIND the eye (w < 0) is railed toward fog=255, not mirrored into [-1,+1]. The `w <= 0.001`
 * floor alone returns `z/0.001`, a finite positive number that can be *anywhere*, which is why the
 * bottom band's census rows never matched the pixel-level signed `k` (iter 164 §5). The floor is kept
 * for the one case the reference actually uses it for (`|w| < 0.001`), and the sign rule is applied to
 * the reciprocal, exactly as written there. */
static float c3d_ref_zw(const float *mp, const float *p)
{
    float z = p[0] * mp[2] + p[1] * mp[6] + p[2] * mp[10] + mp[14];
    float w = p[0] * mp[3] + p[1] * mp[7] + p[2] * mp[11] + mp[15];
    float winv;
    if (w < 0.001f && w > -0.001f) w = 0.001f;   /* gfx_pc.cpp:1753-1755 (fabsf(w) < 0.001f) */
    winv = 1.0f / w;
    if (winv < 0.0f) winv = 32767.0f;            /* gfx_pc.cpp:1756-1758 (INT16_MAX) */
    return z * winv;
}

static int c3d_census_patch(const float *v, int ni, const float *mp, int mi)
{
    C3D_Mtx mvp, mono;
    float cnx, cny;
    const C3dMatPlan *pl;
    int t, k, hits = 0, probe;
    if (!v || ni < 3 || !mp || mi <= 0 || mi > s_nat_mat_count) return 0;
    pl = &s_nat_mats[mi - 1].plan;
    c3d_native_tf_mono(&mono);
    c3d_native_mvp(&mvp, mp, &mono);
    /* ★ 3DS-6 (iter 159) — THE ORDER IS TRIANGLE-THEN-PROBE, not probe-then-triangle. The probe lattice is
     * 24 points and a frame is ~10^4 triangles, so transforming every vertex once per probe would be 24x the
     * census cost; transforming once per triangle and testing 24 cheap NDC points against the triangle's own
     * projected bbox keeps it at the vertex loop's cost (the same prune `c3d_census_owner` uses). The
     * per-probe interpolation below only runs on the few (triangle, probe) pairs that actually cover. */
    for (t = 0; t + 2 < ni; t += 3) {
        float pr[3][3], pw[3];
        float bxlo = 1e9f, bxhi = -1e9f, bylo = 1e9f, byhi = -1e9f;
        int ok = 1;
        for (k = 0; k < 3; k++) {
            const float *p = &v[(t + k) * 10];
            float x = p[0], y = p[1], z = p[2];
            float cw = mvp.r[3].x * x + mvp.r[3].y * y + mvp.r[3].z * z + mvp.r[3].w;
            if (cw <= 0.0f) { ok = 0; break; }
            pw[k] = cw;
            pr[k][0] = (mvp.r[0].x * x + mvp.r[0].y * y + mvp.r[0].z * z + mvp.r[0].w) / cw;
            pr[k][1] = (mvp.r[1].x * x + mvp.r[1].y * y + mvp.r[1].z * z + mvp.r[1].w) / cw;
            pr[k][2] = (mvp.r[2].x * x + mvp.r[2].y * y + mvp.r[2].z * z + mvp.r[2].w) / cw;
            if (pr[k][0] < bxlo) bxlo = pr[k][0];
            if (pr[k][0] > bxhi) bxhi = pr[k][0];
            if (pr[k][1] < bylo) bylo = pr[k][1];
            if (pr[k][1] > byhi) byhi = pr[k][1];
        }
        if (!ok) continue;
        for (probe = 0; probe < C3D_PATCH_NP; probe++) {
        /* The probe's capture pixel -> the two NDC components the compose above produces: `pr[0]` is local
         * `nx` = +N_y and `pr[1]` is local `ny` = -N_x, so the X half inverts capture_x = (0.5+0.5*nx)*240 and
         * the Y half inverts capture_y = (0.5-0.5*ny)*400. iter 149: the two halves were crossed, and iter 148
         * mirrored one of them — see C3D_VMRECT_X0's block comment. iter 159: one pass per LATTICE point
         * (C3D_PATCH_PX/PY), so the rect is described by 24 probes instead of its centre. */
        cnx = 2.0f * C3D_PATCH_PX(probe) / C3D_CAP_W - 1.0f;
        cny = 1.0f - 2.0f * C3D_PATCH_PY(probe) / C3D_CAP_H;
        if (cnx < bxlo || cnx > bxhi || cny < bylo || cny > byhi) continue;   /* the bbox prune */
        {
            /* screen-space barycentrics + the linear-in-window-space z the hardware compares */
            float d = (pr[1][0] - pr[0][0]) * (pr[2][1] - pr[0][1]) -
                      (pr[2][0] - pr[0][0]) * (pr[1][1] - pr[0][1]);
            float l[3];
            if (d > -1e-9f && d < 1e-9f) continue;
            l[0] = ((pr[1][0] - cnx) * (pr[2][1] - cny) - (pr[2][0] - cnx) * (pr[1][1] - cny)) / d;
            l[1] = ((pr[2][0] - cnx) * (pr[0][1] - cny) - (pr[0][0] - cnx) * (pr[2][1] - cny)) / d;
            l[2] = 1.0f - l[0] - l[1];
            if (l[0] < 0.0f || l[1] < 0.0f || l[2] < 0.0f) continue;
            {
                /* ★ 3DS-6 (iter 146) — THE FOG COLUMN, evaluated at this pixel, both ways.
                 * Perspective-correct interpolation (the PICA's default for PRIMARY.a and GL's for a
                 * varying): A_px = sum(l_i*A_i/w_i) / sum(l_i/w_i). Applied to the per-VERTEX FACTOR,
                 * not to z/w — the TEV mixes with the interpolated factor, and interpolating the factor
                 * and the factor-of-an-interpolated-z/w are only equal on a linear-in-1/w surface. */
                float qsum = 0.0f, nsum = 0.0f, rsum = 0.0f, wsum = 0.0f;
                float fa_px = -1.0f;
                /* ★ 3DS-6 (iter 147) — the uv accumulators, filled from the SAME per-vertex tc the shader
                 * consumes and the SAME lane record the shader's uniforms were built from (C3dUvDbg). */
                const C3dUvDbg *ud = &s_nat_mats[mi - 1].uv;
                float usum = 0.0f, vsum = 0.0f;
                /* iter 148: the shade lane at this pixel, interpolated the way the PICA interpolates a
                 * varying (perspective-correct on the barycentrics). */
                float csum0 = 0.0f, csum1 = 0.0f, csum2 = 0.0f;
                float smn = 1e30f, smx = -1e30f, tmn = 1e30f, tmx = -1e30f;
                float pxw, pxh, tpp_u = -1.0f, tpp_v = -1.0f;
                int txi = -1, tiy = -1;
                int have_uv = (ud->pw > 0 && !(s_nat_mats[mi - 1].mat.key.flags & TGFX_MF_TEXGEN));
                for (k = 0; k < 3; k++) {
                    const float *p = &v[(t + k) * 10];
                    float q = l[k] / pw[k];
                    float zwg = 2.0f * pr[k][2] + 1.0f;      /* un-do the PICA remap: the shader's units */
                    float fr;
                    qsum += q;
                    wsum += q * zwg;
                    csum0 += q * p[6]; csum1 += q * p[7]; csum2 += q * p[8];
                    if (have_uv) {
                        /* The shader's texcoord lane, term for term (tgfx_native.v.pica:145-158): the
                         * quantiser gate requires BOTH axes, exactly as the CPU side tests it. */
                        float sk, tk;
                        if (ud->q_s != 0.0f && ud->q_t != 0.0f) {
                            sk = (ud->sc_s / ud->q_s) * floorf(ud->q_s * p[4]) + ud->bi_s;
                            tk = (ud->sc_t / ud->q_t) * floorf(ud->q_t * p[5]) + ud->bi_t;
                        } else {
                            sk = ud->sc_s * p[4] + ud->bi_s;
                            tk = ud->sc_t * p[5] + ud->bi_t;
                        }
                        usum += q * sk; vsum += q * tk;
                        if (sk < smn) smn = sk; if (sk > smx) smx = sk;
                        if (tk < tmn) tmn = tk; if (tk > tmx) tmx = tk;
                    }
                    if (pl->fog == 1) {                       /* 1 = the per-vertex lane (fog_en) */
                        /* ★ 3DS-6 (iter 165): the lane is `z_clip*winv*fm + fo`, not `fm*(z/w) + fo` — the
                         * vertex's own behind-camera rule applies to the reciprocal, so the census and the
                         * shader agree on the near ground plane (see c3d_ref_zw's note). */
                        float wv = pw[k], winv;
                        if (wv < 0.001f && wv > -0.001f) wv = 0.001f;
                        winv = 1.0f / wv;
                        if (winv < 0.0f) winv = 32767.0f;    /* gfx_pc.cpp:1756-1758 */
                        float fn = pl->fog_mul * (zwg * (pw[k] * winv)) + pl->fog_off;
                        if (fn < 0.0f) fn = 0.0f; if (fn > 255.0f) fn = 255.0f;
                        nsum += q * fn;
                    }
                    if (s_fog_geom) {
                        float zr = c3d_ref_zw(mp, p);
                        fr = (float) s_fog_mul * zr + (float) s_fog_off;
                        if (fr < 0.0f) fr = 0.0f; if (fr > 255.0f) fr = 255.0f;
                    } else {
                        fr = (float) s_fog_rgba[3];           /* gfx_pc.cpp:1767 — the constant lane */
                    }
                    rsum += q * fr;
                }
                /* The footprint: texels this triangle spans / capture pixels it spans, i.e. how far one
                 * pixel moves through the texture. Computed from the same two quantities a minification
                 * argument is made of, so "this draw is minified N:1" becomes a number in the log. */
                if (have_uv) {
                    /* iter 149: `pr[0]` is local nx = +N_y = capture X and `pr[1]` is local ny = -N_x =
                     * capture Y, so the capture-X extent scales by CAP_W and the capture-Y one by CAP_H.
                     * They were scaled the other way round while the map's halves were crossed, which
                     * mis-scaled `tpp` by 400/240 on each axis, in opposite directions (a cross-terms
                     * artefact, not a texel fact). */
                    pxw = fabsf(pr[0][0] - pr[2][0]);
                    if (fabsf(pr[1][0] - pr[0][0]) > pxw) pxw = fabsf(pr[1][0] - pr[0][0]);
                    if (fabsf(pr[1][0] - pr[2][0]) > pxw) pxw = fabsf(pr[1][0] - pr[2][0]);
                    pxh = fabsf(pr[0][1] - pr[2][1]);
                    if (fabsf(pr[1][1] - pr[0][1]) > pxh) pxh = fabsf(pr[1][1] - pr[0][1]);
                    if (fabsf(pr[1][1] - pr[2][1]) > pxh) pxh = fabsf(pr[1][1] - pr[2][1]);
                    pxw *= 0.5f * C3D_CAP_W; pxh *= 0.5f * C3D_CAP_H;
                    if (pxw < 1e-3f) pxw = 1e-3f;
                    if (pxh < 1e-3f) pxh = 1e-3f;
                    tpp_u = (smx - smn) * (float) ud->pw / pxw;
                    tpp_v = (tmx - tmn) * (float) ud->ph / pxh;
                }
                if (qsum > 0.0f) {
                    float ts_px = -1.0f, tt_px = -1.0f;
                    unsigned txl = 0, pred = 0;
                    int txl_ok = 0, txlx = -1, txly = -1;
                    if (pl->fog == 1) fa_px = nsum / qsum;
                    if (have_uv) {
                        ts_px = usum / qsum; tt_px = vsum / qsum;
                        txi = (int) floorf(ts_px * (float) ud->pw);
                        tiy = (int) floorf(tt_px * (float) ud->ph);
                        if (txi < 0) txi = 0; if (txi > ud->pw - 1) txi = ud->pw - 1;
                        if (tiy < 0) tiy = 0; if (tiy > ud->ph - 1) tiy = ud->ph - 1;
                        /* iter 148: the SAMPLE the fragment receives — 4 taps, the plan's wrap, level 0. */
                        txl_ok = c3d_texel_sample(s_nat_mats[mi - 1].mat.tex, ts_px, tt_px,
                                                  s_nat_mats[mi - 1].plan.wrap_s,
                                                  s_nat_mats[mi - 1].plan.wrap_t,
                                                  &txl, &txlx, &txly);
                        if (txl_ok) {
                            /* the CPU prediction of THIS pixel (see C3dPatchEnt.pred). */
                            float fw = (fa_px >= 0.0f) ? (fa_px / 255.0f) : 0.0f;
                            float sr = (float) ((txl >> 16) & 0xFFu) * (csum0 / qsum) / 255.0f;
                            float sg = (float) ((txl >> 8) & 0xFFu) * (csum1 / qsum) / 255.0f;
                            float sb = (float) (txl & 0xFFu) * (csum2 / qsum) / 255.0f;
                            unsigned p8[3];
                            int ci;
                            if (sr > 255.0f) sr = 255.0f;
                            if (sg > 255.0f) sg = 255.0f;
                            if (sb > 255.0f) sb = 255.0f;
                            sr = (1.0f - fw) * sr + fw * (float) pl->fog_rgba[0];
                            sg = (1.0f - fw) * sg + fw * (float) pl->fog_rgba[1];
                            sb = (1.0f - fw) * sb + fw * (float) pl->fog_rgba[2];
                            p8[0] = (unsigned) (sr + 0.5f); p8[1] = (unsigned) (sg + 0.5f);
                            p8[2] = (unsigned) (sb + 0.5f);
                            for (ci = 0; ci < 3; ci++) if (p8[ci] > 255) p8[ci] = 255;
                            pred = (p8[0] << 16) | (p8[1] << 8) | p8[2];
                        }
                    }
                    c3d_patch_note(probe, mi, (unsigned) s_nat_mats[mi - 1].mat.key.combine,
                                   l[0] * pr[0][2] + l[1] * pr[1][2] + l[2] * pr[2][2],
                                   wsum / qsum, fa_px, rsum / qsum, s_fog_geom,
                                   ts_px, tt_px, tpp_u, tpp_v, txi, tiy,
                                   txl, txl_ok, txlx, txly,
                                   csum0 / qsum, csum1 / qsum, csum2 / qsum,
                                   ((unsigned) pl->fog_rgba[0] << 16) |
                                   ((unsigned) pl->fog_rgba[1] << 8) | (unsigned) pl->fog_rgba[2],
                                   pred);
                }
            }
            hits++;
        }
        }
    }
    return hits;
}

/* ★ 3DS-6 (iter 146) — THE OWNER LATTICE: which DRAW owns each probe pixel, for the whole frame.
 *
 * Why this exists. The iteration's named probe (the fog column) came back with the two arms IDENTICAL at
 * the patch's centre (`fa=fc=163.6`, `zw=0.993502`), and the residual's FORM refuted the mix family on its
 * own prediction (a `mix(texel, C, f)` scales detail by `1-f`; the measured high-pass `sd` ratio is 1.00).
 * What the artifacts then showed is that the residual is not one mechanism over one surface at all: a
 * 50x50 interior region scores `mae 0.75` while the left strip scores `21.7`, so *some draws agree almost
 * exactly and others do not*. Six iterations of census work have each re-named ONE rect's owner by hand;
 * the thing that ends that loop is the map itself.
 *
 * So: rasterise the depth winner into a coarse lattice of probe pixels (every 10 px, 24x40 = 960 probes),
 * write it to `sdmc:/3ds/turok/ownermap.pgm` with the material index as the value, and log the material
 * table beside it. Offline, `tools/ppm_ab.py --owner ownermap.pgm` turns the two capture arms plus this
 * map into a PER-MATERIAL residual table — every draw on one line, ranked, with its population. The
 * question stops being "which draw owns this rect" and becomes "which draws differ", which is the
 * question the acceptance box actually needs answered.
 *
 * Cost: `debug 1` only, and only on the frame it dumps. The test is the same barycentric + z-winner test
 * `c3d_census_patch` already uses, pruned per triangle by its capture-space bounding box. */
#define C3D_OWN_NX 24
#define C3D_OWN_NY 40
static uint16_t      s_own[C3D_OWN_NX * C3D_OWN_NY];   /* material indices (uint16 since the registry grew past 255) */
static float         s_ownz[C3D_OWN_NX * C3D_OWN_NY];
/* ★ 3DS-6 (iter 155) — THE LOSER COLUMN (iter 154 §4's named probe): the SECOND-nearest cover, any
 * material. The winner map says which draw owns a cell; it cannot say whether another draw is stacked
 * just behind it, and iter 154 §3 promoted exactly that as the only remaining structure that explains
 * opposite-signed residuals on adjacent cells of ONE object (`mat 30` dark at (35,285), `mat 31`
 * bright at (35,275)). `ownloser != own` PROVES a different material is stacked behind the winner and
 * `z2 - z1` is how close; `ownloser == own` means the two nearest triangles are the same material (a
 * single surface at that cell, whose residual is pure shading — the retracted family). The mask is
 * the set of materials covering the cell so "a different set of draws here" is a number, not a guess
 * (materials are 1..s_nat_mat_count; 64 is well above the ~35 this scene ever reaches — anything higher
 * sets the top bit as "other"). */
static uint16_t      s_own2[C3D_OWN_NX * C3D_OWN_NY];
static float         s_ownz2[C3D_OWN_NX * C3D_OWN_NY];
static unsigned long long s_ownmask[C3D_OWN_NX * C3D_OWN_NY];

static void c3d_census_owner(const float *v, int ni, const float *mp, int mi)
{
    C3D_Mtx mvp, mono;
    int t, k, px, py;
    if (!v || ni < 3 || !mp || mi <= 0 || mi > s_nat_mat_count) return;
    c3d_native_tf_mono(&mono);
    c3d_native_mvp(&mvp, mp, &mono);
    for (t = 0; t + 2 < ni; t += 3) {
        float c[3][3];              /* capture px x, capture px y, z_ndc */
        float xlo = 1e9f, xhi = -1e9f, ylo = 1e9f, yhi = -1e9f;
        int ok = 1;
        for (k = 0; k < 3; k++) {
            const float *p = &v[(t + k) * 10];
            float x = p[0], y = p[1], z = p[2];
            float cw = mvp.r[3].x * x + mvp.r[3].y * y + mvp.r[3].z * z + mvp.r[3].w;
            float nx, ny;
            if (cw <= 0.0f) { ok = 0; break; }
            nx = (mvp.r[0].x * x + mvp.r[0].y * y + mvp.r[0].z * z + mvp.r[0].w) / cw;
            ny = (mvp.r[1].x * x + mvp.r[1].y * y + mvp.r[1].z * z + mvp.r[1].w) / cw;
            c[k][0] = (0.5f + 0.5f * nx) * C3D_CAP_W;   /* the map C3D_PATCH_* rests on (iter 149) */
            c[k][1] = (0.5f - 0.5f * ny) * C3D_CAP_H;
            c[k][2] = (mvp.r[2].x * x + mvp.r[2].y * y + mvp.r[2].z * z + mvp.r[2].w) / cw;
            if (c[k][0] < xlo) xlo = c[k][0]; if (c[k][0] > xhi) xhi = c[k][0];
            if (c[k][1] < ylo) ylo = c[k][1]; if (c[k][1] > yhi) yhi = c[k][1];
        }
        if (!ok) continue;
        {
            float d = (c[1][0] - c[0][0]) * (c[2][1] - c[0][1]) -
                      (c[2][0] - c[0][0]) * (c[1][1] - c[0][1]);
            int ix0, ix1, iy0, iy1;
            if (d > -1e-9f && d < 1e-9f) continue;
            ix0 = (int) (xlo / 10.0f); if (ix0 < 0) ix0 = 0;
            ix1 = (int) (xhi / 10.0f); if (ix1 > C3D_OWN_NX - 1) ix1 = C3D_OWN_NX - 1;
            iy0 = (int) (ylo / 10.0f); if (iy0 < 0) iy0 = 0;
            iy1 = (int) (yhi / 10.0f); if (iy1 > C3D_OWN_NY - 1) iy1 = C3D_OWN_NY - 1;
            for (py = iy0; py <= iy1; py++) {
                for (px = ix0; px <= ix1; px++) {
                    float fx = px * 10.0f, fy = py * 10.0f, l1, l2, l3, z;
                    int o = py * C3D_OWN_NX + px;
                    l1 = ((c[1][0] - fx) * (c[2][1] - fy) - (c[2][0] - fx) * (c[1][1] - fy)) / d;
                    l2 = ((c[2][0] - fx) * (c[0][1] - fy) - (c[0][0] - fx) * (c[2][1] - fy)) / d;
                    l3 = 1.0f - l1 - l2;
                    if (l1 < 0.0f || l2 < 0.0f || l3 < 0.0f) continue;
                    z = l1 * c[0][2] + l2 * c[1][2] + l3 * c[2][2];
                    /* iter 155: the mask records every material that covers this cell, and a new
                     * winner pushes the old winner (and its z) into the second-nearest slot. */
                    s_ownmask[o] |= (mi <= 63) ? (1ull << mi) : (1ull << 63);
                    if (z < s_ownz[o]) {
                        s_ownz2[o] = s_ownz[o]; s_own2[o] = s_own[o];
                        s_ownz[o] = z; s_own[o] = (uint16_t) mi;
                    } else if (z < s_ownz2[o]) {
                        s_ownz2[o] = z; s_own2[o] = (uint16_t) mi;
                    }
                }
            }
        }
    }
}

static void c3d_owner_dump(void)
{
    extern int g_cfg_debug;
    char lb[288];
    FILE *fp;
    int i, filled = 0;
    if (!g_cfg_debug) return;
    for (i = 0; i < C3D_OWN_NX * C3D_OWN_NY; i++) if (s_own[i]) filled++;
    snprintf(lb, sizeof lb, "[tgfx3ds] owner f=%d probes=%d/%d mats=%d",
             s_own_frames, filled, C3D_OWN_NX * C3D_OWN_NY, s_nat_mat_count);
    plat3dsBootLog(lb);
    /* The table the lattice's VALUES index into. Logged with the map so the offline tool never has to
     * guess what "mat 11" was: the combine, the material flags and the stage count are what a residual
     * difference is explained by, and they are already resolved here. */
    for (i = 0; i < s_nat_mat_count; i++) {
        const C3dUvDbg *ud = &s_nat_mats[i].uv;
        snprintf(lb, sizeof lb,
                 "[tgfx3ds] ownmat %d cc=%u fl=%08x nst=%d fog=%d tex=%d tex1=%d "
                 "uv=%.6f,%.6f,%.6f,%.6f q=%.4f,%.4f us=%.4f,%.4f dim=%dx%d/%dx%d mip=%d pt=%d",
                 i + 1, (unsigned) s_nat_mats[i].mat.key.combine, (unsigned) s_nat_mats[i].mat.key.flags,
                 s_nat_mats[i].plan.nstages, s_nat_mats[i].plan.fog,
                 (int) s_nat_mats[i].mat.tex, (int) s_nat_mats[i].mat.tex1,
                 (double) ud->sc_s, (double) ud->sc_t, (double) ud->bi_s, (double) ud->bi_t,
                 (double) ud->q_s, (double) ud->q_t, (double) ud->us, (double) ud->vs,
                 ud->w, ud->h, ud->pw, ud->ph, ud->mip, ud->point);
        plat3dsBootLog(lb);
    }
    /* ★ 3DS-6 (iter 155) — THE LOSER DUMP. Two consumers of the second-nearest cover:
     *  (a) `ownloser.pgm`, the same lattice as `ownermap.pgm` but with the second-nearest material, so
     *      offline `ppm_ab.py` can tell a single-surface cell from an overdraw cell per material;
     *  (b) the `owncell` lines below, printed for the viewmodel rect (capture x 0..50, y 275..320 =
     *      lattice px 0..4, py 27..32) where iter 154 placed all three outlier materials, plus a global
     *      `ownloser` population line and every overdraw cell outside the rect (capped). One boot then
     *      says whether a dark cell (mat 30) and a bright neighbour (mat 31) are covered by the SAME set
     *      of draws or not — the decidable question iter 154 §4 named. */
    {
        int over = 0, more = 0, px, py;
        for (i = 0; i < C3D_OWN_NX * C3D_OWN_NY; i++)
            if (s_own2[i] && s_own2[i] != s_own[i]) over++;
        snprintf(lb, sizeof lb, "[tgfx3ds] ownloser f=%d overdraw_cells=%d/%d (loser!=winner)",
                 s_own_frames, over, C3D_OWN_NX * C3D_OWN_NY);
        plat3dsBootLog(lb);
        for (py = 27; py <= 32 && py < C3D_OWN_NY; py++) {
            for (px = 0; px <= 4 && px < C3D_OWN_NX; px++) {
                int o = py * C3D_OWN_NX + px;
                int nm = __builtin_popcountll(s_ownmask[o]);
                if (!s_own[o]) continue;
                snprintf(lb, sizeof lb,
                         "[tgfx3ds] owncell %d,%d win=%d z=%.6f los=%d z2=%.6f nmats=%d",
                         px, py, (int) s_own[o], (double) s_ownz[o],
                         (int) s_own2[o], (double) s_ownz2[o], nm);
                plat3dsBootLog(lb);
            }
        }
        for (i = 0; i < C3D_OWN_NX * C3D_OWN_NY && more < 40; i++) {
            int cx = i % C3D_OWN_NX, cy = i / C3D_OWN_NX;
            int inside = (cy >= 27 && cy <= 32 && cx <= 4);
            int nm;
            if (inside || !s_own2[i] || s_own2[i] == s_own[i]) continue;
            nm = __builtin_popcountll(s_ownmask[i]);
            snprintf(lb, sizeof lb,
                     "[tgfx3ds] ownover %d,%d win=%d los=%d dz=%.6f nmats=%d",
                     cx, cy, (int) s_own[i], (int) s_own2[i],
                     (double) (s_ownz2[i] - s_ownz[i]), nm);
            plat3dsBootLog(lb);
            more++;
        }
    }
    fp = fopen("sdmc:/3ds/turok/ownermap.pgm", "wb");
    if (!fp) { plat3dsBootLog("[tgfx3ds] owner: fopen sdmc:/3ds/turok/ownermap.pgm FAILED"); return; }
    fprintf(fp, "P5\n%d %d\n255\n", C3D_OWN_NX, C3D_OWN_NY);
    {   /* PGM is 8-bit: the display map saturates indices >255; the printed
         * owncell/ownover lines carry the exact uint16 indices. */
        unsigned char pgm[C3D_OWN_NX * C3D_OWN_NY];
        for (i = 0; i < C3D_OWN_NX * C3D_OWN_NY; i++) pgm[i] = (unsigned char) (s_own[i] > 255 ? 255 : s_own[i]);
        fwrite(pgm, 1, sizeof pgm, fp);
    }
    fclose(fp);
    fp = fopen("sdmc:/3ds/turok/ownloser.pgm", "wb");
    if (fp) {
        fprintf(fp, "P5\n%d %d\n255\n", C3D_OWN_NX, C3D_OWN_NY);
        {   unsigned char pgm[C3D_OWN_NX * C3D_OWN_NY];
            for (i = 0; i < C3D_OWN_NX * C3D_OWN_NY; i++) pgm[i] = (unsigned char) (s_own2[i] > 255 ? 255 : s_own2[i]);
            fwrite(pgm, 1, sizeof pgm, fp);
        }
        fclose(fp);
    }
}

static void c3d_census_patch_reset(void)
{   int i;
    memset(&s_pat, 0, sizeof s_pat);
    memset(s_own, 0, sizeof s_own);
    memset(s_own2, 0, sizeof s_own2);
    memset(s_ownmask, 0, sizeof s_ownmask);
    for (i = 0; i < C3D_OWN_NX * C3D_OWN_NY; i++) { s_ownz[i] = 1e9f; s_ownz2[i] = 1e9f; }
}

/* iter 150: the per-frame half of the census (s_cen / s_shd) cleared at the SAME boundary as the
 * per-frame counters inside tgfx_c3d_native_frame_reset, so one report describes one whole frame. */
static void c3d_census_frame_clear(void)
{
    memset(&s_cen, 0, sizeof s_cen);
    memset(&s_shd, 0, sizeof s_shd);
}

/* ★ 3DS-6 (iter 161, lifted to the frame boundary in iter 172) — THE OTHER ARM'S DECISION. `natfogc` is
 * what the NATIVE planner chose; this line is what the Fast3D 3DS backend chose for every draw it recorded
 * in the same frame (`gfx_citro3d_fog_population`, port/fast3d/gfx_citro3d.cpp). A pair whose
 * `perdraw`/`pervertex` split disagrees is a real per-draw divergence: the arm with the per-vertex factor
 * interpolates a distance gradient over the triangle where the other holds one flat factor, or (the other
 * direction) writes a fog factor into the shade alpha of a draw whose alpha is still consumed. `hw` is the
 * residual class on that arm — draws that still fall back to the banding f24 FogLut. `n` is the arm's total
 * recorded cmds, printed so an empty population cannot be read as a null result.
 *
 * ★ It is called unconditionally at the frame boundary (`tgfx_c3d_native_frame_reset`), NOT from
 * `c3d_census_report`: that report returns early when the frame staged no native draw, which is exactly
 * arm A — the arm where this line describes the whole world instead of the leftovers. */
static void c3d_fogref_report(void)
{
    char line[224];
    int rpd = -1, rpv = -1, rhw = -1, ren = -1, rn = -1;
    int f = turokGfxRenderFrame();
    gfx_citro3d_fog_population(&rpd, &rpv, &rhw, &ren, &rn);
    snprintf(line, sizeof line,
             "[tgfx3ds] natfogref f=%d pervertex=%d perdraw=%d hw=%d fogged=%d of %d fast3d cmds",
             f, rpv, rpd, rhw, ren, rn);
    plat3dsBootLog(line);
}

static void c3d_census_report(void)
{
    extern int g_cfg_nativefogscale;   /* iter 153: the fog-factor scale arm (printed so "the arm moved no
                                        * pixel" can be told from "the arm was never taken"). */
    extern int g_cfg_nativefogwinv;     /* iter 165: the behind-camera reciprocal arm, printed for the same
                                        * reason — an arm whose line does not name it can be "measured" on
                                        * the wrong build. */
    extern int g_cfg_nativeuvbias;      /* iter 167: the half-texel centre-convention arm, same duty. */
    char line[224];
    /* `f` is the RENDER frame index, not a call counter: the caller (tgfx_c3d_native_frame_reset) already
     * chose the frame, and every line must name the frame the capture is keyed to. iter 150. */
    int f = turokGfxRenderFrame();
    if (!s_cen.draws) return;
    /* iter 157: `call`/`staged`/`mats` belong on THIS line — they are the three numbers that say whether a
     * duplicated per-draw line set is one draw list reported twice (call=2) or two draws (staged=2·mats). */
    s_cen_report_calls++;
    snprintf(line, sizeof line,
             "[tgfx3ds] census f=%d call=%d staged=%d mats=%d draws=%d fullyOut=%d inPanel=%d verts=%d w<=0=%.1f%% "
             "|x/w|>1=%.1f%% |y/w|>1=%.1f%% zNear=%.1f%% zFar=%.1f%% (raw zFar=%.1f%%)",
             f, s_cen_report_calls, s_cen_frame_draw, s_nat_mat_count,
             s_cen.draws, s_cen.fully_out, s_cen.partial, s_cen.verts,
             s_cen.verts ? 100.0 * s_cen.wneg / s_cen.verts : 0.0,
             s_cen.verts ? 100.0 * s_cen.xout / s_cen.verts : 0.0,
             s_cen.verts ? 100.0 * s_cen.yout / s_cen.verts : 0.0,
             s_cen.verts ? 100.0 * s_cen.znear / s_cen.verts : 0.0,
             s_cen.verts ? 100.0 * s_cen.zfar / s_cen.verts : 0.0,
             s_cen.verts ? 100.0 * s_cen.zfar_raw / s_cen.verts : 0.0);
    /* ★ 3DS-6 (iter 130): the wrap tally rides the same line's neighbour — a separate call site would
     * need its own cadence, and the census already owns the "what did this frame actually contain" job. */
    plat3dsBootLog(line);
    snprintf(line, sizeof line, "[tgfx3ds] wrapc f=%d nonrepeat=%d of %d native draws", f, s_wrap_nr, s_cen.draws);
    plat3dsBootLog(line);
    /* iter 137: the near-plane leg — `skipped` are draws this arm now refuses to submit (wholly
     * behind the eye), `straddle` those it still submits unclipped. A scene whose skipped count is 0
     * on this line is a scene where the change cannot move a pixel (the behavioural-neutrality check). */
    snprintf(line, sizeof line, "[tgfx3ds] natnear f=%d skipped=%d straddle=%d of %d native draws",
             f, s_near_skip, s_near_strad, s_cen.draws + s_near_skip);
    plat3dsBootLog(line);
    /* iter 135: the mip population (see s_mip_nr). */
    snprintf(line, sizeof line,
             "[tgfx3ds] natmipc f=%d mip=%d of %d native draws chains=%d uploads %d tex slots linFreeKB=%u",
             f, s_mip_nr, s_cen.draws, s_nmipchain, s_ntex, (unsigned) (linearSpaceFree() / 1024));
    plat3dsBootLog(line);
    /* iter 160: the alpha-cutoff population (see s_nat_cut). `cut` is the number of draws this frame
     * whose coverage is decided by the texedge cutoff — the population iter 160's hypothesis needed. */
    snprintf(line, sizeof line,
             "[tgfx3ds] natatc f=%d cut=%d zc=%d mask=%d off=%d of %d native draws",
             f, s_nat_cut, s_nat_zc, s_nat_mask, s_nat_atoff, s_cen.draws);
    plat3dsBootLog(line);
    /* iter 139: the fog-channel population (see s_nfog_pv/s_nfog_pd). `pd` is the population the
     * per-draw-average hypothesis needs to be non-empty. */
    snprintf(line, sizeof line,
             "[tgfx3ds] natfogc f=%d pervertex=%d perdraw=%d off=%d pre=%d fscale=%d winv=%d of %d native draws",
             f, s_nfog_pv, s_nfog_pd, s_nfog_off, s_nfog_pre, g_cfg_nativefogscale,
             g_cfg_nativefogwinv, s_cen.draws);
    plat3dsBootLog(line);
    /* ★ 3DS-6 (iter 174) — the per-draw factor's spread histogram (see s_nfog_pd_sp_*). `le1` draws have a
     * factor span under 1/255, i.e. the single byte they are written to loses nothing measurable; a draw in
     * `gt32` really does carry a gradient the flat lane discards. The line is printed unconditionally (when
     * the census prints) so `perdraw=0` reads as an empty population rather than a missing instrument. */
    snprintf(line, sizeof line,
             "[tgfx3ds] natfogspread f=%d perdraw=%d le1=%d le4=%d le16=%d le32=%d gt32=%d max=%d (1/255 units)",
             f, s_nfog_pd, s_nfog_pd_sp_le1, s_nfog_pd_sp_le4, s_nfog_pd_sp_le16,
             s_nfog_pd_sp_le32, s_nfog_pd_sp_gt32, s_nfog_pd_sp_max);
    plat3dsBootLog(line);
    /* iter 167: the uv-bias arm, named on its own line so "the frame did not move" can never be
     * confused with "the arm was never armed" (the lesson of iter 165 §5). */
    snprintf(line, sizeof line, "[tgfx3ds] natuvc f=%d uvbias_tenths=%d of %d native draws",
             f, g_cfg_nativeuvbias, s_cen.draws);
    plat3dsBootLog(line);
    /* iter 141: the shade census (c3d_census_shade). `shade` is the mean shade this program computes for
     * the lit draws, `amb` the mean ambient-only shade over the same vertices, `dir` the mean best n.l.
     * shade == amb with dir > 0 means the directional terms are cancelling/failing at the INPUT (the
     * lights handed over are not this draw's); shade == amb with dir ~ 0 means the normals are wrong;
     * shade >> amb means the shading is live and the residual's owner is elsewhere. `lit` is the
     * population, so an empty arm cannot be read as a null result. */
    snprintf(line, sizeof line,
             "[tgfx3ds] natshade f=%d lit=%d of %d native draws shade=%.3f amb=%.3f dir=%.3f "
             "nl=%d ambc=%02x%02x%02x",
             f, s_shd.lit, s_shd.draws,
             s_shd.lit ? s_shd.s_shade / s_shd.lit : 0.0,
             s_shd.lit ? s_shd.s_amb / s_shd.lit : 0.0,
             s_shd.lit ? s_shd.s_dir / s_shd.lit : 0.0,
             s_light_n,
             (unsigned) (s_lit_amb[0] < 0 ? 0 : (int) s_lit_amb[0]),
             (unsigned) (s_lit_amb[1] < 0 ? 0 : (int) s_lit_amb[1]),
             (unsigned) (s_lit_amb[2] < 0 ? 0 : (int) s_lit_amb[2]));
    plat3dsBootLog(line);
    /* ★★★ 3DS-6 (iter 156) — THE FROZEN-LIGHT POPULATION. `frozen_ne_live` counts the staged draws whose
     * OWN record-time light set differs from the set the live globals hold at this point (the frame's last
     * marker) — i.e. exactly the draws the pre-fix arm shaded with another object's rotated light direction.
     * `lk_stale` is the same count for the reflect-map axes. The live direction is printed with them so the
     * magnitude is nameable: `thelight`'s (-42,30,-36) re-normalised through a modelview rotation is a
     * different unit vector per object, and the shade step it drives is the 0.22<->1.0 flip, not a rounding. */
    {
        int i, litd = 0, stale = 0, lkst = 0;
        const int ln = s_light_n;
        for (i = 0; i < s_nat_mat_count; i++) {
            const C3dLitSet *L = &s_nat_mats[i].lit;
            int j, same = 1;
            if (!(s_nat_mats[i].mat.key.flags & TGFX_MF_LIGHTING)) continue;
            litd++;
            if (L->n != ln) same = 0;
            for (j = 0; j < 3 && same; j++)
                if (L->amb[j] != s_lit_amb[j]) same = 0;
            for (j = 0; j < 4 && same; j++) {
                int k;
                for (k = 0; k < 3; k++)
                    if (L->dir[j][k] != s_lit_coeff[j][k] || L->col[j][k] != s_lit_col[j][k]) { same = 0; break; }
            }
            if (!same) stale++;
            if ((s_nat_mats[i].mat.key.flags & TGFX_MF_TEXGEN)
                && (L->lk_valid != s_lookat_valid
                    || (L->lk_valid && memcmp(L->lk, s_lookat, sizeof s_lookat) != 0))) lkst++;
        }
        snprintf(line, sizeof line,
                 "[tgfx3ds] natlitc f=%d litdraws=%d frozen_ne_live=%d lk_stale=%d of %d native draws "
                 "live n=%d amb=%02x%02x%02x dir=%.4f,%.4f,%.4f",
                 f, litd, stale, lkst, s_cen.draws, ln,
                 (unsigned) (s_lit_amb[0] < 0 ? 0 : (int) s_lit_amb[0]),
                 (unsigned) (s_lit_amb[1] < 0 ? 0 : (int) s_lit_amb[1]),
                 (unsigned) (s_lit_amb[2] < 0 ? 0 : (int) s_lit_amb[2]),
                 (double) s_lit_coeff[0][0], (double) s_lit_coeff[0][1], (double) s_lit_coeff[0][2]);
        plat3dsBootLog(line);
    }
    /* iter 134: the edge-band tally. If `band` equals `draws`, no single draw owns the
     * band is a projection/clip property of the whole frame; if it is a small number, those draws are
     * the owners and the `bandd` lines below name them. */
    snprintf(line, sizeof line, "[tgfx3ds] bandc f=%d band=%d of %d native draws (|ny|>=%.2f)",
             f, s_cen.band, s_cen.draws, (double) C3D_BAND_NY);
    plat3dsBootLog(line);
    /* iter 142: the viewmodel-rect population. This is the number that makes the `vmd` lines below
     * readable as a measurement rather than a hope: `vm` is how many of the frame's draws reach the cells
     * iter 141 conditioned, and the px viewport the predicate used is printed with it. */
    snprintf(line, sizeof line,
             "[tgfx3ds] vmrect f=%d vm=%d of %d native draws (capture px x %.0f..%.0f y %.0f..%.0f of %.0fx%.0f)",
             f, s_cen.vm, s_cen.draws, (double) C3D_VMRECT_X0, (double) C3D_VMRECT_X1,
             (double) C3D_VMRECT_Y0, (double) C3D_VMRECT_Y1, (double) C3D_CAP_W, (double) C3D_CAP_H);
    plat3dsBootLog(line);
    /* iter 175: the stripe population — the partition's largest unenumerated residual region. Printed
     * unconditionally (like vmrect) so an empty stripe reads as a measured absence, not a missing arm. */
    snprintf(line, sizeof line,
             "[tgfx3ds] stripec f=%d stripe=%d of %d native draws (capture px x %.0f..%.0f y %.0f..%.0f)",
             f, s_cen.stripe, s_cen.draws, (double) C3D_STRIPE_PX0, (double) C3D_STRIPE_PX1,
             (double) C3D_STRIPE_PY0, (double) C3D_STRIPE_PY1);
    plat3dsBootLog(line);
    /* ★ 3DS-6 (iter 145/159): the patch's depth winner, one line per (PROBE, covering material). A probe
     * with `cov=0` is an ABSENCE (nothing of this frame covers that pixel under this compose), not a null
     * result — the count is printed per probe so the lattice cannot silently go empty. Entry `i=0` is the
     * nearest z, i.e. the draw the PICA's LESS test keeps there. `at=` is the probe's CAPTURE pixel, printed
     * so the offline reader joins it to both arms' pixels without assuming the lattice's map. `lit`/`sh` are
     * that draw's OWN per-draw shade census; `cv1`/`cv2` are the folded stage-1/2 constants
     * (`c3d_stage_const`, the exact WORDs that go into the TEV constant registers); `txs` is the sampled
     * texel's byte sum (the one number that says whether the texel this draw reads is bright or dark);
     * `bl=on/src/dst` is the plan's blend, which is what separates "a surface lost its shading" from "a
     * surface is not being drawn at all". One line per entry, not one long line per probe: 24 probes x 4
     * covering materials do not fit a boot-log line, and a truncated line is an unreadable measurement. */
    {
        char pl[512];
        int p, i, printed = 0;
        for (p = 0; p < C3D_PATCH_NP; p++) {
            int n = s_pat.pn[p];
            for (i = 0; i < n; i++) {
                const C3dPatchEnt *pe = &s_pat.e[p * C3D_PATCH_MAX + i];
                const C3dMatPlan *pp = (pe->mat > 0 && pe->mat <= s_nat_mat_count)
                                       ? &s_nat_mats[pe->mat - 1].plan : NULL;
                unsigned cv1 = 0, cv2 = 0;
                int txs = -1, bl = 0, bls = 0, bld = 0, nst = 0, unsup = 0;
                if (pp) {
                    nst = pp->nstages; unsup = pp->unsupported;
                    bl = pp->blend; bls = pp->blend_src; bld = pp->blend_dst;
                    if (pe->mat >= 1 && pe->mat <= s_nat_mat_count) {
                        if (nst > 1) cv1 = c3d_stage_const(pp, 1, &s_nat_mats[pe->mat - 1].mat);
                        if (nst > 2) cv2 = c3d_stage_const(pp, 2, &s_nat_mats[pe->mat - 1].mat);
                    }
                }
                if (pe->txl_ok)
                    txs = (int) (((pe->txl >> 16) & 0xFFu) + ((pe->txl >> 8) & 0xFFu) + (pe->txl & 0xFFu));
                snprintf(pl, sizeof pl,
                         "[tgfx3ds] patchp f=%d p=%d/%d at=%.0f,%.0f i=%d cov=%d mat=%d cc=%u lit=%d sh=%.3f "
                         "z=%.5f zw=%.6f fa=%.1f fc=%.1f fg=%d stp=%.4f,%.4f->%d,%d tpp=%.2f,%.2f "
                         "txl=%06x txs=%d pred=%06x cn=%.0f,%.0f,%.0f fogc=%06x cv1=%08x cv2=%08x "
                         "nst=%d unsup=%d bl=%d/%d/%d",
                         f, p, C3D_PATCH_NP, (double) C3D_PATCH_PX(p), (double) C3D_PATCH_PY(p),
                         i, s_pat.cov[p], pe->mat, pe->cc, pe->lit, (double) pe->shade,
                         (double) pe->z, (double) pe->zw,
                         pe->fa >= 0.0f ? (double) pe->fa : -1.0, (double) pe->fc, pe->fg,
                         (double) pe->ts, (double) pe->tt, pe->txi, pe->tiy,
                         (double) pe->tpp_u, (double) pe->tpp_v,
                         pe->txl_ok ? pe->txl : 0u, txs, pe->pred,
                         (double) pe->cn0, (double) pe->cn1, (double) pe->cn2, pe->fogc,
                         cv1, cv2, nst, unsup, bl, bls, bld);
                plat3dsBootLog(pl);
                printed++;
            }
        }
        if (!printed) {
            snprintf(line, sizeof line, "[tgfx3ds] patchc f=%d cov=0 rect=%.0f,%.0f,%.0f,%.0f",
                     f, (double) C3D_PATCH_X0, (double) C3D_PATCH_Y0,
                     (double) C3D_PATCH_X1, (double) C3D_PATCH_Y1);
            plat3dsBootLog(line);
        } else {
            snprintf(line, sizeof line, "[tgfx3ds] patchc f=%d entries=%d rect=%.0f,%.0f,%.0f,%.0f",
                     f, printed, (double) C3D_PATCH_X0, (double) C3D_PATCH_Y0,
                     (double) C3D_PATCH_X1, (double) C3D_PATCH_Y1);
            plat3dsBootLog(line);
        }
    }
    memset(&s_pat, 0, sizeof s_pat);
    { extern int g_cfg_natcull; static int s_cf = -1;
      if (g_cfg_natcull && s_cf != f) {
          snprintf(line, sizeof line, "[tgfx3ds] cullc f=%d mode=%d culled=%d of %d native draws",
                   f, g_cfg_natcull, s_cull_nr, s_cen.draws);
          plat3dsBootLog(line); s_cf = f;
      } }
    memset(&s_cen, 0, sizeof s_cen);
}

void tgfx_draw_mesh_mvp(TGfxMesh m, const TGfxMaterial *mat, const float *mp)
{
    int idx = (int)m - 1, mi, ni, k;
    int didx;
    const C3dMesh *me;
    if (!mp || !s_nat_ready) return;
    didx = ++s_cen_frame_draw;   /* iter 157: this draw's ordinal within the frame (0 resets it) */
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
      mi = c3d_native_stage_mat(mat, exp, ni, mp);
      HWF_END(HWB_MAT, _hw_m); }
    /* ★ 3DS-6 (iter 141): the shade census — see c3d_census_shade's block comment for why the residual's
     * shape (a mix to a constant, ceiling 124 vs 146) makes the SHADE INPUT the thing to count, not the
     * shading formula (that was checked term-for-term in iter 138 and is faithful). */
    { extern int g_cfg_debug, g_cfg_nocensus;
      if (g_cfg_debug && !g_cfg_nocensus && mi > 0 && mi <= s_nat_mat_count)
          c3d_census_shade(exp, ni, s_nat_mats[mi - 1].mat.key.flags, s_light_n - 1, 0);
    }
    /* ★ 3DS-6 (iter 134) — name the band's owners. The census projects every vertex with the same
     * compose the shader runs, so which draws reach the outer band is a CPU fact, and the plan
     * (`cc`/`fog`/`blend`/`at`/`nst`) is already resolved here: one boot then says whether the band's
     * draws are a single material class (→ its realization is the residual) or the whole frame's draws
     * (→ the band is a projection/clip property and no material change can move it). The first 8 are
     * logged with the tallies so a null capture cannot be read as "the probe never ran". */
    { extern int g_cfg_debug, g_cfg_nocensus;
      if (g_cfg_debug && !g_cfg_nocensus) {
          float bb[4] = { 0, 0, 0, 0 }, pbb[4] = { 0, 0, 0, 0 };
          int flags = c3d_census_draw(exp, ni, mp, bb, pbb);
          /* ★★★ 3DS-6 (iter 187) — THE COVERAGE-PARTITIONED BINDING CENSUS (`natcov`), one line per draw.
           * iter 186 §3.2 named the defect in its own read: the exhaustive `natdraw` census (iter 186) counts
           * every staged draw, including the 13 of 32 that project entirely OUTSIDE the panel — and the
           * reference's per-triangle clip never emits those, so their content is legitimately absent from
           * arm A. A multiset diff over all 32 therefore cannot tell "the native arm binds extra off-panel
           * textures" (harmless) from "the native arm binds the wrong texture on screen" (the residual).
           *
           * The coverage classification already exists — `c3d_census_draw` is what computes `fullyOut` /
           * `inPanel` for the aggregate `census` line ([`:4098`]) — and this is its per-draw consumer: the
           * same walk returns the draw's NDC bbox and (new, bit 3) `IN_PANEL`, so this ONE line carries the
           * two facts a per-surface verdict needs and which have never appeared together: the bytes-only
           * content identity (`thb`, iter 184's shared FNV) and whether that draw can reach the panel.
           *
           * Printed at RECORD time (not beside `natdraw`, which is replay time) because that is where the
           * draw's material index, projection and identity all exist, and because a material index can be
           * reused by two staged draws — a field on the retained material would keep only the last one's
           * coverage. `d=` is the per-frame draw ordinal (`didx`), so lines pair with `bandd`/`vmd`.
           * `debug 1` only; a play build computes none of it. */
          if (s_natcen_want && didx <= 64) {
              char cl[320];
              unsigned long long thb = 0;
              unsigned cc = 0;
              unsigned long tsr = 0, tsg = 0, tsb = 0, tsa = 0;
              if (mi > 0 && mi <= s_nat_mat_count) {
                  TGfxTex th = s_nat_mats[mi - 1].mat.tex;
                  int ti2 = (int) th - 1;
                  cc = (unsigned) s_nat_mats[mi - 1].mat.key.combine;
                  if (th > TGFX_NULL && ti2 >= 0 && ti2 < s_ntex && s_textures[ti2].used) {
                      thb = s_textures[ti2].bhash;
                      /* 3DS-6 (iter 188) - the bound content's PRICE, on the same line as its identity:
                       * the reference's [gbdraw] now carries the identical four sums, so the substituted
                       * pairs are priced in one boot without an offline join. */
                      tsr = s_textures[ti2].cr; tsg = s_textures[ti2].cg;
                      tsb = s_textures[ti2].cb; tsa = s_textures[ti2].ca;
                  }
              }
              snprintf(cl, sizeof cl,
                       "[tgfx3ds] natcov f=%d d=%d mat=%d pan=%d band=%d vm=%d str=%d "
                       "nx=%.2f..%.2f ny=%.2f..%.2f thb=%016llx cc=%u verts=%d "
                       "tr=%lu tg=%lu tb=%lu ta=%lu",
                       turokGfxRenderFrame(), didx, mi, (flags & 8) ? 1 : 0,
                       flags & 1, (flags & 2) ? 1 : 0, (flags & 4) ? 1 : 0,
                       (double) bb[0], (double) bb[1], (double) bb[2], (double) bb[3],
                       thb, cc, ni, tsr, tsg, tsb, tsa);
              plat3dsBootLog(cl);
          }
          /* ★★★ 3DS-6 (iter 211) — THE SHADE-INPUT LINE (`natshade2`), see `s_shd2`'s block comment.
           * Printed for every ON-PANEL lit draw (bit 3) rather than for the band alone, because the thing that
           * makes the band's numbers readable is the within-frame control next to them: the same census on the
           * same boot's non-band lit draws. `band=` carries the band fact, so the two populations can be split
           * without a second run, and a null (no line at all) is distinguishable from a zero (a line with
           * `n=0`) by the `s_shd2.n` gate. Capped so a frame cannot swamp the log. */
          if (s_natcen_want && s_shd_dr_lit && s_shd2.n > 0 && (flags & 8) && s_shdin_log < 16) {
              char sl[320];
              s_shd2.band = flags & 1;
              snprintf(sl, sizeof sl,
                       "[tgfx3ds] natshade2 #%d f=%d d=%d mat=%d band=%d vm=%d n=%d "
                       "nrm=%.2f,%.2f,%.2f i0=%.3f amb=%d,%d,%d L0C=%.2f,%.2f,%.2f L0K=%d,%d,%d "
                       "ref=%.4f shd=%.4f dmax=%.0f ndiff=%d",
                       s_shdin_log, turokGfxRenderFrame(), didx, mi, s_shd2.band,
                       (flags & 2) ? 1 : 0, s_shd2.n,
                       s_shd2.nrm[0], s_shd2.nrm[1], s_shd2.nrm[2], s_shd2.i0,
                       (int) s_shd2.amb[0], (int) s_shd2.amb[1], (int) s_shd2.amb[2],
                       s_shd2.c0[0], s_shd2.c0[1], s_shd2.c0[2],
                       (int) s_shd2.k0[0], (int) s_shd2.k0[1], (int) s_shd2.k0[2],
                       s_shd2.ref, s_shd2.shd, s_shd2.dmax, s_shd2.ndiff);
              plat3dsBootLog(sl);
              s_shdin_log++;
          }
          /* ★ 3DS-6 (iter 145): and the PATCH's depth winner — `vmd`/`vmrect` only prove a bbox reaches the
           * rect; this proves WHICH draw's triangle covers its centre and at what z (see C3D_PATCH_X0). */
          c3d_census_patch(exp, ni, mp, mi);
          /* ★ 3DS-6 (iter 146): the same walk, accumulated into the frame's owner lattice (see
           * c3d_census_owner). One boot then yields a per-material residual table instead of one
           * material per boot. */
          c3d_census_owner(exp, ni, mp, mi);
          if (flags & 1) {
              if (s_cen_blog < 8) {
                  char bl[224];
                  /* ★ 3DS-6 (iter 140) — the fog stage's CONSTANT and the gate's two live bits, on the
                   * owner line itself. iter 139 §5 asked "what does the fog mix toward?" and "is the gate
                   * the interpreter's?": both are one field each, so neither needs its own boot. The
                   * colour is the frozen plan value (the same WORD `c3d_stage_const` folds into the stage
                   * constant); `fg`/`fd` are the interpreter's G_FOG / use-fog bits recorded at this very
                   * draw, which is what `c3d_mat_wants_fog` ORs. */
                  snprintf(bl, sizeof bl,
                           "[tgfx3ds] bandd #%d d=%d f=%d mat=%d cc=%u nst=%d fog=%d fsi=%d fc=%02x%02x%02x "
                           "fg=%d fd=%d blend=%d %d/%d at=%d/%d "
                           "dep=%d/%d ny=%.2f..%.2f nx=%.2f..%.2f verts=%d",
                           s_cen_blog, didx, turokGfxRenderFrame(),
                           mi, (unsigned) s_nat_mats[mi - 1].mat.key.combine,
                           s_nat_mats[mi - 1].plan.nstages, s_nat_mats[mi - 1].plan.fog,
                           s_nat_mats[mi - 1].plan.fog_stage,
                           s_nat_mats[mi - 1].plan.fog_rgba[0], s_nat_mats[mi - 1].plan.fog_rgba[1],
                           s_nat_mats[mi - 1].plan.fog_rgba[2],
                           s_fog_geom, s_fog_draw,
                           s_nat_mats[mi - 1].plan.blend, s_nat_mats[mi - 1].plan.blend_src,
                           s_nat_mats[mi - 1].plan.blend_dst, s_nat_mats[mi - 1].plan.at_en,
                           s_nat_mats[mi - 1].plan.at_ref, s_nat_mats[mi - 1].plan.depth_test,
                           s_nat_mats[mi - 1].plan.depth_write,
                           (double) bb[2], (double) bb[3], (double) bb[0], (double) bb[1], ni);
                  plat3dsBootLog(bl);
                  s_cen_blog++;
              }
          }
          /* ★ 3DS-6 (iter 142) — NAME THE VIEWMODEL CELLS' OWNERS, with THEIR shade.
           * iter 141 §5.2: the frame-wide `natshade` mean cannot answer the open question (is THIS draw's
           * shade the ambient alone?), so the draw that reaches the cells iter 141 conditioned is logged with
           * its per-draw shade/amb/dir (`s_shd_dr_*`, the last c3d_census_shade call = this draw), its
           * combiner and its plan, plus the px bbox it actually projected into — which is also the check on
           * the NDC->capture map (see C3D_VMRECT_X0's block comment). */
          if ((flags & 2) && mi > 0 && mi <= s_nat_mat_count) {
              if (s_cen_vmlog < 8) {
                  char vl[248];
                  snprintf(vl, sizeof vl,
                           "[tgfx3ds] vmd #%d d=%d f=%d mat=%d cc=%u nst=%d fog=%d blend=%d at=%d "
                           "lit=%d shade=%.3f amb=%.3f dir=%.3f px=%.0f..%.0f,%.0f..%.0f "
                           "ndc=%.2f..%.2f,%.2f..%.2f verts=%d flags=%08x t1=%d",
                           s_cen_vmlog, didx, turokGfxRenderFrame(),
                           mi, (unsigned) s_nat_mats[mi - 1].mat.key.combine,
                           s_nat_mats[mi - 1].plan.nstages, s_nat_mats[mi - 1].plan.fog,
                           s_nat_mats[mi - 1].plan.blend, s_nat_mats[mi - 1].plan.at_en,
                           s_shd_dr_lit, (double) s_shd_dr_shade, (double) s_shd_dr_amb,
                           (double) s_shd_dr_dir,
                           (double) pbb[0], (double) pbb[1], (double) pbb[2], (double) pbb[3],
                           (double) bb[0], (double) bb[1], (double) bb[2], (double) bb[3], ni,
                           (unsigned) s_nat_mats[mi - 1].mat.key.flags,
                           (int) s_nat_mats[mi - 1].mat.tex1);
                  plat3dsBootLog(vl);
                  s_cen_vmlog++;
              }
          }
          /* ★ 3DS-6 (iter 175) — NAME THE STRIPE'S OWNER DRAWS (the partition's `stripe`, capture px
           * x 0..96 y 40..280, iter-174 §5's named next). Same columns as `bandd` plus the capture-px
           * bbox, so the offline reader can join each owner to the region directly. A `cc=12/13` family
           * here makes the stripe and the two edge bands one mechanism; a different/empty family means the
           * stripe is not world shading and the shading-family refutations do not reach it. */
          if ((flags & 4) && mi > 0 && mi <= s_nat_mat_count) {
              if (s_cen_slog < 8) {
                  char sl[248];
                  snprintf(sl, sizeof sl,
                           "[tgfx3ds] striped #%d d=%d f=%d mat=%d cc=%u nst=%d fog=%d fsi=%d fc=%02x%02x%02x "
                           "fg=%d fd=%d blend=%d %d/%d at=%d/%d dep=%d/%d "
                           "px=%.0f..%.0f,%.0f..%.0f ndc=%.2f..%.2f,%.2f..%.2f verts=%d",
                           s_cen_slog, didx, turokGfxRenderFrame(),
                           mi, (unsigned) s_nat_mats[mi - 1].mat.key.combine,
                           s_nat_mats[mi - 1].plan.nstages, s_nat_mats[mi - 1].plan.fog,
                           s_nat_mats[mi - 1].plan.fog_stage,
                           s_nat_mats[mi - 1].plan.fog_rgba[0], s_nat_mats[mi - 1].plan.fog_rgba[1],
                           s_nat_mats[mi - 1].plan.fog_rgba[2],
                           s_fog_geom, s_fog_draw,
                           s_nat_mats[mi - 1].plan.blend, s_nat_mats[mi - 1].plan.blend_src,
                           s_nat_mats[mi - 1].plan.blend_dst, s_nat_mats[mi - 1].plan.at_en,
                           s_nat_mats[mi - 1].plan.at_ref, s_nat_mats[mi - 1].plan.depth_test,
                           s_nat_mats[mi - 1].plan.depth_write,
                           (double) pbb[0], (double) pbb[1], (double) pbb[2], (double) pbb[3],
                           (double) bb[0], (double) bb[1], (double) bb[2], (double) bb[3], ni);
                  plat3dsBootLog(sl);
                  s_cen_slog++;
              }
          }
          /* iter 150: the census is reported at the FRAME BOUNDARY now (tgfx_c3d_native_frame_reset),
           * so a line set describes one whole frame and can be matched to the captured PPM. */
      } }
    if (!mi) {
        extern int g_cfg_debug;
        if (g_cfg_debug && s_cen_nomat < 8) {
            char line[160];
            snprintf(line, sizeof line,
                     "[tgfx3ds] native draw NO PLAN d=%d f=%d combine=%u matcount=%d",
                     didx, turokGfxRenderFrame(), (unsigned) mat->key.combine, s_nat_mat_count);
            plat3dsBootLog(line);
            s_cen_nomat++;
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
    s_cen_frame_draw++;          /* keep the frame's draw ordinal unique across both transports */
    { HWF_BEGIN(_hw_m)
      mi = c3d_native_stage_mat(mat, s_exp, nv, mp);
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
