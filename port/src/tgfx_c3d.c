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
void tgfx_set_fog(const uint8_t rgba[4], int16_t fm, int16_t fo) { (void)rgba; (void)fm; (void)fo; }
/* The interpreter's live G_FOG bit (see turok_gfx.h). The Citro3D backend is still on the GBI path
 * for world draws, so there is nothing to gate yet; defined here so the shared seam links on 3DS the
 * moment gfx_pc.cpp publishes it. */
void tgfx_set_geom_fog(int on) { (void)on; }
/* The interpreter's live blend-derived fog bit (see turok_gfx.h). Same reasoning as tgfx_set_geom_fog:
 * the C3D backend still renders world draws on the GBI path, so there is nothing to gate; defined so
 * gfx_pc.cpp's publication links on 3DS. */
void tgfx_set_draw_fog(int on) { (void)on; }
void tgfx_set_cycle_2cyc(int on) { (void)on; }
/* The interpreter's live per-draw DEPTH state (see turok_gfx.h). Same reasoning as tgfx_set_geom_fog:
 * the native C3D draw must program depth from the interpreter's decision, not from the render-mode id.
 * Record-only for now — the native C3D draw does not exist (tgfx_native_draw_supported() = 0). */
void tgfx_set_depth_state(int test, int update, int compare, int src_prim, TGfxZMode zmode)
{ (void)test; (void)update; (void)compare; (void)src_prim; (void)zmode; }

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

void tgfx_bind_material(const TGfxMaterial *m) { (void)m; /* TODO(S3DS): C3D_TexEnv + blend/depth from the key */ }
void tgfx_draw_mesh(TGfxMesh m) { (void)m; /* TODO(S3DS): C3D_BufInfo + glDrawArrays through the native shader */ }

/* PD-revision 1: Fast3D ⇄ native shared-GPU-state invalidation. The C3D native draw is still
 * deferred (tgfx_native_draw_supported()==0), so there is no native shadow to drop yet; the
 * symbols are provided now so call sites in gfx_pc.cpp link on this target too. When the C3D
 * native material lands it must mirror tgfx_gl.c: clear the material key + program shadow. */
void tgfx_mat_invalidate(void) { }
void tgfx_note_pipeline_lost(void) { }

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
