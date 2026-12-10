/* lib/citro3d/gdx/c3d_gdx.h -- GDX (c5submit): the submission diet's control surface, taken from the
 * sibling project gdx-3ds (what was taken and what was left out: ../PROVENANCE.md).
 *
 * The vendored citro3d keeps its stock code paths verbatim. When C3Dgdx_mode is 0, C3D_DrawElements /
 * C3D_DrawArrays run exactly the stock code. When it is not, the draw goes through
 * source/gdx_submit.c, which can:
 *
 *   C3DGDX_DIET_UNIFSCAN  scan the float-uniform dirty arrays a word (4 flags) at a time
 *                         instead of a byte at a time, for the vertex AND the geometry
 *                         shader, so the never-bound GS costs a 24-word OR instead of a
 *                         96-step loop. Same runs, same order: byte-identical.
 *   C3DGDX_DIET_EMIT      the draw prologue/epilogue and every single-parameter register
 *                         write of the context update written straight into gpuCmdBuf
 *                         (one bounds check per packet group, no GPUCMD_Add call chain),
 *                         with GPUCMD_AddInternal's exact word layout: byte-identical.
 *   C3DGDX_DIET_FLAGSKIP  one test of the dirty flags against every flag the context update
 *                         handles, skipping the ~18 individual flag tests when none is set
 *                         (and only then): byte-identical.
 *
 * Every bit leaves the command words and citro3d's own state exactly as stock leaves them, so a
 * command list recorded with the diet can be resubmitted (the stereo right eye) like a stock one.
 *
 * C3DGDX_VERIFY runs every draw twice from the same citro3d state -- the stock path, then the
 * diet -- and compares the command words each emitted AND the citro3d state each left behind
 * (context, dirty flags, the uniform module's statics). The stock result is what stays in the
 * command buffer. C3DGDX_VERIFY_SELFTEST corrupts one diet word every 997th draw so the detector
 * itself is tested.
 *
 * C3DGDX_PROF_SPLIT times the stock path per section (tick reads around each section of a
 * verbatim copy of C3Di_UpdateContext); C3DGDX_PROF_TOTAL times each draw call as a whole (one
 * read pair), stock or diet, so the two can be compared on one build. */
#ifndef C3D_GDX_H
#define C3D_GDX_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	C3DGDX_DIET_UNIFSCAN = 1u << 0,
	C3DGDX_DIET_EMIT     = 1u << 1,
	C3DGDX_DIET_FLAGSKIP = 1u << 2,
	C3DGDX_DIET_ALL      = 7u,   // the byte-identical diet
	C3DGDX_DIET_MASK     = 7u,

	C3DGDX_VERIFY        = 1u << 8,
	C3DGDX_PROF_SPLIT    = 1u << 9,
	C3DGDX_PROF_TOTAL    = 1u << 10,
	C3DGDX_VERIFY_SELFTEST = 1u << 11,
	C3DGDX_MODE_MASK     = C3DGDX_DIET_MASK | C3DGDX_VERIFY | C3DGDX_PROF_SPLIT | C3DGDX_PROF_TOTAL
	                     | C3DGDX_VERIFY_SELFTEST,
};

/* Section ids of C3DGDX_PROF_SPLIT (C3Dgdx_Stats.secTicks / secFired / secWords). */
enum {
	C3DGDX_SEC_FB = 0,     /* framebuffer, viewport, scissor */
	C3DGDX_SEC_PROGRAM,    /* shaderProgramConfigure (program switch) */
	C3DGDX_SEC_ATTR,       /* attribute info */
	C3DGDX_SEC_BUF,        /* buffer info */
	C3DGDX_SEC_EFFECT,     /* depth/stencil/blend/alpha/cull */
	C3DGDX_SEC_TEX,        /* texture units + texture status */
	C3DGDX_SEC_TEXENVBUF,  /* procedural texture, combiner buffer, fog LUT, gas */
	C3DGDX_SEC_TEXENV,     /* the six combiner stages */
	C3DGDX_SEC_LIGHTFIX,   /* light environment + fixed attributes */
	C3DGDX_SEC_VSUNIF,     /* C3D_UpdateUniforms(GPU_VERTEX_SHADER) */
	C3DGDX_SEC_GSUNIF,     /* C3D_UpdateUniforms(GPU_GEOMETRY_SHADER) */
	C3DGDX_SEC_DRAW,       /* the draw call's own prologue/trigger/epilogue */
	C3DGDX_SEC_COUNT
};

typedef struct {
	uint32_t draws;          /* draw calls that took the gdx path */
	uint32_t drawsStock;     /* ...of which ran the stock code (mode without any diet bit) */
	uint64_t totTicks;       /* PROF_TOTAL: ticks inside the draw calls, read pair included */
	uint32_t totDraws;
	uint64_t secTicks[C3DGDX_SEC_COUNT]; /* PROF_SPLIT: per section, one read included */
	uint32_t secFired[C3DGDX_SEC_COUNT]; /* draws in which the section emitted words */
	uint32_t secWords[C3DGDX_SEC_COUNT]; /* words the section emitted */
	uint32_t splitDraws;
	uint32_t words;          /* command words emitted by the draw calls (all modes) */
	uint32_t unifVec4;       /* profile modes: float-uniform vec4s uploaded (VS) */
	uint32_t unifSame;       /* ...whose value equals the last upload of that register */
	uint32_t verified;       /* VERIFY: draws compared */
	uint32_t mismatchWords;  /* VERIFY: draws whose command words differ */
	uint32_t mismatchState;  /* VERIFY: draws whose post-draw citro3d state differs */
	uint32_t unverifiable;   /* VERIFY: draws skipped (light env / procedural texture / gas bound,
	                            or a stream too long for the compare buffer) */
	uint32_t firstBadDraw;   /* VERIFY: index (1-based, since arming) of the first mismatch */
	uint32_t firstBadWord;   /* ...its first differing word index */
	uint32_t firstBadStock;  /* ...the stock word there */
	uint32_t firstBadDiet;   /* ...the diet word there */
} C3Dgdx_Stats;

/* 0 = stock citro3d (the default). Otherwise a mask of the bits above. */
extern uint32_t C3Dgdx_mode;

/* Ticks one svcGetSystemTick read costs, measured by C3Dgdx_Calibrate (for PROF_*). */
uint32_t C3Dgdx_Calibrate(void);

/* Copies the counters out; reset != 0 zeroes them (not the arming-relative draw index). */
void C3Dgdx_GetStats(C3Dgdx_Stats* out, int reset);

#ifdef __cplusplus
}
#endif

#endif /* C3D_GDX_H */
