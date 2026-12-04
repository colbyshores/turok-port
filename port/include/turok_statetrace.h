/* turok_statetrace.h — the PER-DRAW GPU state a native draw must reproduce.
 *
 * ★ WHY THIS EXISTS: the native path's state ownership is being moved off the Fast3D
 * interpreter (the interpreter's live `rsp`/`rdp` at the S2 marker). A PIXEL diff is far too
 * coarse to verify that migration: the first attempt at it (a build-time mirror of the game's
 * `gSPMatrix` calls) produced an MP that matched the interpreter's element-for-element and a
 * display list that was byte-identical, yet the A/B went 16/16 PASS -> 0/16 PASS, because the
 * modelview the native path held was ONE FRAME STALE (`gSPMatrix` is a MOVEWORD that carries the
 * matrix's ADDRESS; the RSP copies the bytes at WALK time, and the game rebuilds its matrices
 * every frame).
 *
 * A pixel diff says "wrong". This trace says WHICH FIELD is wrong, for WHICH draw — which is
 * the difference between a one-line fix and a day of bisection.
 *
 * ★ IT IS AN ORACLE, NOT A LOG: each run emits the SAME field names in the SAME order
 * (the `src` tag says which run wrote the line), so two runs — e.g. before/after a change —
 * diff field-by-field with plain text tools. The interpreter half of the original
 * interpreter-vs-native comparison was retired with the GBI removal.
 *
 * The field set is exactly what the interpreter publishes at the S2 marker (gfx_pc.cpp):
 *   MP / modelview / projection, the light set, the lookat axes, fog, the three combiner facts
 *   (geom_fog, draw_fog, cycle_2cyc), the depth state, and the X-aspect triple.
 */
#ifndef TUROK_STATETRACE_H
#define TUROK_STATETRACE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The maximum directional lights the trace carries (the interpreter's MAX_LIGHTS is 7, plus the
 * ambient as the last entry, so 8 covers every case). */
#define TGFX_TRACE_MAX_LIGHTS 8

typedef struct {
    /* The transform. `mp` is what the draw submits (modelview * projection); `mv` and `proj` are
     * its two factors, kept separately because the modelview is what the LIGHT coefficients are
     * derived from (the interpreter's `calculate_normal_dir`). */
    float mp[16];
    float mv[16];
    float proj[16];
    /* The modelview stack DEPTH at this draw. The RSP's stack is level-indexed (the interpreter's
     * `modelview_matrix_stack_size - 1`), so a depth mismatch means the two stacks are out of
     * sync — which shows up as a completely different modelview even though every op matched. */
    int      mv_depth;
    /* The light set. `lights_n` counts the ambient (the interpreter's `current_num_lights` does
     * too), so the directional lights are 0..lights_n-2 and the ambient is lights_n-1. */
    int      lights_n;
    float    lights_coeff[TGFX_TRACE_MAX_LIGHTS][3];
    uint8_t  lights_col[TGFX_TRACE_MAX_LIGHTS][3];
    /* The lookat axes (TEXGEN reflect-map). */
    int      lookat_enabled;
    float    lookat[2][3];
    /* Fog: colour, the mul/offset pair, and the two facts that decide whether a fog FACTOR
     * exists (geom_fog) and whether it is MIXED into the colour (draw_fog). */
    uint8_t  fog_rgba[4];
    int      fog_mul, fog_offset;
    int      geom_fog, draw_fog, cycle_2cyc;
    /* The depth state: test / update / compare / special, and the ZMODE. */
    int      depth_test, depth_update, depth_compare, depth_special;
    int      zmode;
    /* The X-aspect triple the interpreter applies to every transformed vertex. */
    float    aspect_ofs, aspect_scale, aspect_ratio;
    int      aspect_fb_active;
} TGfxStateSnapshot;

/* The trace is OFF unless TUROK_STATETRACE names a file. */
int  tgfx_statetrace_enabled(void);
/* Open (truncate) the trace file. `path` is the file name; the caller owns the env var. */
void tgfx_statetrace_open(const char *path);
void tgfx_statetrace_close(void);
/* The frame index, incremented once per presented frame. The diff tool aligns by (frame, draw),
 * NOT by line number: the game's own state can diverge between runs in a late, time-dependent
 * frame (the title/legal animation), and a line-aligned diff would then report every later draw
 * as different when only the frame itself moved. */
void tgfx_statetrace_frame_advance(void);
unsigned long tgfx_statetrace_frame(void);
/* Emit one draw's state. `src` is a short arm tag ("ref" = the interpreter's live state,
 * "nat" = the native path's own published state). */
void tgfx_statetrace_emit(const char *src, uint32_t draw_id, const TGfxStateSnapshot *s);

#ifdef __cplusplus
}
#endif

#endif /* TUROK_STATETRACE_H */
