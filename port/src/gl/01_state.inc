/* === 01_state.inc -- part of tgfx_gl.c (SINGLE TRANSLATION UNIT). ===
 * GL object tables (meshes, textures), file-scope draw state and the matrix helpers.
 * Not a header; the include order in the host file is load-bearing. */
/* ============================ handle tables ============================ */
typedef struct { GLuint vbo, ibo; GLsizei index_count; uint64_t hash; int used;
                 int refs;   /* owners sharing this content hash (dedup) */
                 /* object-space AABB, for the near-plane straddle test */
                 float mn[3], mx[3];
                 /* CPU copy for the near clipper: a straddling section cannot be handed to GL
                  * as-is (a vertex behind the eye sweeps a full-screen triangle) and the clip
                  * interpolates attributes, so vertices and indices stay resident. */
                 TGfxVtxN64 *verts; int nverts;
                 uint16_t   *indices; int nindices; } GlMesh;
typedef struct { GLuint tex; int w, h; uint64_t hash; int used; int refs;
                 /* decoded texel-alpha range (read by the dynamic-draw log) */
                 int amin, amax; } GlTex;

static GlMesh *s_meshes; static int s_nmesh, s_capmesh;
static GlTex  *s_textures; static int s_ntex, s_captex;

static GLuint s_vao, s_dyn_vbo;
static GLuint s_prog;
static GLint  s_u_mvp, s_u_texScale, s_u_fogMul, s_u_fogOff, s_u_useFog,
              s_u_useTex, s_u_prim, s_u_env, s_u_fogColor, s_u_tex, s_u_alphaRef, s_u_opaque,
              s_u_tex1, s_u_useTex1,
              s_u_lit, s_u_nlights, s_u_ambient, s_u_lcoeff, s_u_lcol, s_u_cc, s_u_edge, s_u_amask,
              s_u_2cyc,
              s_u_lod, s_u_primlod, s_u_idc, s_u_fogvis, s_u_texgen, s_u_lookat, s_u_shadeGain,
              s_u_texQ, s_u_uvStep, s_u_qlit, s_u_qfog, s_u_uvBias, s_u_edgeref;

/* Fragment-shader constants (the shader keeps the matching uniforms): shade gain 1, alpha-edge
 * threshold 0.19 (the RDP's TEX_EDGE coverage rule). UVs are always quantised (u_texQ); lit and fog
 * truncation are off. */
#define TGFX_GL_EDGE_REF 0.19f
/* Look-at axes for texgen (see tgfx_native_set_lookat). s_tg_valid is 0 until the first native
 * marker publishes them; the texgen branch is then skipped and the mesh's own texcoords sample. */
static int    s_tg_valid;
static float  s_lookat[2][3];
static int    s_inited;
/* The two alpha-coverage rules are not expressible as a render-mode id, so they are tracked
 * separately from the key:
 *  - texture edge (CVG_X_ALPHA): the RM_*_TEX_EDGE modes (ids 6/17/18) set it in their
 *    OTHERMODE_L word (`CVG_X_ALPHA | ALPHA_CVG_SEL | ZMODE_OPA | TEX_EDGE` in u64inc/gbi.h).
 *    The rule is `if (a > 0.19) a = 1.0; else discard;` on the combiner output alpha.
 *  - alpha threshold (G_AC_THRESHOLD, set by the MATERIAL_MASK path in DrawSection):
 *    `if (a < 8.0/256.0) discard;` on the combiner output.
 * (vault: turok/findings/tex-edge-rule-corrected) */
static int    s_tex_edge;

/* per-draw light state handed in by the engine (N64 light coefficients) */
static int   s_lit_n;                    /* number of DIRECTIONAL lights (ambient excluded) */
static float s_lit_coeff[8][3];
static float s_lit_col[8][3];
static float s_lit_amb[3];

/* shader state */
static float  s_proj[16];
static float  s_mvstack[32][16];
static int    s_mvdepth;
static int    s_cur_eye;
static float  s_alphaRef;
static int    s_opaque;   /* 1 = opaque render mode: force fragment alpha 1 (N64 opaque CFB) */
static float  s_fog_rgba[4];
static int16_t s_fog_mul, s_fog_off;

/* Game-fed backend clip rect (set in CCamera__DisplayListSetup, applied at the native world
 * draw). A zero width or height means unset. */
static int s_vp[4];
static int s_sc[4];

/* Material state dedup. The shadow covers everything the bind touches, not just the render-state
 * key: a section's texture handle and texcoord scale vary independently of (combine, render,
 * flags), so comparing the key alone would skip the texture rebind for every section after the
 * first and sample the first section's texture for the whole frame. */
static TGfxMaterialKey s_bound_key;
static TGfxTex s_bound_tex;
static TGfxTex s_bound_tex1;
static float   s_bound_ts, s_bound_tt;
static int s_bound_valid;

/* Whether the native shader program is the one bound on the GL context. Cleared by
 * tgfx_note_pipeline_lost() when another renderer binds its own program, so the next native draw
 * rebinds. */
static int s_native_prog_bound;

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

