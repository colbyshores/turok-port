/*
 * tgfx_gl.c — OpenGL backend for the GBI-free HAL (port/include/turok_gfx.h).
 *
 * PC only. Runs inside the SAME GL context Fast3D already created (the Fast3D window
 * manager owns context + frame begin/end), so tgfx_begin_frame/end_frame are no-ops and
 * every draw here composites into the frame Fast3D opened. On handoff back to Fast3D,
 * Fast3D re-asserts its own VAO/shader before it draws, so state left by this backend is
 * harmless (spec §7 risk table).
 *
 * ★ SKELETON SCOPE (Phase 1, SPEC §4 step 1): the whole HAL surface is implemented so S1
 * (mesh build) and S2 (material + draw) can migrate without reopening the API. World
 * materials use ONE generic shader (vertex colour * [texture|prim], optional fog); the
 * per-combine shader-variant set is S2's job. Dynamic geometry reuses the same shader via
 * a float vertex layout; 2D reuses it via an ortho projection.
 */
#if defined(PLATFORM_PORT) && !defined(PLATFORM_3DS)

#include "turok_gfx.h"

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#include "glad/glad.h"

/* ============================ handle tables ============================ */
typedef struct { GLuint vbo, ibo; GLsizei index_count; uint64_t hash; int used; } GlMesh;
typedef struct { GLuint tex; int w, h; uint64_t hash; int used; } GlTex;

static GlMesh *s_meshes; static int s_nmesh, s_capmesh;
static GlTex  *s_textures; static int s_ntex, s_captex;

static GLuint s_vao, s_dyn_vbo;
static GLuint s_prog;
static GLint  s_u_mvp, s_u_texScale, s_u_fogMul, s_u_fogOff, s_u_useFog,
              s_u_useTex, s_u_prim, s_u_env, s_u_fogColor, s_u_tex, s_u_alphaRef, s_u_opaque;
static int    s_inited;

/* shader state */
static float  s_proj[16];
static float  s_mvstack[32][16];
static int    s_mvdepth;
static int    s_cur_eye;
static float  s_alphaRef;
static int    s_opaque;   /* 1 = opaque render mode: force fragment alpha 1 (N64 opaque CFB) */
static uint8_t s_fog_rgba[4];
static int16_t s_fog_mul, s_fog_off;

/* material state dedup (perf item Q1 + the §16 style state-shadow) */
static TGfxMaterialKey s_bound_key;
static int s_bound_valid;

/* ============================ helpers ============================ */
static void mat_identity(float *m) {
    memset(m, 0, 16 * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

/* out = a * b (column-major, matches GLSL mat4 * vec4) */
static void mat_mul(float *out, const float *a, const float *b) {
    float t[16];
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
            t[c * 4 + r] = s;
        }
    memcpy(out, t, sizeof t);
}

static GLuint compile(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024]; glGetShaderInfoLog(s, sizeof log, NULL, log);
        fprintf(stderr, "[tgfx_gl] shader compile failed: %s\n", log);
        glDeleteShader(s); return 0;
    }
    return s;
}

static GLuint build_program(void) {
    static const char *VS =
        "#version 130\n"
        "in vec3 a_pos;\n"
        "in vec2 a_uv;\n"
        "in vec4 a_color;\n"
        "uniform mat4 u_mvp;\n"
        "uniform vec2 u_texScale;\n"
        "uniform float u_fogMul, u_fogOff;\n"
        "uniform int u_useFog;\n"
        "out vec2 v_uv;\n"
        "out vec4 v_color;\n"
        "out float v_fog;\n"
        "void main(){\n"
        "  v_uv = a_uv * u_texScale;\n"
        "  v_color = a_color;\n"
        "  vec4 p = u_mvp * vec4(a_pos, 1.0);\n"
        "  v_fog = clamp(p.z / p.w * u_fogMul + u_fogOff, 0.0, 1.0);\n"
        "  gl_Position = p;\n"
        "}\n";
    static const char *FS =
        "#version 130\n"
        "in vec2 v_uv;\n"
        "in vec4 v_color;\n"
        "in float v_fog;\n"
        "uniform sampler2D u_tex;\n"
        "uniform int u_useTex;\n"
        "uniform int u_useFog;\n"
        "uniform vec4 u_prim;\n"
        "uniform vec4 u_env;\n"
        "uniform vec4 u_fogColor;\n"
        "uniform float u_alphaRef;\n"
        "uniform int u_opaque;\n"
        "out vec4 fragColor;\n"
        "void main(){\n"
        "  vec4 c = v_color;\n"
        "  if (u_useTex == 1) c *= texture(u_tex, v_uv);\n"
        "  else c *= u_prim;\n"
        "  if (u_opaque == 1) c.a = 1.0;\n"   /* opaque world: full CFB alpha, like Fast3D */
        "  if (u_alphaRef > 0.0 && c.a < u_alphaRef) discard;\n"
        "  if (u_useFog == 1) c.rgb = mix(c.rgb, u_fogColor.rgb, v_fog);\n"
        "  fragColor = c;\n"
        "}\n";
    GLuint vs = compile(GL_VERTEX_SHADER, VS);
    GLuint fs = compile(GL_FRAGMENT_SHADER, FS);
    if (!vs || !fs) return 0;
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glBindAttribLocation(p, 0, "a_pos");
    glBindAttribLocation(p, 1, "a_uv");
    glBindAttribLocation(p, 2, "a_color");
    glLinkProgram(p);
    GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024]; glGetProgramInfoLog(p, sizeof log, NULL, log);
        fprintf(stderr, "[tgfx_gl] program link failed: %s\n", log);
        glDeleteProgram(p); return 0;
    }
    glDeleteShader(vs); glDeleteShader(fs);
    return p;
}

/* ============================ lifecycle ============================ */
const char *tgfx_backend_name(void) { return "OpenGL"; }

void tgfx_init(void) {
    if (s_inited) return;
    s_inited = 1;
    s_prog = build_program();
    if (s_prog) {
        s_u_mvp      = glGetUniformLocation(s_prog, "u_mvp");
        s_u_texScale = glGetUniformLocation(s_prog, "u_texScale");
        s_u_fogMul   = glGetUniformLocation(s_prog, "u_fogMul");
        s_u_fogOff   = glGetUniformLocation(s_prog, "u_fogOff");
        s_u_useFog   = glGetUniformLocation(s_prog, "u_useFog");
        s_u_useTex   = glGetUniformLocation(s_prog, "u_useTex");
        s_u_prim     = glGetUniformLocation(s_prog, "u_prim");
        s_u_env      = glGetUniformLocation(s_prog, "u_env");
        s_u_fogColor = glGetUniformLocation(s_prog, "u_fogColor");
        s_u_tex      = glGetUniformLocation(s_prog, "u_tex");
        s_u_alphaRef = glGetUniformLocation(s_prog, "u_alphaRef");
        s_u_opaque   = glGetUniformLocation(s_prog, "u_opaque");
    }
    /* One VAO owns the stream/attribute layout, re-specified per draw from the bound VBO
     * (a VAO captures the buffer binding at glVertexAttribPointer time, so re-issuing the
     * pointers after binding the right VBO is what actually wires the stream). */
    glGenVertexArrays(1, &s_vao);
    glGenBuffers(1, &s_dyn_vbo);

    mat_identity(s_proj);
    s_mvdepth = 0;
    mat_identity(s_mvstack[0]);
    s_bound_valid = 0;
    for (int i = 0; i < 4; i++) s_fog_rgba[i] = 0;
    fprintf(stderr, "[tgfx] OpenGL backend ready (prog=%u)\n", (unsigned)s_prog);
}

void tgfx_shutdown(void) {
    if (!s_inited) return;
    if (s_prog) glDeleteProgram(s_prog);
    if (s_vao) glDeleteVertexArrays(1, &s_vao);
    if (s_dyn_vbo) glDeleteBuffers(1, &s_dyn_vbo);
    for (int i = 0; i < s_nmesh; i++) if (s_meshes[i].used) {
        glDeleteBuffers(1, &s_meshes[i].vbo);
        if (s_meshes[i].ibo) glDeleteBuffers(1, &s_meshes[i].ibo);
    }
    for (int i = 0; i < s_ntex; i++) if (s_textures[i].used) glDeleteTextures(1, &s_textures[i].tex);
    s_inited = 0;
}

/* Fast3D owns the GL context and the frame; nothing to do here. */
void tgfx_begin_frame(void) { if (!s_inited) tgfx_init(); }
void tgfx_end_frame(void) { /* present is Fast3D's gfx_end_frame */ }
void tgfx_set_eye(int eye) { s_cur_eye = eye; }
void tgfx_clear(int color, int depth, const uint8_t rgba[4]) {
    glClearColor(rgba[0] / 255.0f, rgba[1] / 255.0f, rgba[2] / 255.0f, rgba[3] / 255.0f);
    GLbitfield bits = 0;
    if (color) bits |= GL_COLOR_BUFFER_BIT;
    if (depth) bits |= GL_DEPTH_BUFFER_BIT;
    glClear(bits);
}
void tgfx_clear_depth_rect(int x0, int y0, int x1, int y1) {
    glEnable(GL_SCISSOR_TEST);
    glScissor(x0, y0, x1 - x0, y1 - y0);
    glClear(GL_DEPTH_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
}
void tgfx_set_viewport(int x, int y, int w, int h) { glViewport(x, y, w, h); }
void tgfx_set_scissor(int x, int y, int w, int h) {
    if (w <= 0 || h <= 0) { glDisable(GL_SCISSOR_TEST); return; }
    glEnable(GL_SCISSOR_TEST);
    glScissor(x, y, w, h);
}

/* ============================ transforms ============================ */
void tgfx_set_projection(const float m[16]) { memcpy(s_proj, m, sizeof s_proj); }
void tgfx_load_matrix(const float m[16]) { memcpy(s_mvstack[s_mvdepth], m, sizeof s_mvstack[0]); }
void tgfx_mul_matrix(const float m[16]) { mat_mul(s_mvstack[s_mvdepth], s_mvstack[s_mvdepth], m); }
void tgfx_push_matrix(void) {
    if (s_mvdepth + 1 < 32) { memcpy(s_mvstack[s_mvdepth + 1], s_mvstack[s_mvdepth], 16 * sizeof(float)); s_mvdepth++; }
}
void tgfx_pop_matrix(void) { if (s_mvdepth > 0) s_mvdepth--; }

/* Decode an N64 `Mtx` (libultra PR/gbi.h: `long m[4][4]`) into a float[16] in Fast3D's matrix
 * layout. The N64 Mtx is NOT 16 contiguous s15.16 words: the FIRST 8 words are the integer
 * portion and the LAST 8 are the fraction portion, with two 16-bit elements packed per word
 * (high half = left element, low half = right). This mirrors gfx_pc.cpp gfx_sp_matrix's
 * GBI_FLOATS-disabled decode exactly, so the HAL's projection/modelview stack follows the same
 * numbers Fast3D uses. out[i*4+j] corresponds to that decode's matrix[i][j]; the HAL's
 * mat_mul(s_proj, s_mv) then reproduces Fast3D's MP = modelview * P (see finding). */
static void n64mtx_to_float(const void *mtx, float *out) {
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
void tgfx_set_lights(const TGfxLight *l, int n, const uint8_t ambient[3]) {
    /* Skeleton: lighting is folded into shade/vertex colour by the game for the world
     * path; dynamic per-vertex lights land with S2's LIT material variants. */
    (void)l; (void)n; (void)ambient;
}
void tgfx_set_fog(const uint8_t rgba[4], int16_t fm, int16_t fo) {
    memcpy(s_fog_rgba, rgba, 4);
    s_fog_mul = fm; s_fog_off = fo;
}

/* ============================ textures ============================ */
TGfxTex tgfx_tex_create(int w, int h, TGfxTexFmt fmt, const void *texels, uint64_t content_hash) {
    if (!s_inited) tgfx_init();
    TGfxTex h2 = tgfx_tex_lookup(content_hash);
    if (h2 != TGFX_NULL) return h2;
    if (getenv("TUROK_TEX_CENSUS")) fprintf(stderr, "[texcensus] create w=%d h=%d fmt=%d hash=%llx\n", w, h, (int)fmt, (unsigned long long)content_hash);
    /* SKELETON: upload as RGBA8 / 16-bit luminance from the resolved bytes; the exact
     * RGBA16/IA8/I8 decode is S2's texture-loader seam. */
    if (s_ntex == s_captex) {
        int nc = s_captex ? s_captex * 2 : 128;
        GlTex *nt = (GlTex *)realloc(s_textures, nc * sizeof(GlTex));
        if (!nt) return TGFX_NULL;
        s_textures = nt; s_captex = nc;
    }
    int id = s_ntex++;
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    GLint ifmt = (fmt == TGFX_TF_IA8 || fmt == TGFX_TF_I8) ? GL_R8 : GL_RGBA8;
    GLenum efmt = (fmt == TGFX_TF_IA8 || fmt == TGFX_TF_I8) ? GL_RED : GL_RGBA;
    glTexImage2D(GL_TEXTURE_2D, 0, ifmt, w, h, 0, efmt, GL_UNSIGNED_BYTE, texels);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    s_textures[id].tex = tex; s_textures[id].w = w; s_textures[id].h = h;
    s_textures[id].hash = content_hash; s_textures[id].used = 1;
    return (TGfxTex)(id + 1);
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
    glDeleteTextures(1, &s_textures[i].tex);
    s_textures[i].used = 0;
}

/* ============================ meshes ============================ */
TGfxMesh tgfx_mesh_create(const TGfxVtxN64 *v, int nv, const uint16_t *idx, int ni, uint64_t content_hash) {
    if (!s_inited) tgfx_init();
    TGfxMesh h = tgfx_mesh_lookup(content_hash);
    if (h != TGFX_NULL) return h;
    if (s_nmesh == s_capmesh) {
        int nc = s_capmesh ? s_capmesh * 2 : 256;
        GlMesh *nm = (GlMesh *)realloc(s_meshes, nc * sizeof(GlMesh));
        if (!nm) return TGFX_NULL;
        s_meshes = nm; s_capmesh = nc;
    }
    int id = s_nmesh++;
    glGenBuffers(1, &s_meshes[id].vbo);
    glBindBuffer(GL_ARRAY_BUFFER, s_meshes[id].vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)nv * sizeof(TGfxVtxN64)), v, GL_STATIC_DRAW);
    GLuint ibo = 0;
    if (ni > 0 && idx) {
        glGenBuffers(1, &ibo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)((size_t)ni * sizeof(uint16_t)), idx, GL_STATIC_DRAW);
    }
    s_meshes[id].ibo = ibo;
    s_meshes[id].index_count = (GLsizei)ni;
    s_meshes[id].hash = content_hash;
    s_meshes[id].used = 1;
    return (TGfxMesh)(id + 1);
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
    glDeleteBuffers(1, &s_meshes[i].vbo);
    if (s_meshes[i].ibo) glDeleteBuffers(1, &s_meshes[i].ibo);
    s_meshes[i].used = 0;
}

/* Map a material key's render mode (1:1 with geometry.h's render-mode ids, see
 * turok_gfx.h) to GL blend/depth/alpha-test. Grouped by N64 semantics:
 *   OPA*  -> no blend, depth test+write
 *   XLU*  -> src-alpha blend, depth test, NO depth write (unless Z_UPD)
 *   CLD*  -> src-alpha blend, depth test, no depth write (cloud/coverage)
 *   EDGE  -> src-alpha blend + alpha-test cutout, depth test+write
 *   NOOP  -> neither blend nor depth (invisible; the draw should be skipped)
 * Decal modes (DECAL) use a small polygon-offset in N64; the depth-bias equivalent
 * is a follow-up once S2 draws (the world path uses SURF/INTER, not DECAL, today). */
static void apply_render_state(TGfxRender rm) {
    s_opaque = 0;
    switch (rm) {
        /* ---- opaque ---- */
        case TGFX_RM_FOG_SHADE_A_OPA_DECAL:
        case TGFX_RM_FOG_SHADE_A_OPA_INTER_AA:
        case TGFX_RM_FOG_SHADE_A_OPA_INTER_RA:
        case TGFX_RM_FOG_SHADE_A_OPA_SURF_AA:
        case TGFX_RM_FOG_SHADE_A_OPA_SURF_RA:
            glDisable(GL_BLEND); glEnable(GL_DEPTH_TEST); glDepthMask(GL_TRUE); s_alphaRef = 0.0f; s_opaque = 1; break;

        /* ---- alpha blended, depth-test, no depth write ---- */
        case TGFX_RM_PASS_XLU_SURF:
        case TGFX_RM_FOG_SHADE_A_XLU_SURF:
        case TGFX_RM_PASS_ZB_XLU_SURF:
        case TGFX_RM_FOG_SHADE_A_XLU_DECAL:
        case TGFX_RM_XLU_INTER:
        case TGFX_RM_XLU_SURF:
        case TGFX_RM_ZB_XLU_DECAL:
        case TGFX_RM_PCL_SURF_BLEND:
        case TGFX_RM_XLU_SURF_NODEPTH:
            glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glEnable(GL_DEPTH_TEST); glDepthMask(GL_FALSE); s_alphaRef = 0.0f; break;

        /* ---- alpha blended WITH depth write (Z_UPD) ---- */
        case TGFX_RM_FOG_SHADE_A_XLU_SURF_ZUPD:
            glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glEnable(GL_DEPTH_TEST); glDepthMask(GL_TRUE); s_alphaRef = 0.0f; break;

        /* ---- cloud / coverage ---- */
        case TGFX_RM_PASS_ZB_CLD_SURF:
        case TGFX_RM_ZB_CLD_SURF:
        case TGFX_RM_CLD_SURF:
        case TGFX_RM_FOG_SHADE_A_ZB_CLD_SURF:
            glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glEnable(GL_DEPTH_TEST); glDepthMask(GL_FALSE); s_alphaRef = 0.0f; break;

        /* ---- alpha-test masked cutout ---- */
        case TGFX_RM_FOG_SHADE_A_TEX_EDGE:
        case TGFX_RM_TEX_EDGE:
            glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glEnable(GL_DEPTH_TEST); glDepthMask(GL_TRUE); s_alphaRef = 0.5f; break;
        case TGFX_RM_TEX_EDGE_NODEPTH:
            glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glDisable(GL_DEPTH_TEST); glDepthMask(GL_FALSE); s_alphaRef = 0.5f; break;

        /* ---- 2D ---- */
        case TGFX_RM_PASS_XLU_SURF_2D:
        case TGFX_RM_PASS_CLD_SURF_2D:
            glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glDisable(GL_DEPTH_TEST); glDepthMask(GL_FALSE); s_alphaRef = 0.0f; break;

        /* ---- invisible ---- */
        case TGFX_RM_NOOP:
        case TGFX_RM_VISCVG:
            glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDepthMask(GL_FALSE); s_alphaRef = 0.0f; break;

        default:
            glDisable(GL_BLEND); glEnable(GL_DEPTH_TEST); glDepthMask(GL_TRUE); s_alphaRef = 0.0f; break;
    }
}

static void attribs_static(void) {
    glEnableVertexAttribArray(0); glEnableVertexAttribArray(1); glEnableVertexAttribArray(2);
    glVertexAttribPointer(0, 3, GL_SHORT,         GL_FALSE, 16, (void*)0);
    glVertexAttribPointer(1, 2, GL_SHORT,         GL_FALSE, 16, (void*)8);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE,  16, (void*)12);
}
static void attribs_dyn(void) {
    glEnableVertexAttribArray(0); glEnableVertexAttribArray(1); glEnableVertexAttribArray(2);
    glVertexAttribPointer(0, 3, GL_FLOAT,         GL_FALSE, 24, (void*)0);
    glVertexAttribPointer(1, 2, GL_FLOAT,         GL_FALSE, 24, (void*)12);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE,  24, (void*)20);
}

/* Upload current MVP + common uniforms. */
static void set_frame_uniforms(const TGfxMaterial *m, float texscale_s, float texscale_t, int use_tex) {
    float mvp[16];
    mat_mul(mvp, s_proj, s_mvstack[s_mvdepth]);
    glUseProgram(s_prog);
    if (s_u_mvp >= 0) glUniformMatrix4fv(s_u_mvp, 1, GL_FALSE, mvp);
    if (s_u_texScale >= 0) glUniform2f(s_u_texScale, texscale_s, texscale_t);
    if (s_u_useTex >= 0) glUniform1i(s_u_useTex, use_tex);
    if (m) {
        if (s_u_prim >= 0) glUniform4f(s_u_prim, m->prim[0] / 255.0f, m->prim[1] / 255.0f, m->prim[2] / 255.0f, m->prim[3] / 255.0f);
        if (s_u_env  >= 0) glUniform4f(s_u_env,  m->env[0] / 255.0f,  m->env[1] / 255.0f,  m->env[2] / 255.0f,  m->env[3] / 255.0f);
    }
    int fog = (m && (m->key.flags & TGFX_MF_FOG)) ? 1 : 0;
    if (s_u_alphaRef >= 0) glUniform1f(s_u_alphaRef, s_alphaRef);
    if (s_u_opaque >= 0) glUniform1i(s_u_opaque, s_opaque);
    if (s_u_useFog >= 0) glUniform1i(s_u_useFog, fog);
    if (fog) {
        if (s_u_fogMul >= 0) glUniform1f(s_u_fogMul, s_fog_mul / 256.0f);
        if (s_u_fogOff >= 0) glUniform1f(s_u_fogOff, s_fog_off / 256.0f);
        if (s_u_fogColor >= 0) glUniform4f(s_u_fogColor, s_fog_rgba[0] / 255.0f, s_fog_rgba[1] / 255.0f, s_fog_rgba[2] / 255.0f, 1.0f);
    }
}

void tgfx_bind_material(const TGfxMaterial *m) {
    if (!m) return;
    if (s_bound_valid && memcmp(&s_bound_key, &m->key, sizeof(TGfxMaterialKey)) == 0) return;
    s_bound_key = m->key;
    s_bound_valid = 1;
    apply_render_state((TGfxRender)m->key.render);
    GLuint tex = 0;
    int use_tex = 0;
    if (m->tex != TGFX_NULL) {
        int ti = (int)m->tex - 1;
        if (ti >= 0 && ti < s_ntex && s_textures[ti].used) { tex = s_textures[ti].tex; use_tex = 1; }
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    if (s_u_tex >= 0) { glUseProgram(s_prog); glUniform1i(s_u_tex, 0); }
    set_frame_uniforms(m, m->tex_scale_s, m->tex_scale_t, use_tex);
}

void tgfx_draw_mesh(TGfxMesh m) {
    int i = (int)m - 1;
    if (i < 0 || i >= s_nmesh || !s_meshes[i].used) return;
    if (!s_prog) return;
    glBindVertexArray(s_vao);
    glBindBuffer(GL_ARRAY_BUFFER, s_meshes[i].vbo);
    attribs_static();
    if (s_meshes[i].ibo) {
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s_meshes[i].ibo);
        glDrawElements(GL_TRIANGLES, s_meshes[i].index_count, GL_UNSIGNED_SHORT, (void*)0);
    }
    glBindVertexArray(0);
}

/* ============================ native draw transport (S2) ============================
 * Render one staged world section using an MVP supplied by the interpreter (Fast3D's live
 * rsp.MP_matrix). mp is a row-major float[4][4] flattened (mp[c*4+r] == MP[c][r]); uploaded
 * with GL_FALSE (column-major) so GLSL sees M[c][r] == MP[c][r] and out[r] = Σ_c MP[c][r]*v[c]
 * — bit-for-bit the same clip-space vertex Fast3D computes (see findings/game-fed-transform-seam). */
int tgfx_native_draw_supported(void) { return 1; }

void tgfx_draw_mesh_mvp(TGfxMesh m, const TGfxMaterial *mat, const float *mp) {
    int i = (int)m - 1;
    if (!s_inited) tgfx_init();
    if (!s_prog) return;
    if (mat) tgfx_bind_material(mat);   /* render state + texture + prim/env (dedups on key) */
    glUseProgram(s_prog);
    if (s_u_mvp >= 0 && mp) glUniformMatrix4fv(s_u_mvp, 1, GL_FALSE, mp);
    if (i < 0 || i >= s_nmesh || !s_meshes[i].used) return;
    glBindVertexArray(s_vao);
    glBindBuffer(GL_ARRAY_BUFFER, s_meshes[i].vbo);
    attribs_static();
    if (s_meshes[i].ibo) {
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s_meshes[i].ibo);
        glDrawElements(GL_TRIANGLES, s_meshes[i].index_count, GL_UNSIGNED_SHORT, (void*)0);
    }
    glBindVertexArray(0);
}

/* ============================ dynamic geometry ============================ */
static TGfxVtxDyn *s_dyn; static int s_dyn_n, s_dyn_cap;
TGfxVtxDyn *tgfx_dyn_alloc(int nv) {
    if (nv <= 0) return NULL;
    if (s_dyn_n + nv > s_dyn_cap) {
        int nc = (s_dyn_n + nv) * 2;
        TGfxVtxDyn *nd = (TGfxVtxDyn *)realloc(s_dyn, nc * sizeof(TGfxVtxDyn));
        if (!nd) return NULL;
        s_dyn = nd; s_dyn_cap = nc;
    }
    TGfxVtxDyn *p = &s_dyn[s_dyn_n];
    s_dyn_n += nv;
    return p;
}
void tgfx_dyn_draw(const TGfxVtxDyn *v, int nv, int prim) {
    if (!s_prog || nv <= 0 || !v) return;
    glBindVertexArray(s_vao);
    glBindBuffer(GL_ARRAY_BUFFER, s_dyn_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)nv * sizeof(TGfxVtxDyn)), v, GL_STREAM_DRAW);
    attribs_dyn();
    GLenum mode = (prim == TGFX_PRIM_STRIP) ? GL_TRIANGLE_STRIP
                 : (prim == TGFX_PRIM_QUADS) ? GL_TRIANGLES : GL_TRIANGLES;
    if (prim == TGFX_PRIM_QUADS) {
        /* expand quads to tris (skeleton: caller passes 4nv verts) */
        glDrawArrays(GL_TRIANGLES, 0, nv);
    } else {
        glDrawArrays(mode, 0, nv);
    }
    glBindVertexArray(0);
    s_dyn_n = 0;
}
void tgfx_draw_lines(const TGfxVtxDyn *v, int nv, float width_px) {
    if (nv <= 0 || !v) return;
    glLineWidth(width_px > 0 ? width_px : 1.0f);
    tgfx_dyn_draw(v, nv, TGFX_PRIM_STRIP);   /* callers pass line-strip vertex pairs */
}

/* ============================ 2D ============================ */
static int s_2d_w, s_2d_h;
void tgfx_2d_begin(int w, int h) {
    s_2d_w = w; s_2d_h = h;
    float o[16]; mat_identity(o);
    o[0] = 2.0f / (float)w; o[5] = -2.0f / (float)h; o[10] = 0.0f;
    o[12] = -1.0f; o[13] = 1.0f;
    tgfx_set_projection(o);       /* ortho projection */
    mat_identity(s_mvstack[s_mvdepth]);   /* pixel-space modelview = identity */
}
static void emit_quad(TGfxTex t, float x, float y, float w, float h,
                      float u0, float v0, float u1, float v1, const uint8_t rgba[4], TGfxRender rm) {
    TGfxVtxN64 vtx[4];
    float x1 = x + w, y1 = y + h;
    const float pos[4][3] = {{x,y,0},{x1,y,0},{x,y1,0},{x1,y1,0}};
    const float uv[4][2]  = {{u0,v0},{u1,v0},{u0,v1},{u1,v1}};
    for (int i = 0; i < 4; i++) {
        vtx[i].x = (int16_t)pos[i][0]; vtx[i].y = (int16_t)pos[i][1]; vtx[i].z = 0;
        vtx[i].flag = 0;
        vtx[i].s = (int16_t)(uv[i][0] * 32.0f);
        vtx[i].t = (int16_t)(uv[i][1] * 32.0f);
        memcpy(vtx[i].cn.rgba, rgba, 4);
    }
    TGfxMaterial m; memset(&m, 0, sizeof m);
    m.key.render = (uint16_t)rm; m.tex = t; m.tex_scale_s = 1.0f / 32.0f; m.tex_scale_t = 1.0f / 32.0f;
    memcpy(m.prim, rgba, 4);
    tgfx_bind_material(&m);
    /* draw 2 triangles directly through the static VAO with a tiny VBO */
    glBindVertexArray(s_vao);
    glBindBuffer(GL_ARRAY_BUFFER, s_dyn_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof vtx, vtx, GL_STREAM_DRAW);
    attribs_static();
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
}
void tgfx_2d_quad(TGfxTex t, float x, float y, float w, float h,
                  float u0, float v0, float u1, float v1, const uint8_t rgba[4], TGfxRender rm) {
    emit_quad(t, x, y, w, h, u0, v0, u1, v1, rgba, rm);
}
void tgfx_2d_fill(float x, float y, float w, float h, const uint8_t rgba[4], TGfxRender rm) {
    emit_quad(TGFX_NULL, x, y, w, h, 0, 0, 0, 0, rgba, rm);
}
void tgfx_2d_end(void) { /* batched immediately in the skeleton */ }
void tgfx_fullscreen_tint(const uint8_t rgba[4]) {
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    tgfx_2d_begin(320, 240);
    tgfx_2d_fill(0, 0, 320, 240, rgba, TGFX_RM_PASS_XLU_SURF_2D);
}

/* ============================ render targets / queries ============================ */
TGfxRT tgfx_rt_create(int w, int h) { (void)w; (void)h; return TGFX_NULL; }
void   tgfx_rt_bind(TGfxRT rt) { (void)rt; }
TGfxTex tgfx_rt_texture(TGfxRT rt) { (void)rt; return TGFX_NULL; }
int    tgfx_occlusion_visible(float sx, float sy, float depth) { (void)sx; (void)sy; (void)depth; return 1; }

#endif /* PLATFORM_PORT && !PLATFORM_3DS */
