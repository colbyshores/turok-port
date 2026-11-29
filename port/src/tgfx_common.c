/*
 * tgfx_common.c — platform-agnostic part of the GBI-free HAL (port/include/turok_gfx.h).
 *
 * Owns the runtime migration switch `g_turok_native` (the SEPARATE-file-so-both-backends-
 * agree trick: the mask must have exactly one definition reachable from both tgfx_gl.c and
 * tgfx_c3d.c, neither of which is compiled on the other platform). Also the one-time
 * parser for the TUROK_NATIVE lever, mirroring ../gdx-3ds `gdx3ds_native_cfg.h`'s
 * per-feature-lever idea (spec §2).
 *
 * Grammar accepted by TUROK_NATIVE (all optional whitespace):
 *   all | none | 0x<hex> | <dec> | s1,s2,s10 | s1|s2 | 3,7
 * Anything unparseable leaves the mask unchanged (fail-safe: stay on Fast3D).
 */
#include "turok_gfx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint32_t g_turok_native = 0u;      /* 0 = Fast3D handles everything (Phase 0 default) */

static int s_init_done = 0;

static int tgfx_nearclip_selftest(void);   /* PD-revision 3 (defined below) */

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

void tgfx_native_set(uint32_t mask)
{
    if (mask == g_turok_native) return;
    g_turok_native = mask;
    fprintf(stderr, "[tgfx] native mask = 0x%08x\n", (unsigned)mask);
}

void tgfx_native_init(void)
{
    const char *e;
    uint32_t mask;

    if (s_init_done) return;
    s_init_done = 1;

    /* PD-revision 3: the near-clip self-test. Runs before anything else so a broken clipper is
     * caught without a GPU, a capture or a device ("every probe falsifiable"). */
    if (getenv("TUROK_NATIVE_CLIPTEST"))
        tgfx_nearclip_selftest();

    e = getenv("TUROK_NATIVE");
    if (e == NULL || e[0] == '\0') return;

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
 * (lib/ultralib/src/gu/perspective.c: m[2][3] = -1 => w = -z_view, near at z = +w). The GL/PICA
 * clip volume is -w <= z <= w, i.e. LARGER than the N64's near..far range, so the only vertices
 * that actually break are the ones with w <= 0 (behind the eye), where PICA's clip is ill-defined.
 * The interpreter's guard-band form (z + w*(1+1e-4) >= 0) is that eye-plane test expressed in
 * clip z/w and is what the shipped 3DS path uses; copying the PREDICATE (not just the idea) is
 * what makes a native cut land on the same edge as the interpreter's.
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

/* ============================ native draw transport (S2) ============================
 * Platform-agnostic staging for the marker/replay draw (see turok_gfx.h). A TGfxMaterial is
 * copied by value so the record is self-contained; tgfx_native_replay() just consults it and
 * calls the backend. Kept in the shared TU so both backends (and the interpreter, which calls
 * the replay) agree on the one list. */
typedef struct { TGfxMesh mesh; TGfxMaterial mat; } TGfxNativeDraw;

#define TGFX_NATIVE_MAX_DRAWS 65534   /* index+1 must fit the 16-bit tag payload */
static TGfxNativeDraw s_native_draws[TGFX_NATIVE_MAX_DRAWS];
static uint32_t       s_native_count;

/* Rewind the staging list AFTER the frame has been submitted/replayed — NOT at start-of-frame.
 * PD failure-catalogue #7 / pdgfx.h:630-638: the game stages the list BEFORE the interpreter
 * runs, and on the C3D stereo path the interpreter replays every staged draw once per eye
 * inside end_frame. Rewinding at start-of-frame would drop slots the second eye (or the GPU
 * work behind a SYNCDRAW fence) still references. Callers invoke this from turokGfxEndFrame
 * immediately after gfx_end_frame(). */
void tgfx_native_end_frame(void)
{
    if (s_nearlog > 0 && s_nearcount.total) {
        static int s_frames = 0;
        if ((s_frames++ % 30) == 0)
            fprintf(stderr, "[nearlog] frame %d: draws=%u in=%u straddle=%u behind=%u\n",
                s_frames, s_nearcount.total, s_nearcount.in, s_nearcount.straddle, s_nearcount.behind);
        s_nearcount.in = s_nearcount.straddle = s_nearcount.behind = s_nearcount.total = 0;
    }
    s_native_count = 0;
}

uint32_t tgfx_native_stage(TGfxMesh m, const TGfxMaterial *mat)
{
    if (m == TGFX_NULL || mat == NULL) return 0;
    if (s_native_count >= TGFX_NATIVE_MAX_DRAWS) return 0;
    s_native_draws[s_native_count].mesh = m;
    s_native_draws[s_native_count].mat  = *mat;
    return ++s_native_count;   /* 1-based so 0 can mean "no draw" */
}

void tgfx_native_replay(uint32_t idx, const float *mp)
{
    if (idx == 0 || idx > s_native_count) return;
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
    tgfx_draw_mesh_mvp(s_native_draws[idx - 1].mesh, &s_native_draws[idx - 1].mat, mp);
}
