/*
 * tgfx_common.c — platform-agnostic part of the GBI-free HAL (port/include/turok_gfx.h).
 *
 * Owns the runtime migration switch `g_turok_native` (the SEPARATE-file-so-both-backends-
 * agree trick: the mask must have exactly one definition reachable from both tgfx_gl.c and
 * tgfx_c3d.c, neither of which is compiled on the other platform). Also the one-time
 * parser for the TUROK_NATIVE lever, mirroring ../gdx-3ds `gdx3ds_native_cfg.h`'s
 * per-feature-lever idea (spec §2).
 *
 * Grammar accepted by the mask lever (all optional whitespace):
 *   all | none | 0x<hex> | <dec> | s1,s2,s10 | s1|s2 | 3,7
 * Anything unparseable leaves the mask unchanged (fail-safe: stay on Fast3D).
 *
 * Two transports, ONE parser (mask_parse, below): the `TUROK_NATIVE` env var (host — the A/B driver
 * sets it per arm) and the `native <mask>` turok.cfg key (device — the 3DS has no environment
 * variables, so a getenv-only lever made the entire native path unreachable on hardware; that was
 * the real 3DS-0 blocker, not the marker seam, which compiles for both targets because PLATFORM_PORT
 * is defined for both — the gate is the backend capability query `tgfx_native_draw_supported()`).
 */
#include "turok_gfx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* ★ NOTE: <math.h> is deliberately NOT included. The game tree force-includes its own math
 * declarations and several TUs in this port have been bitten by an IMPLICITLY DECLARED float fn
 * (a bare `fabsf`/`fmodf` becomes `int f()` => garbage return, see CLAUDE.md's fmodf lesson).
 * The self-tests below therefore use explicit comparisons, never a libm call. */

/* ★ P5 build-flag coupling (iter 323). `TUROK_GBI_DL` (port/include/turok_port.h:34) is the
 * compile-time P5 gate: at `=0` the game's GBI emits AND Fast3D's rasteriser compile out, so the
 * native transport is the ONLY renderer that build can execute. The mask must therefore START at
 * ALL there — otherwise a shipped native-only build draws nothing — while `=1` (the dev/A-B build,
 * and the reference arm's requirement) keeps 0 "Fast3D handles everything". Gated on the build flag
 * so the `=1` arm is byte-identical: this is a build-time default, not a runtime policy. */
#if TUROK_GBI_DL
uint32_t g_turok_native = 0u;                  /* 0 = Fast3D handles everything (Phase 0 default) */
#else
uint32_t g_turok_native = TGFX_SEAM_ALL;       /* native-only build: every seam must be native    */
#endif

static int s_init_done = 0;
static int s_announced = 0;                    /* the live mask has been published at least once */

static int tgfx_nearclip_selftest(void);   /* PD-revision 3 (defined below) */
int tgfx_frameclear_selftest(void);        /* S4 frame-clear bands (defined below) */

static int seam_from_token(const char *p, int len)
{
    /* "s<N>" (1-based) or a bare decimal bit index. Returns a bit mask, or 0 if unknown. */
    int n = 0, i = 0;
    if (len <= 0) return 0;
    if (p[0] == 's' || p[0] == 'S') { i = 1; }
    if (i >= len) return 0;
    for (; i < len; i++) {
        if (p[i] < '0' || p[i] > '9') return 0;
        n = n * 10 + (p[i] - '0');
    }
    if (n == 0) return 0;
    if (n > 31) return TGFX_SEAM_ALL;
    return (uint32_t)1u << (n - 1);
}

/* Publishes the LIVE mask on both legs (stderr on the host, boot.log on the device). Split out of
 * `tgfx_native_set` so the BUILD-default case can publish too: a native-only build starts at
 * ALL and nothing calls set(), and a silent log must not be the evidence for "the arm is live"
 * (iter 323's finding, owed instrument — landed iter 324). */
void tgfx_native_announce(void)
{
    s_announced = 1;
    fprintf(stderr, "[tgfx] native mask = 0x%08x\n", (unsigned)g_turok_native);
#ifdef PLATFORM_3DS
    /* ★ The 3DS has no env vars and no useful `stderr` (no console on hardware, and a shipped build
     * does not init one), so the mask announcement must ride the boot.log channel or "did the lever
     * arm on the device?" stays an assumption. Through plat3dsBootLog, so it obeys the same `debug 1`
     * gate as every other device trace (a play build stays silent). */
    {   extern void plat3dsBootLog(const char *);
        extern int  tgfx_native_draw_supported(void);
        extern int  tgfx_native_seam_supported(uint32_t seam);
        extern int  g_cfg_nativemip;   /* 3DS-6: the mip-chain knob (config.c, turok.cfg `nativemip`) */
        /* ★ 3DS-3e — report the PATH capability word, not just the world bit. `path_supported` has
         * bit i set iff this backend owns the transport for seam S(i+1), so a device log line says
         * exactly which seams an arm can legally carry: on Citro3D 0x67 (S1|S2|S3|S5|S7) means the world,
         * shadows and node transforms are native and the sky/HUD/particles/map are not. Without this
         * number a `native all` arm on the device looks like four silent regressions. */
        unsigned sup = 0;
        int i;
        char b[144];
        for (i = 0; i < 14; i++)
            if (tgfx_native_seam_supported(1u << i)) sup |= 1u << i;
        snprintf(b, sizeof b,
                 "[tgfx] native mask = 0x%08x draw_supported=%d path_supported=0x%08x nativemip=%d",
                 (unsigned)g_turok_native, tgfx_native_draw_supported(), sup,
                 (int) g_cfg_nativemip);
        plat3dsBootLog(b);
    }
#endif
}

void tgfx_native_set(uint32_t mask)
{
    if (mask == g_turok_native) return;
    g_turok_native = mask;
    tgfx_native_announce();
}

/* One parser for both transports: the TUROK_NATIVE env var (host) and the `native` turok.cfg key
 * (device — there are no env vars on the 3DS, CLAUDE.md §10). Kept as one function so the grammar
 * cannot drift between the two legs. */
static void mask_parse(const char *e)
{
    uint32_t mask;

    if (strcmp(e, "all") == 0) { tgfx_native_set(TGFX_SEAM_ALL); return; }
    if (strcmp(e, "none") == 0 || strcmp(e, "0") == 0) { tgfx_native_set(0); return; }

    /* Whole string as one number? */
    {
        char *end = NULL;
        unsigned long v = strtoul(e, &end, 0);
        if (end && *end == '\0') { tgfx_native_set((uint32_t)v); return; }
    }

    /* Otherwise: comma / pipe / space separated seam tokens ("s1,s2,s10"). */
    mask = 0;
    {
        const char *p = e;
        while (*p) {
            const char *q;
            while (*p == ',' || *p == '|' || *p == ' ' || *p == '\t') p++;
            q = p;
            while (*q && *q != ',' && *q != '|' && *q != ' ' && *q != '\t') q++;
            if (q > p) mask |= (uint32_t)seam_from_token(p, (int)(q - p));
            p = q;
        }
    }
    tgfx_native_set(mask);
}

void tgfx_native_init(void)
{
    const char *e;

    if (s_init_done) return;
    s_init_done = 1;

    /* PD-revision 3: the near-clip self-test. Runs before anything else so a broken clipper is
     * caught without a GPU, a capture or a device ("every probe falsifiable"). */
    if (getenv("TUROK_NATIVE_CLIPTEST"))
        tgfx_nearclip_selftest();
    /* S4: the frame-clear band decomposition, same rule. */
    if (getenv("TUROK_NATIVE_FRAMETEST"))
        tgfx_frameclear_selftest();

    /* Env var wins (the host A/B driver sets it per arm); otherwise the turok.cfg key, which is the
     * ONLY transport on a device. Precedence matters: tools/golden_ab.sh swaps arms by setting the env
     * var on one launch and not the other, so a cfg key must never override an explicit env arm. */
    e = getenv("TUROK_NATIVE");
    if (e != NULL && e[0] != '\0') { mask_parse(e); goto out; }

    {   extern const char *turokCfgNativeMask(void);
        e = turokCfgNativeMask();
        if (e != NULL && e[0] != '\0' && strcmp(e, "0") != 0) mask_parse(e);
    }

out:
#if !TUROK_GBI_DL
    /* A native-only build's mask is a BUILD default: nobody called set(), so without this the
     * device log carries no mask line at all and "the arm ran and drew nothing" and "the arm did
     * not run" stay the same observation. Announced once, and only when no lever already spoke. */
    if (!s_announced) {
        extern void plat3dsBootLog(const char *);
        char b[96];
        fprintf(stderr, "[tgfx] native-only build (TUROK_GBI_DL=0): mask defaults to ALL\n");
#ifdef PLATFORM_3DS
        snprintf(b, sizeof b, "[tgfx] native-only build (TUROK_GBI_DL=0): mask defaults to 0x%08x",
                 (unsigned)g_turok_native);
        plat3dsBootLog(b);
#endif
        (void)b;
        tgfx_native_announce();
    }
#endif
}

int tgfx_native_seam(uint32_t seam)
{
    return (g_turok_native & seam) != 0u;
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

/* ---- self-test (TUROK_NATIVE_CLIPTEST=1): falsifiable, no GPU needed ----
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

/* ---- straddle census (TUROK_NATIVE_NEARLOG=1) ----
 * Answers the question the C3D design turns on, on real data: how often does a whole SECTION
 * mesh straddle the eye plane? (PD measured 33 of 64 rooms in one Villa sweep —
 * 44_kill_the_gbi_log.md §44.97 — and those were the rooms that lost geometry. If Turok's world
 * sections essentially never straddle, a per-mesh `near_state` fast path is enough and no CPU
 * clip pass is needed; if they do, the C3D draw must clip or fall back to Fast3D per mesh.)
 * AABB-based, so it OVER-estimates: a draw counted here may have no straddling triangle. */
static struct { unsigned in, straddle, behind, total; } s_nearcount;
static int s_nearlog = -1;

/* ============================ PD-revision 4: resource ownership ============================
 * The ledger behind turok_gfx.h's owner API: every mesh/texture create records (owner, kind,
 * handle) while an owner is current; evicting that owner's cart-cache entry moves its records to
 * a pending list that tgfx_owner_flush() drains at END of frame. See the header comment for why
 * frees are deferred and why the handles are refcounted (the backends own the refcounts). */
typedef struct { const void *owner; uint32_t handle; uint16_t kind; } TGfxOwnerRef;

static TGfxOwnerRef *s_ownrefs;  static int s_nown, s_capown;
static TGfxOwnerRef *s_pending;  static int s_npending, s_cappending;
static const void   *s_cur_owner;
static int           s_reslog = -1;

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
    for (i = 0; i < s_nown; i++)
        if (s_ownrefs[i].owner == s_cur_owner &&
            s_ownrefs[i].handle == handle &&
            s_ownrefs[i].kind == (uint16_t) kind)
            return 0;
    /* On a ledger allocation failure report 1 (leak) rather than 0 (an unbalanced decrement
     * that could destroy an object another owner still references). */
    sref_push(s_cur_owner, handle, kind);
    return 1;
}

void tgfx_owner_release(const void *owner)
{
    int i, kept = 0, n = 0;
    static int s_calls = 0;
    s_calls++;
    if (s_reslog < 0) s_reslog = getenv("TUROK_NATIVE_RESLOG") ? 1 : 0;
    if (owner == NULL || s_nown == 0) {
        if (s_reslog > 0 && (s_calls < 8 || (s_calls % 64) == 0))
            fprintf(stderr, "[reslog] release #%d owner=%p ledger=%d (nothing to drop)\n",
                    s_calls, owner, s_nown);
        return;
    }
    for (i = 0; i < s_nown; i++) {
        if (s_ownrefs[i].owner == owner) {
            own_push(owner, s_ownrefs[i].handle, s_ownrefs[i].kind);
            n++;
        } else {
            s_ownrefs[kept++] = s_ownrefs[i];
        }
    }
    s_nown = kept;
    if (s_reslog < 0) s_reslog = getenv("TUROK_NATIVE_RESLOG") ? 1 : 0;
    if (s_reslog > 0)
        fprintf(stderr, "[reslog] release #%d owner %p dropped: %d native resource(s) -> pending %d (ledger %d)\n",
                s_calls, owner, n, s_npending, s_nown);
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
    if (s_reslog < 0) s_reslog = getenv("TUROK_NATIVE_RESLOG") ? 1 : 0;
    if (s_reslog > 0) {
        int ml = 0, tl = 0;
        tgfx_resource_stats(&ml, &tl);
        fprintf(stderr, "[reslog] flushed %d handle(s); live meshes=%d textures=%d\n",
                s_npending, ml, tl);
    }
    s_npending = 0;
}

/* ---- PD-revision 4 self-test (TUROK_NATIVE_OWNERTEST=1) ----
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

    fprintf(stderr, "[ownertest] 5 checks, %d failure(s) -> %s\n", own_fail, own_fail ? "FAIL" : "PASS");
    return own_fail;
}

/* ============================ native draw transport (S2) ============================
 * Platform-agnostic staging for the marker/replay draw (see turok_gfx.h). A TGfxMaterial is
 * copied by value so the record is self-contained; tgfx_native_replay() just consults it and
 * calls the backend. Kept in the shared TU so both backends (and the interpreter, which calls
 * the replay) agree on the one list. */
typedef struct {
    TGfxMesh mesh;      /* static section mesh (S1/S2), or TGFX_NULL for a dynamic draw (S6/S8) */
    TGfxMaterial mat;
    const TGfxVtxDyn *dyn;   /* per-frame pool copy; NULL = use `mesh` */
    int ndyn, prim;
    uint8_t kind;       /* TGFX_STAGE_DRAW, or TGFX_STAGE_DEPTH_CLEAR (S4 mid-frame z reset) */
} TGfxNativeDraw;

/* The staging list is not only draws: the mid-frame depth reset (`CEngineApp__ClearZBuffer`) has
 * to happen at its own position in the stream, so it rides the same marker/replay transport as
 * one more staged OP rather than a second mechanism (vault
 * 30-architecture/patterns/the-command-stream-is-the-ordering-authority.md — the DL position IS the
 * ordering, so anything that must happen "between the world and the weapon" must be a stream
 * entry, not a call from the build phase). */
#define TGFX_STAGE_DRAW        0
#define TGFX_STAGE_DEPTH_CLEAR 1

#define TGFX_NATIVE_MAX_DRAWS 65534   /* index+1 must fit the 16-bit tag payload */
static TGfxNativeDraw s_native_draws[TGFX_NATIVE_MAX_DRAWS];
static uint32_t       s_native_count;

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
/* TUROK_GBI_DL is the P5 build flag (port/include/turok_port.h), force-included into the GAME TUs.
 * This file is a PORT TU and does not take that force-include, so the build systems pass the same
 * value explicitly (tools/build_port.sh, Makefile.3ds PORT_CFLAGS). The default below is the safe
 * one — "Fast3D still emits the fill rects, so it owns the clear" — so a build path that forgets the
 * flag keeps the interpreter's clear instead of silently dropping it. */
#ifndef TUROK_GBI_DL
#define TUROK_GBI_DL 1
#endif

static TGfxFrameClear s_fc;
static int            s_fc_valid = 0;
static int            s_fo_env = -1;

int tgfx_frame_owned(void)
{
    if (s_fo_env < 0) {
        const char *e = getenv("TUROK_NATIVE_FRAMEOWN");
        /* ★ DEFAULT = the compile-time DL gate, so ownership and the emit are ONE fact: a build that
         * compiled the fill rects out (TUROK_GBI_DL=0) cannot believe Fast3D still clears the frame,
         * and a build that kept them (default) keeps Fast3D as the sole clear. Stating it this way is
         * what makes the executor reachable at all — before this it was dead code in both backends
         * (docs/gbi-free/findings/p5-tengine-c-the-frame-clear-has-no-executor-and-three-emits-are-dead.md).
         * TUROK_NATIVE_FRAMEOWN still overrides, for an instrument that needs the native clear while the
         * rects are still in the DL (then BOTH run, and the rects win because they come later in the
         * stream — use it only to debug the executor itself). */
        s_fo_env = e ? (atoi(e) ? 1 : 0) : (TUROK_GBI_DL ? 0 : 1);
        if (s_fo_env)
            fprintf(stderr, "[tgfx] frame clear owned by the native path (TUROK_GBI_DL=%d%s); "
                            "the interpreter still emits the same fill rects\n",
                    TUROK_GBI_DL, e ? ", TUROK_NATIVE_FRAMEOWN override" : "");
    }
    return s_fo_env;
}

void tgfx_set_frame_clear(const TGfxFrameClear *c)
{
    if (!c) { s_fc_valid = 0; return; }
    s_fc = *c;
    s_fc_valid = 1;
    {   static int s_log = -1;
        if (s_log < 0) s_log = getenv("TUROK_NATIVE_FRAMELOG") ? 1 : 0;
        if (s_log) {
            static unsigned s_f = 0;
            if ((s_f++ % 30) == 0)
                fprintf(stderr, "[frameclear] f=%u fill=%04x depth=%d band=%d..%d owned=%d\n",
                        s_f, (unsigned)c->fill5551, c->depth, c->lb_top, c->lb_bottom,
                        tgfx_frame_owned());
        }
    }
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
 * TUROK_NATIVE_FRAMETEST=1 */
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

/* ★ Seam-correspondence instrument (TUROK_NATIVE_INDEXLOG=1). The S2 marker protocol is only
 * sound while the stage-list index carried by a tag and the position the record was staged at
 * stay in lock-step: every replay must arrive in strict 1..N order, exactly once. A violation
 * means one call site staged a record the interpreter never reaches, or reached one twice —
 * exactly the class that made S7 replay a SECTION's record where the shadow's tag sat
 * (findings/s7-shadow-seam-breaks-under-native-world.md). Reports the first violation per
 * frame together with the mesh handles on both sides of it.
 * (vault: 30-architecture/patterns/gbi-interpreter-native-gpu-migration-seams.md — Seam 1.) */
static uint32_t s_rep_count;      /* replays observed this frame (cleared in end_frame)      */
static uint32_t s_rep_bad_idx;    /* first out-of-order/invalid idx this frame (0 = none)     */
static uint32_t s_rep_bad_exp;    /* the position that got the wrong idx                     */
static uint32_t s_rep_bad_exp_mesh, s_rep_bad_got_mesh;
static int      s_idxlog = -1;
static unsigned s_idxlog_frame;

/* ★ Frame ordinal for the PIXEL-WATCH probe (port/src/tgfx_gl.c pixwatch_draw). This is the
 * only place in the HAL that is guaranteed to run exactly once per replayed frame, so it is
 * where the frame number comes from: indexlog_frame already counts replays-completed frames and
 * is monotonic from 0. A probe that wants "the draw that painted pixel p of frame N" has to be
 * able to name the frame; without it every readback in the run would have to be logged. */
unsigned tgfx_native_frame_no(void) { return s_idxlog_frame; }

void tgfx_native_end_frame(void)
{
    if (s_nearlog > 0 && s_nearcount.total) {
        static int s_frames = 0;
        if ((s_frames++ % 30) == 0)
            fprintf(stderr, "[nearlog] frame %d: draws=%u in=%u straddle=%u behind=%u\n",
                s_frames, s_nearcount.total, s_nearcount.in, s_nearcount.straddle, s_nearcount.behind);
        s_nearcount.in = s_nearcount.straddle = s_nearcount.behind = s_nearcount.total = 0;
    }
    {   static int s_bl = -1;
        if (s_bl < 0) s_bl = getenv("TUROK_NATIVE_BOXLOG") ? 1 : 0;
        if (s_bl) { static int s_f = 0; if ((s_f++ % 20) == 0)
            fprintf(stderr, "[natcount] frame %d staged=%u\n", s_f, s_native_count); }
    }
    if (s_idxlog > 0 && (s_rep_bad_idx || s_rep_count != s_native_count)) {
        fprintf(stderr, "[idxlog] f=%u staged=%u replayed=%u%s%s",
                s_idxlog_frame, s_native_count, s_rep_count,
                s_rep_bad_idx ? " first_bad=" : "",
                s_rep_bad_idx ? "" : " (count mismatch only)");
        if (s_rep_bad_idx)
            fprintf(stderr, "%u pos=%u got_mesh=%u want_mesh=%u",
                    s_rep_bad_idx, s_rep_bad_exp, s_rep_bad_got_mesh, s_rep_bad_exp_mesh);
        fprintf(stderr, "\n");
    }
    s_idxlog_frame++;
    s_rep_count = 0; s_rep_bad_idx = 0; s_rep_bad_exp = 0;
    s_rep_bad_exp_mesh = s_rep_bad_got_mesh = 0;
    s_native_count = 0;
    s_dynn = 0;                 /* the dynamic vertex pool rewinds with the staging list */
    /* S4: the recorded frame-clear intent covers exactly the frame just replayed (both eyes on
     * 3DS). Dropping it here — not at start-of-frame — is the same rule as the staging rewind
     * (PD failure-catalogue #7): the build of the NEXT frame happens before its present. */
    s_fc_valid = 0;
    /* PD-revision 4: the staged draws are gone, so handles whose owning cart block was evicted
     * during this frame's build phase can now be destroyed for real. */
    tgfx_owner_flush();

    /* PD-revision 4 leak probe: a periodic ledger/live-resource line makes "is the table
     * bounded?" a measurement instead of an assumption (absence of a drop is not zero drops). */
    if (s_reslog < 0) s_reslog = getenv("TUROK_NATIVE_RESLOG") ? 1 : 0;
    if (s_reslog > 0) {
        static unsigned s_f = 0;
        if ((s_f++ % 120) == 0) {
            int ml = 0, tl = 0;
            tgfx_resource_stats(&ml, &tl);
            fprintf(stderr, "[reslog] f=%u ledger=%d live meshes=%d textures=%d\n", s_f, s_nown, ml, tl);
        }
    }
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
        const char *v = getenv("TUROK_NATIVE_ONLYMESH");
        s_on = 0;
        if (v && *v) { snprintf(s_list, sizeof s_list, "%s", v); s_on = 1; }
    }
    if (!s_on) return 1;
    snprintf(buf, sizeof buf, "%s", s_list);
    for (p = strtok(buf, ","); p; p = strtok(NULL, ","))
        if (atoi(p) == (int) m) return 1;
    return 0;
}

uint32_t tgfx_native_stage(TGfxMesh m, const TGfxMaterial *mat)
{
    if (m == TGFX_NULL || mat == NULL) return 0;
    if (!tgfx_native_mesh_selected(m)) return 0;
    if (s_native_count >= TGFX_NATIVE_MAX_DRAWS) return 0;
    s_native_draws[s_native_count].mesh = m;
    s_native_draws[s_native_count].mat  = *mat;
    s_native_draws[s_native_count].dyn  = NULL;
    s_native_draws[s_native_count].ndyn = 0;
    s_native_draws[s_native_count].prim = TGFX_PRIM_TRIS;
    s_native_draws[s_native_count].kind = TGFX_STAGE_DRAW;
    return ++s_native_count;   /* 1-based so 0 can mean "no draw" */
}

/* S6/S8: stage a per-frame dynamic draw (sky fan today, particles/fx later). The vertices are
 * COPIED into the frame pool, so a caller may keep reusing its own scratch buffer while the
 * rest of the display list is built. Returns idx+1 like tgfx_native_stage (0 = failed). */
uint32_t tgfx_native_stage_dyn(const TGfxVtxDyn *v, int nv, const TGfxMaterial *mat, int prim)
{
    uint32_t idx;
    if (v == NULL || mat == NULL || nv < 3) return 0;
    if (s_native_count >= TGFX_NATIVE_MAX_DRAWS) return 0;
    if (s_dynn + nv > s_dyncap) {
        int nc = (s_dynn + nv) * 2;
        TGfxVtxDyn *nd = (TGfxVtxDyn *) realloc(s_dynpool, (size_t) nc * sizeof(*nd));
        if (nd == NULL) return 0;
        s_dynpool = nd; s_dyncap = nc;
    }
    memcpy(&s_dynpool[s_dynn], v, (size_t) nv * sizeof(TGfxVtxDyn));
    s_native_draws[s_native_count].mesh = TGFX_NULL;
    s_native_draws[s_native_count].mat  = *mat;
    s_native_draws[s_native_count].dyn  = &s_dynpool[s_dynn];
    s_native_draws[s_native_count].ndyn = nv;
    s_native_draws[s_native_count].prim = prim;
    s_native_draws[s_native_count].kind = TGFX_STAGE_DRAW;
    s_dynn += nv;
    idx = ++s_native_count;     /* 1-based so 0 can mean "no draw" */
    return idx;
}

/* S4 — the mid-frame depth reset, as a staged OP. `CEngineApp__ClearZBuffer` records the rect
 * (`tgfx_clear_depth_rect`) and calls this at the point in the DL where the fill rect used to be;
 * the replay at that marker runs `tgfx_clear_depth_apply()`, i.e. AFTER the world's native draws
 * (already submitted) and BEFORE the weapon's (staged after this index) — exactly the position the
 * interpreter gives the fill. Returns idx+1 for the caller's TGFX_NATIVE_TAG, 0 on failure. */
uint32_t tgfx_native_stage_depth_clear(void)
{
    TGfxNativeDraw *d;
    if (s_native_count >= TGFX_NATIVE_MAX_DRAWS) return 0;
    d = &s_native_draws[s_native_count];
    memset(d, 0, sizeof *d);
    d->mesh = TGFX_NULL;
    d->kind = TGFX_STAGE_DEPTH_CLEAR;
    return ++s_native_count;   /* 1-based, same contract as tgfx_native_stage */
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
uint32_t tgfx_native_stage_tint(const uint8_t rgba[4])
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
    return tgfx_native_stage_dyn(v, 4, &mat, TGFX_PRIM_QUADS_NDC);
}

/* TEMP diagnostic: TUROK_NATIVE_RANGE=a,b draws ONLY staged records [a,b) so a bad draw can be
 * bisected out of a frame with plain captures (no rebuild per probe). */
static int s_rng0 = -1, s_rng1 = 1 << 30;
static void rng_parse(void)
{
    static int done = 0;
    const char *v;
    if (done) return; done = 1;
    v = getenv("TUROK_NATIVE_RANGE");
    if (v && *v) { int a = 0, b = 0; if (sscanf(v, "%d,%d", &a, &b) == 2) { s_rng0 = a; s_rng1 = b; } }
}

void tgfx_native_replay(uint32_t idx, const float *mp)
{
    if (s_idxlog < 0) s_idxlog = getenv("TUROK_NATIVE_INDEXLOG") ? 1 : 0;
    if (s_idxlog) {
        s_rep_count++;
        if (s_rep_bad_idx == 0 && idx != s_rep_count) {
            s_rep_bad_idx = idx;
            s_rep_bad_exp = s_rep_count;
            s_rep_bad_exp_mesh = (s_rep_bad_exp >= 1 && s_rep_bad_exp <= s_native_count)
                                 ? s_native_draws[s_rep_bad_exp - 1].mesh : 0xffffffffu;
            s_rep_bad_got_mesh = (idx >= 1 && idx <= s_native_count)
                                 ? s_native_draws[idx - 1].mesh : 0xffffffffu;
        }
    }
    if (idx == 0 || idx > s_native_count) return;
    rng_parse();
    if ((int)(idx - 1) < s_rng0 || (int)(idx - 1) >= s_rng1) return;
    {
        static int s_dbg = -1; static int s_n = 0;
        if (s_dbg < 0) s_dbg = getenv("TUROK_NATIVE_DBG") ? 1 : 0;
        if (s_dbg && s_n++ < 8)
            fprintf(stderr, "[natdraw] idx=%u mp00=%.3f mp11=%.3f mp22=%.3f mp33=%.3f t=(%.1f,%.1f,%.1f)\n",
                idx, mp[0], mp[5], mp[10], mp[15], mp[12], mp[13], mp[14]);
    }
    /* PD-revision 3: classify this draw against the eye plane in the SAME clip space the draw will
     * submit (object AABB through the live MP). Cheap (8 corners) and conservative. */
    if (s_nearlog < 0) s_nearlog = getenv("TUROK_NATIVE_NEARLOG") ? 1 : 0;
    if (s_nearlog) {
        switch (tgfx_mesh_near_state(s_native_draws[idx - 1].mesh, mp)) {
            case TGFX_NEAR_IN:       s_nearcount.in++;       break;
            case TGFX_NEAR_STRADDLE: s_nearcount.straddle++; break;
            default:                 s_nearcount.behind++;   break;
        }
        s_nearcount.total++;
    }
    if (s_native_draws[idx - 1].kind == TGFX_STAGE_DEPTH_CLEAR) {
        /* The interpreter already `gfx_flush()`ed the queued Fast3D triangles before calling us,
         * and every earlier staged native draw has been submitted to the GPU, so the depth reset
         * lands exactly where the display list put it.
         * `TUROK_NATIVE_NODCLEAR=1` suppresses ONLY this executor — the control arm that proves the
         * clear is load-bearing (it is the P5 analogue of TUROK_NATIVE_FRAMEOWN: without it, a
         * cross-build pixel identity cannot be distinguished from "the op was never needed"). */
        static int s_suppress = -1;
        if (s_suppress < 0) {
            s_suppress = getenv("TUROK_NATIVE_NODCLEAR") ? 1 : 0;
            if (s_suppress) fprintf(stderr, "[tgfx] mid-frame depth clear SUPPRESSED (TUROK_NATIVE_NODCLEAR)\n");
        }
        if (!s_suppress) tgfx_clear_depth_apply();
        return;
    }
    if (s_native_draws[idx - 1].dyn != NULL) {
        tgfx_draw_dyn_mvp(s_native_draws[idx - 1].dyn, s_native_draws[idx - 1].ndyn,
                          &s_native_draws[idx - 1].mat, mp, s_native_draws[idx - 1].prim);
        return;
    }
    tgfx_draw_mesh_mvp(s_native_draws[idx - 1].mesh, &s_native_draws[idx - 1].mat, mp);
}
