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
    tgfx_draw_mesh_mvp(s_native_draws[idx - 1].mesh, &s_native_draws[idx - 1].mat, mp);
}
