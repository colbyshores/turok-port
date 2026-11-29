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
 * CLAMP_S/T, MIRROR_S/T, ALPHA_MASK, TEX_POINT, NO_MIP); this file consumes NONE of them, so every
 * PICA path below must eventually read the same flags or the 3DS will silently render the GL look
 * minus the feature. The two exceptions are DEPTH_TEST/DEPTH_WRITE, which have no setter anywhere
 * in `src/PR/tengine` — depth arrives via `tgfx_set_depth_state()` (see the note in turok_gfx.h),
 * so do NOT implement them here and assume they are live.
 */
#if defined(PLATFORM_3DS)

#include "turok_gfx.h"

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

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

/* ============================ handle tables ============================ */
typedef struct {
    TGfxVtxN64 *verts; int nv;
    uint16_t  *idx;    int ni;
    uint64_t   hash;   int used;
    int        refs;   /* PD-revision 4: owners sharing this content hash (dedup) */
    /* PD-revision 3: object-space AABB for the near-plane straddle test. */
    float      mn[3], mx[3];
} C3dMesh;
typedef struct {
    void *data; int w, h; int fmt; uint64_t hash; int used; int refs;
} C3dTex;

static C3dMesh *s_meshes; static int s_nmesh, s_capmesh;
static C3dTex  *s_textures; static int s_ntex, s_captex;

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
} C3dNativeUniforms;

static DVLB_s           *s_nat_dvlb;
static shaderProgram_s   s_nat_prog;
static C3dNativeUniforms s_nat_u;
static int               s_nat_ready;

#define C3D_BOOL_LOC_OK(l) ((l) >= 0x68 && (l) < 0x68 + 16)

static void c3d_native_shader_init(void) {
    if (s_nat_ready) return;
    s_nat_dvlb = DVLB_ParseFile((u32 *) tgfx_native_shbin, tgfx_native_shbin_size);
    if (!s_nat_dvlb) {
        plat3dsBootLog("[tgfx3ds] native vshader: DVLB_ParseFile FAILED");
        return;
    }
    if (R_FAILED(shaderProgramInit(&s_nat_prog))) {
        plat3dsBootLog("[tgfx3ds] native vshader: shaderProgramInit FAILED");
        return;
    }
    shaderProgramSetVsh(&s_nat_prog, &s_nat_dvlb->DVLE[0]);
    s_nat_u.mvp       = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "mvp");
    s_nat_u.uvx       = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "uvx");
    s_nat_u.tgv       = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "tgv");
    s_nat_u.lights    = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "lights");
    s_nat_u.fogv      = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "fogv");
    s_nat_u.uv_quant  = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "uv_quant");
    s_nat_u.texgen_en = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "texgen_en");
    s_nat_u.light_en  = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "light_en");
    s_nat_u.fog_en    = shaderInstanceGetUniformLocation(s_nat_prog.vertexShader, "fog_en");
    {
        char line[192];
        snprintf(line, sizeof line,
                 "[tgfx3ds] native vshader: shbin=%uB loc mvp=%d uvx=%d tgv=%d lights=%d fogv=%d "
                 "bools uv_quant=0x%02x texgen=0x%02x light=0x%02x fog=0x%02x",
                 (unsigned) tgfx_native_shbin_size,
                 s_nat_u.mvp, s_nat_u.uvx, s_nat_u.tgv, s_nat_u.lights, s_nat_u.fogv,
                 (unsigned) (s_nat_u.uv_quant & 0xff), (unsigned) (s_nat_u.texgen_en & 0xff),
                 (unsigned) (s_nat_u.light_en & 0xff), (unsigned) (s_nat_u.fog_en & 0xff));
        plat3dsBootLog(line);
    }
    if (s_nat_u.mvp < 0 || s_nat_u.uvx < 0 || s_nat_u.tgv < 0 || s_nat_u.lights < 0 || s_nat_u.fogv < 0
        || !C3D_BOOL_LOC_OK(s_nat_u.uv_quant) || !C3D_BOOL_LOC_OK(s_nat_u.texgen_en)
        || !C3D_BOOL_LOC_OK(s_nat_u.light_en) || !C3D_BOOL_LOC_OK(s_nat_u.fog_en)) {
        /* A stale/mismatched .pica, or picasso renamed a uniform. Uploading a uniform to a -1
         * location is undefined, so refuse to arm the native path at all — 3DS-3's draw gates on
         * this flag, and until then Fast3D renders the world (spec §7 fail-safe). */
        plat3dsBootLog("[tgfx3ds] native vshader: uniform resolve FAILED - native draw disabled");
        return;
    }
    s_nat_ready = 1;
    plat3dsBootLog("[tgfx3ds] native vshader ready (3DS-1)");
}

/* Readiness query: 3DS-3's draw must not submit geometry before the program exists. */
int tgfx_c3d_native_shader_ready(void) { return s_nat_ready; }

/* Defined with the 3DS-2 material code below; declared here because tgfx_init calls it. */
void tgfx_c3d_mat_selftest(void);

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
}

void tgfx_shutdown(void) {
    for (int i = 0; i < s_nmesh; i++) if (s_meshes[i].used) {
        if (s_meshes[i].verts) linearFree(s_meshes[i].verts);
        if (s_meshes[i].idx) linearFree(s_meshes[i].idx);
        s_meshes[i].used = 0;
    }
    for (int i = 0; i < s_ntex; i++) if (s_textures[i].used) {
        if (s_textures[i].data) linearFree(s_textures[i].data);
        s_textures[i].used = 0;
    }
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
/* GBI-free S4: the game-fed backend clip rect. Stored for the future native C3D draw (which will
 * re-apply it at draw time, same as tgfx_gl.c); the 3DS native draw is still deferred, so nothing
 * consumes these yet. */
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
 * Until then it records the decomposition so the future replay pass (and the FRAMELOG trace) can
 * show the intent, and returns without touching the GPU. */
static TGfxClearBand s_fcbands[4];
static int           s_fcbandn;
void tgfx_frame_clear_apply(int target_w, int target_h)
{
    TGfxFrameClear c;
    if (!s_inited) tgfx_init();
    s_fcbandn = 0;
    if (!tgfx_frame_clear_read(&c)) return;
    s_fcbandn = tgfx_frame_clear_bands(&c, s_fcbands, 4);
    (void)target_w; (void)target_h;
    if (!tgfx_frame_owned()) return;   /* gfx_3ds / Fast3D own the frame today */
    /* Phase 5: C3D_Clear(GPU_RGBA8_from(fill5551), depth?GX_MAX_DEPTH:0, ...) per band with
     * C3D_SetScissor; the depth clear is one full-target C3D_Clear beforehand (the game fills the
     * z-buffer to G_MAXFBZ over the whole screen before the colour pass). */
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
 * Fast3D route here already uses for every fogged draw (CLAUDE.md's perVertexFog/perDrawFog split,
 * driven by the f24 FogLut banding failure documented in docs/3DS_FOG_INVESTIGATION.md). Two things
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
void tgfx_set_depth_state(int test, int update, int compare, int src_prim, TGfxZMode zmode)
{
    s_dp_test = test ? 1 : 0;
    s_dp_write = update ? 1 : 0;
    s_dp_cmp = compare;
    (void)src_prim; (void)zmode;
}

/* ============================ textures ============================ */
TGfxTex tgfx_tex_create(int w, int h, TGfxTexFmt fmt, const void *texels, uint64_t content_hash) {
    if (!s_inited) tgfx_init();
    TGfxTex h2 = tgfx_tex_lookup(content_hash);
    if (h2 != TGFX_NULL) {
        if (tgfx_owner_adopt(TGFX_RES_TEX, (uint32_t) h2))
            s_textures[(int)h2 - 1].refs++;
        return h2;
    }
    {
        int id = -1;
        for (int i = 0; i < s_ntex; i++) if (!s_textures[i].used) { id = i; break; }
        if (id < 0) {
            if (s_ntex == s_captex) {
                int nc = s_captex ? s_captex * 2 : 128;
                C3dTex *nt = (C3dTex *)realloc(s_textures, nc * sizeof(C3dTex));
                if (!nt) return TGFX_NULL;
                s_textures = nt; s_captex = nc;
            }
            id = s_ntex++;
        }
        /* TODO(S3DS): decode + PICA-swizzle + C3D_TexInit here (the texture-loader seam, S2). */
        s_textures[id].data = NULL;
        s_textures[id].w = w; s_textures[id].h = h; s_textures[id].fmt = (int)fmt;
        s_textures[id].hash = content_hash; s_textures[id].used = 1; s_textures[id].refs = 1;
        (void)texels;
        tgfx_owner_adopt(TGFX_RES_TEX, (uint32_t)(id + 1));
        return (TGfxTex)(id + 1);
    }
}
TGfxTex tgfx_tex_lookup(uint64_t content_hash) {
    if (content_hash == 0) return TGFX_NULL;
    for (int i = 0; i < s_ntex; i++)
        if (s_textures[i].used && s_textures[i].hash == content_hash) return (TGfxTex)(i + 1);
    return TGFX_NULL;
}
void tgfx_tex_release(TGfxTex t) {
    int i = (int)t - 1;
    if (i < 0 || i >= s_ntex || !s_textures[i].used) return;
    /* PD-revision 4: refcounted (content-hash dedup shares one object between blocks). */
    if (--s_textures[i].refs > 0) return;
    if (s_textures[i].data) linearFree(s_textures[i].data);
    s_textures[i].data = NULL;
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
                if (!nm) return TGFX_NULL;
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
void tgfx_mesh_release(TGfxMesh m) {
    int i = (int)m - 1;
    if (i < 0 || i >= s_nmesh || !s_meshes[i].used) return;
    if (--s_meshes[i].refs > 0) return;
    if (s_meshes[i].verts) linearFree(s_meshes[i].verts);
    if (s_meshes[i].idx) linearFree(s_meshes[i].idx);
    s_meshes[i].verts = NULL; s_meshes[i].idx = NULL;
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

/* PICA source operand classification for a raw N64 combiner selector. */
enum { C3D_S_UNSUP = 0, C3D_S_TEX0, C3D_S_TEX1, C3D_S_PRIMARY, C3D_S_PREV,
       C3D_S_CPRIM, C3D_S_CENV, C3D_S_CLIT, C3D_S_CZERO };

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
} C3dTevStage;

typedef struct {
    int          nstages, over_budget, unsupported;
    int          fog;            /* 0 = none, 1 = per-vertex (PRIMARY.a), 2 = per-draw (CONSTANT.a) */
    int          fog_stage;      /* index of the appended fog stage, -1 when fog == 0 */
    C3dTevStage  st[6];
    /* render-mode state, mirrored from tgfx_gl.c apply_render_state */
    int blend, blend_src, blend_dst, depth_test, depth_write, cull, at_en, at_ref;
} C3dMatPlan;

/* One TEV stage from one N64 cycle: c[4] = {a,b,c,d} raw selectors, `alpha` picks the classifier.
 * Formula is the N64's own (a-b)*c+d, which PICA expresses as INTERPOLATE(a,b,c) when d==b
 * (do_mix), MODULATE(a,c) when b==d==0 (do_multiply), and REPLACE(d) when c==0 (do_single) — the
 * same three specialisations gfx_cc.cpp:50-56 derives and gfx_citro3d.cpp:636 applies. */
static void c3d_plan_stage(C3dTevStage *s, const unsigned char c[4], int alpha /*0=rgb,1=alpha*/)
{
    int cls[4], i;
    int do_single, do_multiply, do_mix;
    int func, *fsrc, *fop, *fconst;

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
                case C3D_S_TEX1: srcc = GPU_TEXTURE1;
                                 if (!alpha && (c[k] == G_CCMUX_TEXEL1_ALPHA)) op = GPU_TEVOP_RGB_SRC_ALPHA;
                                 break;
                case C3D_S_PRIMARY: srcc = GPU_PRIMARY_COLOR; break;
                case C3D_S_PREV:    srcc = GPU_PREVIOUS; break;
                case C3D_S_CPRIM: case C3D_S_CENV: case C3D_S_CLIT: case C3D_S_CZERO:
                    srcc = GPU_CONSTANT;
                    if (cl == C3D_S_CZERO) op = alpha ? GPU_TEVOP_A_ONE_MINUS_SRC_ALPHA
                                                      : GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR;
                    /* ONE constant register per stage: first-wins, and SAY SO. */
                    if (*fconst == C3D_S_UNSUP) { *fconst = cl; }
                    else if (*fconst != cl) { s->const_collide = 1; }
                    break;
                default:
                    /* NOISE/K4/K5/LOD/centre: not modelled. Draw as the shade colour rather than
                     * as black, and let the caller count it (c3d_plan.unsupported). */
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
    s->rgb_const  = C3D_S_CENV;            /* rank carried for the dedup signature; the DRAW fills it */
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

/* Full plan for a material. `sel` = the 16 raw selectors (g_turok_cc_selectors[combine]).
 * `fog_mode`: 0 = no fog stage, 1 = per-vertex factor, 2 = per-draw factor (see c3d_plan_fog). */
static void c3d_plan_build(const TGfxMaterial *m, const unsigned char sel[16], int two_cyc,
                          int dp_test, int dp_write, int dp_cmp, int fog_mode, C3dMatPlan *p)
{
    int cyc, i, ncyc = two_cyc ? 2 : 1;

    memset(p, 0, sizeof *p);
    p->fog_stage = -1;
    for (cyc = 0; cyc < ncyc; cyc++) {
        C3dTevStage *s = &p->st[p->nstages++];
        unsigned char rgb[4], al[4];
        for (i = 0; i < 4; i++) { rgb[i] = sel[cyc * 8 + i]; al[i] = sel[cyc * 8 + 4 + i]; }
        s->rgb_const = C3D_S_UNSUP; s->a_const = C3D_S_UNSUP;
        /* Normalisation, mirrored from gfx_pc.cpp gfx_generate_cc: (a==b || c==0) collapses the
         * whole formula to 0, so the Fast3D arm's c[] would be all-zero — reproduce that here or the
         * two arms plan different stages for the same combine id. */
        if (rgb[0] == rgb[1] || rgb[2] == G_CCMUX_0) { rgb[0] = rgb[1] = rgb[2] = G_CCMUX_0; rgb[3] = G_CCMUX_0; }
        if (al[0] == al[1] || al[2] == G_ACMUX_0)    { al[0] = al[1] = al[2] = G_ACMUX_0;    al[3] = G_ACMUX_0; }
        c3d_plan_stage(s, rgb, 0);
        c3d_plan_stage(s, al, 1);
        if (s->const_collide) p->unsupported++;
    }
    if (fog_mode && p->nstages < 6 && c3d_sel_alpha_uses_shade(sel, ncyc)) fog_mode = 2;
    c3d_plan_fog(p, fog_mode);
    if (p->nstages > 6) p->over_budget = 1;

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
    p->at_ref = (m->key.flags & TGFX_MF_ALPHA_MASK) ? 1 : p->at_en;
    (void) dp_cmp;
    /* The native mesh is submitted with the game's own winding, so the GPU culls. Fast3D instead
     * sets GPU_CULL_NONE and culls on the CPU (gfx_citro3d.cpp:2967) — the native path has no CPU
     * cull stage, hence a real CULL_BACK here. TGFX_MF_CULL_BACK is measured on the PC arm
     * (tgfx_gl.c:2388), so trusting it on PICA is the same decision, not a new one. */
    p->cull = (m->key.flags & TGFX_MF_CULL_BACK) ? GPU_CULL_BACK_CCW : GPU_CULL_NONE;
}

/* Apply a plan. ★ Per-draw state DEDUP, deliberately: re-issuing the SAME TEV/blend/depth register
 * writes on every draw is the documented PICA200 quirk that intermittently renders alpha==0 fragments
 * OPAQUE (CLAUDE.md "BILLBOARD/PARTICLE OPACITY BUG — redundant per-draw register-write quirk"), and
 * Turok submits long runs of same-material draws. So the last applied value is shadowed and an
 * unchanged one is not re-sent — identical state, fewer writes. `c3d_mat_invalidate()` drops the
 * shadow when anything else touches C3D state (the Fast3D path, a frame boundary). */
static struct { int valid, blend, bsrc, bdst, dtest, dwrite, cull, aten, atref; } s_st;
static int s_applied_nstages = -1;
static uint32_t s_applied_env[6][4];        /* last TEV stage state, for the stage dedup */

void tgfx_mat_invalidate(void) { s_st.valid = 0; s_applied_nstages = -1; }

static void c3d_mat_apply(const C3dMatPlan *p, const TGfxMaterial *m)
{
    int i, any_stage = 0;
    (void) m;
    for (i = 0; i < 6; i++) {
        if (i >= p->nstages) break;
        {   const C3dTevStage *s = &p->st[i];
            uint32_t sig[4];
            /* Signature of the stage's EFFECTIVE state (funcs, sources, ops, constant rank). */
            sig[0] = (uint32_t) (s->rgb_func | (s->a_func << 8));
            sig[1] = (uint32_t) (s->rgb_src[0] | (s->rgb_src[1] << 8) | (s->rgb_src[2] << 16));
            sig[2] = (uint32_t) (s->a_src[0] | (s->a_src[1] << 8) | (s->a_src[2] << 16));
            sig[3] = (uint32_t) ((s->rgb_const & 0xff) | ((s->a_const & 0xff) << 8)
                                 | ((s->rgb_op[0] & 0xf) << 16) | ((s->rgb_op[1] & 0xf) << 20)
                                 | ((s->rgb_op[2] & 0xf) << 24) | ((s->a_op[0] & 0xf) << 28));
            if (i >= s_applied_nstages || memcmp(sig, s_applied_env[i], sizeof sig) != 0) {
                C3D_TexEnv env;
                C3D_TexEnvInit(&env);
                C3D_TexEnvColor(&env, 0xFFFFFFFF);     /* constant filled per draw by the caller */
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
                memcpy(s_applied_env[i], sig, sizeof sig);
                any_stage = 1;
            }
        }
    }
    if (any_stage) s_applied_nstages = p->nstages;
    /* PICA only chains the stages C3D_SetTexEnv was told about through GPU_PREVIOUS; a chain that
     * got SHORTER must not leave a stale stage feeding PREVIOUS. */
    for (; i < s_applied_nstages && i < 6; i++) { C3D_TexEnv env; C3D_TexEnvInit(&env); C3D_SetTexEnv(i, &env); }
    s_applied_nstages = p->nstages;

    if (!s_st.valid || s_st.blend != p->blend || s_st.bsrc != p->blend_src || s_st.bdst != p->blend_dst) {
        if (p->blend) C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD,
                                     (GPU_BLENDFACTOR) p->blend_src, (GPU_BLENDFACTOR) p->blend_dst,
                                     (GPU_BLENDFACTOR) p->blend_src, (GPU_BLENDFACTOR) p->blend_dst);
        else          C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
        s_st.blend = p->blend; s_st.bsrc = p->blend_src; s_st.bdst = p->blend_dst;
    }
    if (!s_st.valid || s_st.dtest != p->depth_test || s_st.dwrite != p->depth_write) {
        C3D_DepthTest(p->depth_test ? true : false,
                      (GPU_TESTFUNC) (s_dp_cmp ? GPU_GEQUAL : GPU_LEQUAL),
                      p->depth_write ? GPU_WRITE_DEPTH : GPU_WRITE_COLOR);
        s_st.dtest = p->depth_test; s_st.dwrite = p->depth_write;
    }
    if (!s_st.valid || s_st.cull != p->cull) {
        C3D_CullFace((GPU_CULLMODE) p->cull);
        s_st.cull = p->cull;
    }
    if (!s_st.valid || s_st.aten != p->at_ref) {
        if (p->at_ref) C3D_AlphaTest(true, GPU_GREATER, 0);
        else           C3D_AlphaTest(false, GPU_ALWAYS, 0);
        s_st.aten = p->at_ref;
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
    return (s_fog_geom || s_fog_draw) ? 1 : 0;
}

void tgfx_bind_material(const TGfxMaterial *m)
{
    C3dMatPlan p;
    if (!m) return;
    if (m->key.combine >= TGFX_CC_COUNT) return;
    c3d_plan_build(m, g_turok_cc_selectors[m->key.combine], s_cycle_2cyc,
                   s_dp_test, s_dp_write, s_dp_cmp,
                   c3d_mat_wants_fog(m) ? 1 : 0, &p);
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
            c3d_plan_build(&m, g_turok_cc_selectors[comb], two, 1, 1, 1, 0, &p);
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
    {   int fmax = 0, fover = 0, fdraw = 0, fperv = 0, nfog = 0;
        for (comb = 0; comb < TGFX_CC_COUNT; comb++) {
            for (two = 0; two <= 1; two++) {
                TGfxMaterial m;
                C3dMatPlan p;
                memset(&m, 0, sizeof m);
                m.key.combine = (uint16_t) comb;
                m.key.render  = TGFX_RM_FOG_SHADE_A_OPA_SURF_RA;
                c3d_plan_build(&m, g_turok_cc_selectors[comb], two, 1, 1, 1, 1, &p);
                if (p.fog == 0) continue;
                nfog++;
                if (p.nstages > fmax) fmax = p.nstages;
                if (p.over_budget) fover++;
                if (p.fog == 2) fdraw++; else fperv++;
            }
        }
        {   char line[224];
            /* factor check: zw = 0 -> fo, zw = huge -> 255, and the mid case vs the formula. */
            s_fog_valid = 1; s_fog_mul = 400; s_fog_off = -100;
            snprintf(line, sizeof line,
                     "[tgfx3ds] fog plan: fogged=%d maxstages=%d over_budget=%d perdraw=%d "
                     "pervertex=%d factor(zw=0)=%.3f factor(zw=0.5)=%.3f factor(zw=1e9)=%.3f",
                     nfog, fmax, fover, fdraw, fperv,
                     (double) c3d_fog_factor(0.0f), (double) c3d_fog_factor(0.5f),
                     (double) c3d_fog_factor(1e9f));
            plat3dsBootLog(line);
            s_fog_valid = 0; s_fog_mul = 0; s_fog_off = 0;
        }
    }
}
void tgfx_draw_mesh(TGfxMesh m) { (void)m; /* TODO(S3DS): C3D_BufInfo + glDrawArrays through the native shader */ }

/* PD-revision 1: Fast3D ⇄ native shared-GPU-state invalidation. The C3D native draw is still
 * deferred (tgfx_native_draw_supported()==0), so there is no native shadow to drop yet; the
 * symbols are provided now so call sites in gfx_pc.cpp link on this target too. When the C3D
 * native material lands it must mirror tgfx_gl.c: clear the material key + program shadow. */
/* (`tgfx_mat_invalidate` is defined next to the material shadow it drops, see 3DS-2 above.) */
void tgfx_note_pipeline_lost(void) { tgfx_mat_invalidate(); }

/* Native draw transport (S2): the C3D native path is not written yet, so report 0 — the
 * caller then keeps the Fast3D gSPDisplayList and the world is NOT erased on 3DS (spec §7:
 * suppression must be gated on a backend capability query, not the S2 bit alone). */
int  tgfx_native_draw_supported(void) { return 0; }
void tgfx_draw_mesh_mvp(TGfxMesh m, const TGfxMaterial *mat, const float *mp) { (void)m; (void)mat; (void)mp; }
/* The native C3D draw is not written yet, so the interpreter's live light set is unused here.
 * Defined so the shared gfx_pc.cpp marker path links on 3DS. */
void tgfx_native_set_lights(int n, const float *dir_coeffs, const unsigned char *cols) {
    (void)n; (void)dir_coeffs; (void)cols;
}
/* Same: no native draw yet, so the texgen coefficients have no consumer. Stored nowhere. */
void tgfx_native_set_lookat(int enabled, const float coeffs[2][3]) {
    (void)enabled; (void)coeffs;
}
/* Same: the C3D native draw (which will own a CPU pre-projection) lands with the rest of the C3D
 * consumer; nothing here projects, so the aspect mirror has no consumer yet. */
void tgfx_native_set_aspect(float ofs, float scale, float ratio, int fb_active) {
    (void)ofs; (void)scale; (void)ratio; (void)fb_active;
}

/* S10: the C3D backend is a stub for the native 2-D dynamic path (tgfx_draw_dyn_mvp below draws
 * nothing), so this is the plain screen->NDC mapping without the aspect/pillarbox correction the
 * GL backend applies. Keep the two in step when the C3D dyn path lands. */
void tgfx_hud_ndc(float px, float py, float *ox, float *oy) {
    if (ox) *ox = px * (1.0f / 160.0f) - 1.0f;   /* HALF_SCREEN_WIDTH, see tgfx_gl.c */
    if (oy) *oy = 1.0f - py * (1.0f / 120.0f);   /* HALF_SCREEN_HEIGHT */
}

/* ============================ dynamic geometry ============================ */
TGfxVtxDyn *tgfx_dyn_alloc(int nv) { (void)nv; return NULL; }
void tgfx_dyn_draw(const TGfxVtxDyn *v, int nv, int prim) { (void)v; (void)nv; (void)prim; }
void tgfx_draw_lines(const TGfxVtxDyn *v, int nv, float width_px) { (void)v; (void)nv; (void)width_px; }
/* S6/S8: the C3D native draw lands with the rest of the C3D consumer; tgfx_native_draw_supported()
 * is 0 here, so a caller never stages one (Turok's sky stays on Fast3D on 3DS). */
void tgfx_draw_dyn_mvp(const TGfxVtxDyn *v, int nv, const TGfxMaterial *mat,
                       const float *mp, int prim)
{ (void)v; (void)nv; (void)mat; (void)mp; (void)prim; }

/* ============================ 2D ============================ */
void tgfx_2d_begin(int w, int h) { (void)w; (void)h; }
void tgfx_2d_quad(TGfxTex t, float x, float y, float w, float h,
                  float u0, float v0, float u1, float v1, const uint8_t rgba[4], TGfxRender rm) {
    (void)t; (void)x; (void)y; (void)w; (void)h; (void)u0; (void)v0; (void)u1; (void)v1; (void)rgba; (void)rm;
}
void tgfx_2d_fill(float x, float y, float w, float h, const uint8_t rgba[4], TGfxRender rm) {
    (void)x; (void)y; (void)w; (void)h; (void)rgba; (void)rm;
}
void tgfx_2d_end(void) { }
void tgfx_fullscreen_tint(const uint8_t rgba[4]) { (void)rgba; }

/* ============================ render targets / queries ============================ */
TGfxRT tgfx_rt_create(int w, int h) { (void)w; (void)h; return TGFX_NULL; }
void   tgfx_rt_bind(TGfxRT rt) { (void)rt; }
TGfxTex tgfx_rt_texture(TGfxRT rt) { (void)rt; return TGFX_NULL; }
int    tgfx_occlusion_visible(float sx, float sy, float depth) { (void)sx; (void)sy; (void)depth; return 1; }

#endif /* PLATFORM_3DS */
