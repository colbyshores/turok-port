/* turok_statetrace.c — the per-draw GPU state trace.
 *
 * See port/include/turok_statetrace.h for WHY. This is the writer: one line per draw, a FIXED
 * field order, machine-diffable.
 *
 * ★ The format is a single line of `key=value` pairs, because the diff tool must compare a
 * REFERENCE line (the interpreter's live state) against a NATIVE line (the native path's own
 * published state) FIELD BY FIELD — a line-oriented format with stable keys makes that a
 * dictionary comparison, and a wrong field names itself.
 *
 * Floats are printed with %.7g: enough to catch a one-frame or one-ULP divergence (the modelview
 * staleness this trace was built to find differs in the THIRD decimal), without the noise of
 * full binary precision.
 */
#include "turok_statetrace.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static FILE *s_trace = NULL;
static char  s_path[512];
static unsigned long s_lines = 0;
static unsigned long s_frame = 0;
static unsigned long s_max_lines = 0;   /* 0 = unlimited */
static int   s_enabled = -1;            /* -1 = not yet probed */

static void turok_statetrace_probe(void)
{
    const char *p;
    if (s_enabled >= 0) return;
    s_enabled = 0;
    p = getenv("TUROK_STATETRACE");
    if (!p || !p[0]) return;
    /* TUROK_STATETRACE_MAXLINES caps the trace (a whole scene is thousands of draws). */
    {
        const char *m = getenv("TUROK_STATETRACE_MAXLINES");
        if (m && *m) s_max_lines = strtoul(m, NULL, 10);
    }
    snprintf(s_path, sizeof s_path, "%s", p);
    s_trace = fopen(s_path, "w");
    if (!s_trace) {
        fprintf(stderr, "[statetrace] cannot open '%s' for writing\n", s_path);
        s_enabled = 0;
        return;
    }
    s_enabled = 1;
    fprintf(stderr, "[statetrace] writing %s\n", s_path);
}

int tgfx_statetrace_enabled(void)
{
    turok_statetrace_probe();
    return s_enabled;
}

void tgfx_statetrace_open(const char *path)
{
    turok_statetrace_probe();
    if (s_trace) { fclose(s_trace); s_trace = NULL; }
    if (!path || !path[0]) return;
    snprintf(s_path, sizeof s_path, "%s", path);
    s_trace = fopen(s_path, "w");
    s_enabled = s_trace ? 1 : 0;
    if (!s_trace) fprintf(stderr, "[statetrace] cannot open '%s' for writing\n", s_path);
}

void tgfx_statetrace_frame_advance(void)
{
    s_frame++;
}

unsigned long tgfx_statetrace_frame(void)
{
    return s_frame;
}

void tgfx_statetrace_close(void)
{
    if (s_trace) {
        fclose(s_trace);
        s_trace = NULL;
    }
}

static void put_floats(FILE *f, const char *name, const float *v, int n)
{
    int i;
    fprintf(f, " %s=", name);
    for (i = 0; i < n; i++) fprintf(f, "%s%.7g", i ? "," : "", (double)v[i]);
}

void tgfx_statetrace_emit(const char *src, uint32_t draw_id, const TGfxStateSnapshot *s)
{
    FILE *f;
    int i, n;
    turok_statetrace_probe();
    f = s_trace;
    if (!f || !s) return;
    if (s_max_lines && s_lines >= s_max_lines) return;
    s_lines++;

    fprintf(f, "frame=%lu draw=%u src=%s", s_frame, (unsigned)draw_id, src ? src : "?");
    fprintf(f, " mvd=%d", s->mv_depth);
    put_floats(f, "mp",  s->mp, 16);
    put_floats(f, "mv",  s->mv, 16);
    put_floats(f, "prj", s->proj, 16);
    fprintf(f, " ln=%d", s->lights_n);
    n = s->lights_n; if (n < 0) n = 0; if (n > TGFX_TRACE_MAX_LIGHTS) n = TGFX_TRACE_MAX_LIGHTS;
    for (i = 0; i < n; i++) {
        fprintf(f, " lc%d=%.7g,%.7g,%.7g", i,
                (double)s->lights_coeff[i][0], (double)s->lights_coeff[i][1], (double)s->lights_coeff[i][2]);
        fprintf(f, " lk%d=%u,%u,%u", i,
                (unsigned)s->lights_col[i][0], (unsigned)s->lights_col[i][1], (unsigned)s->lights_col[i][2]);
    }
    fprintf(f, " la=%d", s->lookat_enabled);
    put_floats(f, " lax", s->lookat[0], 3);
    put_floats(f, " lay", s->lookat[1], 3);
    fprintf(f, " fog=%u,%u,%u,%u fmul=%d foff=%d",
            (unsigned)s->fog_rgba[0], (unsigned)s->fog_rgba[1],
            (unsigned)s->fog_rgba[2], (unsigned)s->fog_rgba[3],
            s->fog_mul, s->fog_offset);
    fprintf(f, " gf=%d df=%d cy2=%d", s->geom_fog, s->draw_fog, s->cycle_2cyc);
    fprintf(f, " dt=%d du=%d dc=%d ds=%d zm=%d",
            s->depth_test, s->depth_update, s->depth_compare, s->depth_special, s->zmode);
    fprintf(f, " ao=%.7g asc=%.7g arat=%.7g afb=%d",
            (double)s->aspect_ofs, (double)s->aspect_scale,
            (double)s->aspect_ratio, s->aspect_fb_active);
    fprintf(f, "\n");
    fflush(f);
}
