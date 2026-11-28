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
