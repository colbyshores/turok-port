/*
 * tgfx_common.c — platform-agnostic part of the native renderer HAL (port/include/turok_gfx.h):
 * the code both backends (tgfx_gl.c, tgfx_c3d.c) share, plus the boot-time HAL self-tests.
 */
#include "turok_gfx.h"
#include "turok_statetrace.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "turok_hwinstr.h"
#include "turok_env.h"
#include "tgfx_resid.h"
#if !defined(PLATFORM_3DS)
#include <malloc.h>
#endif
/* ★ NOTE: <math.h> is deliberately NOT included. The game tree force-includes its own math
 * declarations and several TUs in this port have been bitten by an IMPLICITLY DECLARED float fn
 * (a bare `fabsf`/`fmodf` becomes `int f()` => garbage return, see CLAUDE.md's fmodf lesson).
 * The self-tests below therefore use explicit comparisons, never a libm call. */

static int s_init_done = 0;

static int tgfx_nearclip_selftest(void);   /* PD-revision 3 (defined below) */
int tgfx_frameclear_selftest(void);        /* S4 frame-clear bands (defined below) */

void tgfx_native_init(void)
{
    if (s_init_done) return;
    s_init_done = 1;

    /* The near-clip self-test runs before anything else so a broken clipper is caught without a
     * GPU, a capture or a device. */
    if (turokEnvHasWord(TENV_SELFTEST, "clip"))
        tgfx_nearclip_selftest();
    /* The frame-clear band decomposition, same rule. */
    if (turokEnvHasWord(TENV_SELFTEST, "frame"))
        tgfx_frameclear_selftest();
}

/* ============================ PD-revision 3: near-clip ============================
 * Mirrors the interpreter's §29 Sutherland-Hodgman pass (port/fast3d/gfx_pc.cpp:1679-1736) so a
 * native draw is cut on exactly the plane Fast3D cuts on. The interpreter keeps its inserted
 * vertices on the plane and fans the result into two triangles; this returns the polygon and
 * lets the caller fan it. Pure float math, no backend state — shared so the GL path, the C3D
 * path and the self-test below cannot drift.
 *
 * ★ WHY THE PLANE IS `z + w*(1+GB)` AND NOT `z >= 0`: Turok's clip space is N64/guPerspective
 * (lib/ultralib/src/gu/perspective.c: m[2][3] = -1, so with N64's ROW-vector convention
 * w = -z_view > 0 in front of the eye; m[2][2] = (n+f)/(n-f), m[3][2] = 2nf/(n-f), and checking
 * z_view = -n and -f gives clip z = -w at NEAR and +w at FAR, i.e. the ordinary GL/PICA clip
 * volume -w <= z <= w). `-w <= z` is therefore the near plane and this predicate is it with the
 * interpreter's guard band; the earlier wording in this comment ("near at z = +w") was simply
 * wrong. No vertex inside the volume is cut, so only the guard band's tolerance changes.
 *
 * ★ PD's warning, ported: do NOT "clamp z" instead of clipping. §44.95 row 7 / 44.96
 * (../perfect_dark/docs/gbi_removal/44_kill_the_gbi_log.md) is a shipped, hardware-confirmed
 * regression from `z = max(z,-w)`: for w<0 that is a huge POSITIVE value, and it corrupts depth
 * and the clip crossing. The clamp is only safe AFTER a software near-clip has removed every
 * w<0 vertex — its precondition, which is this function. */
int tgfx_clip_near_tri(const TGfxClipPos in[3], TGfxClipPos out[4])
{
    float d[3];
    int np = 0, e;

    for (e = 0; e < 3; e++)
        d[e] = in[e].z + in[e].w * (1.0f + TGFX_NEAR_GB);

    for (e = 0; e < 3; e++) {
        const int e2 = (e + 1) % 3;
        const int ine  = (d[e]  >= 0.0f);
        const int ine2 = (d[e2] >= 0.0f);
        if (ine) out[np++] = in[e];
        if (ine != ine2) {
            /* edge crosses the plane: insert the intersection (t = 0 at this vertex) */
            const float t = d[e] / (d[e] - d[e2]);
            out[np].x = in[e].x + t * (in[e2].x - in[e].x);
            out[np].y = in[e].y + t * (in[e2].y - in[e].y);
            out[np].z = in[e].z + t * (in[e2].z - in[e].z);
            out[np].w = in[e].w + t * (in[e2].w - in[e].w);
            np++;
        }
    }
    return (np >= 3) ? np : 0;
}

int tgfx_clip_fan_indices(int np, int idx[6])
{
    if (np < 3) return 0;
    idx[0] = 0; idx[1] = 1; idx[2] = 2;
    if (np == 3) return 3;
    /* a quad MUST become two triangles; emitting 4 vertices into a triangle list is a
     * corruption bug, not a seam (see the declaration comment in turok_gfx.h). */
    idx[3] = 0; idx[4] = 2; idx[5] = 3;
    return 6;
}

/* ---- self-test (TUROK_SELFTEST=clip): falsifiable, no GPU needed ----
 * The four properties the C3D clip depends on:
 *   (1) a fully-in-front triangle comes back UNTOUCHED (the fast path must be free);
 *   (2) every returned vertex is on or in front of the plane (the PICA precondition);
 *   (3) an inserted vertex lands ON the plane (t exact) so the cut edge cannot re-clip;
 *   (4) w > 0 for every returned vertex — the property d >= 0 is supposed to imply, and the one
 *       that makes "straddle => clip" sufficient (a vertex with w <= 0 must never survive).
 * The corpus uses real Turok-shaped numbers: a guPerspective-like z/w (near 4, far 1024, so
 * z = a*w + b with a ~ -0.99, b ~ -4) and section-sized world coordinates in the thousands. */
static int tgfx_nearclip_selftest(void)
{
    static const float kNear = 4.0f, kFar = 1024.0f;
    const float a = (kNear + kFar) / (kNear - kFar);        /* m[2][2] */
    const float b = (2.0f * kNear * kFar) / (kNear - kFar); /* m[3][2] */
    int fails = 0, cases = 0;

    /* corner: clip-space position of a world-space xyz through a view translation (z_view = z - camz)
     * with the real projection — w = -z_view, z = a*z_view + b. */
    #define MK(p, X, Y, Zv) do { p.x = (X); p.y = (Y); p.w = -(Zv); p.z = a * (Zv) + b; } while (0)

    /* case table: z_view of each vertex; negative = IN FRONT of the eye (camera looks down -z),
     * so w = -z_view > 0. Positive = behind the eye. */
    static const float cases_zv[5][3] = {
        { -50.0f, -60.0f, -45.0f },   /* all in front            -> 3, untouched  */
        {   5.0f, -60.0f, -45.0f },   /* one behind the eye      -> 4 (quad)    */
        {  30.0f,  10.0f, -45.0f },   /* two behind              -> 3            */
        {  10.0f,   8.0f,   6.0f },   /* all behind              -> 0 (drop)     */
        {   0.0f, -60.0f, -45.0f },   /* exactly at the eye plane-> 4, degenerate t=1 */
    };

    for (int c = 0; c < 5; c++) {
        TGfxClipPos in[3], out[4];
        int np; float mind = 1e9f, maxw = -1e9f;
        cases++;
        for (int i = 0; i < 3; i++) {
            MK(in[i], 100.0f * (float)(i + 1), 40.0f * (float)(i - 1), cases_zv[c][i]);
        }
        np = tgfx_clip_near_tri(in, out);
        if (np == 3 && cases_zv[c][0] < 0.0f && cases_zv[c][1] < 0.0f && cases_zv[c][2] < 0.0f) {
            /* (1) untouched fast path */
            for (int i = 0; i < 3; i++)
                if (out[i].x != in[i].x || out[i].y != in[i].y || out[i].z != in[i].z || out[i].w != in[i].w) {
                    fprintf(stderr, "[cliptest] case %d: in-front triangle was MODIFIED\n", c); fails++;
                }
        }
        if (cases_zv[c][0] > 0.0f && cases_zv[c][1] > 0.0f && cases_zv[c][2] > 0.0f) {
            if (np != 0) { fprintf(stderr, "[cliptest] case %d: all-behind returned np=%d (want 0)\n", c, np); fails++; }
            continue;
        }
        for (int i = 0; i < np; i++) {
            const float d = out[i].z + out[i].w * (1.0f + TGFX_NEAR_GB);
            if (d < mind) mind = d;
            if (out[i].w > maxw) maxw = out[i].w;
            /* (2)+(4) */
            if (d < -1e-3f || out[i].w <= 0.0f) {
                fprintf(stderr, "[cliptest] case %d vert %d: d=%.4f w=%.4f (want d>=0, w>0)\n", c, i, d, out[i].w);
                fails++;
            }
        }
        /* (3) at least one vertex sits on the plane for a straddling case */
        if (np > 3 && mind > 1e-3f) {
            fprintf(stderr, "[cliptest] case %d: np=%d but no inserted vertex on the plane (mind=%.4f)\n", c, np, mind);
            fails++;
        }
        fprintf(stderr, "[cliptest] case %d np=%d mind=%.5f maxw=%.2f\n", c, np, mind, maxw);
    }

    /* ---- (5) THE FAN — the property that was WRONG in the GL consumer. A clip result is a
     * POLYGON; a triangle-list draw needs a FAN of it. The GL path used to append the polygon's
     * 4 vertices verbatim into a GL_TRIANGLES list, which (a) drops half of every quad and
     * (b) shifts every FOLLOWING triangle's vertex alignment by one, so the rest of a straddling
     * mesh rasterises as garbage. Falsifiable here without a GPU: the fanned triangles' total area
     * must equal the polygon's own area, and the emitted count must be a multiple of 3. ---- */
    {
        TGfxClipPos in[3], poly[4];
        int idx[6], np, ni, k, ntri = 0, fails_fan = 0;
        double a_poly = 0.0, a_tri = 0.0;
        cases++;
        /* x/y from a real section-sized face; z from the projection. The third vertex is pushed
         * past the plane (z+w < 0) so the cut produces a QUAD - the case the fan must handle. */
        MK(in[0], -300.0f, -100.0f, -50.0f);
        MK(in[1],  250.0f, -120.0f, -60.0f);
        MK(in[2],   40.0f,  320.0f,   5.0f);
        /* keep w > 0 (no libm here: see the include note above) */
        if (in[2].w < 0.0f) in[2].w = -in[2].w;

        np = tgfx_clip_near_tri(in, poly);
        ni = tgfx_clip_fan_indices(np, idx);
        if (np != 4) { fprintf(stderr, "[cliptest] fan: clip returned np=%d (want 4, a quad)\n", np); fails_fan++; }
        if (ni % 3 != 0 || ni != (np == 4 ? 6 : 3)) {
            fprintf(stderr, "[cliptest] fan: emitted %d indices for np=%d (want a multiple of 3)\n", ni, np);
            fails_fan++;
        }
        for (k = 0; k < ni; k++)
            if (idx[k] < 0 || idx[k] >= np) { fprintf(stderr, "[cliptest] fan: index %d out of range\n", idx[k]); fails_fan++; }
        if (np >= 3) {
            /* shoelace in NDC x/y (these verts all have comparable w, so the divide is monotone) */
            for (k = 0; k < np; k++) {
                const int k2 = (k + 1) % np;
                a_poly += (double) poly[k].x / poly[k].w * poly[k2].y / poly[k2].w
                        - (double) poly[k2].x / poly[k2].w * poly[k].y / poly[k].w;
            }
            a_poly = (a_poly < 0.0) ? -a_poly : a_poly;
            a_poly *= 0.5;
            for (k = 0; k + 2 < ni; k += 3) {
                const TGfxClipPos *p0 = &poly[idx[k]], *p1 = &poly[idx[k + 1]], *p2 = &poly[idx[k + 2]];
                double t = (double) p0->x / p0->w * p1->y / p1->w - (double) p1->x / p1->w * p0->y / p0->w
                         + (double) p1->x / p1->w * p2->y / p2->w - (double) p2->x / p2->w * p1->y / p1->w
                         + (double) p2->x / p2->w * p0->y / p0->w - (double) p0->x / p0->w * p2->y / p2->w;
                a_tri += (t < 0.0 ? -t : t) * 0.5;
                ntri++;
            }
            if (ntri != (np == 4 ? 2 : 1)) { fprintf(stderr, "[cliptest] fan: %d triangles for np=%d\n", ntri, np); fails_fan++; }
            const double adiff = (a_poly - a_tri < 0.0) ? (a_tri - a_poly) : (a_poly - a_tri);
            if (a_poly > 1e-6 && adiff > 1e-3 * a_poly) {
                fprintf(stderr, "[cliptest] fan: area %.4f != polygon area %.4f (uncovered %.1f%%)\n",
                        a_tri, a_poly, 100.0 * (a_poly - a_tri) / a_poly);
                fails_fan++;
            }
        }
        fprintf(stderr, "[cliptest] case %d fan np=%d indices=%d tris=%d area %.4f/%.4f -> %s\n",
                cases - 1, np, ni, ntri, a_tri, a_poly, fails_fan ? "FAIL" : "OK");
        fails += fails_fan;
    }
    #undef MK
    fprintf(stderr, "[cliptest] %d cases, %d failures -> %s\n", cases, fails, fails ? "FAIL" : "PASS");
    return fails;
}


/* ============================ PD-revision 4: resource ownership ============================
 * The ledger behind turok_gfx.h's owner API: every mesh/texture create records (owner, kind,
 * handle) while an owner is current; evicting that owner's cart-cache entry moves its records to
 * a pending list that tgfx_owner_flush() drains at END of frame. See the header comment for why
 * frees are deferred and why the handles are refcounted (the backends own the refcounts). */
typedef struct { const void *owner; uint32_t handle; uint16_t kind; } TGfxOwnerRef;

static TGfxOwnerRef *s_ownrefs;  static int s_nown, s_capown;
static int s_ndead;               /* tombstoned ledger entries (owner == NULL) below s_nown */
static TGfxOwnerRef *s_pending;  static int s_npending, s_cappending;
static const void   *s_cur_owner;
static int           s_level_pending;   /* a level reset's releases are queued: the boundary is the next flush */

static int own_push(const void *owner, uint32_t handle, int kind)
{
    TGfxOwnerRef **arr = &s_pending;
    int *n = &s_npending, *cap = &s_cappending;
    TGfxOwnerRef *a;
    if (*n == *cap) {
        int nc = *cap ? *cap * 2 : 256;
        a = (TGfxOwnerRef *) realloc(*arr, (size_t) nc * sizeof(**arr));
        if (!a) return 0;
        *arr = a; *cap = nc;
    }
    (*arr)[*n].owner  = owner;
    (*arr)[*n].handle = handle;
    (*arr)[*n].kind   = (uint16_t) kind;
    (*n)++;
    return 1;
}

/* OWNER-O1: open-addressed (linear probe) set of ledger indices keyed on (owner, kind, handle).
 * Stores ledger index + 1 (0 = empty). Entries are only ever added at the tail (sref_push) or the
 * whole ledger is compacted (tgfx_owner_release), which rebuilds the set, so no tombstones. The
 * table doubles whenever the ledger reaches half its size (starts 2048 x uint16 = 4 KB). It used
 * to be fixed at 2048 and ABANDON itself past 1024 entries, after which every adopt was a linear
 * scan of the whole ledger: 2000-5000 entries in a real session, ~0.3 ms per draw late on the
 * 3DS. It now stops only at OIDX_MAX (uint16 index limit), far past any measured ledger. */
#define OIDX_MIN 2048                      /* power of two (R11: mask, not %) */
#define OIDX_MAX 65536
static unsigned short s_oidx_min[OIDX_MIN];
static unsigned short *s_oidx = s_oidx_min;
static unsigned s_oidx_n = OIDX_MIN;
static int s_oidx_ok = 1;
static unsigned oidx_slot(const void *owner, uint32_t handle, int kind)
{
    unsigned x = (unsigned)(size_t) owner >> 3;
    x ^= handle * 0x9E3779B1u;
    x ^= (unsigned) kind * 0x85EBCA6Bu;
    x ^= x >> 15;
    x *= 0x2C1B3C6Du;
    x ^= x >> 13;
    return x & (s_oidx_n - 1);
}
static void oidx_ins(int idx)
{
    unsigned h = oidx_slot(s_ownrefs[idx].owner, s_ownrefs[idx].handle, s_ownrefs[idx].kind);
    while (s_oidx[h]) h = (h + 1) & (s_oidx_n - 1);
    s_oidx[h] = (unsigned short)(idx + 1);
}
static void oidx_add(int idx)
{
    if (!s_oidx_ok) return;
    if ((unsigned) idx >= s_oidx_n / 2) {
        unsigned nn = s_oidx_n * 2;
        unsigned short *t = nn <= OIDX_MAX ? (unsigned short *) calloc(nn, sizeof *t) : NULL;
        int i;
        if (!t) { s_oidx_ok = 0; return; }
        if (s_oidx != s_oidx_min) free(s_oidx);
        s_oidx = t; s_oidx_n = nn;
        for (i = 0; i < idx; i++) if (s_ownrefs[i].owner) oidx_ins(i);   /* tombstones are not members */
    }
    oidx_ins(idx);
}
static int oidx_has(const void *owner, uint32_t handle, int kind)
{
    unsigned h = oidx_slot(owner, handle, kind);
    unsigned e;
    while ((e = s_oidx[h]) != 0) {
        const TGfxOwnerRef *r = &s_ownrefs[e - 1];
        if (r->owner == owner && r->handle == handle && r->kind == (uint16_t) kind) return 1;
        h = (h + 1) & (s_oidx_n - 1);
    }
    return 0;
}
/* Remove ledger entry `idx` from the set (it must be present). Linear-probe backward-shift deletion:
 * every later entry of the probe cluster that may no longer be reachable past the hole is moved into
 * it, so the table stays tombstone-free and lookups see exactly the remaining set. Must run while
 * s_ownrefs[idx] still holds its key. */
static void oidx_del(int idx)
{
    const unsigned mask = s_oidx_n - 1;
    unsigned h = oidx_slot(s_ownrefs[idx].owner, s_ownrefs[idx].handle, s_ownrefs[idx].kind);
    unsigned j, k;
    while (s_oidx[h] != (unsigned short)(idx + 1)) {
        if (s_oidx[h] == 0) return;      /* not indexed: nothing to remove */
        h = (h + 1) & mask;
    }
    s_oidx[h] = 0;
    for (j = (h + 1) & mask; s_oidx[j] != 0; j = (j + 1) & mask) {
        const TGfxOwnerRef *r = &s_ownrefs[s_oidx[j] - 1];
        k = oidx_slot(r->owner, r->handle, r->kind);
        /* the entry at j stays iff its home k lies cyclically in (h, j] */
        if (h <= j ? (h < k && k <= j) : (h < k || k <= j)) continue;
        s_oidx[h] = s_oidx[j];
        s_oidx[j] = 0;
        h = j;
    }
}
static void oidx_rebuild(void)
{
    int i;
    memset(s_oidx, 0, s_oidx_n * sizeof *s_oidx);
    s_oidx_ok = 1;
    for (i = 0; i < s_nown && s_oidx_ok; i++) if (s_ownrefs[i].owner) oidx_add(i);
}

static int sref_push(const void *owner, uint32_t handle, int kind)
{
    TGfxOwnerRef *a;
    if (s_nown == s_capown) {
        int nc = s_capown ? s_capown * 2 : 512;
        a = (TGfxOwnerRef *) realloc(s_ownrefs, (size_t) nc * sizeof(*s_ownrefs));
        if (!a) return 0;
        s_ownrefs = a; s_capown = nc;
    }
    s_ownrefs[s_nown].owner  = owner;
    s_ownrefs[s_nown].handle = handle;
    s_ownrefs[s_nown].kind   = (uint16_t) kind;
    s_nown++;
    oidx_add(s_nown - 1);
    return 1;
}

void tgfx_owner_begin(const void *owner) { s_cur_owner = owner; }
void tgfx_owner_end(void) { s_cur_owner = NULL; }

/* Record `handle` as owned by the current owner, ONCE per (owner, handle, kind). Returns 1 when
 * this is the first time THIS owner holds the handle (the caller then bumps the backend refcount),
 * 0 when it already does (a re-create of the same content: no new reference). */
int tgfx_owner_adopt(int kind, uint32_t handle)
{
    int i;
    if (handle == TGFX_NULL || s_cur_owner == NULL) return 0;
    {
        int found;
        if (s_oidx_ok) {
            found = oidx_has(s_cur_owner, handle, kind);
        } else {
            found = 0;
            for (i = 0; i < s_nown; i++)
                if (s_ownrefs[i].owner == s_cur_owner && s_ownrefs[i].handle == handle &&
                    s_ownrefs[i].kind == (uint16_t) kind) { found = 1; break; }
        }
        if (found) return 0;
    }
    /* On a ledger allocation failure report 1 (leak) rather than 0 (an unbalanced decrement
     * that could destroy an object another owner still references). */
    sref_push(s_cur_owner, handle, kind);
    return 1;
}

int tgfx_owner_adopt_as(const void *owner, int kind, uint32_t handle)
{
    const void *saved = s_cur_owner;
    int first;
    s_cur_owner = owner;
    first = tgfx_owner_adopt(kind, handle);
    s_cur_owner = saved;
    return first;
}

/* BURST-FIX: a release TOMBSTONES the owner's entries (owner = NULL) and unlinks each from the set
 * in place, instead of compacting the ledger and rebuilding the whole set on every call. The rebuild
 * was O(ledger) hashing per release - the ledger reaches 4000+ entries in a session - and two paths
 * release every frame: the 3DS frame-hold owner (tgfx_c3d_native_frame_reset), and the HUD's 96-slot
 * texture registry, which recycles a slot (and releases its owner) on every miss. A HUD element
 * whose tint/alpha changes per frame (the weapon-select barrel: the selected icon's pulse and the
 * spin/fade alphas, onscrn.c DrawWeaponSelectItem) misses on every block of every icon, ~15
 * releases per frame for the 1-3 s it is on screen: the Old-3DS "slowdown when enemies die" bursts
 * (HUD 40-90 ms per frame, growing with the ledger over the session).
 * Observable behaviour is unchanged: the live entries keep their relative order (tombstones are
 * skipped), so the pending-release queue is filled in exactly the order the compacting version
 * used, and the set answers adopt() exactly as before. Tombstones are trimmed off the tail at once
 * and compacted away (one rebuild) only when they outnumber the live entries, so the rebuild cost
 * is amortised over at least as many releases as there are live entries. */
/* One line per level reset: the residency peaks of the level being left (debug 1 on the 3DS, TUROK_MEMW
 * on the host). */
static void resid_level_log(void)
{
    TGfxResStats rs;
    char b[200];
#if defined(PLATFORM_3DS)
    extern void plat3dsBootLog(const char *);
#else
    if (!turokEnv(TENV_MEMW)) return;
#endif
    tgfx_resid_stats(&rs);
    snprintf(b, sizeof b, "[memlvl] n=%u texPkKB=%u meshPkKB=%u spanPkKB=%u liveTex=%d liveMesh=%d ledger=%d",
             rs.levels, (unsigned) (rs.peak[TGFX_RK_TEX][TGFX_HEAP_GPU] >> 10),
             (unsigned) (rs.peak[TGFX_RK_MESH][TGFX_HEAP_GPU] >> 10),
             (unsigned) (rs.peak[TGFX_RK_SPAN][TGFX_HEAP_GPU] >> 10),
             rs.live[TGFX_RK_TEX], rs.live[TGFX_RK_MESH], s_nown - s_ndead);
#if defined(PLATFORM_3DS)
    plat3dsBootLog(b);
#else
    fprintf(stderr, "%s\n", b);
#endif
}

/* Release every owner whose address lies in [lo, hi). */
static void owner_release_span(uintptr_t lo, uintptr_t hi)
{
    int i, kept, n = 0;
    if (lo == 0 || s_nown == 0) return;
    for (i = 0; i < s_nown; i++) {
        const uintptr_t o = (uintptr_t) s_ownrefs[i].owner;
        if (o >= lo && o < hi) {
            own_push(s_ownrefs[i].owner, s_ownrefs[i].handle, s_ownrefs[i].kind);
            if (s_oidx_ok) oidx_del(i);
            s_ownrefs[i].owner = NULL;
            n++;
        }
    }
    if (!n) return;
    s_ndead += n;
    /* tail tombstones are not in the set: dropping them shifts no index */
    while (s_nown > 0 && s_ownrefs[s_nown - 1].owner == NULL) { s_nown--; s_ndead--; }
    if (s_ndead > 64 && s_ndead > s_nown - s_ndead) {
        for (i = 0, kept = 0; i < s_nown; i++)
            if (s_ownrefs[i].owner != NULL) s_ownrefs[kept++] = s_ownrefs[i];
        s_nown = kept;
        s_ndead = 0;
        oidx_rebuild();   /* OWNER-O1: indices shifted by the compaction */
    }
    /* With the set abandoned (OIDX_MAX) adopt() scans the ledger, where a tombstone never matches. */
}
void tgfx_owner_release(const void *owner)
{
    owner_release_span((uintptr_t) owner, (uintptr_t) owner + 1u);
}
/* The level reset constructs a new cart cache over the old one's entry table without emptying it (the
 * N64 re-initialises its pool), so the previous scene's entries never reach tgfx_owner_release. The cache
 * releases its whole entry table here instead; without it every level visited stays resident for the
 * session. The frees are deferred to the end of the frame like any other owner release.
 * (vault: turok/findings/level-reset-orphans-cart-owned-resources) */
void tgfx_owner_release_span(const void *lo, const void *hi)
{
    if (!s_level_pending) resid_level_log();   /* one line per boundary, however many resets it spans */
    owner_release_span((uintptr_t) lo, (uintptr_t) hi);
    s_level_pending = 1;
}

void tgfx_owner_stats(int *live, int *cap)
{
    if (live) *live = s_nown - s_ndead;
    if (cap) *cap = s_capown;
}

/* Drain the queued releases. Runs at END of frame, after every stereo eye has replayed the
 * staged draws (PD: never free mid-frame, ../perfect_dark/port/fast3d/gfx_pc.cpp:8324). */
static void tgfx_owner_flush(void)
{
    int i;
    if (s_npending == 0) return;
    for (i = 0; i < s_npending; i++) {
        if (s_pending[i].kind == TGFX_RES_TEX) tgfx_tex_release((TGfxTex) s_pending[i].handle);
        else                                   tgfx_mesh_release((TGfxMesh) s_pending[i].handle);
    }
    s_npending = 0;
    if (s_level_pending) { s_level_pending = 0; tgfx_resid_level(); }
}

/* ---- PD-revision 4 self-test (TUROK_SELFTEST=owner) ----
 * The ownership contract, made falsifiable without a capture:
 *   (1) a created resource is owned (adopt), and a SECOND owner of the same content-hash shares
 *       it (live count unchanged) rather than duplicating it;
 *   (2) releasing ONE of two owners must NOT destroy the shared object (refcount), releasing the
 *       second must;
 *   (3) re-adopting the same handle for the SAME owner (the per-frame texture re-select) must not
 *       inflate the refcount - otherwise the object is immortal and the ledger grows forever
 *       (measured: 24 re-adopts/frame at warp 0 before this rule).
 * Needs a live backend (a GL/C3D context), so it is called from turokGfxInit after gfx_init(). */
static int own_fail;
#define OWN_CHECK(cond, fmt, ...) do { if (!(cond)) { fprintf(stderr, "[ownertest] " fmt "\n", __VA_ARGS__); own_fail++; } } while (0)

int tgfx_owner_selftest(void)
{
    static const uint64_t kTexHash  = 0x0000dead0000beefULL;
    static const uint64_t kMeshHash = 0x0000feed0000cafeULL;
    static const uint16_t idx[3]    = { 0, 1, 2 };
    static TGfxVtxN64 vtx[3];
    static char kOwnerA = 1, kOwnerB = 2;   /* two distinct, stable owner addresses */
    int m0 = 0, t0 = 0, m1 = 0, t1 = 0;

    tgfx_resource_stats(&m0, &t0);

    /* (1) two owners, one object */
    tgfx_owner_begin(&kOwnerA);
    tgfx_tex_create(1, 1, TGFX_TF_RGBA32, vtx, kTexHash);
    tgfx_owner_end();
    tgfx_owner_begin(&kOwnerB);
    tgfx_tex_create(1, 1, TGFX_TF_RGBA32, vtx, kTexHash);
    tgfx_owner_end();
    tgfx_resource_stats(&m1, &t1);
    OWN_CHECK(t1 - t0 == 1, "dedup: 2 creates of one hash -> %d texture(s), want 1", t1 - t0);

    /* (2) one owner gone, the object must survive; the last one takes it down */
    tgfx_owner_release(&kOwnerA);
    tgfx_owner_flush();
    tgfx_resource_stats(&m1, &t1);
    OWN_CHECK(t1 - t0 == 1, "refcount: releasing 1 of 2 owners destroyed it (%d left, want 1)", t1 - t0);
    tgfx_owner_release(&kOwnerB);
    tgfx_owner_flush();
    tgfx_resource_stats(&m1, &t1);
    OWN_CHECK(t1 == t0, "refcount: releasing the last owner left %d texture(s)", t1 - t0);

    /* (3) re-adoption by the SAME owner must not inflate the count */
    tgfx_owner_begin(&kOwnerA);
    tgfx_mesh_create(vtx, 3, idx, 3, kMeshHash);
    tgfx_mesh_create(vtx, 3, idx, 3, kMeshHash);   /* the per-frame re-select */
    tgfx_mesh_create(vtx, 3, idx, 3, kMeshHash);
    tgfx_owner_end();
    tgfx_resource_stats(&m1, &t1);
    OWN_CHECK(m1 - m0 == 1, "re-adopt: 3 creates by one owner -> %d mesh(es), want 1", m1 - m0);
    tgfx_owner_release(&kOwnerA);
    tgfx_owner_flush();
    tgfx_resource_stats(&m1, &t1);
    OWN_CHECK(m1 == m0 && t1 == t0, "re-adopt: after release %d mesh / %d tex left (want 0/0)",
              m1 - m0, t1 - t0);

    /* (4) a span release (the level reset) takes every owner inside the span and no other */
    {   static char kSpan[3];
        tgfx_owner_begin(&kSpan[0]); tgfx_tex_create(1, 1, TGFX_TF_RGBA32, vtx, kTexHash); tgfx_owner_end();
        tgfx_owner_begin(&kSpan[2]); tgfx_mesh_create(vtx, 3, idx, 3, kMeshHash); tgfx_owner_end();
        tgfx_owner_begin(&kOwnerB); tgfx_tex_create(1, 1, TGFX_TF_RGBA32, vtx, kTexHash ^ 1u); tgfx_owner_end();
        tgfx_owner_release_span(&kSpan[0], &kSpan[3]);
        tgfx_owner_flush();
        tgfx_resource_stats(&m1, &t1);
        OWN_CHECK(m1 == m0 && t1 - t0 == 1, "span: after the span release %d mesh / %d tex left (want 0/1)",
                  m1 - m0, t1 - t0);
        tgfx_owner_release(&kOwnerB);
        tgfx_owner_flush();
        tgfx_resource_stats(&m1, &t1);
        OWN_CHECK(t1 == t0, "span: the owner outside the span left %d tex after its release", t1 - t0);
    }

    fprintf(stderr, "[ownertest] 7 checks, %d failure(s) -> %s\n", own_fail, own_fail ? "FAIL" : "PASS");
    return own_fail;
}

/* The light state is dirty whenever the modelview changed (the interpreter's `lights_changed`
 * flag, gfx_pc.cpp:1828-1834): the light coefficients are DERIVED from the modelview, so they must
 * be recomputed before the next draw. */
static int    s_nat_mtx_dirty = 1;

/* CAP-ONCE (item 40). s_nat_pub_valid: s_nat_pub_* already hold what turok_native_publish_lights
 * would write and the backend already received those values; cleared by every write of an input
 * of the publish. s_nat_mp_valid: s_nat_mp is modelview * projection of the current stack top;
 * cleared by every write to the matrix stack, its depth or the projection. */
static int    s_nat_pub_valid;
static float  s_nat_mp[16];
static int    s_nat_mp_valid;
#if !defined(PLATFORM_3DS)
static int    s_caponce_check = -1;      /* TUROK_CAPONCE_CHECK=1: self-check the skips */
static unsigned s_caponce_bad;
unsigned tgfx_native_frame_no(void);
#endif

/* ============================ the native path's own modelview stack ============================
 * The GBI-free replacement for the RSP's modelview stack. Until this existed the native path
 * read the interpreter's LIVE `rsp.MP_matrix` at the S2 marker (gfx_pc.cpp's G_NOOP handler),
 * which made the GBI interpreter LOAD-BEARING for the native renderer: delete the interpreter
 * and every native draw loses its transform.
 *
 * ★ WHY A SHADOW STACK AND NOT THE BACKENDS' STACK: the backends carry a modelview stack of
 * their own, but it is fed by the game's OTHER, unrelated calls (the camera's projection and the
 * world instance's orientation) and is READ by the 2-D/HUD path. Feeding the game's matrix ops
 * into it would change what the HUD draws. This stack is the native path's OWN, and it is fed
 * only by the mirror.
 *
 * ★ THE SEMANTICS ARE THE RSP's EXACTLY (gfx_pc.cpp gfx_sp_matrix / gfx_sp_pop_matrix):
 *   - MODELVIEW|LOAD  replaces the top of the stack;
 *   - MODELVIEW|MUL   top = matrix * top (the matrix on the LEFT — gfx_pc.cpp:1706-1707 computes
 *                      `gfx_matrix_mul(stack[top], matrix, stack[top])`);
 *   - G_MTX_PUSH      duplicates the top and descends one level;
 *   - POPMTX          ascends one level, floored at the base (the RSP refuses to pop the camera
 *                      matrix away).
 *   - PROJECTION|LOAD replaces the projection matrix.
 * The base is level 0 and holds the camera/modelview matrix — the interpreter's `gfx_sp_reset`
 * sets its stack SIZE to 1 (one level of base) and the base's CONTENT survives across frames, so
 * this stack's base also survives.
 *
 * ★ THE ARITHMETIC IS THE INTERPRETER'S, IN THE INTERPRETER'S LAYOUT. The interpreter's matrices
 * are `float[4][4]` row-major and its `gfx_matrix_mul(res, a, b)` computes res = a*b in that
 * layout (gfx_pc.cpp:1627). So this stack stores the matrices the same way (out[i*4+j] == M[i][j])
 * and composes the same way — which makes the composed MP the SAME FLAT BYTES the interpreter
 * hands the native path (`rsp.MP_matrix` flattened), so the native draw submits byte-identical
 * data to the reference. VERIFIED: an element-by-element comparison against the interpreter's
 * live MP matched on every draw.
 */
#define TGFX_NATIVE_MTX_DEPTH 64   /* the interpreter's MODELVIEW_STACK_DEPTH (gfx_pc.cpp:153) */
static float s_nmtx_stack[TGFX_NATIVE_MTX_DEPTH][16];
static int   s_nmtx_depth = 0;
static float s_nmtx_proj[16];

/* The N64 Mtx decode — ONE implementation, shared with the backends (see the header). */
void turok_n64mtx_to_float(const void *mtx, float out[16])
{
    const int32_t *addr = (const int32_t *)mtx;
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j += 2) {
            int32_t  int_part  = addr[i * 2 + j / 2];
            uint32_t frac_part = (uint32_t)addr[8 + i * 2 + j / 2];
            /* The `int_part << 16` is SIGNED in the interpreter (a left shift of a negative int is
             * UB in C, but it is what the original code does and what the numbers were composed
             * against), so it is reproduced here SIGNED. */
            int32_t v0 = (int32_t)((int_part & 0xffff0000) | (frac_part >> 16));
            int32_t v1 = (int32_t)(((int_part << 16) | (frac_part & 0xffff)));
            out[i * 4 + j]     = (float) v0 / 65536.0f;
            out[i * 4 + j + 1] = (float) v1 / 65536.0f;
        }
    }
}

/* out = a * b, row-major, the interpreter's `gfx_matrix_mul` (gfx_pc.cpp:1627). */
static void turok_nmtx_mul(float *out, const float *a, const float *b)
{
    /* Unrolled so the four independent column sums of a row overlap in the VFP pipeline (the rolled
     * loop was one 64-long dependent vmla chain on the ARM11). Bit-identical to the rolled loop: every
     * output keeps the same left-to-right order (((0 + a0*b0) + a1*b1) + a2*b2) + a3*b3, the `0.0f +`
     * is kept (it turns a -0.0 first product into +0.0 exactly as the old `float s = 0.0f; s += ...`
     * did), and all 16 results are formed before any store because `out` may alias `a` or `b`. */
    float t[16];
#define NMUL_ROW(i)                                                                              \
    do {                                                                                         \
        const float a0 = a[(i)*4], a1 = a[(i)*4 + 1], a2 = a[(i)*4 + 2], a3 = a[(i)*4 + 3];     \
        t[(i)*4 + 0] = (((0.0f + a0 * b[0]) + a1 * b[4]) + a2 * b[8]) + a3 * b[12];             \
        t[(i)*4 + 1] = (((0.0f + a0 * b[1]) + a1 * b[5]) + a2 * b[9]) + a3 * b[13];             \
        t[(i)*4 + 2] = (((0.0f + a0 * b[2]) + a1 * b[6]) + a2 * b[10]) + a3 * b[14];            \
        t[(i)*4 + 3] = (((0.0f + a0 * b[3]) + a1 * b[7]) + a2 * b[11]) + a3 * b[15];            \
    } while (0)
    NMUL_ROW(0); NMUL_ROW(1); NMUL_ROW(2); NMUL_ROW(3);
#undef NMUL_ROW
    memcpy(out, t, sizeof t);
}

/* The RSP's G_MTX_* flags (F3DEX, not F3DEX2) — asserted against the build's own gbi.h by
 * tools/check_gbi_flags.sh, so a GBI variant change cannot silently desync the mirror. */
#define TUROK_G_MTX_PROJECTION 0x01
#define TUROK_G_MTX_LOAD       0x02
#define TUROK_G_MTX_PUSH       0x04

/* ★ THE STACK IS FED BY THE DISPLAY-LIST WALK, NOT BY A BUILD-TIME MIRROR.
 *
 * A build-time mirror (the game calling a `turokMatrix` wrapper that also updated this stack)
 * looks equivalent and is NOT, for two measured reasons:
 *
 *   1. THE RSP READS A MATRIX'S CONTENTS WHEN THE LIST IS WALKED, not when the command was
 *      emitted (`gSPMatrix` is a MOVEWORD that carries the matrix's ADDRESS). The game rebuilds
 *      its matrices every frame, so an emit-time copy can be a frame stale.
 *   2. THE GAME'S DISPLAY LISTS ARE NESTED. A section's own display list carries its `gSPMatrix`
 *      commands, and the interpreter applies them when it descends into that list — a call-site
 *      mirror in the game's own code NEVER SEES THEM. Measured: a build-time mirror diverged from
 *      the interpreter on 62% of the draws.
 *
 * So the native stack is fed by the SAME walk that applies the interpreter's, at the SAME point,
 * with the matrix ALREADY DECODED (so the decode is not duplicated). The feed is a pair of calls
 * from the walker's matrix/pop handlers.
 *
 * The semantics are the RSP's EXACTLY (gfx_pc.cpp gfx_sp_matrix / gfx_sp_pop_matrix):
 *   - MODELVIEW|LOAD  replaces the top of the stack;
 *   - MODELVIEW|MUL   top = matrix * top (the matrix on the LEFT);
 *   - G_MTX_PUSH      duplicates the top and descends one level;
 *   - POPMTX          ascends one level, floored at the base;
 *   - PROJECTION|LOAD replaces the projection matrix.
 * and the ARITHMETIC is the interpreter's, in the interpreter's flat layout (out[i*4+j] == M[i][j]),
 * so the composed MP is the same flat bytes as `rsp.MP_matrix`. */
/* Build-time matrix feed for DL=0: decode the game's N64 Mtx NOW (a copy, at the emit
 * moment) and feed the native stack. Paired with stage-time MP capture below, this is
 * not the stale build-time mirror the findings retired: that mirror captured the MP at
 * REPLAY time from a stack whose tops had moved on; here each staged draw snapshots its
 * MP at stage time, in stream order. */
void turok_native_walk_matrix_n64(int flags, const void *mtx)
{
    float f[16];
    turok_n64mtx_to_float(mtx, f);
    turok_native_walk_matrix(flags, f);
}
void turok_native_walk_lookat_pair(const void *la)
{
    /* gSPLookAt: X record at la+0 -> index 0, Y record at la+16 -> index 1
     * (the interpreter's !((index-G_MV_LOOKATY)/2) mapping, G_MV_LOOKATY=0x82). */
    turok_native_walk_lookat(0, la);
    turok_native_walk_lookat(1, (const char *) la + 16);
}
void turok_native_walk_lights1(const void *lights1)
{
    /* Lights1 = { Ambient a (8B); Light l[1] (12B) }: NUMLIGHT counts ambient+l = 2,
     * directional at index 0, ambient record at index 1 (same layout the MOVEMEM feed
     * produces; the 12-byte read of the ambient mirrors the interpreter's). */
    const char *b = (const char *) lights1;
    turok_native_walk_num_lights(2);
    turok_native_walk_light(0, b + 8);
    turok_native_walk_light(1, b);
}
void turok_native_walk_matrix(int flags, const float m[16])
{
    if (flags & TUROK_G_MTX_PUSH) {
        if (s_nmtx_depth + 1 < TGFX_NATIVE_MTX_DEPTH) {
            s_nat_mp_valid = 0;
            memcpy(s_nmtx_stack[s_nmtx_depth + 1], s_nmtx_stack[s_nmtx_depth], sizeof s_nmtx_stack[0]);
            s_nmtx_depth++;
        }
    }
    if (flags & TUROK_G_MTX_PROJECTION) {
        memcpy(s_nmtx_proj, m, sizeof s_nmtx_proj);
        s_nat_mp_valid = 0;
        {   /* The interpreter's 2D-ortho classification (gfx_pc.cpp:1701): the perspective
             * column's L1 norm; the native C3D arm reads g_turok_proj_is_2d for its
             * pillarbox decision, and at DL=0 this walk is its only source. */
            extern int g_turok_proj_is_2d;
            float p0 = s_nmtx_proj[3], p1 = s_nmtx_proj[7], p2 = s_nmtx_proj[11];
            float persp = (p0 < 0 ? -p0 : p0) + (p1 < 0 ? -p1 : p1) + (p2 < 0 ? -p2 : p2);
            g_turok_proj_is_2d = (persp < 0.5f) ? 1 : 0;
        }
        /* ★ A PROJECTION op does NOT dirty the lights: the interpreter sets `lights_changed`
         * only in the MODELVIEW branch (gfx_pc.cpp:1719), so the light coefficients it keeps
         * CACHED stay cached across a projection change. Dirtying here would recompute the
         * coefficients from a newer modelview than the interpreter's cached ones, and the two
         * would disagree on every draw after a projection op. */
    } else {
        s_nat_mp_valid = 0;
        s_nat_pub_valid = 0;
        if (flags & TUROK_G_MTX_LOAD) {
            memcpy(s_nmtx_stack[s_nmtx_depth], m, 16 * sizeof(float));
        } else {
            /* MUL: top = matrix * top (the matrix on the LEFT). */
            turok_nmtx_mul(s_nmtx_stack[s_nmtx_depth], m, s_nmtx_stack[s_nmtx_depth]);
        }
        /* The modelview changed, so the light coefficients derived from it must be recomputed —
         * the native counterpart of the interpreter's `lights_changed` flag. */
        s_nat_mtx_dirty = 1;
    }
}

void turok_native_walk_pop(void)
{
    /* The RSP floors a POP at the base (gfx_sp_pop_matrix refuses to pop the camera away). */
    if (s_nmtx_depth > 0) { s_nmtx_depth--; s_nat_mp_valid = 0; }
    /* ★ A POP DOES NOT INVALIDATE THE CACHED COEFFICIENTS. The interpreter's POP
     * (gfx_sp_pop_matrix) does NOT set `lights_changed` — so the coefficients it keeps cached
     * stay keyed to the modelview from BEFORE the pop. The native path must do the same: dirtying
     * here would recompute from the post-pop modelview and disagree with the interpreter on
     * exactly the draws that follow a pop. (Measured: the disagreement was 10 of 45 093 draws —
     * the group that follows a pop.) */
}

/* The native modelview stack's current depth (the RSP's level index). */
int turok_native_mtx_depth(void) { return s_nmtx_depth; }

/* The MP that applies to the draw being staged: modelview * projection, in the interpreter's flat
 * layout (so the bytes are identical to the interpreter's `rsp.MP_matrix`). */
static void turok_native_mtx_get_mp(float out[16])
{
    if (s_nat_mp_valid) {
#if !defined(PLATFORM_3DS)
        if (s_caponce_check < 0) s_caponce_check = turokEnv(TENV_CAPONCE_CHECK) ? 1 : 0;
        if (s_caponce_check) {
            float chk[16];
            turok_nmtx_mul(chk, s_nmtx_stack[s_nmtx_depth], s_nmtx_proj);
            if (memcmp(chk, s_nat_mp, sizeof chk) && s_caponce_bad++ < 8)
                fprintf(stderr, "[caponce] MP mismatch f=%u\n", tgfx_native_frame_no());
        }
#endif
        memcpy(out, s_nat_mp, sizeof s_nat_mp);
        return;
    }
    turok_nmtx_mul(s_nat_mp, s_nmtx_stack[s_nmtx_depth], s_nmtx_proj);
    s_nat_mp_valid = 1;
    memcpy(out, s_nat_mp, sizeof s_nat_mp);
}

/* ============================ the native path's own light set ============================
 * The RSP transforms each light's direction by the LIVE modelview and normalises it
 * (gfx_pc.cpp calculate_normal_dir), and shades every vertex with the result. The native path
 * read the interpreter's computed coefficients at the S2 marker, which made the interpreter
 * load-bearing for the native renderer's LIGHTING exactly as it was for its transform.
 *
 * ★ THE LIGHT STATE IS FED BY THE DISPLAY-LIST WALK, AND IT IS THE INTERPRETER'S OWN STATE.
 * `gSPLight(pkt, &name.l[0], n)` is a MOVEMEM that carries the light record's ADDRESS; the RSP
 * copies the record's bytes out of that address when the list is WALKED, and the game rebuilds its
 * light every frame (`CScene__SetupRealTimeLight`, `CEngineApp__UpdateSpiritMode`). So the native
 * path copies from the same address at the same moment — it does not re-derive the light set, and
 * it does not guess where the ambient is.
 *
 * The block layout is read BYTE-SIZED so the port does not depend on the N64 header's struct
 * padding: the RSP's own in-memory layout is what the display list encodes and therefore what the
 * interpreter reads (its MOVEMEM handler memcpy's `sizeof(Light_t)` bytes out of the block).
 *
 *   Light_t  = { col[3], pad1, colc[3], pad2, dir[3], pad3 }   -> 12 bytes (MEASURED, not assumed)
 *   Ambient_t= { col[3], pad1, colc[3], pad2 }                 ->  8 bytes
 *   Lights1  = { Ambient a; Light l[1]; }
 *   Lights2  = { Ambient a; Light l[2]; }
 *
 * ★ The SIZES are the N64's, MEASURED with a sizeof probe: the display list carries the RSP's
 * layout, so reading the block with the host's idea of the struct size reads the WRONG bytes for
 * the second light.
 */
#define TUROK_N64_LIGHT_SZ   12
#define TUROK_N64_AMBIENT_SZ  8
#define TUROK_NATIVE_MAX_LIGHTS 8

static int    s_nat_num_lights = 2;      /* the interpreter's `current_num_lights` (ambient included) */
/* The CACHED light coefficients and lookat axes — recomputed only when the modelview (or the
 * light set) changed, exactly as the interpreter's `lights_changed` flag does. */
static float  s_nat_lit_coeff[TUROK_NATIVE_MAX_LIGHTS][3];
static float  s_nat_lookat_coeff[2][3];
static uint8_t s_nat_lit_col[TUROK_NATIVE_MAX_LIGHTS][3];
static uint8_t s_nat_light[TUROK_NATIVE_MAX_LIGHTS][TUROK_N64_LIGHT_SZ];
static uint8_t s_nat_lookat[2][TUROK_N64_LIGHT_SZ];
static int    s_nat_lookat_enabled = 0;

static void turok_normalize3(float v[3])
{
    /* The interpreter's `gfx_normalize_vector` (gfx_pc.cpp:1598) — `sqrtf`, NO zero guard.
     *
     * ★ `__builtin_sqrtf`, NOT `sqrtf`: this file deliberately does not include <math.h> (see the
     * note at the top — an IMPLICITLY DECLARED float function becomes `int f()` and returns
     * garbage). The first version of this code called `sqrtf` and got `int f()`, so the root was
     * truncated and the coefficients came out as inf/NaN — the light set silently wrong for every
     * draw. The builtin is the same IEEE single-precision sqrt the interpreter's `sqrtf` performs,
     * with no header and no implicit declaration. */
    float s = __builtin_sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    v[0] /= s; v[1] /= s; v[2] /= s;
}

/* The interpreter's `gfx_transposed_matrix_mul` (gfx_pc.cpp:1606): each component of `a` dotted
 * with a ROW of `b`. `b` is the interpreter's float[4][4] modelview; this stack holds the SAME
 * matrix in the SAME flat layout, so row i is out[i*4 .. i*4+3]. */
static void turok_transposed_mul3(float res[3], const float a[3], const float b[16])
{
    res[0] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    res[1] = a[0] * b[4] + a[1] * b[5] + a[2] * b[6];
    res[2] = a[0] * b[8] + a[1] * b[9] + a[2] * b[10];
}

/* The interpreter's `calculate_normal_dir` (gfx_pc.cpp:1611-1615), applied to the native stack's
 * modelview: coeffs = normalize(transpose(modelview) * (dir / 127.f)). */
static void turok_native_calculate_normal_dir(const uint8_t *light, float coeffs[3])
{
    const float d[3] = { (float)(int8_t)light[8] / 127.f,
                         (float)(int8_t)light[9] / 127.f,
                         (float)(int8_t)light[10] / 127.f };
    turok_transposed_mul3(coeffs, d, s_nmtx_stack[s_nmtx_depth]);
    turok_normalize3(coeffs);
}

/* ★ THE WALK FEEDS: the light count (the RSP's NUMLIGHT word) and the light records (the RSP's
 * MOVEMEM, which carries the record's ADDRESS and is copied at walk time). */
void turok_native_walk_num_lights(int n)
{
    s_nat_num_lights = n;
    s_nat_pub_valid = 0;
    /* The interpreter sets `lights_changed` on the NUMLIGHT word (gfx_pc.cpp:2779). */
    s_nat_mtx_dirty = 1;
}

void turok_native_walk_light(int index, const void *data)
{
    if (index < 0 || index >= TUROK_NATIVE_MAX_LIGHTS) return;
    memcpy(s_nat_light[index], data, TUROK_N64_LIGHT_SZ);
    s_nat_pub_valid = 0;
}

void turok_native_walk_lookat(int index, const void *data)
{
    if (index < 0 || index > 1) return;
    /* The interpreter copies the Light record's `l` member (gfx_pc.cpp:2757) — i.e. the Light_t
     * at the address, which is what the RSP reads. */
    memcpy(s_nat_lookat[index], data, TUROK_N64_LIGHT_SZ);
    s_nat_pub_valid = 0;
    s_nat_lookat_enabled = (index == 0) ||
        (s_nat_lookat[1][8] || s_nat_lookat[1][9]);
    /* The interpreter sets `lights_changed` on the lookat MOVEMEM (gfx_pc.cpp:2759). */
    s_nat_mtx_dirty = 1;
}

/* Publish the light state for a draw: the interpreter's own layout — `n` counts the ambient (so
 * the directional lights are 0..n-2 and the ambient is n-1), the directional coefficients first,
 * and the ambient's COLOUR last. The interpreter's coefficients are computed for
 * 0..current_num_lights-2 (the ambient has none). */
/* The PUBLISHED light state, kept so the state oracle can report what the native draw is drawn
 * with (and so a reader can see the values without re-deriving them). */
static int     s_nat_pub_n = 0;
static float   s_nat_pub_coeff[TUROK_NATIVE_MAX_LIGHTS][3];
static uint8_t s_nat_pub_col[TUROK_NATIVE_MAX_LIGHTS][3];
static int     s_nat_pub_lookat_enabled = 0;
static float   s_nat_pub_lookat[2][3];

void turok_native_publish_lights(void)
{
    float    coeff[TUROK_NATIVE_MAX_LIGHTS][3];
    uint8_t  col[TUROK_NATIVE_MAX_LIGHTS][3];
    int      n = s_nat_num_lights, i, ndir;

    if (s_nat_pub_valid) {
#if !defined(PLATFORM_3DS)
        if (s_caponce_check < 0) s_caponce_check = turokEnv(TENV_CAPONCE_CHECK) ? 1 : 0;
        if (s_caponce_check) {   /* recompute through the full path and compare with the cache */
            int   sn = s_nat_pub_n, sl = s_nat_pub_lookat_enabled;
            float sc[TUROK_NATIVE_MAX_LIGHTS][3], sa[2][3];
            uint8_t so[TUROK_NATIVE_MAX_LIGHTS][3];
            memcpy(sc, s_nat_pub_coeff, sizeof sc); memcpy(so, s_nat_pub_col, sizeof so);
            memcpy(sa, s_nat_pub_lookat, sizeof sa);
            s_nat_pub_valid = 0;
            turok_native_publish_lights();
            if ((sn != s_nat_pub_n || sl != s_nat_pub_lookat_enabled ||
                 memcmp(sc, s_nat_pub_coeff, sizeof sc) || memcmp(so, s_nat_pub_col, sizeof so) ||
                 memcmp(sa, s_nat_pub_lookat, sizeof sa)) && s_caponce_bad++ < 8)
                fprintf(stderr, "[caponce] publish mismatch f=%u\n", tgfx_native_frame_no());
        }
#endif
        return;
    }

    /* ★ THE COEFFICIENTS ARE CACHED, AND RECOMPUTED ONLY WHEN THE MODELVIEW (OR THE LIGHT SET)
     * CHANGED — the interpreter's own `lights_changed` semantics (gfx_pc.cpp:1828-1834: recompute
     * when the flag is set, then clear it). Recomputing every time is NOT the same: the
     * interpreter's CACHED coefficients can be older than the live modelview, and a native path
     * that always recomputes disagrees with it on exactly those draws. */
    if (s_nat_mtx_dirty) {
        for (i = 0; i < s_nat_num_lights - 1 && i < TUROK_NATIVE_MAX_LIGHTS; i++)
            turok_native_calculate_normal_dir(s_nat_light[i], s_nat_lit_coeff[i]);
        if (s_nat_lookat_enabled) {
            turok_native_calculate_normal_dir(s_nat_lookat[0], s_nat_lookat_coeff[0]);
            turok_native_calculate_normal_dir(s_nat_lookat[1], s_nat_lookat_coeff[1]);
        }
        s_nat_mtx_dirty = 0;
    }
    memcpy(coeff, s_nat_lit_coeff, sizeof coeff);
    memcpy(col, s_nat_lit_col, sizeof col);
    if (n < 0) n = 0;
    if (n > TUROK_NATIVE_MAX_LIGHTS) n = TUROK_NATIVE_MAX_LIGHTS;
    ndir = n - 1;                       /* the ambient is the LAST entry */
    for (i = 0; i < n; i++) { col[i][0] = col[i][1] = col[i][2] = 0; }
    for (i = 0; i < ndir && i < TUROK_NATIVE_MAX_LIGHTS; i++) {
        col[i][0] = s_nat_light[i][0];
        col[i][1] = s_nat_light[i][1];
        col[i][2] = s_nat_light[i][2];
    }
    if (ndir > 0 && ndir < TUROK_NATIVE_MAX_LIGHTS) {
        /* The ambient's colour is the RSP's LAST Light record's `col` — the game emits it as the
         * ambient (gSPSetLights1 emits `&name.a` LAST), and the interpreter reads the ambient from
         * `current_lights[num_lights-1]`. */
        col[ndir][0] = s_nat_light[ndir][0];
        col[ndir][1] = s_nat_light[ndir][1];
        col[ndir][2] = s_nat_light[ndir][2];
    }
    /* ★ NO BACKEND WRITE HERE (perf item 2A). Every staged record snapshots what this publishes and
     * `tgfx_native_replay` hands those values to `tgfx_native_set_lights`/`set_lookat` before it
     * submits the draw, so a stage-time backend write is the same conversion twice. Nothing reads
     * the backend's light state between stage and replay: the only draws submitted there are the
     * replayed ones (each applies its own record first), `tgfx_get_published_state` is called only
     * from that same point in the replay, and the two non-staged fills (`tgfx_2d_fill` on each arm)
     * carry no LIGHTING/TEXGEN flag, so the shader's `u_lit`/`u_texgen` gates never look at them.
     * What MUST stay here is the coefficient cache above and its timing: it is keyed to the modelview
     * at the last invalidation, so skipping this call would change which draws get fresh coefficients. */
    /* Keep the published values for the oracle. */
    s_nat_pub_n = n;
    memcpy(s_nat_pub_coeff, coeff, sizeof coeff);
    memcpy(s_nat_pub_col, col, sizeof col);
    s_nat_pub_lookat_enabled = s_nat_lookat_enabled;
    if (s_nat_lookat_enabled) {
        memcpy(s_nat_pub_lookat, s_nat_lookat_coeff, sizeof s_nat_pub_lookat);
    } else {
        memset(s_nat_pub_lookat, 0, sizeof s_nat_pub_lookat);
    }
    s_nat_pub_valid = 1;
}

/* ===================== todo 8: fog / combiner / depth / aspect =====================
 * The native path's OWN copies of the last state the interpreter used to publish at the S2
 * marker, fed by the same walk at the same moments (the lights pattern above). The RSP
 * constants are restated locally (gbi.h values) so this TU needs no N64 header:
 *   G_ZBUFFER 0x1, G_FOG 0x10000, G_ZS_PRIM (1<<2), Z_CMP 0x10, Z_UPD 0x20,
 *   ZMODE_DEC 0xc00, cycle field shift 20 (1CYCLE=0, 2CYCLE=1), G_BL_CLR_FOG 3, G_BL_A_FOG 1. */
#define TUROK_G_ZBUFFER   0x00000001u
#define TUROK_G_FOG       0x00010000u
#define TUROK_Z_CMP       0x10u
#define TUROK_Z_UPD       0x20u
#define TUROK_ZMODE_DEC   0xc00u
#define TUROK_CYCLE_SHIFT 20u
#define TUROK_BL_CLR_FOG  3u
#define TUROK_BL_A_FOG    1u

static uint32_t s_nat_geom_mode = 0;
static uint32_t s_last_rm;   /* exact word of the most recent render-mode emit (T3 prep) */
static int      s_last_gf;   /* funnel mirrors of the geometry-mode G_FOG / G_ZBUFFER bits */
static int      s_last_zbuf;

void turok_native_walk_geometry_mode(uint32_t clear, uint32_t set)
{
    s_nat_geom_mode = (s_nat_geom_mode & ~clear) | set;
    /* T3 prep: funnel mirrors for the two geometry bits a migrated draw site needs when it
     * INHERITS its geometry state (e.g. the sky's GEOM_CLR(G_FOG) reaching the particle/fx
     * sites). Exact by construction — every geometry emit routes through here. */
    s_last_gf    = (s_nat_geom_mode & TUROK_G_FOG) ? 1 : 0;
    s_last_zbuf  = (s_nat_geom_mode & TUROK_G_ZBUFFER) ? 1 : 0;
}
void turok_native_walk_render_mode(uint32_t combined)
{
    /* T3 prep: the exact word every render-mode emit fed, kept as a global mirror so a
     * draw site that INHERITS its render mode (one emitted by another TU, or earlier in
     * this TU) can decode its own df/du/dc/zm via tgfx_drawstate_apply_rendermode without
     * reading any inherited walk state. geometry.c's TU-local s_native_staged_rm stays: it is the
     * per-site provenance for sites that emit right before staging. A migrated site may
     * rely on the global mirror only while NO render-mode emit executes between the emit
     * whose word it needs and its stage. */
    s_last_rm = combined;
}

/* ============================ native draw transport (S2) ============================
 * Platform-agnostic staging for the marker/replay draw (see turok_gfx.h). A TGfxMaterial is
 * copied by value so the record is self-contained; tgfx_native_replay() just consults it and
 * calls the backend. Kept in the shared TU so both backends (and the interpreter, which calls
 * the replay) agree on the one list. */
typedef struct {
    TGfxMesh mesh;      /* static section mesh (S1/S2), or TGFX_NULL for a dynamic draw (S6/S8) */
    TGfxMaterial mat;
    int dyn_off;   /* vertex offset into s_dynpool for a dynamic draw; -1 = use `mesh`.
                    * An OFFSET, never a pointer: the pool reallocs as it grows, and a
                    * pointer stored here would dangle for every record staged before a
                    * growth (host probe: staging 3 dyn quads across one relocation left
                    * 2 of 3 records addressing retired storage). Resolved at replay. */
    int ndyn, prim;
    uint8_t kind;       /* TGFX_STAGE_DRAW, or TGFX_STAGE_DEPTH_CLEAR (S4 mid-frame z reset) */
    /* The MP captured at STAGE (DL-build) time: modelview * projection in the INTERPRETER's flat
     * layout, so the bytes are identical to the `rsp.MP_matrix` the interpreter hands over
     * (verified element-by-element). The native modelview stack's top is this draw's modelview
     * while the draw is staged, and replay draws with this captured matrix — not a live stack read.
     * That stage-time timing is the one that agrees with the interpreter (the coefficients are a
     * CACHE, keyed to the modelview at the last invalidation, so a per-draw recomputation at replay
     * would NOT agree with it). */
    float    mp[16];
    /* Todo 8/9: fog/combiner/depth/aspect CAPTURED AT STAGE TIME from the native copies.
     * Used only in TUROK_GBI_DL=0 builds, where game sites feed the native copies directly
     * at build time (in stream order, immediately before staging) — there is no walk left
     * to publish at marker time. In DL=1 builds the marker publishes walk-fed state and
     * these fields are unused. */
    uint8_t  st_fog[4]; int16_t st_fmul, st_foff;
    uint8_t  st_gf, st_df, st_cy2, st_dt, st_du, st_dc, st_dsp, st_zm;
    float    st_ao, st_asc, st_arat; int st_afb;
    /* Lights published at STAGE time (DL=0): the coefficient cache applied to the
     * build-time modelview stack, snapshotted. Replay must not recompute from the
     * final stack — per-object (glare) lights would shade with the wrong matrix.
     * The block itself lives in the side pool below; this names it. */
    uint32_t lit_i;
} TGfxNativeDraw;
_Static_assert(sizeof(TGfxNativeDraw) == 164,
               "staging record: 164 B with the light block in the side pool (perf item 2B)");

/* Frame-owned explicit state. tengine calls frame_init() with the frame's initial RSP state
 * (rspinit_dl: G_ZBUFFER, 1-cycle) and mirrors every frame-level feed it drives (fog, cycle,
 * depth source).
 *
 * INVARIANT (T2, updated T6): the base is valid at a stage site only while every frame-level
 * feed executed since frame_init that touches fog/cycle/depth-source has a frame mirror. That
 * is TRUE TODAY for the two world-pass sites in geometry.c by call-graph ordering — scene.c
 * stages terrain/objects/shadows BEFORE the sky's reference 1CYCLE op (its walk feed was
 * removed in T6), and the weapon z-clear re-aligns 2CYCLE (tengine.c) after the particle/fx
 * feeds — and the mirror is complete in tengine.c itself. It is NOT a global property: the
 * map/pause/fx/particle/onscrn sites derive cy2/dt/gf from their OWN ops (map clears
 * G_ZBUFFER and runs 1-cycle; the sky runs 1-cycle)
 * instead of trusting this base. */
static TGfxDrawState s_frame_state;
static uint32_t      s_frame_cycle;   /* raw 2-bit G_CYC_* index */
static int           s_frame_zbuf = 1;

static void turok_frame_recalc(void)
{
    s_frame_state.cy2 = (s_frame_cycle == 1u) ? 1 : 0;
    /* G6 note: the reference depth predicate (gfx_pc.cpp:1740, retained worktree copy) is
     * (zbuf||dsp) with NO cycle restriction — its `(other_mode_h & G_CYC_1CYCLE)==G_CYC_1CYCLE`
     * disjunct is vacuously true because G_CYC_1CYCLE==0. The cycle gate below is therefore a
     * deliberate extra restriction that is UNREACHABLE today: every explicit-state draw stages
     * at cycle raw 0/1, and after T6 no walker can move the frame cycle to FILL/COPY. If a
     * future site stages under FILL/COPY, drop the gate to match the reference. */
    s_frame_state.dt  = (((s_frame_zbuf || s_frame_state.dsp)) &&
                         (s_frame_cycle == 0u || s_frame_cycle == 1u)) ? 1 : 0;
}

void tgfx_drawstate_frame_init(void)
{
    /* rdpinit_dl resets NO depth source (guiltless-sidewalk/dlists.c:40-59), so the
     * ZS_PIXEL bit persists across frames once the viscvg cheats set it (tengine.c's two
     * G_ZS_PRIM feeds are the only writers and nothing ever clears it). The frame base must
     * persist the same way or the explicit records would say dsp=0 for every frame after a
     * cheat (adversarial review MINOR-1). */
    int dsp = s_frame_state.dsp;
    memset(&s_frame_state, 0, sizeof s_frame_state);
    s_frame_state.fog[3] = 255;
    s_frame_state.asc = 1.0f;
    s_frame_state.arat = 1.0f;
    s_frame_state.dsp = dsp;
    s_frame_cycle = 0u;   /* G_CYC_1CYCLE */
    s_frame_zbuf = 1;     /* rspinit_dl sets G_ZBUFFER */
    turok_frame_recalc();
}

void tgfx_drawstate_frame_fog(uint8_t r, uint8_t g, uint8_t b, int gf)
{
    s_frame_state.fog[0] = r; s_frame_state.fog[1] = g; s_frame_state.fog[2] = b;
    s_frame_state.fog[3] = 255;
    s_frame_state.gf = gf ? 1 : 0;
}

void tgfx_drawstate_frame_fog_position(int min, int max)
{
    /* gSPFogPosition's moveword arithmetic, verbatim (gbi.h:2704). The max == min early-out
     * leaves the previous fog position in force, whereas the retired interpreter's
     * gSPFogPosition would have divided by zero. */
    if (max == min) return;
    s_frame_state.fmul = (int16_t)(128000 / (max - min));
    s_frame_state.foff = (int16_t)(((500 - min) * 256) / (max - min));
}

void tgfx_drawstate_frame_cycle(uint32_t cyc)
{
    s_frame_cycle = (cyc >> TUROK_CYCLE_SHIFT) & 3u;
    turok_frame_recalc();
}

void tgfx_drawstate_frame_depth_source(int prim)
{
    s_frame_state.dsp = prim ? 1 : 0;
    turok_frame_recalc();
}

const TGfxDrawState *tgfx_drawstate_get_frame(void) { return &s_frame_state; }

/* The exact word of the most recent render-mode emit (see the note in
 * turok_native_walk_render_mode). Initial value 0 matches the RSP's reset other_mode_l. */
uint32_t tgfx_drawstate_last_rendermode(void) { return s_last_rm; }
/* Funnel mirrors of the walk's geometry-mode G_FOG / G_ZBUFFER bits (see the note in
 * turok_native_walk_geometry_mode). rspinit_dl's Set(G_ZBUFFER) rides the funnel, so the
 * zbuf mirror reads 1 from the first frame on. */
int tgfx_drawstate_last_geomfog(void) { return s_last_gf; }
int tgfx_drawstate_last_zbuf(void) { return s_last_zbuf; }

void tgfx_drawstate_apply_rendermode(TGfxDrawState *s, uint32_t word)
{
    if (s == NULL) return;
    s->df = (((word >> 30) == TUROK_BL_CLR_FOG) ||
             ((word >> 26) == TUROK_BL_A_FOG)) ? 1 : 0;
    s->du = ((word & TUROK_Z_UPD) == TUROK_Z_UPD) ? 1 : 0;
    s->dc = ((word & TUROK_Z_CMP) == TUROK_Z_CMP) ? 1 : 0;
    s->zm = (uint8_t)((word & TUROK_ZMODE_DEC) >> 10);
}

/* Fill a staged record's fog/combiner/depth/aspect fields from the explicit per-draw state. */
static void turok_native_fill_state(TGfxNativeDraw *d, const TGfxDrawState *st)
{
    memcpy(d->st_fog, st->fog, sizeof d->st_fog);
    d->st_fmul = st->fmul; d->st_foff = st->foff;
    d->st_gf = st->gf; d->st_df = st->df; d->st_cy2 = st->cy2;
    d->st_dt = st->dt; d->st_du = st->du; d->st_dc = st->dc;
    d->st_dsp = st->dsp; d->st_zm = st->zm;
    d->st_ao = st->ao; d->st_asc = st->asc; d->st_arat = st->arat; d->st_afb = st->afb;
}

/* The light block a staged draw is drawn with, kept OUT of the record (perf item 2B). Consecutive
 * records repeat it almost always (light colours identical in ~100% of consecutive pairs, light +
 * lookat coefficients in 29-54%), so the record carries an index and the pool keeps one entry per
 * CHANGE. Entry 0 is the all-zero set: a zero-initialised record (the S4 depth-clear op) names it,
 * so that op replays `set_lights(0)`/`set_lookat(0)` exactly as when the block was inline. The pool
 * is frame-scoped like the staging list and rewinds with it (PD failure-catalogue #7, the same rule
 * as s_dynpool).
 * ★ THE INVARIANT: an entry a live record names is never rewritten. Interning only ever APPENDS at
 * `s_lightn` (a match reuses the last entry, it does not overwrite it), and the rewind never truncates
 * below the highest index a kept record names — so a read through a record yields the same bytes for
 * the whole frame, which is what makes the STAGEHASH oracle read by value the way the old embedded
 * block did. A record's index is NOT monotonic along the list: the S4 depth-clear op is a zeroed
 * record and names entry 0 in the middle of a run of high indices, and after a mid-frame rewind the
 * next intern appends where the truncation left the pool, so a later record can name a LOWER entry
 * than an earlier one. The rewind therefore scans every kept record, not just the last. */
typedef struct {
    int      lit_n, la_en;
    float    lit_coeff[TUROK_NATIVE_MAX_LIGHTS][3];
    uint8_t  lit_col[TUROK_NATIVE_MAX_LIGHTS][3];
    float    la_coeff[2][3];
} TGfxLightSet;
#define TGFX_LIGHT_NONE     0xFFFFFFFFu  /* a culled record carries no lights: replay never reads it */
#define TGFX_LIGHT_POOL_MAX 65535        /* one entry per staged draw (TGFX_NATIVE_MAX_DRAWS) + entry 0 */

static TGfxLightSet *s_lightpool;
static int           s_lightn, s_lightcap;
static const TGfxLightSet s_light_zero;   /* all-zero set: the DEFINED read for a record naming no live entry */

/* Every read of a record's light block goes through here, so a record that names a truncated or
 * absent entry reads zeros instead of whatever the realloc'd pool happens to hold there. With the
 * rewind's high-water rule it cannot happen; it stays total so that it never can. */
static const TGfxLightSet *turok_native_record_lights(const TGfxNativeDraw *d)
{
    return (d->lit_i < (uint32_t) s_lightn) ? &s_lightpool[d->lit_i] : &s_light_zero;
}

/* Room for one more entry, and entry 0 in place before any record can name it. Every staging entry
 * point calls this next to native_draws_ensure, so a stage either gets both or fails both. */
static int turok_native_light_room(void)
{
    int nc;
    TGfxLightSet *np;
    if (!s_lightpool) {
        np = (TGfxLightSet *) malloc(2 * sizeof *np);
        if (!np) return 0;
        memset(np, 0, 2 * sizeof *np);
        s_lightpool = np; s_lightcap = 2; s_lightn = 1;
        return 1;
    }
    if (s_lightn + 1 <= s_lightcap) return 1;
    if (s_lightcap >= TGFX_LIGHT_POOL_MAX) return 0;
    nc = s_lightcap * 2;
    if (nc < s_lightn + 1) nc = s_lightn + 1;
    if (nc > TGFX_LIGHT_POOL_MAX) nc = TGFX_LIGHT_POOL_MAX;
    np = (TGfxLightSet *) realloc(s_lightpool, (size_t) nc * sizeof *np);
    if (!np) return 0;
    s_lightpool = np; s_lightcap = nc;
    return 1;
}

/* Intern the published light set: reuse the last entry when nothing changed (the common case),
 * otherwise append. Requires turok_native_light_room() to have succeeded for this record. */
static void turok_native_light_intern(TGfxNativeDraw *d)
{
    TGfxLightSet *e = &s_lightpool[s_lightn - 1];
    if (e->lit_n != s_nat_pub_n || e->la_en != s_nat_pub_lookat_enabled ||
        memcmp(e->lit_coeff, s_nat_pub_coeff, sizeof e->lit_coeff) ||
        memcmp(e->lit_col,   s_nat_pub_col,   sizeof e->lit_col) ||
        memcmp(e->la_coeff,  s_nat_pub_lookat, sizeof e->la_coeff)) {
        e = &s_lightpool[s_lightn++];
        e->lit_n = s_nat_pub_n;
        e->la_en = s_nat_pub_lookat_enabled;
        memcpy(e->lit_coeff, s_nat_pub_coeff, sizeof e->lit_coeff);
        memcpy(e->lit_col,   s_nat_pub_col,   sizeof e->lit_col);
        memcpy(e->la_coeff,  s_nat_pub_lookat, sizeof e->la_coeff);
    }
    d->lit_i = (uint32_t) (s_lightn - 1);
}

/* Publish (advancing the coefficient cache exactly as the marker would) and intern what was
 * published, so replay draws with THIS draw's lights. Skipping it would drift the cache timing. */
static void turok_native_capture_lights(TGfxNativeDraw *d)
{
    turok_native_publish_lights();
    turok_native_light_intern(d);
}

static void turok_native_capture_state(TGfxNativeDraw *d, const TGfxDrawState *st)
{
    turok_native_fill_state(d, st);
    turok_native_capture_lights(d);
}

/* The staging list is not only draws: the mid-frame depth reset (`CEngineApp__ClearZBuffer`) has
 * to happen at its own position in the stream, so it rides the same marker/replay transport as
 * one more staged OP rather than a second mechanism (vault
 * 30-architecture/patterns/the-command-stream-is-the-ordering-authority.md — the DL position IS the
 * ordering, so anything that must happen "between the world and the weapon" must be a stream
 * entry, not a call from the build phase). */
#define TGFX_STAGE_DRAW        0
#define TGFX_STAGE_DEPTH_CLEAR 1
#define TGFX_STAGE_CULLED      2   /* a mesh draw outside the view volume (stage_impl): never drawn */

#define TGFX_NATIVE_MAX_DRAWS 65534   /* index+1 must fit the 16-bit tag payload (hard sanity ceiling) */
/* The staging table grows geometrically from 512 records instead of reserving the
 * ceiling statically: 65534 x 312B was 19.50 MiB of BSS reserved before the heap
 * split, on every boot, for a high-water real frames never approach (temple
 * cinematic ~600 draws). Records are addressed by index everywhere (staging,
 * replay watermark, replay), never by held pointer across a stage call, so a
 * realloc move is safe: growth copies the records and every later access
 * re-indexes. Forsaken applied the same worst-case-static-storage removal to
 * its per-level texture groups/model headers. */
static TGfxNativeDraw *s_native_draws;
static int             s_native_cap;
static uint32_t        s_native_count;
static int native_draws_ensure(int need) {
    int nc;
    TGfxNativeDraw *nd;
    if (need <= s_native_cap) return 1;
    if (need > TGFX_NATIVE_MAX_DRAWS) return 0;
    nc = s_native_cap ? s_native_cap : 512;
    while (nc < need) nc *= 2;
    if (nc > TGFX_NATIVE_MAX_DRAWS) nc = TGFX_NATIVE_MAX_DRAWS;
    nd = (TGfxNativeDraw *) realloc(s_native_draws, (size_t) nc * sizeof(TGfxNativeDraw));
    if (!nd) return 0;
    s_native_draws = nd; s_native_cap = nc;
    return 1;
}
static uint32_t       s_replay_watermark;   /* DL=0 finale: draws already replayed this frame */

/* Vertex pool for the dynamic staged draws. Owned by the staging list, so it rewinds with it
 * (end-of-frame, after both stereo eyes replay — the same PD failure-catalogue #7 rule). */
static TGfxVtxDyn   *s_dynpool; static int s_dynn, s_dyncap;

/* Rewind the staging list AFTER the frame has been submitted/replayed — NOT at start-of-frame.
 * PD failure-catalogue #7 / pdgfx.h:630-638: the game stages the list BEFORE the interpreter
 * runs, and on the C3D stereo path the interpreter replays every staged draw once per eye
 * inside end_frame. Rewinding at start-of-frame would drop slots the second eye (or the GPU
 * work behind a SYNCDRAW fence) still references. Callers invoke this from turokGfxEndFrame
 * immediately after gfx_end_frame(). */
/* ================= S4: frame clear intent + executor contract =================
 * Storage + policy only; the GPU half is per-backend (`tgfx_frame_clear_apply`). Everything is
 * inert while `tgfx_frame_owned()` is 0, i.e. while Fast3D still executes the clear fill rects. */
/* TUROK_GBI_DL is pinned 0 by every build (tools/build_port.sh, Makefile.3ds);
 * this TU takes no force-include, so it relies on the explicit define. There is
 * no fallback: the =1 interpreter the old default protected no longer exists. */

static TGfxFrameClear s_fc;
static int            s_fc_valid = 0;

/* The native path owns the frame clear exactly when the build compiled the interpreter's fill rects
 * out (TUROK_GBI_DL=0), so ownership and the emit are one fact. */
int tgfx_frame_owned(void)
{
    return TUROK_GBI_DL ? 0 : 1;
}

void tgfx_set_frame_clear(const TGfxFrameClear *c)
{
    if (!c) { s_fc_valid = 0; return; }
    s_fc = *c;
    s_fc_valid = 1;
}

int tgfx_frame_clear_read(TGfxFrameClear *out)
{
    if (!s_fc_valid) return 0;
    if (out) *out = s_fc;
    return 1;
}

/* The band decomposition (ONE implementation shared by both backends).
 *  in:  fog band [lb_top, lb_bottom) in 320x240 display space, fill5551 = the fog colour.
 *  out: 0 bands when the band is empty (nothing visible to fill — the caller must still clear
 *       depth), 1 band = fog everywhere, 3 bands = black above, fog inside, black below.
 * Bands are non-overlapping and gap-free by construction; the self-test proves it. */
int tgfx_frame_clear_bands(const TGfxFrameClear *c, TGfxClearBand *out, int max)
{
    int n = 0, top, bot;
    if (!c || max < 1) return 0;
    top = c->lb_top;
    bot = c->lb_bottom;
    if (top < 0) top = 0;
    if (bot > TGFX_SCREEN_HT) bot = TGFX_SCREEN_HT;
    if (bot <= top) return 0;
    if (top == 0 && bot == TGFX_SCREEN_HT) {
        out[n].x0 = 0; out[n].y0 = 0; out[n].x1 = TGFX_SCREEN_WD; out[n].y1 = TGFX_SCREEN_HT;
        out[n].fill5551 = c->fill5551; n++;
        return n;
    }
    if (top > 0) {           /* the game fills the letterbox with opaque black (GPACK_RGBA5551(0,0,0,0)) */
        if (n >= max) return n;
        out[n].x0 = 0; out[n].y0 = 0; out[n].x1 = TGFX_SCREEN_WD; out[n].y1 = top;
        out[n].fill5551 = 0x00000000u; n++;
    }
    if (n >= max) return n;
    out[n].x0 = 0; out[n].y0 = top; out[n].x1 = TGFX_SCREEN_WD; out[n].y1 = bot;
    out[n].fill5551 = c->fill5551; n++;
    if (bot < TGFX_SCREEN_HT) {
        if (n >= max) return n;
        out[n].x0 = 0; out[n].y0 = bot; out[n].x1 = TGFX_SCREEN_WD; out[n].y1 = TGFX_SCREEN_HT;
        out[n].fill5551 = 0x00000000u; n++;
    }
    return n;
}

/* Falsifiable without a GPU, a capture or a device ("a probe that cannot fail is not evidence",
 * 30-architecture/patterns/a-probe-that-cannot-fail-is-not-evidence.md): the band list must
 * cover every row exactly once, in top-to-bottom order, with the fog colour on the visible band.
 * TUROK_SELFTEST=frame */
int tgfx_frameclear_selftest(void)
{
    static const struct { int top, bot, depth; int want_n; } cases[] = {
        {    0, 240, 1, 1 },   /* plain full screen                        */
        {   48, 192, 0, 3 },   /* cinematic letterbox (camera.c band)      */
        {    0, 192, 1, 2 },   /* partial (only the bottom bar): fog + black */
        {    0,   0, 1, 0 },   /* degenerate band -> nothing to fill       */
        {  240, 240, 1, 0 },   /* inverted/degenerate                      */
    };
    int fails = 0, i;
    const uint32_t fog = 0x6b9f0501u;   /* arbitrary non-zero, non-black fog colour */
    for (i = 0; i < (int)(sizeof cases / sizeof cases[0]); i++) {
        TGfxFrameClear c; TGfxClearBand b[4]; int n, j, row = 0;
        c.fill5551 = fog; c.depth = cases[i].depth;
        c.lb_top = cases[i].top; c.lb_bottom = cases[i].bot;
        n = tgfx_frame_clear_bands(&c, b, 4);
        if (n != cases[i].want_n) {
            fprintf(stderr, "[frametest] case %d: %d bands, want %d\n", i, n, cases[i].want_n);
            fails++; continue;
        }
        /* coverage: contiguous, ordered, in screen space, fog colour where visible */
        for (j = 0; j < n; j++) {
            if (b[j].y0 != row) { fprintf(stderr, "[frametest] case %d band %d: gap at row %d (y0=%d)\n", i, j, row, b[j].y0); fails++; }
            if (b[j].y1 <= b[j].y0) { fprintf(stderr, "[frametest] case %d band %d: empty\n", i, j); fails++; }
            if (b[j].x0 != 0 || b[j].x1 != TGFX_SCREEN_WD) { fprintf(stderr, "[frametest] case %d band %d: not full width\n", i, j); fails++; }
            if (b[j].y1 > TGFX_SCREEN_HT) { fprintf(stderr, "[frametest] case %d band %d: past the screen\n", i, j); fails++; }
            row = b[j].y1;
        }
        /* total coverage must reach the bottom of the screen (the letterbox is black, not a gap) */
        if (n && row != TGFX_SCREEN_HT) {
            fprintf(stderr, "[frametest] case %d: covers to %d, want %d\n", i, row, TGFX_SCREEN_HT);
            fails++;
        }
        /* the fog band (the widest one) must carry the fog colour; the rest black */
        for (j = 0; j < n; j++) {
            int is_fog = (b[j].y0 == c.lb_top && b[j].y1 == c.lb_bottom);
            uint32_t want = is_fog ? fog : 0u;
            if (b[j].fill5551 != want) {
                fprintf(stderr, "[frametest] case %d band %d: fill %08x want %08x\n", i, j,
                        (unsigned)b[j].fill5551, (unsigned)want);
                fails++;
            }
        }
    }
    fprintf(stderr, "[frametest] %d cases, %d failures: %s\n", (int)(sizeof cases / sizeof cases[0]),
            fails, fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}


static unsigned s_frame_no;
#if !defined(PLATFORM_3DS)
/* TUROK_MEMW=N: every N frames, the residency totals, the owner ledger and the malloc heap. */
static void resid_memw_host(void)
{
    static int every = -1;
    TGfxResStats rs;
    if (every < 0) { const char *e = turokEnv(TENV_MEMW); every = e ? atoi(e) : 0; }
    if (every <= 0 || (s_frame_no % (unsigned) every) != 0) return;
    tgfx_resid_stats(&rs);
    fprintf(stderr, "[memw] f=%u lvl=%u liveTex=%d texKB=%u texEvKB=%u liveMesh=%d meshKB=%u meshMainKB=%u "
            "ledger=%d/%d residKB=%u mallocKB=%u\n",
            s_frame_no, rs.levels, rs.live[TGFX_RK_TEX], (unsigned) (tgfx_resid_total(TGFX_RK_TEX, TGFX_HEAP_GPU) >> 10),
            (unsigned) (rs.bytes[TGFX_RK_TEX][TGFX_RC_EVICTABLE][TGFX_HEAP_GPU] >> 10),
            rs.live[TGFX_RK_MESH], (unsigned) (tgfx_resid_total(TGFX_RK_MESH, TGFX_HEAP_GPU) >> 10),
            (unsigned) (tgfx_resid_total(TGFX_RK_MESH, TGFX_HEAP_MAIN) >> 10),
            s_nown - s_ndead, s_capown, (unsigned) (rs.table_bytes >> 10), (unsigned) (mallinfo2().uordblks >> 10));
}
#endif

/* ★ Frame ordinal for the PIXEL-WATCH probe (port/src/tgfx_gl.c pixwatch_draw). This is the
 * only place in the HAL that is guaranteed to run exactly once per replayed frame, so it is
 * where the frame number comes from: s_frame_no counts replays-completed frames and
 * is monotonic from 0. A probe that wants "the draw that painted pixel p of frame N" has to be
 * able to name the frame; without it every readback in the run would have to be logged. */
unsigned tgfx_native_frame_no(void) { return s_frame_no; }

/* Residency class request for the next tgfx_tex_create (turok_gfx.h). */
int g_tgfx_tex_evictable;

#if !defined(PLATFORM_3DS)
/* TUROK_STAGEHASH: 64-bit FNV-1a over everything the backends consume from the game for one frame.
 * Fields are hashed one by one, never as struct bytes (producers leave padding and an unused tex1). */
static uint64_t sh_u(uint64_t h, uint64_t v, int nbytes)
{
    while (nbytes-- > 0) { h ^= (uint8_t) v; h *= 1099511628211ull; v >>= 8; }
    return h;
}
static uint64_t sh_f(uint64_t h, float f)
{
    uint32_t u; memcpy(&u, &f, sizeof u);
    return sh_u(h, u, 4);
}
static int s_sh_canon = -1;   /* TUROK_STAGEHASH=canon: hash texture CONTENT, not the handle */
static uint64_t stagehash_range(uint32_t from)
{
    uint64_t h = 14695981039346656037ull;
    uint32_t i; int j, k;
    if (s_sh_canon < 0) { const char *v = turokEnv(TENV_STAGEHASH); s_sh_canon = (v && v[0] == 'c') ? 1 : 0; }
    for (i = from; i < s_native_count; i++) {
        const TGfxNativeDraw *d = &s_native_draws[i];
        const TGfxLightSet *L;
        h = sh_u(h, d->mesh, 4);
        /* A CULLED record carries neither lights nor material: it is never drawn, and the only two
         * readers of a staged material (turokRetainSect, turokSectNote) are excluded from the deferred
         * path, so a section culled by the hoisted test (item 1) legitimately stores a zeroed material
         * where a section culled by the in-stage test still carries the one its caller built. The
         * material is therefore not part of what a culled record promises; the lights already were not. */
        if (d->kind != TGFX_STAGE_CULLED) {
            h = sh_u(h, d->mat.key.combine, 2); h = sh_u(h, d->mat.key.render, 2);
            h = sh_u(h, d->mat.key.flags, 4);
            /* TUROK_STAGEHASH=canon hashes the texture's CONTENT instead of its handle. A handle is an
             * allocation position, so it moves whenever the set of decoded textures changes — which is
             * exactly what a change that decodes less (item 1) does. Canonicalised, the hash compares what
             * a draw samples, not where the registry happened to put it. */
            if (s_sh_canon) {
            h = sh_u(h, (uint32_t) (tgfx_tex_hash(d->mat.tex) >> 32), 4);
            h = sh_u(h, (uint32_t) tgfx_tex_hash(d->mat.tex), 4);
            } else h = sh_u(h, d->mat.tex, 4);
            if (d->mat.key.flags & TGFX_MF_TEX1) {
            if (s_sh_canon) {
                h = sh_u(h, (uint32_t) (tgfx_tex_hash(d->mat.tex1) >> 32), 4);
                h = sh_u(h, (uint32_t) tgfx_tex_hash(d->mat.tex1), 4);
            } else h = sh_u(h, d->mat.tex1, 4);
        }
        for (j = 0; j < 4; j++) h = sh_u(h, d->mat.prim[j], 1);
        for (j = 0; j < 4; j++) h = sh_u(h, d->mat.env[j], 1);
        h = sh_u(h, d->mat.prim_lod, 1);
        h = sh_f(h, d->mat.tex_scale_s); h = sh_f(h, d->mat.tex_scale_t);
        h = sh_f(h, d->mat.tex_q_s);     h = sh_f(h, d->mat.tex_q_t);
        }
        h = sh_u(h, (uint32_t) d->dyn_off, 4); h = sh_u(h, (uint32_t) d->ndyn, 4);
        h = sh_u(h, (uint32_t) d->prim, 4);    h = sh_u(h, d->kind, 1);
        for (j = 0; j < 16; j++) h = sh_f(h, d->mp[j]);
        for (j = 0; j < 4; j++) h = sh_u(h, d->st_fog[j], 1);
        h = sh_u(h, (uint16_t) d->st_fmul, 2); h = sh_u(h, (uint16_t) d->st_foff, 2);
        h = sh_u(h, d->st_gf, 1); h = sh_u(h, d->st_df, 1); h = sh_u(h, d->st_cy2, 1);
        h = sh_u(h, d->st_dt, 1); h = sh_u(h, d->st_du, 1); h = sh_u(h, d->st_dc, 1);
        h = sh_u(h, d->st_dsp, 1); h = sh_u(h, d->st_zm, 1);
        h = sh_f(h, d->st_ao); h = sh_f(h, d->st_asc); h = sh_f(h, d->st_arat);
        h = sh_u(h, (uint32_t) d->st_afb, 4);
        if (d->kind == TGFX_STAGE_CULLED) continue;   /* a culled record carries no lights */
        L = turok_native_record_lights(d);
        h = sh_u(h, (uint32_t) L->lit_n, 4); h = sh_u(h, (uint32_t) L->la_en, 4);
        for (j = 0; j < TUROK_NATIVE_MAX_LIGHTS; j++)
            for (k = 0; k < 3; k++) h = sh_f(h, L->lit_coeff[j][k]);
        for (j = 0; j < TUROK_NATIVE_MAX_LIGHTS; j++)
            for (k = 0; k < 3; k++) h = sh_u(h, L->lit_col[j][k], 1);
        for (j = 0; j < 2; j++)
            for (k = 0; k < 3; k++) h = sh_f(h, L->la_coeff[j][k]);
    }
    for (j = (from ? s_dynn : 0); j < s_dynn; j++) {
        const TGfxVtxDyn *v = &s_dynpool[j];
        h = sh_f(h, v->x); h = sh_f(h, v->y); h = sh_f(h, v->z);
        h = sh_f(h, v->u); h = sh_f(h, v->v);
        for (k = 0; k < 4; k++) h = sh_u(h, v->rgba[k], 1);
    }
    return h;
}
static uint64_t stagehash_frame(void) { return stagehash_range(0); }
/* WORLD-RETAIN check mode: hash of the records staged since `from`; rewind drops them again. */
uint64_t tgfx_native_stagehash_since(uint32_t from) { return stagehash_range(from); }
static unsigned s_light_trips;            /* tripwire reports printed, capped like the other check instruments */
void tgfx_native_staged_rewind(uint32_t n)
{
    uint32_t k, hi = 0;
    int found = 0;
    if (n >= s_native_count) return;
    s_native_count = n;
    /* The pool rewinds with the list, down to one past the HIGHEST index any kept record names.
     * There is no shortcut (see the invariant above): a depth-clear record names entry 0 between
     * high indices, and after a rewind the next intern appends where the truncation left the pool,
     * so the newest record is not the highest one. Truncating below a live index lets the next
     * intern overwrite an entry an earlier kept draw still names, and that draw then replays with
     * another draw's lights. Rewind only runs in the host replay-vs-slow-path check modes, so the
     * full scan costs nothing where it runs. */
    for (k = 0; k < n; k++)
        if (s_native_draws[k].lit_i != TGFX_LIGHT_NONE &&
            (!found || s_native_draws[k].lit_i > hi)) { hi = s_native_draws[k].lit_i; found = 1; }
    s_lightn = found ? (int) hi + 1 : 1;
    /* Tripwire, not a second opinion on `hi`: if this reconstruction is ever broken again the check
     * modes print their MISMATCH token instead of quietly rendering a frame with wrong lights. */
    for (k = 0; k < n; k++) {
        uint32_t i = s_native_draws[k].lit_i;
        if (i == TGFX_LIGHT_NONE || i < (uint32_t) s_lightn) continue;
        if (s_light_trips++ < 8)
            fprintf(stderr, "[lightpool] MISMATCH kept record %u names entry %u, pool holds %d\n",
                    k, i, s_lightn);
        if ((int) i < s_lightcap) s_lightn = (int) i + 1;   /* keep the kept records' reads in bounds */
    }
}
#endif

/* WORLD-RETAIN: read back a staged mesh draw (its mesh and material are all a replay needs). */
uint32_t tgfx_native_staged_count(void) { return s_native_count; }
uint32_t tgfx_native_geom_mode(void) { return s_nat_geom_mode; }
int tgfx_native_staged_get(uint32_t idx1, TGfxMesh *m, TGfxMaterial *mat)
{
    const TGfxNativeDraw *d;
    if (idx1 == 0 || idx1 > s_native_count) return 0;
    d = &s_native_draws[idx1 - 1];
    if (d->mesh == TGFX_NULL || (d->kind != TGFX_STAGE_DRAW && d->kind != TGFX_STAGE_CULLED)) return 0;
    *m = d->mesh; *mat = d->mat;
    return 1;
}

void tgfx_native_end_frame(void)
{
    s_nat_pub_valid = 0;   /* the replay overwrote the backend's published lights */
#if !defined(PLATFORM_3DS)
    {   /* TUROK_STAGEHASH: one line per replayed frame (docs/PERF_O3DS_60FPS_PLAN.md item 36). */
        static int s_sh = -1;
        if (s_sh < 0) s_sh = turokEnv(TENV_STAGEHASH) ? 1 : 0;
        if (s_sh)
            fprintf(stderr, "[stagehash] f=%u n=%u h=%016llx\n", s_frame_no, s_native_count,
                    (unsigned long long) stagehash_frame());
    }
    {   /* TUROK_DRAWSTATS: the load of the frame just replayed: staged draws, dynamic draws and their
         * vertices (the world meshes' own vertex counts are not tracked here). */
        static int s_ds = -1;
        if (s_ds < 0) s_ds = turokEnv(TENV_DRAWSTATS) ? 1 : 0;
        if (s_ds && s_native_count) {
            uint32_t i, ndyn = 0, nculled = 0;
            for (i = 0; i < s_native_count; i++) {
                if (s_native_draws[i].kind == TGFX_STAGE_DRAW && s_native_draws[i].ndyn > 0) ndyn++;
                if (s_native_draws[i].kind == TGFX_STAGE_CULLED) nculled++;
            }
            fprintf(stderr, "[drawstats] f=%u draws=%u dyn=%u dynverts=%d culled=%u\n",
                    s_frame_no, s_native_count - nculled, ndyn, s_dynn, nculled);
        }
    }
#endif
    s_frame_no++;
    s_native_count = 0;
    s_replay_watermark = 0;     /* DL=0 finale: the next frame's tasks replay from draw 1 */
    s_dynn = 0;                 /* the dynamic vertex pool rewinds with the staging list */
    s_lightn = 1;               /* so does the light pool, down to entry 0 (the zero set it starts with) */
    /* S4: the recorded frame-clear intent covers exactly the frame just replayed (both eyes on
     * 3DS). Dropping it here — not at start-of-frame — is the same rule as the staging rewind
     * (PD failure-catalogue #7): the build of the NEXT frame happens before its present. */
    s_fc_valid = 0;
    /* PD-revision 4: the staged draws are gone, so handles whose owning cart block was evicted
     * during this frame's build phase can now be destroyed for real. */
    tgfx_owner_flush();
#if !defined(PLATFORM_3DS)
    resid_memw_host();
#endif
}

/* Per-draw parity isolation (TUROK_NATIVE_ONLYMESH="185,195"): stage native draws ONLY for the
 * listed mesh handles and let every other section fall through to its `gSPDisplayList`, so the
 * interpreter renders the whole frame except the probed meshes. Diffing that frame against the
 * pure-interpreter frame isolates ONE mesh's native-vs-GBI rendering with everything else held
 * identical (PD `44_kill_the_gbi_log.md` per-subject instrumenting; gdx-3ds `gdx3ds_verify.h`).
 * Empty/unset = every section is native-capable (the normal S2 behaviour). */
int tgfx_native_mesh_selected(TGfxMesh m)
{
    static char s_list[1024]; static int s_on = -1;
    char buf[1024], *p;
    if (s_on < 0) {
        const char *v = turokEnv(TENV_NATIVE_ONLYMESH);
        s_on = 0;
        if (v && *v) { snprintf(s_list, sizeof s_list, "%s", v); s_on = 1; }
    }
    if (!s_on) return 1;
    snprintf(buf, sizeof buf, "%s", s_list);
    for (p = strtok(buf, ","); p; p = strtok(NULL, ","))
        if (atoi(p) == (int) m) return 1;
    return 0;
}

/* ============================ section frustum cull ============================
 * The N64 culled sections on the RSP: geometry.c loaded a section's 8 bounding-box vertices and issued
 * gSPCullDisplayList, which skips the section's display list when all 8 are outside the same clip plane
 * (BOUNDS_CHECK_THRESHOLD: sections of more than 24 vertices). The native path staged every section and
 * the backends drew them: 12-106 draws a frame at the benchmark warps lie wholly outside the view.
 *
 * A mesh draw is tested here, at stage time: the mesh's object-space AABB
 * (tgfx_mesh_bounds) goes through the draw's own MP, and the draw is dropped only when all 8 corners are
 * outside the same plane that the backend itself clips or drops on. A half-space is convex, so the whole
 * box, and every triangle in it, is outside, and the image does not change. The planes:
 *   x, y   -w <= x, y <= w: GL and PICA both clip to them. The test keeps a margin of 2^-13 of the
 *          terms' magnitude (|x*mp[0]| + ... + |mp[12]| plus the same for w, bounded once per draw from
 *          the box's largest coordinates): PICA evaluates the MP in f24 with truncated uniforms, so a
 *          box float32 puts barely outside could still reach an edge pixel there. A margin only culls
 *          less, so both backends use it. x is left out when something moves x after the MP: the X
 *          aspect adjustment (identity in play) and, on the 3DS, the stereo shear, whose x planes
 *          turok_native_stereo_x_culled tests per eye at replay; a 3DS warp zoom below 1 widens x and y.
 *   near   the backends' own BEHIND drop (tgfx_mesh_near_state, z + w*(1+GB) < 0). A box that is only
 *          behind the near plane is confirmed with that same function, so the decision is theirs.
 * There is no far plane: the PC GL context runs with GL_DEPTH_CLAMP (gfx_opengl.cpp), so a mesh beyond
 * it is still drawn there, at the clamped depth and fully fogged. (PICA does clip it, but at the
 * benchmark warps a far test with a margin for the shader's f24 rounding culled nothing more.)
 *
 * Render-only: the game side (instance visibility, AI) is untouched. The record is still written, as
 * TGFX_STAGE_CULLED with its mesh, material, MP and fog/depth/aspect state: the retain/section caches
 * that read a staged draw back (tgfx_native_staged_get) capture a culled section like a drawn one and
 * their replays re-test it, and the light publish still runs (it advances the coefficient cache). The
 * lights are not snapshotted and the replay skips the record, so its setters do not run either: every
 * drawn record applies its own complete state before it draws, so a skipped record's setters are
 * overwritten unread. The one exception is the last record of a replay batch, whose state outlives the
 * batch (tgfx_hud_ndc reads the aspect at stage time, the 3DS letterbox bands read the depth state at
 * frame open): a culled last record applies its captured state (see tgfx_native_replay). Nothing outside
 * a draw reads the backend's lights.
 * turok.dev.cfg `sectcull`: 0 = off, 1 = every mesh (default), 2 = meshes of more than 24 vertices only
 * (the N64's set). */
#define SCULL_XN 0x01u
#define SCULL_XP 0x02u
#define SCULL_YN 0x04u
#define SCULL_YP 0x08u
#define SCULL_NEAR 0x10u
#define SCULL_ABS(v) __builtin_fabsf(v)   /* vabs.f32; no compare */
#define SCULL_ABSMAX(a, b) (SCULL_ABS(a) > SCULL_ABS(b) ? SCULL_ABS(a) : SCULL_ABS(b))
static int turok_native_mesh_culled(TGfxMesh m, const float *mp, const TGfxDrawState *st)
{
    extern int g_cfg_sectcull;
    float mn[3], mx[3], ex, ey;
    unsigned planes = SCULL_XN | SCULL_XP | SCULL_YN | SCULL_YP | SCULL_NEAR;
    int c, nv;

    if (!g_cfg_sectcull) return 0;
    nv = tgfx_mesh_bounds(m, mn, mx);
    if (nv <= 0 || (g_cfg_sectcull == 2 && nv <= 24)) return 0;
    {   /* the backends read arat == 0 as 1 (gl/03_frame_state.inc, tgfx_c3d.c); so does the identity test */
        const float rat = (st->arat != 0.0f) ? st->arat : 1.0f;
        if (!st->afb && (st->ao != 0.0f || st->asc != rat)) planes &= ~(SCULL_XN | SCULL_XP);
    }
#if defined(PLATFORM_3DS)
    {
        extern int gfx3dsStereoActive(void);
        extern float g_turok_warp_zoom;
        if (gfx3dsStereoActive()) planes &= ~(SCULL_XN | SCULL_XP);
        if (g_turok_warp_zoom < 1.0f) planes &= ~(SCULL_XN | SCULL_XP | SCULL_YN | SCULL_YP);
    }
#endif
    {   /* per-draw bound of the terms' magnitude: |x|max*|mp[0]| + |y|max*|mp[4]| + |z|max*|mp[8]| + |mp[12]| */
        const float ax = SCULL_ABSMAX(mn[0], mx[0]), ay = SCULL_ABSMAX(mn[1], mx[1]), az = SCULL_ABSMAX(mn[2], mx[2]);
        const float bw = ax * SCULL_ABS(mp[3]) + ay * SCULL_ABS(mp[7]) + az * SCULL_ABS(mp[11]) + SCULL_ABS(mp[15]);
        ex = (ax * SCULL_ABS(mp[0]) + ay * SCULL_ABS(mp[4]) + az * SCULL_ABS(mp[8]) + SCULL_ABS(mp[12]) + bw)
             * (1.0f / 8192.0f);
        ey = (ax * SCULL_ABS(mp[1]) + ay * SCULL_ABS(mp[5]) + az * SCULL_ABS(mp[9]) + SCULL_ABS(mp[13]) + bw)
             * (1.0f / 8192.0f);
    }
    /* @vfp-exempt R3 — clip-space plane tests are float compares by nature; <= 8 corners x 5 per staged
     * mesh draw, early exit once no plane is left. measured cpu -0.12..-2.43 ms/frame net (Old 3DS
     * timedemo A/B, docs/merge-evidence/p3-sectioncull.md). Verified 2026-12-09. */
    for (c = 0; c < 8; c++) {
        const float x = (c & 1) ? mx[0] : mn[0], y = (c & 2) ? mx[1] : mn[1], z = (c & 4) ? mx[2] : mn[2];
        const float cx = x * mp[0] + y * mp[4] + z * mp[8]  + mp[12];
        const float cy = x * mp[1] + y * mp[5] + z * mp[9]  + mp[13];
        const float cz = x * mp[2] + y * mp[6] + z * mp[10] + mp[14];
        const float cw = x * mp[3] + y * mp[7] + z * mp[11] + mp[15];
        unsigned out = 0;
        if (cx + cw < -ex) out |= SCULL_XN;
        if (cx - cw >  ex) out |= SCULL_XP;
        if (cy + cw < -ey) out |= SCULL_YN;
        if (cy - cw >  ey) out |= SCULL_YP;
        if (!(cz + cw * (1.0f + TGFX_NEAR_GB) >= 0.0f)) out |= SCULL_NEAR;
        planes &= out;
        if (!planes) return 0;  /* no plane has every corner so far outside it */
    }
    if (planes == SCULL_NEAR) return tgfx_mesh_near_state(m, mp) == TGFX_NEAR_BEHIND;
    return 1;
}

#if defined(PLATFORM_3DS)
/* The x planes under the stereo shear, for a mesh record the stage-time test kept. Each eye's panel x
 * is out.y = -x + s*(A*z' + B*w) (buildTransform row 1, s = -1 left / +1 right, z' = (z - w)/2 the
 * PICA depth remap c3d_native_mvp folds in), so eye s sees the box only if u = x - s*(A*z' + B*w)
 * stays within -w..w. The record is culled when every corner is outside one x plane for the left eye
 * and outside one x plane for the right eye. A, B come from gfx_citro3d_eye_shear at replay: the
 * options menu can change the shear after the world is staged (UpdatePause runs late in the build),
 * and no game code runs between the replay and gfx_citro3d_end_frame. A warp zoom of 1 or more only
 * scales x, so the test holds for it. The margin bounds PICA's f24 MVP and the right eye's added
 * delta (2*A*z' + 2*B*w) as the stage-time test does. */
static int turok_native_stereo_x_culled(const TGfxNativeDraw *d)
{
    extern int g_cfg_sectcull;
    extern float g_turok_warp_zoom;
    extern int gfx_citro3d_eye_shear(float *a, float *b);
    const float *mp = d->mp;
    float mn[3], mx[3], sa, sb, ex;
    unsigned pl = SCULL_XN | SCULL_XP, pr = SCULL_XN | SCULL_XP;
    int c, nv;

    if (!g_cfg_sectcull || !gfx_citro3d_eye_shear(&sa, &sb) || g_turok_warp_zoom < 1.0f) return 0;
    {
        const float rat = (d->st_arat != 0.0f) ? d->st_arat : 1.0f;
        if (!d->st_afb && (d->st_ao != 0.0f || d->st_asc != rat)) return 0;
    }
    nv = tgfx_mesh_bounds(d->mesh, mn, mx);
    if (nv <= 0 || (g_cfg_sectcull == 2 && nv <= 24)) return 0;
    {
        const float ax = SCULL_ABSMAX(mn[0], mx[0]), ay = SCULL_ABSMAX(mn[1], mx[1]);
        const float az = SCULL_ABSMAX(mn[2], mx[2]);
        const float bx = ax * SCULL_ABS(mp[0]) + ay * SCULL_ABS(mp[4]) + az * SCULL_ABS(mp[8])
                       + SCULL_ABS(mp[12]);
        const float bz = ax * SCULL_ABS(mp[2]) + ay * SCULL_ABS(mp[6]) + az * SCULL_ABS(mp[10])
                       + SCULL_ABS(mp[14]);
        const float bw = ax * SCULL_ABS(mp[3]) + ay * SCULL_ABS(mp[7]) + az * SCULL_ABS(mp[11])
                       + SCULL_ABS(mp[15]);
        ex = (bx + bw + SCULL_ABS(sa) * (bz + bw) + 2.0f * SCULL_ABS(sb) * bw) * (1.0f / 8192.0f);
    }
    /* @vfp-exempt R3 — clip-space plane tests are float compares by nature; <= 8 corners x 4 per drawn
     * mesh record while stereo is on, early exit once an eye has no plane left. measured n/a (the Old
     * 3DS A/B is listed in docs/merge-evidence/p3-cull2.md). Verified 2026-12-10. */
    for (c = 0; c < 8; c++) {
        const float x = (c & 1) ? mx[0] : mn[0], y = (c & 2) ? mx[1] : mn[1], z = (c & 4) ? mx[2] : mn[2];
        const float cx = x * mp[0] + y * mp[4] + z * mp[8]  + mp[12];
        const float cz = x * mp[2] + y * mp[6] + z * mp[10] + mp[14];
        const float cw = x * mp[3] + y * mp[7] + z * mp[11] + mp[15];
        const float sh = sa * (0.5f * (cz - cw)) + sb * cw;
        const float ul = cx + sh, ur = cx - sh;
        unsigned ol = 0, orr = 0;
        if (ul + cw < -ex) ol |= SCULL_XN;
        if (ul - cw >  ex) ol |= SCULL_XP;
        if (ur + cw < -ex) orr |= SCULL_XN;
        if (ur - cw >  ex) orr |= SCULL_XP;
        pl &= ol; pr &= orr;
        if (!pl || !pr) return 0;
    }
    return 1;
}
#endif

/* ============================ the hoisted section cull (item 1) ============================
 * The slow path (src/PR/tengine/geometry.c CGeometry__DrawSectionSlow) asks this BEFORE it decodes
 * the section's texture or builds its material, so a section outside the view pays for neither.
 *
 * ★ WHY THIS IS THE SAME DECISION, NOT A SECOND ONE. It calls turok_native_mesh_culled with the same
 * MP (turok_native_mtx_get_mp caches it, so the stage call's fetch is a memcpy) and with the frame's
 * own draw state. The test reads exactly four fields of the draw state — arat, afb, ao, asc — and
 * tgfx_drawstate_apply_rendermode, which the stage call applies to its copy, writes only df, du, dc
 * and zm. So the frame state and the staged state agree on every field the test reads, and the two
 * verdicts cannot differ. TUROK_P1VERIFY (below) runs both and reports any frame where they do.
 * Returns 0 when the mesh would not be staged at all (not selected, no bounds, sectcull off), which
 * leaves those sections on the normal path exactly as they are today. */
static int s_p1_verify = -1;
static int s_p1_diverge;

#if !defined(PLATFORM_3DS)
static void turok_native_p1_report(void)
{   /* An absent line is not a zero: print the count even when it is 0. */
    fprintf(stderr, "[p1pretest] hoisted-vs-in-stage cull divergences: %d\n", s_p1_diverge);
}
#endif

int tgfx_native_pretest_culled(TGfxMesh m)
{
    float mp[16];
    const TGfxDrawState *st;

    if (m == TGFX_NULL) return 0;
    if (!tgfx_native_mesh_selected(m)) return 0;
    if (s_p1_verify < 0) {
        s_p1_verify = turokEnv(TENV_P1VERIFY) ? 1 : 0;
#if !defined(PLATFORM_3DS)
        if (s_p1_verify) atexit(turok_native_p1_report);
#endif
    }
    st = tgfx_drawstate_get_frame();
    turok_native_mtx_get_mp(mp);
    return turok_native_mesh_culled(m, mp, st) ? 1 : 0;
}

/* item 1 (docs/merge-evidence/p1-hoisted-cull.md): the cull test hoisted ABOVE the section's texture
 * decode and material build, so a section that is outside the view never pays for either. `pretest`
 * is that hoisted verdict: 0/1 = the caller already tested with tgfx_native_pretest_culled() and the
 * record's kind follows it; -1 = test here, which is what every other caller does.
 *
 * ★ ONE TEST, ONE PLACE. tgfx_native_pretest_culled runs THIS function on the same MP (the
 * turok_native_mtx_get_mp cache makes the second fetch a memcpy) and the same draw state, so hoisting
 * cannot fork the verdict — there is no second cull implementation to drift. The two calls agree by
 * construction because nothing between the pretest site and the stage site writes the matrix stack or
 * the frame draw state (see the proof at the call site, src/PR/tengine/geometry.c, and the runtime
 * falsification below). */
static uint32_t turok_native_stage_impl(TGfxMesh m, const TGfxMaterial *mat, const TGfxDrawState *st,
                                        int pretest)
{
    TGfxNativeDraw *d;
    if (m == TGFX_NULL || mat == NULL || st == NULL) return 0;
    if (!tgfx_native_mesh_selected(m)) return 0;
    if (!native_draws_ensure((int) s_native_count + 1)) return 0;
    if (!turok_native_light_room()) return 0;
    d = &s_native_draws[s_native_count];
    d->mesh = m;
    d->mat  = *mat;
    d->dyn_off = -1;
    d->ndyn = 0;
    d->prim = TGFX_PRIM_TRIS;
    d->kind = TGFX_STAGE_DRAW;
    HWI_ZONE_BEGIN(capture);
    turok_native_mtx_get_mp(d->mp);
#if !defined(PLATFORM_3DS)
    /* TUROK_P1VERIFY: run the in-stage test anyway and report any disagreement with the hoisted one.
     * turok_native_mesh_culled is pure, so this is a free oracle for the identity claim. */
    if (pretest >= 0 && s_p1_verify == 1) {
        int here = turok_native_mesh_culled(m, d->mp, st);
        if (here != pretest && s_p1_diverge++ < 8)
            fprintf(stderr, "[p1pretest] DIVERGE f=%u m=%u hoisted=%d instage=%d\n",
                    s_frame_no, (unsigned) m, pretest, here);
    }
#endif
    if (pretest >= 0 ? pretest : turok_native_mesh_culled(m, d->mp, st)) {
        d->kind = TGFX_STAGE_CULLED;
        d->lit_i = TGFX_LIGHT_NONE;
        turok_native_fill_state(d, st);
        turok_native_publish_lights();
    } else {
        turok_native_capture_state(d, st);
    }
    HWI_ZONE_END(capture);
    /* ★ THE TRANSFORM AND THE LIGHT STATE ARE CAPTURED AT STAGE (DL-BUILD) TIME, NOT AT REPLAY
     * TIME: the native modelview stack's top is this draw's modelview while the draw is being
     * staged, and replay only restores the captured values in stream order. */
    return ++s_native_count;   /* 1-based so 0 can mean "no draw" */
}

uint32_t tgfx_native_stage_state(TGfxMesh m, const TGfxMaterial *mat, const TGfxDrawState *st)
{
    return turok_native_stage_impl(m, mat, st, -1);
}

/* The staged-record entry for a caller that already ran tgfx_native_pretest_culled() and passes its
 * verdict (`pretest` 0/1). The record's kind follows that verdict; the test is not run again. */
uint32_t tgfx_native_stage_state_pre(TGfxMesh m, const TGfxMaterial *mat, const TGfxDrawState *st,
                                     int pretest)
{
    return turok_native_stage_impl(m, mat, st, pretest ? 1 : 0);
}

/* S6/S8: stage a per-frame dynamic draw (sky fan today, particles/fx later). The vertices are
 * COPIED into the frame pool, so a caller may keep reusing its own scratch buffer while the
 * rest of the display list is built. Returns idx+1 like the other stage entry points (0 = failed). */
static uint32_t turok_native_stage_dyn_impl(const TGfxVtxDyn *v, int nv, const TGfxMaterial *mat,
                                            int prim, const TGfxDrawState *st)
{
    uint32_t idx;
    if (v == NULL || mat == NULL || st == NULL) return 0;
    if (prim == TGFX_PRIM_LINES) { if (nv < 2) return 0; }
    else if (nv < 3) return 0;
    if (!native_draws_ensure((int) s_native_count + 1)) return 0;
    if (!turok_native_light_room()) return 0;
    if (s_dynn + nv > s_dyncap) {
        int nc = (s_dynn + nv) * 2;
        TGfxVtxDyn *nd = (TGfxVtxDyn *) realloc(s_dynpool, (size_t) nc * sizeof(*nd));
        if (nd == NULL) return 0;
        s_dynpool = nd; s_dyncap = nc;
    }
    memcpy(&s_dynpool[s_dynn], v, (size_t) nv * sizeof(TGfxVtxDyn));
    s_native_draws[s_native_count].mesh = TGFX_NULL;
    s_native_draws[s_native_count].mat  = *mat;
    s_native_draws[s_native_count].dyn_off = s_dynn;
    s_native_draws[s_native_count].ndyn = nv;
    s_native_draws[s_native_count].prim = prim;
    s_native_draws[s_native_count].kind = TGFX_STAGE_DRAW;
    HWI_ZONE_BEGIN(capture);
    turok_native_capture_state(&s_native_draws[s_native_count], st);
    turok_native_mtx_get_mp(s_native_draws[s_native_count].mp);
    HWI_ZONE_END(capture);
    s_dynn += nv;
    idx = ++s_native_count;     /* 1-based so 0 can mean "no draw" */
    return idx;
}

uint32_t tgfx_native_stage_dyn_state(const TGfxVtxDyn *v, int nv, const TGfxMaterial *mat,
                                     int prim, const TGfxDrawState *st)
{
    return turok_native_stage_dyn_impl(v, nv, mat, prim, st);
}

/* S4 — the mid-frame depth reset, as a staged OP. `CEngineApp__ClearZBuffer` records the rect
 * (`tgfx_clear_depth_rect`) and calls this at the point in the DL where the fill rect used to be;
 * the replay at that marker runs `tgfx_clear_depth_apply()`, i.e. AFTER the world's native draws
 * (already submitted) and BEFORE the weapon's (staged after this index) — exactly the position the
 * interpreter gives the fill. Returns idx+1 for the caller's TGFX_NATIVE_TAG, 0 on failure. */
uint32_t tgfx_native_stage_depth_clear(void)
{
    TGfxNativeDraw *d;
    if (!native_draws_ensure((int) s_native_count + 1)) return 0;
    if (!turok_native_light_room()) return 0;   /* the zeroed record names pool entry 0 */
    d = &s_native_draws[s_native_count];
    memset(d, 0, sizeof *d);
    d->mesh = TGFX_NULL;
    d->dyn_off = -1;
    d->kind = TGFX_STAGE_DEPTH_CLEAR;
    return ++s_native_count;   /* 1-based, same contract as the draw entry points */
}

/* ★★ S13 — the fullscreen tint. `CEngineApp__RenderTint` emits
 * `gDPScisFillRectangle(0,0,SCREEN_WD,SCREEN_HT)` under G_CC_PRIMITIVE + G_RM_CLD_SURF
 * (tengine.c:2007): one whole-viewport fill of the PRIM colour, SRC_ALPHA/1-SRC_ALPHA, depth off.
 * The native equivalent is a single NDC quad spanning the WHOLE viewport — deliberately NOT the
 * 4:3 pillarbox that `tgfx_hud_ndc` would give a 2-D draw, because the interpreter BROADENS a
 * full-screen fill to the whole widescreen output (gfx_pc.cpp gfx_dp_fill_rectangle), so the
 * reference tint covers the letterbox/pillarbox area too and the two arms must agree there.
 * STAGED, not immediate: the tint is emitted from the DL BUILD phase, mid-frame, so it must replay
 * at its marker — calling a draw now would paint it under the world it is supposed to fade. */
uint32_t tgfx_native_stage_tint_state(const uint8_t rgba[4], const TGfxDrawState *st)
{
    TGfxVtxDyn   v[4];
    TGfxMaterial mat;
    int          i;
    if (rgba == NULL) return 0;
    /* ul, ll, ur, lr — the TRIANGLE_STRIP order tgfx_draw_dyn_mvp's QUADS_NDC branch expects. */
    for (i = 0; i < 4; i++) {
        v[i].x = (i == 0 || i == 1) ? -1.0f : 1.0f;
        v[i].y = (i == 0 || i == 2) ? -1.0f : 1.0f;
        v[i].z = 0.0f;
        v[i].u = 0.0f; v[i].v = 0.0f;
        v[i].rgba[0] = v[i].rgba[1] = v[i].rgba[2] = v[i].rgba[3] = 255;
    }
    memset(&mat, 0, sizeof mat);
    mat.key.combine = (uint16_t) TGFX_CC_PRIMITIVE;    /* G_CC_PRIMITIVE: rgb AND alpha = PRIM   */
    mat.key.render  = (uint16_t) TGFX_RM_PASS_CLD_SURF_2D;  /* blend on, depth off (the 2-D pair) */
    mat.key.flags   = 0u;                              /* no texture, no clamp, no texgen       */
    mat.tex         = TGFX_NULL;
    mat.tex1        = TGFX_NULL;
    memcpy(mat.prim, rgba, 4);
    mat.env[0] = mat.env[1] = mat.env[2] = mat.env[3] = 255;
    mat.prim_lod    = 0;
    mat.tex_scale_s = 1.0f; mat.tex_scale_t = 1.0f;
    /* MUST be initialised even though QUADS_NDC never quantises: upload_uv_uniforms() reads
     * tex_q_* unconditionally for the bound material (see the same note in on16_stage_uv). */
    mat.tex_q_s     = 0.0f; mat.tex_q_t     = 0.0f;
    return tgfx_native_stage_dyn_state(v, 4, &mat, TGFX_PRIM_QUADS_NDC, st);
}

/* Diagnostic: TUROK_NATIVE_RANGE=a,b draws ONLY staged records [a,b) so a bad draw can be
 * bisected out of a frame with plain captures (no rebuild per probe). */
static int s_rng0 = -1, s_rng1 = 1 << 30;
static void rng_parse(void)
{
    static int done = 0;
    const char *v;
    if (done) return; done = 1;
    v = turokEnv(TENV_NATIVE_RANGE);
    if (v && *v) { int a = 0, b = 0; if (sscanf(v, "%d,%d", &a, &b) == 2) { s_rng0 = a; s_rng1 = b; } }
}

/* Finale (DL=0): replay every staged draw in stage order — the staged list IS the
 * native ordered command stream, so no display list and no marker walk are needed.
 * Each record carries the lights captured at its own stage time.
 * The game submits several gfx tasks per frame, so replay only the draws staged
 * since the last task (a watermark), exactly as markers replayed once each. */
void tgfx_native_replay_all(void)
{
    uint32_t i, n = s_native_count;
    for (i = s_replay_watermark + 1; i <= n; i++) {
        /* No publish_lights() here: each record carries the lights published at
         * its own stage time, and replay applies them (see the DL=0 block in
         * tgfx_native_replay). Publishing here would recompute coefficients
         * from the final modelview stack for every draw. */
        tgfx_native_replay(i, NULL);
    }
    s_replay_watermark = n;
}

void tgfx_native_replay(uint32_t idx, const float *mp_unused)
{
    /* ★ THE STATE THIS DRAW IS DRAWN WITH IS THE ONE CAPTURED AT STAGE TIME (the record's note),
     * not the interpreter's live values: the native modelview stack is a BUILD-time structure and
     * by replay time its top is not this draw's modelview. The `mp` argument is kept only so the
     * call site (and the =1 reference arm) is unchanged. */
    const float *mp = mp_unused;
    if (idx >= 1 && idx <= s_native_count) {
        /* DL=0: the record's mp was captured at STAGE time from the build-fed stack. */
        mp = s_native_draws[idx - 1].mp;
    }
    if (idx == 0 || idx > s_native_count) return;
#if defined(PLATFORM_3DS)
    if (s_native_draws[idx - 1].kind == TGFX_STAGE_DRAW && s_native_draws[idx - 1].mesh != TGFX_NULL
        && turok_native_stereo_x_culled(&s_native_draws[idx - 1]))
        s_native_draws[idx - 1].kind = TGFX_STAGE_CULLED;
#endif
    /* A culled record is skipped unless it ends the batch (see the section cull's note). */
    if (s_native_draws[idx - 1].kind == TGFX_STAGE_CULLED && idx != s_native_count) return;
    rng_parse();
    if ((int)(idx - 1) < s_rng0 || (int)(idx - 1) >= s_rng1) return;
    /* ★ P0.2 RENDER STUB, NATIVE PATH. The three Fast3D-backend stub sites do not
     * cover this path (cycle F: stub on/off gave identical gfx — a null experiment).
     * Suppress ALL GPU-side work here — state apply, texture bind/upload, VBO fill,
     * C3D draws — while staging, state records and the game sim keep running. */
    { extern int g_cfg_renderstub; if (g_cfg_renderstub) return; }
    /* ★ THE LIGHT STATE COMES FROM THE RECORD, and the record's copy was published at STAGE time by
     * `turok_native_publish_lights()` — the RSP's timing, and the only timing that agrees with the
     * interpreter (the coefficients are a CACHE, keyed to the modelview at the last invalidation, so
     * a per-draw recomputation here would NOT agree with it). The publish no longer writes the
     * backend itself (perf item 2A): this is the ONE place a staged draw's lights reach the backend,
     * and the culled record that ends a batch deliberately sends none. */
    /* DL=0: no walk publishes at the marker, so the draw is drawn with the state captured
     * into its record at stage time (game sites fed the native copies in stream order). */
    if (idx >= 1 && idx <= s_native_count) {
        const TGfxNativeDraw *rd = &s_native_draws[idx - 1];
        tgfx_set_fog(rd->st_fog, rd->st_fmul, rd->st_foff);
        tgfx_set_geom_fog(rd->st_gf);
        tgfx_set_draw_fog(rd->st_df);
        tgfx_set_cycle_2cyc(rd->st_cy2);
        tgfx_set_depth_state(rd->st_dt, rd->st_du, rd->st_dc, rd->st_dsp, (TGfxZMode)rd->st_zm);
        tgfx_native_set_aspect(rd->st_ao, rd->st_asc, rd->st_arat, rd->st_afb);
        /* The last record of a batch, culled: its state outlives the batch; it has no lights. */
        if (rd->kind == TGFX_STAGE_CULLED) return;
        {   /* the light block lives in the side pool, named by the record (perf item 2B) */
            const TGfxLightSet *L = turok_native_record_lights(rd);
            tgfx_native_set_lights(L->lit_n, &L->lit_coeff[0][0], &L->lit_col[0][0]);
            tgfx_native_set_lookat(L->la_en, L->la_en ? L->la_coeff : NULL);
        }
    }
    /* ★ THE NATIVE SIDE OF THE STATE ORACLE: what the native draw is drawn WITH. The
     * reference arm (interpreter at the marker + tools/state_trace_diff.py) was retired
     * with the GBI removal; the emitter stays as a per-draw trace instrument. */
    if (tgfx_statetrace_enabled()) {
        TGfxStateSnapshot snap;
        memset(&snap, 0, sizeof snap);
        memcpy(snap.mp,  mp, sizeof snap.mp);
        memcpy(snap.mv,  s_nmtx_stack[s_nmtx_depth], sizeof snap.mv);
        memcpy(snap.proj, s_nmtx_proj, sizeof snap.proj);
        /* ★ WHAT THE DRAW IS ACTUALLY DRAWN WITH: the BACKEND's own state — the lights it holds,
         * the fog, the combiner facts, the depth state, the aspect triple. Reporting the native
         * path's local arrays instead would compare the SOURCE with itself and prove nothing. */
        tgfx_get_published_state(&snap);
        snap.mv_depth = turok_native_mtx_depth();
        tgfx_statetrace_emit("nat", idx, &snap);
    }
    if (s_native_draws[idx - 1].kind == TGFX_STAGE_DEPTH_CLEAR) {
        /* The interpreter already `gfx_flush()`ed the queued Fast3D triangles before calling us,
         * and every earlier staged native draw has been submitted to the GPU, so the depth reset
         * lands exactly where the display list put it. */
        tgfx_clear_depth_apply();
        return;
    }
    if (s_native_draws[idx - 1].dyn_off >= 0) {
        /* Resolve the pool address HERE, at consumption: the pool may have been
         * reallocated any number of times since this record was staged. */
        const TGfxVtxDyn *dv = &s_dynpool[s_native_draws[idx - 1].dyn_off];
        HWI_ZONE_BEGIN(stage);
        tgfx_draw_dyn_mvp(dv, s_native_draws[idx - 1].ndyn,
                          &s_native_draws[idx - 1].mat, mp, s_native_draws[idx - 1].prim);
        HWI_ZONE_END(stage);
        return;
    }
    HWI_ZONE_BEGIN(stage);
    tgfx_draw_mesh_mvp(s_native_draws[idx - 1].mesh, &s_native_draws[idx - 1].mat, mp);
    HWI_ZONE_END(stage);
}
