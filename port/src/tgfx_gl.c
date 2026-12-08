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
#include "turok_statetrace.h"

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#include "glad/glad.h"

/* ============================ handle tables ============================ */
typedef struct { GLuint vbo, ibo; GLsizei index_count; uint64_t hash; int used;
                 int refs;   /* PD-revision 4: owners sharing this content hash (dedup) */
                 /* PD-revision 3: object-space AABB, for the near-plane straddle test. */
                 float mn[3], mx[3];
                 /* PD-revision 3 CONSUMER: the CPU copy the near-clipper needs. A straddling
                  * section cannot be handed to GL/PICA as-is (a vertex behind the eye sweeps a
                  * garbage full-screen triangle: measured 108 481 px of error at warp 0, mesh 7,
                  * whose AABB has wmin=-153), and the clip has to interpolate attributes, so the
                  * vertices + indices stay resident here. */
                 TGfxVtxN64 *verts; int nverts;
                 uint16_t   *indices; int nindices; } GlMesh;
typedef struct { GLuint tex; int w, h; uint64_t hash; int used; int refs;
                 /* GBI-free S2 alpha audit (TUROK_NATIVE_ALPHALOG): the decoded texel-alpha
                  * range, so a "card renders opaque" artifact can be attributed to the decode
                  * path (alpha arrives 255 everywhere) vs the shader's alpha pipe. */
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

/* TUROK_NATIVE_QUANT bitmask (A/B lever): 1 int shade truncation, 2 uint8 fog truncation,
 * 4 1/32-texel UV truncation. ★ DEFAULT 0 (off): the faithful per-vertex quantization was
 * MEASURED slightly WORSE than the float path against the GBI oracle (w0 4.46->4.53,
 * w2000 3.63->3.69, w6000 3.65->3.70 mae; finding texture-set-parity-and-residual-quantization.md),
 * so the residual is not quantization. Set =7 to render the faithful variant. */
static int quant_mask(void) {
    static int s_m = -1;
    /* ★ DEFAULT = 4 (UV quantizer ON, shade/fog truncation OFF). Bit 4 was OFF when this lever
     * landed, because at that time `tex_q`/`tex_scale` did not mirror the RDP tile SHIFT and the
     * quantized path was therefore a different function than Fast3D's
     * (findings/s6-sky-residual-is-not-fog.md). The iter-55 shift fix put the shift into tex_scale,
     * and the quantizer is now net-POSITIVE on every scene measured (iter 72, mask s1,s2):
     * map mae 0.92 -> 0.90 (bad_pct 0.9775 -> 0.9753), sun 0.06 -> 0.05 (max_delta 2.46 -> 1.86),
     * w0 1.23 -> 1.21, w8000 unchanged. Fast3D ALWAYS quantizes UV per vertex
     * (port/fast3d/gfx_pc.cpp:1585-1586), so ON is the faithful default; bits 1/2 stay OFF (each one
     * measured worse, see the u_qlit comment in the shader). */
    if (s_m < 0) { const char *v = getenv("TUROK_NATIVE_QUANT"); s_m = v ? atoi(v) : 4; }
    return s_m;
}
/* GBI-free S2 LIGHTING-FLAG A/B LEVER (TUROK_NATIVE_LITOVERRIDE=0|1).
 *
 * WHY. The `map` residual's largest class is (cc=13 `G_CC_ROB_LIGHTED_TEXTURE`, rm=6 TEX_EDGE) — a
 * lit, alpha-tested world cutout (findings/p1-map-residual-is-lit-cutout-foliage-not-an-affine-
 * shift.md §2). Its interior pixels are DARKER on the native arm by a roughly constant ratio
 * (~0.78, same hue). In this combiner the colour is exactly `TEXEL0 * SHADE` (geometry.h:128-130),
 * and the fog term is already measured to match (findings/p1-fog-term-matches-and-the-prop-parity-
 * pixel-is-retracted.md), so the two remaining candidates are (a) our SHADE value and (b) whether
 * the reference applies lighting to this draw AT ALL: Fast3D keys shading off the LIVE
 * `rsp.geometry_mode & G_LIGHTING` bit (port/fast3d/gfx_pc.cpp:1587), while the native material
 * keys it off the section's `TGFX_MF_LIGHTING` flag captured at STAGE time — two different
 * sources for one bit. This lever forces the uniform either way so a single capture answers which.
 * -1 (unset) = ship behaviour: the material's own flag. Not an acceptance knob. */
static float shade_gain(void) {
    static float s_g = -1.0f;
    if (s_g < 0.0f) {
        const char *v = getenv("TUROK_NATIVE_SHADEGAIN");
        s_g = (v && v[0]) ? (float) atof(v) : 1.0f;
        if (s_g <= 0.0f) s_g = 1.0f;
        if (s_g != 1.0f) fprintf(stderr, "[tgfx_gl] SHADE GAIN %.4f (TUROK_NATIVE_SHADEGAIN)\n", s_g);
    }
    return s_g;
}
/* GBI-free S2 ALPHA-COVERAGE A/B LEVER (TUROK_NATIVE_EDGEREF=<float>, default 0.19).
 *
 * WHY. The `map` residual (mae 0.77 / 0.68 % bad, the last scene over the gate) is dominated by
 * ONE-PIXEL-WIDE edges (finding p1-map-residual-is-.../iter 73: 80 % of the failing population),
 * and a two-arm pixel probe at (183,18) (iter 91) shows the arms disagreeing about whether a
 * lit alpha-cutout fragment paints at all: the reference resolves the FAR surface behind it
 * (z24 3184238111) while the native arm keeps the cutout's fragment (z24 1625206739). A nearer
 * fragment is never overwritten by a farther one, so the reference must have DISCARDED that
 * fragment — the coverage rule (`c.a > 0.19 → 1.0, else discard`, gfx_opengl.cpp:539), not
 * geometry or depth, is what differs. The remaining question is whether the threshold VALUE or
 * the ALPHA fed to it differs, so make the threshold a measured lever instead of a constant.
 * Default = the reference's 0.19 (ships unchanged); a sweep ({0.0, 0.19, 0.5, 0.9}) answers it in
 * one capture each. Not an acceptance knob. */
static float native_edge_ref(void) {
    static float s_r = -1.0f;
    if (s_r < 0.0f) {
        const char *v = getenv("TUROK_NATIVE_EDGEREF");
        s_r = (v && v[0]) ? (float) atof(v) : 0.19f;
        if (s_r != 0.19f) fprintf(stderr, "[tgfx_gl] TEX_EDGE threshold %.3f (TUROK_NATIVE_EDGEREF)\n", (double) s_r);
    }
    return s_r;
}
/* ★★ SAMPLER A/B LEVERS — and the reason they must live HERE, not at texture-create time.
 *
 * `tgfx_bind_material` re-establishes BOTH filters from the material key on EVERY draw
 * (`TGFX_MF_TEX_POINT` → NEAREST, else bilinear + mip chain, see the block at the bottom of this
 * function). A lever applied once at `tgfx_tex_create` is therefore overwritten before the first
 * draw that uses the texture. MEASURED (iter 92): `TUROK_NATIVE_MAGFILTER=nearest`, alone and with
 * `TUROK_NATIVE_MINFILTER_OFF=1`, produced a BYTE-IDENTICAL A/B — `map` 0.77 / 0.6784 %, `w2000`
 * 0.97 / 0.0055 %, `max_delta` and `diff_pct` equal to 4 decimals — while a control lever read in
 * the shader uniform path (`TUROK_NATIVE_EDGEREF=0.0` on the same scene) moved `bad_pct`
 * 0.0055 → 0.0296 %. So this is the third instance of the iter-82/83 defect class: a lever that
 * cannot move, reported as a negative result (vault:
 * 50-tooling/a-check-whose-threshold-is-orders-of-magnitude-from-its-value-is-unreachable-not-passing).
 * Defaults reproduce the shipped sampler exactly.
 *
 * `TUROK_NATIVE_MIPBIAS=<float>` is the iter-91 follow-up probe: the `map` residual is an
 * alpha-test COVERAGE disagreement on thin cutout edges, the threshold value is provably optimal,
 * so the open question is the ALPHA fed to it — i.e. which mip level / filter kernel produced
 * `TEXEL0.a`. LOD bias moves the mip selection without touching uv, geometry or the combiner. */
static int native_mag_point(void) {
    static int s_m = -2;
    if (s_m == -2) {
        const char *v = getenv("TUROK_NATIVE_MAGFILTER");
        s_m = (v && v[0] && v[0] != '0') ? 1 : 0;
        if (s_m) fprintf(stderr, "[tgfx_gl] sampler MAG=NEAREST (TUROK_NATIVE_MAGFILTER)\n");
    }
    return s_m;
}
/* 0 = off; 1 = GL_NEAREST min (point, no mip — aliasing probe); 2 = GL_LINEAR min (bilinear, no
 * mip — the FAITHFUL twin of the reference's MIPMAP_DISABLED min filter, gfx_opengl.cpp:782). Mode
 * 2 is the matched arm for TUROK_GBI_NOMIP: both arms then sample level 0 bilinear, isolating the
 * residual to the mip path itself rather than to nearest-vs-bilinear. */
static int native_min_off(void) {
    static int s_o = -2;
    if (s_o == -2) {
        const char *v = getenv("TUROK_NATIVE_MINFILTER_OFF");
        if (!v || !v[0] || v[0] == '0') s_o = 0;
        else if (v[0] == '2' || v[0] == 'b' || v[0] == 'B') s_o = 2;  /* bilinear, no mip */
        else s_o = 1;                                                 /* nearest, no mip */
        if (s_o == 1) fprintf(stderr, "[tgfx_gl] sampler MIN=NEAREST/no-mip (TUROK_NATIVE_MINFILTER_OFF)\n");
        else if (s_o == 2) fprintf(stderr, "[tgfx_gl] sampler MIN=LINEAR/no-mip (TUROK_NATIVE_MINFILTER_OFF)\n");
    }
    return s_o;
}
static float native_mip_bias(void) {
    static float s_b = -999.0f;
    if (s_b < -900.0f) {
        const char *v = getenv("TUROK_NATIVE_MIPBIAS");
        s_b = (v && v[0]) ? (float) atof(v) : 0.0f;
        if (s_b != 0.0f) fprintf(stderr, "[tgfx_gl] LOD bias %+.2f (TUROK_NATIVE_MIPBIAS)\n", (double) s_b);
    }
    return s_b;
}
static int lit_override(void) {
    static int s_o = -2;
    if (s_o == -2) {
        const char *v = getenv("TUROK_NATIVE_LITOVERRIDE");
        s_o = (v && v[0]) ? atoi(v) : -1;
        if (s_o >= 0) fprintf(stderr, "[tgfx_gl] u_lit FORCED to %d (TUROK_NATIVE_LITOVERRIDE)\n", s_o);
    }
    return s_o;
}
/* GBI-free S2 texgen: the interpreter's live lookat axes (see tgfx_native_set_lookat).
 * `s_tg_valid` is 0 until the first native marker publishes them, and the texgen branch is
 * then skipped (the mesh's own texcoords sample, i.e. the pre-texgen behaviour). */
static int    s_tg_valid;
static float  s_lookat[2][3];
static int    s_inited;
/* GBI-free S2 — the two ALPHA-COVERAGE rules, both decoded from other_mode_l by Fast3D but
 * NOT expressible as a render-mode id, so they are tracked separately from the key:
 *  - texture edge (CVG_X_ALPHA): RM_*_TEX_EDGE (ids 6/17/18) set it in their OTHERMODE_L word
 *    (src/PR/tengine/u64inc/gbi.h:681-683 `CVG_X_ALPHA | ALPHA_CVG_SEL | ZMODE_OPA | TEX_EDGE`),
 *    Fast3D decodes `(other_mode_l & CVG_X_ALPHA) == CVG_X_ALPHA` (gfx_pc.cpp:1844) and applies
 *    `if (texel.a > 0.19) texel.a = 1.0; else discard;` on the COMBINER OUTPUT (gfx_opengl.cpp:524).
 *  - alpha threshold (G_AC_THRESHOLD, set by the MATERIAL_MASK path in DrawSection):
 *    `if (texel.a < 8.0/256.0) discard;` on the COMBINER OUTPUT (gfx_opengl.cpp:541).
 * Until this landed the TEX_EDGE rule was uploaded as a constant 0 (dead code) and the edge family
 * was instead discarded on `c.a < 0.5` — strictly wrong in both directions (it killed cutouts whose
 * combined alpha is between 0.19 and 0.5, and it kept ones whose raw texel was transparent). */
static int    s_tex_edge;

/* GBI-free S2: per-draw light state handed in by the interpreter (Fast3D-exact coefficients). */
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

/* GBI-free S4: the game-fed backend clip rect (set in CCamera__DisplayListSetup, applied at the
 * native world draw). 0 width/height = unset -> keep the interpreter's own state. */
static int s_vp[4];
static int s_sc[4];

/* material state dedup (perf item Q1 + the §16 style state-shadow).
 * ★ The shadow must cover EVERYTHING the bind touches, not just the render-state key: a section's
 * texture handle + texcoord scale vary independently of (combine, render, flags), so comparing the
 * key alone made the second and every later section skip the texture rebind and sample the FIRST
 * section's texture for the whole frame (uniform "one texel" colour, shade-only variation).
 * PD models this correctly by owning the texture refs inside the material, see
 * ../perfect_dark/port/include/pdgfx.h:100 "PdMaterial owns a precompiled TEV chain + texture refs +
 * state" - PD never dedups a material whose texture differs. */
static TGfxMaterialKey s_bound_key;
static TGfxTex s_bound_tex;
static TGfxTex s_bound_tex1;
static float   s_bound_ts, s_bound_tt;
static int s_bound_valid;

/* PD-revision 1: is the native shader program currently the one bound on the GL context?
 * Cleared by tgfx_note_pipeline_lost() whenever the Fast3D interpreter binds its own
 * program, so the next native draw rebinds instead of assuming it is still current. */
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
    /* GBI-free S2 shader. The vertex stage reproduces Fast3D's SHADE: when the material is LIT,
     * a_color.rgb holds the N64 normal (int8, [-128,127]) and the interpreter-supplied light
     * coefficients are dotted against it exactly as gfx_sp_vertex does; otherwise a_color is the
     * vertex colour. The fragment stage is a full 2-cycle N64 combiner evaluator driven by the
     * 16 selectors in g_turok_cc_selectors, matching Fast3D's gfx_generate_cc formula
     * (a-b)*c+d with its WRAP/clamp, then fog + alpha test. */
    static const char *VS =
        "#version 130\n"
        /* a_pos is vec4: the static/dyn paths supply 3 components (w defaults to 1), while the
         * CPU near-clip path supplies the CLIP position with its real w and an identity u_mvp,
         * so the eye-plane cut survives (w is what perspective interpolation and the fog factor
         * both divide by - a pre-divided NDC vertex would break both). */
        "in vec4 a_pos;\n"
        "in vec2 a_uv;\n"
        "in vec4 a_color;\n"
        "uniform mat4 u_mvp;\n"
        "uniform vec2 u_texScale;\n"
        /* PER-VERTEX UV QUANTIZATION (Fast3D gfx_pc.cpp:1524: U = (tc*factor)>>16, then /32/width).
         * u_texQ = factor/65536 (integer texel units per raw s,t), u_uvStep = 1/(32*width). With
         * u_texQ == 0 the quantizer is off and the plain float scale applies. */
        "uniform vec2 u_texQ;\n"
        "uniform vec2 u_uvStep;\n"
        /* HALF-TEXEL CENTRE OFFSET. Fast3D adds `u += 0.5f; v += 0.5f;` to every non-rect draw
         * whose TEXTFILT is not G_TF_POINT, BEFORE dividing by the texture size
         * (port/fast3d/gfx_pc.cpp:2072-2075 + :2079) — the GL convention that a texel's CENTRE is
         * at k+0.5 while the N64 fixed-point texcoord addresses the texel CORNER. Omitting it
         * shifts every sample by half a texel; on minified/stretched surfaces (the sky, which is a
         * tiny tiling texture stretched over the whole band) that reads as a systematic small
         * error. Set per bind from the BOUND texture's size: (0.5/w, 0.5/h). */
        "uniform vec2 u_uvBias;\n"
        /* TEXGEN (reflection map): the interpreter's lookat axes, already transformed by the live
         * modelview + normalized (gfx_pc.cpp calculate_normal_dir). */
        "uniform int u_texgen;\n"
        "uniform vec3 u_lookat[2];\n"
        "uniform float u_fogMul, u_fogOff;\n"
        "uniform int u_useFog;\n"
        "uniform int u_lit;\n"
        "uniform int u_nlights;\n"
        "uniform vec3 u_ambient;\n"
        "uniform vec3 u_lcoeff[8];\n"
        "uniform vec3 u_lcol[8];\n"
        /* TUROK_NATIVE_QUANT bitmask: 1 = int shade truncation, 2 = uint8 fog truncation,
         * 4 = 1/32-texel UV truncation (CPU sets u_texQ=0).
         * ★ THE TRUNCATION BITS (1 = shade, 2 = fog) DEFAULT OFF and stay off: measured worse
         * (on the S6 sky, `TUROK_NATIVE_QUANT=7` cost mae 4.00 -> 7.65 when the tile shift was still
         * unmodelled; see docs/gbi-free/findings/s6-sky-residual-is-not-fog.md). The UV bit (4) is a
         * different story: once the iter-55 shift fix put the RDP tile shift into tex_scale, the
         * quantizer became the FAITHFUL function and is net-positive — it is ON by default since
         * iter 72 (see quant_mask()). */
        "uniform int u_qlit;\n"
        "uniform float u_shadeGain;\n"
        "uniform int u_qfog;\n"
        "out vec2 v_uv;\n"
        "out vec4 v_color;\n"
        "out float v_fog;\n"
        "void main(){\n"
        /* a_color is an UNSIGNED normalized byte, but a LIT vertex stores a SIGNED int8 normal in
         * cn; reinterpret each component as int8 (>=128 -> -256). A naive *255-128 would map byte
         * 0x7F (normal +127) to -1, i.e. every normal rotated 180 degrees.
         * Decoded unconditionally: texgen needs the normal even for a non-LIT material. */
        "  vec3 nrm = a_color.rgb * 255.0;\n"
        "  nrm -= 256.0 * step(128.0, nrm);\n"
        "  if (u_lit == 1) {\n"
        /* Fast3D accumulates the SHADE in an INT and truncates per light (gfx_pc.cpp:1541-1554):
         * `int r = ambient_col; r += intensity*col;` -> (int) truncation to whole 1/255 steps after
         * every light, then clamped. Reproduce it in 0..255 units or the native shade runs up to
         * ~nl+1 levels BRIGHTER than the reference (float accumulation, round-to-nearest). */
        "    vec3 s = (u_qlit == 1) ? floor(u_ambient * 255.0 + 0.5) : (u_ambient * 255.0);\n"
        "    for (int i = 0; i < 8; i++) {\n"
        "      if (i >= u_nlights) break;\n"
        "      float d = dot(nrm, u_lcoeff[i]) / 127.0;\n"
        "      if (d > 0.0) s = (u_qlit == 1) ? floor(s + d * (u_lcol[i] * 255.0))\n"
        "                                   : s + d * (u_lcol[i] * 255.0);\n"
        "    }\n"
        "    v_color = vec4(clamp(s * u_shadeGain, 0.0, 255.0) / 255.0, a_color.a);\n"
        "  } else {\n"
        "    v_color = a_color;\n"
        "  }\n"
        /* TEXGEN (MATERIAL_REFLECT_MAP): mirror the interpreter verbatim (gfx_pc.cpp:1560-1602) -
         * dot the RAW int8 normal against the transformed lookat axis, /127, clamp, then
         * (d+1)/4 (G_TEXTURE_GEN; Turok never sets G_TEXTURE_GEN_LINEAR, geometry.c:1256) and
         * scale by the material tex_scale, which already carries the reflect-map
         * `1<<(6+widthShift)` override from geometry.c:646-651 (mirrored at geometry.c:822-827).
         *
         * ★★ iter 88 — THE `* 65536` IS NOT OPTIONAL (it is the whole `map`/`particles`/`w6000`
         * residual). tex_scale is `(multU/65536)/32/texW` (geometry.c:829-831): the `/65536` is
         * there because the ORDINARY texcoord path gets that factor for free, from
         * `(tc*sc)>>16` in the interpreter (gfx_pc.cpp:1524 / gfx_sp_vertex). The TEXGEN path has
         * NO `>>16` — it is literally `U = (int32)(dotx * texture_scaling_factor.s)` with
         * `texture_scaling_factor.s == multU` (gfx_pc.cpp:1710-1717) — so the reflect-map uv must
         * be scaled by `multU`, i.e. by `tex_scale * 65536`, not by tex_scale.
         * MEASURED (map, frame 200, px 320,300, same covering triangle on both arms — identical
         * NDC to 1e-5, identical barycentrics, identical depth 671.009244541): the reference
         * interpolates uv=0.854419,0.577403 and the native arm uv=0.000013,0.000009 — a factor of
         * 65536 with the reflect map sampling the texel at (0,0) instead of (27,18), which is why
         * the map surface read as a uniform ~0.54 same-hue scale (iter 86). */
        "  if (u_texgen == 1) {\n"
        "    float dx = clamp(dot(nrm, u_lookat[0]) / 127.0, -1.0, 1.0);\n"
        "    float dy = clamp(dot(nrm, u_lookat[1]) / 127.0, -1.0, 1.0);\n"
        "    v_uv = vec2(dx + 1.0, dy + 1.0) * 0.25 * u_texScale * 65536.0 + u_uvBias;\n"
        "  } else if (u_texQ.x != 0.0 && u_texQ.y != 0.0) {\n"
        "    v_uv = floor(a_uv * u_texQ) * u_uvStep + u_uvBias;\n"
        "  } else {\n"
        "    v_uv = a_uv * u_texScale + u_uvBias;\n"
        "  }\n"
        "  vec4 p = u_mvp * a_pos;\n"
        /* Fast3D stores the fog factor in a uint8_t: d->fog = (uint8)clamp(z*winv*mul+off,0,255)
         * (gfx_pc.cpp:1645-1653), so the reference TRUNCATES to 1/255 before interpolating. Also
         * mirror its negative-w guard (winv = INT16_MAX), gfx_pc.cpp:1636-1641. */
        "  float fg = clamp(p.z / p.w * u_fogMul + u_fogOff, 0.0, 255.0);\n"
        "  if (u_qfog == 1) fg = floor(fg);\n"
        "  v_fog = fg / 255.0;\n"
        "  gl_Position = p;\n"
        "}\n";
    static const char *FS =
        "#version 130\n"
        "in vec2 v_uv;\n"
        "in vec4 v_color;\n"
        "in float v_fog;\n"
        "uniform sampler2D u_tex;\n"
        /* Second texture unit (TGFX_MF_TEX1): the RDP's TILE1. Only the two-tile combiners
         * (G_CC_MULTIBIT_ALPHA and friends) read it, and they read it at the SAME uv as TILE0, so
         * one uv attribute serves both tiles exactly as the RDP texrect does. */
        "uniform sampler2D u_tex1;\n"
        "uniform int u_useTex1;\n"
        "uniform int u_useTex;\n"
        "uniform int u_useFog;\n"
        "uniform vec4 u_prim;\n"
        "uniform vec4 u_env;\n"
        "uniform vec4 u_fogColor;\n"
        "uniform float u_alphaRef;\n"
        "uniform int u_opaque;\n"
        "uniform int u_edge;\n"
        /* TEX_EDGE discard threshold. Fast3D hard-codes 0.19 (gfx_opengl.cpp:539); it is a uniform
         * here only because it is the surviving suspect for the `map` residual's one-pixel cutout
         * edges (iter 91) — TUROK_NATIVE_EDGEREF overrides it, default is the reference's 0.19. */
        "uniform float u_edgeref;\n"
        "uniform int u_amask;\n"
        "uniform float u_lod;\n"
        "uniform float u_primlod;\n"
        "uniform int u_cc[16];\n"
        /* CYCLE: Turok's world is G_CYC_1CYCLE (dlists.c:42), and the interpreter only emits the
         * cycle-2 combiner when the draw is 2-cycle (gfx_opengl.cpp:504 loops c < opt_2cyc?2:1).
         * Running cycle 2 unconditionally multiplied the cycle-1 result by a SECOND cycle the
         * reference never evaluates, for every mode whose cycle 2 is not PASS2 (e.g. mode 12
         * TRILERP__MODULATERGB2 = TEXEL0*SHADE). Published per draw by the interpreter. */
        "uniform int u_2cyc;\n"
        /* GBI-free S2 draw-ID attribution (TUROK_NATIVE_IDBUF): when .a > 0.5 every fragment of this
         * draw is painted with its own mesh-id colour instead of shading, so a captured frame tells
         * you WHICH draw owns each pixel. Non-destructive (a diagnostic mode, never the default). */
        "uniform vec4 u_idc;\n"
        /* TEMP diagnostic (TUROK_TGFX_FOGVIS=1): paint this backend's own fog factor as greyscale,
         * the native counterpart of the GBI-side TUROK_GBI_FOGVIS, so the two factors can be
         * diffed pixel-for-pixel. */
        "uniform int u_fogvis;\n"
        "out vec4 fragColor;\n"
        "#define WRAP(x, low, high) mod((x)-(low), (high)-(low)) + (low)\n"
        /* rgb selector -> vec3 (G_CCMUX_*: 0 COMBINED,1 TEXEL0,2 TEXEL1,3 PRIM,4 SHADE,5 ENV,
         * 6 one, 7 COMBINED_ALPHA, 8/9 TEXEL0/1_ALPHA, 10 PRIM_A, 11 SHADE_A, 12 ENV_A,
         * 13 LOD, 14 PRIM_LOD, 31 zero) */
        "vec3 cc_rgb(int m, vec4 t0, vec4 t1, vec4 pr, vec4 en, vec4 sh, vec4 cb) {\n"
        "  if (m == 0) return cb.rgb;\n"
        "  if (m == 1) return t0.rgb;\n"
        "  if (m == 2) return t1.rgb;\n"
        "  if (m == 3) return pr.rgb;\n"
        "  if (m == 4) return sh.rgb;\n"
        "  if (m == 5) return en.rgb;\n"
        "  if (m == 6) return vec3(1.0);\n"
        "  if (m == 7) return vec3(cb.a);\n"
        "  if (m == 8) return vec3(t0.a);\n"
        "  if (m == 9) return vec3(t1.a);\n"
        "  if (m == 10) return vec3(pr.a);\n"
        "  if (m == 11) return vec3(sh.a);\n"
        "  if (m == 12) return vec3(en.a);\n"
        "  if (m == 13) return vec3(u_lod);\n"
        "  if (m == 14) return vec3(u_primlod);\n"
        "  return vec3(0.0);\n"
        "}\n"
        /* alpha selector -> float (G_ACMUX_*: 0 COMBINED,1 TEXEL0,2 TEXEL1,3 PRIM,4 SHADE,5 ENV,
         * 6 one, 7 zero; note LOD_FRACTION aliases 0 and PRIM_LOD_FRAC aliases 6) */
        "float cc_a(int m, vec4 t0, vec4 t1, vec4 pr, vec4 en, vec4 sh, vec4 cb) {\n"
        "  if (m == 0) return cb.a;\n"
        "  if (m == 1) return t0.a;\n"
        "  if (m == 2) return t1.a;\n"
        "  if (m == 3) return pr.a;\n"
        "  if (m == 4) return sh.a;\n"
        "  if (m == 5) return en.a;\n"
        "  if (m == 6) return 1.0;\n"
        "  return 0.0;\n"
        "}\n"
        "vec4 cc_cycle(ivec4 rgb, ivec4 al, vec4 t0, vec4 t1, vec4 pr, vec4 en, vec4 sh, vec4 cb) {\n"
        "  vec3 r = (cc_rgb(rgb.r,t0,t1,pr,en,sh,cb) - cc_rgb(rgb.g,t0,t1,pr,en,sh,cb))"
        " * cc_rgb(rgb.b,t0,t1,pr,en,sh,cb) + cc_rgb(rgb.a,t0,t1,pr,en,sh,cb);\n"
        "  float a = (cc_a(al.r,t0,t1,pr,en,sh,cb) - cc_a(al.g,t0,t1,pr,en,sh,cb))"
        " * cc_a(al.b,t0,t1,pr,en,sh,cb) + cc_a(al.a,t0,t1,pr,en,sh,cb);\n"
        "  return vec4(r, a);\n"
        "}\n"
        "void main(){\n"
        "  if (u_idc.a > 0.5) { fragColor = vec4(u_idc.rgb, 1.0); return; }\n"
        "  if (u_fogvis == 1) { fragColor = vec4(vec3(v_fog), 1.0); return; }\n"
        "  vec4 t0 = (u_useTex == 1) ? texture(u_tex, v_uv) : vec4(1.0);\n"
        "  vec4 t1 = (u_useTex1 == 1) ? texture(u_tex1, v_uv) : t0;\n"   /* TEXEL1: a real second tile when bound, else TEXEL0 (TRILERP collapses) */
        "  vec4 c0 = cc_cycle(ivec4(u_cc[0],u_cc[1],u_cc[2],u_cc[3]), ivec4(u_cc[4],u_cc[5],u_cc[6],u_cc[7]), t0,t1,u_prim,u_env,v_color,vec4(0.0));\n"
        /* Fast3D wraps BETWEEN cycles only, and skips cycle 2 entirely for G_CYC_1CYCLE. */
        "  vec4 c;\n"
        "  if (u_2cyc == 1) {\n"
        "    c0 = WRAP(c0, -1.01, 1.01);\n"
        "    c = cc_cycle(ivec4(u_cc[8],u_cc[9],u_cc[10],u_cc[11]), ivec4(u_cc[12],u_cc[13],u_cc[14],u_cc[15]), t0,t1,u_prim,u_env,v_color,c0);\n"
        "  } else {\n"
        "    c = c0;\n"
        "  }\n"
        "  c = WRAP(c, -0.51, 1.51);\n"
        "  c = clamp(c, 0.0, 1.0);\n"
        "  if (u_opaque == 1) c.a = 1.0;\n"   /* opaque world: full CFB alpha, like Fast3D */
        /* TEX_EDGE (CVG_X_ALPHA). ★ CORRECTED: Fast3D's rule tests the COMBINER OUTPUT alpha, not
         * the raw texel — `texel` at that point in the generated fragment shader IS the evaluated
         * combiner result (port/fast3d/gfx_opengl.cpp:497-520 assigns `texel = <cc formula>`), and
         * the test is `if (texel.a > 0.19) texel.a = 1.0; else discard;` (:524-526). A previous
         * iteration had changed this to the raw texel on the strength of that snippet alone; that
         * was a misread of the anchor (and was inert anyway, see s_tex_edge's note).
         * ALPHA THRESHOLD (G_AC_THRESHOLD, the MATERIAL_MASK path) then discards on < 8/256 of the
         * same value; Fast3D's order is edge -> threshold -> output (:524-543). */
        "  if (u_edge == 1) { if (c.a > u_edgeref) c.a = 1.0; else discard; }\n"
        "  if (u_amask == 1 && c.a < 8.0 / 256.0) discard;\n"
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
        s_u_tex1     = glGetUniformLocation(s_prog, "u_tex1");
        s_u_useTex1  = glGetUniformLocation(s_prog, "u_useTex1");
        s_u_alphaRef = glGetUniformLocation(s_prog, "u_alphaRef");
        s_u_opaque   = glGetUniformLocation(s_prog, "u_opaque");
        s_u_lit      = glGetUniformLocation(s_prog, "u_lit");
        s_u_nlights  = glGetUniformLocation(s_prog, "u_nlights");
        s_u_ambient  = glGetUniformLocation(s_prog, "u_ambient");
        s_u_lcoeff   = glGetUniformLocation(s_prog, "u_lcoeff[0]");
        s_u_lcol     = glGetUniformLocation(s_prog, "u_lcol[0]");
        s_u_cc       = glGetUniformLocation(s_prog, "u_cc[0]");
        s_u_edge     = glGetUniformLocation(s_prog, "u_edge");
        s_u_edgeref  = glGetUniformLocation(s_prog, "u_edgeref");
        s_u_amask    = glGetUniformLocation(s_prog, "u_amask");
        s_u_2cyc     = glGetUniformLocation(s_prog, "u_2cyc");
        s_u_lod      = glGetUniformLocation(s_prog, "u_lod");
        s_u_primlod  = glGetUniformLocation(s_prog, "u_primlod");
        s_u_shadeGain = glGetUniformLocation(s_prog, "u_shadeGain");
        s_u_texgen   = glGetUniformLocation(s_prog, "u_texgen");
        s_u_lookat   = glGetUniformLocation(s_prog, "u_lookat[0]");
        s_u_texQ     = glGetUniformLocation(s_prog, "u_texQ");
        s_u_uvStep   = glGetUniformLocation(s_prog, "u_uvStep");
        s_u_uvBias   = glGetUniformLocation(s_prog, "u_uvBias");
        s_u_qlit     = glGetUniformLocation(s_prog, "u_qlit");
        s_u_qfog     = glGetUniformLocation(s_prog, "u_qfog");
        s_u_idc      = glGetUniformLocation(s_prog, "u_idc");
        s_u_fogvis   = glGetUniformLocation(s_prog, "u_fogvis");
    }
    s_lit_n = 0;
    s_lit_amb[0] = s_lit_amb[1] = s_lit_amb[2] = 0.0f;
    /* One VAO owns the stream/attribute layout, re-specified per draw from the bound VBO
     * (a VAO captures the buffer binding at glVertexAttribPointer time, so re-issuing the
     * pointers after binding the right VBO is what actually wires the stream). */
    glGenVertexArrays(1, &s_vao);
    glGenBuffers(1, &s_dyn_vbo);

    mat_identity(s_proj);
    s_mvdepth = 0;
    mat_identity(s_mvstack[0]);
    s_bound_valid = 0;
    s_native_prog_bound = 0;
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
/* S4: the mid-frame depth reset — `CEngineApp__ClearZBuffer` STOREs the rect here at build time.
 * STORE only: this runs in the DL-BUILD phase, before the frame this clear belongs to has been
 * opened by `gfx_run`, so executing a glClear here would clear the PREVIOUS frame's target (and
 * then Fast3D would clear again). The executor is `tgfx_clear_depth_apply`, replayed at the staged
 * clear's own marker — the same record-then-execute rule as the frame clear above. */
static int s_dcr[4];
void tgfx_clear_depth_rect(int x0, int y0, int x1, int y1) {
    s_dcr[0] = x0; s_dcr[1] = y0; s_dcr[2] = x1; s_dcr[3] = y1;
}

/* S4 executor — the mid-frame z reset that puts the first-person weapon on top of the world.
 * Deliberately a REAL clear, not a full-screen quad (vault pattern
 * quad-emulated-clear-inherits-the-raster-pipeline): a quad would inherit the world pass's alpha
 * test / combiner / cull and can rasterize nothing. This is the same operation the interpreter
 * performs for the same fill (`gfx_opengl_clear_framebuffer(false, true)`, gfx_pc.cpp
 * gfx_dp_fill_rectangle), INCLUDING its full-target scope: the game asks for a rect, but the
 * reference arm clears the whole depth buffer, so matching that (rather than the rect) is what
 * keeps the two arms pixel-identical. Scissor + depth mask are saved and restored because the
 * GL context is shared with Fast3D and with the native draws around this op. */
void tgfx_clear_depth_apply(void) {
    GLboolean sc_on, depth_mask_on;
    GLint sc_box[4];
    if (!s_inited) tgfx_init();
    if (!tgfx_frame_owned()) return;      /* Fast3D's fill rect is the clear */
    sc_on = glIsEnabled(GL_SCISSOR_TEST);
    glGetIntegerv(GL_SCISSOR_BOX, sc_box);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_mask_on);
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_TRUE);
    glClearDepth(1.0);
    glClear(GL_DEPTH_BUFFER_BIT);
    glDepthMask(depth_mask_on ? GL_TRUE : GL_FALSE);
    glScissor(sc_box[0], sc_box[1], sc_box[2], sc_box[3]);
    if (sc_on) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
}
void tgfx_set_viewport(int x, int y, int w, int h) {
    /* GBI-free S4: STORE only. The camera feeds this at DL-build time, BEFORE gfx_run opens
     * the frame; applying glViewport/glScissor then would touch a frame the interpreter hasn't
     * begun. The native world draw re-applies the stored rect at draw time (tgfx_draw_mesh_mvp),
     * which is where it must own its clip region (the interpreter pushes viewport/scissor lazily
     * at its first triangle, i.e. after the world's native markers — PD §43.30). */
    s_vp[0] = x; s_vp[1] = y; s_vp[2] = w; s_vp[3] = h;
}

/* S4: the frame's clear, as a REAL clear op over the stored intent's bands. Inert while Fast3D
 * still owns the frame (tgfx_frame_owned() == 0), which is every build today.
 *
 * Two rules from the vault shape this:
 *  - a clear must not be emulated as a full-screen quad: the quad rasterizes through whatever
 *    alpha test / TEV / cull the previous draw left bound
 *    (30-architecture/patterns/quad-emulated-clear-inherits-the-raster-pipeline.md). glClear
 *    ignores all of it, which is exactly why the reference path never shows the class.
 *  - the port shares ONE GL context with Fast3D, so anything this touches is saved and restored
 *    (the same lesson as the VAO restore below — iter 16).
 * Band rows are top-down 320x240 (the space of the game's fill rects); GL is bottom-up, and the
 * rects themselves are scaled by the same ratio Fast3D applies to the game's fill rects. */
void tgfx_frame_clear_apply(int target_w, int target_h)
{
    TGfxFrameClear c;
    TGfxClearBand b[4];
    int n, i;
    GLboolean sc_on, blend_on, at_on, cull_on, depth_mask_on;
    GLint box[4];
    GLfloat prev_clear[4];
    float sx, sy;

    if (!s_inited) tgfx_init();
    if (!tgfx_frame_owned()) return;              /* Fast3D's fill rects are the clear */
    if (!tgfx_frame_clear_read(&c)) return;
    if (target_w <= 0 || target_h <= 0) return;
    sx = (float)target_w / (float)TGFX_SCREEN_WD;
    sy = (float)target_h / (float)TGFX_SCREEN_HT;

    sc_on = glIsEnabled(GL_SCISSOR_TEST);
    blend_on = glIsEnabled(GL_BLEND);
#ifdef GL_ALPHA_TEST
    at_on = glIsEnabled(GL_ALPHA_TEST);
#else
    at_on = GL_FALSE;   /* core profile: no fixed-function alpha test to leak */
#endif
    cull_on = glIsEnabled(GL_CULL_FACE);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_mask_on);
    glGetIntegerv(GL_SCISSOR_BOX, box);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, prev_clear);

    /* The game fills the z-buffer to G_MAXFBZ over the whole screen BEFORE the colour pass
     * (CEngineApp__ClearBuffers' first block), so depth is one full-target clear, not per band. */
    if (c.depth) {
        glDisable(GL_SCISSOR_TEST);
        glDepthMask(GL_TRUE);
        glClearDepth(1.0);
        glClear(GL_DEPTH_BUFFER_BIT);
    }

    n = tgfx_frame_clear_bands(&c, b, 4);
    if (n > 0) {
        glDisable(GL_BLEND);        /* a fill rect is opaque; a leftover SRC_ALPHA would tint it */
#ifdef GL_ALPHA_TEST
        glDisable(GL_ALPHA_TEST);   /* ...and a leftover alpha test can discard it entirely */
#endif
        glDisable(GL_CULL_FACE);    /* an unrotated screen quad's winding is not guaranteed */
        glDepthMask(GL_FALSE);      /* colour fills must not disturb the depth just cleared */
        glEnable(GL_SCISSOR_TEST);
        for (i = 0; i < n; i++) {
            int gx0 = (int)(b[i].x0 * sx + 0.5f);
            int gx1 = (int)(b[i].x1 * sx + 0.5f);
            int gy0 = target_h - (int)(b[i].y1 * sy + 0.5f);   /* top-down -> bottom-up */
            int gy1 = target_h - (int)(b[i].y0 * sy + 0.5f);
            uint32_t f = b[i].fill5551;
            glScissor(gx0, gy0, gx1 - gx0, gy1 - gy0);
            glClearColor(((f >> 11) & 0x1f) / 31.0f, ((f >> 6) & 0x1f) / 31.0f,
                         ((f >> 1) & 0x1f) / 31.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
        }
    }

    glClearColor(prev_clear[0], prev_clear[1], prev_clear[2], prev_clear[3]);
    glScissor(box[0], box[1], box[2], box[3]);
    if (sc_on) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
    if (blend_on) glEnable(GL_BLEND); else glDisable(GL_BLEND);
#ifdef GL_ALPHA_TEST
    if (at_on) glEnable(GL_ALPHA_TEST); else glDisable(GL_ALPHA_TEST);
#endif
    if (cull_on) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
    glDepthMask(depth_mask_on ? GL_TRUE : GL_FALSE);
}
void tgfx_set_scissor(int x, int y, int w, int h) {
    s_sc[0] = x; s_sc[1] = y; s_sc[2] = w; s_sc[3] = h;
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
/* GBI-free combiner fidelity: the interpreter's live G_FOG bit (see turok_gfx.h). 1 while the
 * display list has fog enabled, 0 for the 2D/UI/sky passes that clear it. */
static int s_geom_fog = 1;
void tgfx_set_geom_fog(int on)
{
    on = on ? 1 : 0;
    if (on == s_geom_fog) return;
    s_geom_fog = on;
    /* The material key does not carry the interpreter's geometry mode, so a section that differs
     * ONLY in G_FOG would be de-duped away and inherit the previous section's u_useFog. Drop the
     * shadow; the next draw re-uploads the effective state. */
    s_bound_valid = 0;
}

/* GBI-free combiner fidelity: the interpreter's blend-derived fog bit (see turok_gfx.h). G_FOG only
 * says "compute a fog factor"; whether that factor is MIXED INTO THE COLOUR is decided by the draw's
 * blend mode (gfx_pc.cpp:1845), and Turok's `G_RM_PASS__...` render modes deliberately do not fog even
 * though the section asks for it. Default 1 so a frame that never publishes keeps the old behaviour. */
/* GBI-free combiner fidelity: the interpreter's CYCLE TYPE for the draw being replayed. Fast3D
 * emits the cycle-2 combiner ONLY when the draw is G_CYC_2CYCLE (gfx_opengl.cpp:504), and Turok's
 * world is G_CYC_1CYCLE (dlists.c:42 gsDPSetCycleType(G_CYC_1CYCLE)), so a native shader that
 * always evaluates both cycles is wrong for every material whose cycle-2 selectors are not PASS2
 * (G_CC_PASS2 = 0,0,0,COMBINED is identity; G_CC_MODULATERGB2 = TEXEL0*SHADE is not, and mode 12
 * TRILERP__MODULATERGB2 is a world mode). Default 1 = 2 cycles so a frame that never publishes
 * keeps the previous behaviour. Published per draw from the live other_mode_h. */
static int s_cycle_2cyc = 1;
void tgfx_set_cycle_2cyc(int on) { s_cycle_2cyc = on ? 1 : 0; }

/* ---- GBI-free combiner fidelity: the interpreter's per-draw DEPTH state (see turok_gfx.h) ----
 * The native draw must NOT infer depth test/compare/write from the render-mode id: Fast3D reads them
 * out of `other_mode_l`/`geometry_mode` (gfx_pc.cpp:1818-1822) and derives the GL DEPTH FUNC from
 * ZMODE (gfx_opengl.cpp:796-817). Two of those have no render-id equivalent at all — the `G_ZBUFFER`
 * bit (the 2D/sky/UI passes CLEAR it, e.g. scene.c:3982) and ZMODE — so mirroring the interpreter's
 * own decision is the only way the two paths agree. Defaults reproduce the pre-existing opaque
 * behaviour, so a frame that never publishes keeps working. */
static int s_depth_test = 1, s_depth_update = 1, s_depth_compare = 1, s_depth_src_prim = 0;
static TGfxZMode s_zmode = TGFX_ZMODE_OPA;
void tgfx_set_depth_state(int test, int update, int compare, int src_prim, TGfxZMode zmode)
{
    s_depth_test = test ? 1 : 0;
    s_depth_update = update ? 1 : 0;
    s_depth_compare = compare ? 1 : 0;
    s_depth_src_prim = src_prim ? 1 : 0;
    if ((int) zmode < (int) TGFX_ZMODE_OPA || (int) zmode > (int) TGFX_ZMODE_DEC) zmode = TGFX_ZMODE_OPA;
    s_zmode = zmode;
}

/* Verbatim `gfx_opengl.cpp:789-820` (the reference's own set_depth_mode) so the two paths program
 * identical GL state. Applied per DRAW, not per material bind: the state is per-draw, and
 * tgfx_bind_material() de-dups on the material key, so a bind-time apply would leave a de-duped
 * draw running with the previous draw's depth func (the same hazard iter 12/21 hit for the texture
 * bind and the TEX_EDGE uniform). */
static void apply_depth_state(void)
{
    if (!s_depth_test) { glDisable(GL_DEPTH_TEST); return; }
    glEnable(GL_DEPTH_TEST);
    glDepthMask(s_depth_update ? GL_TRUE : GL_FALSE);
    if (!s_depth_compare) {
        glDepthFunc(GL_ALWAYS);
        glDisable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(0, 0);
        return;
    }
    switch (s_zmode) {
        case TGFX_ZMODE_DEC:
            glDepthFunc(GL_LEQUAL);
            glEnable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(-2, -2);
            break;
        case TGFX_ZMODE_INTER:
            glDepthFunc(GL_LEQUAL);
            glDisable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(0, 0);
            break;
        default:   /* OPA / XLU: GL_LESS, unless the draw sources depth from prim (Z_ZS_PRIM) */
            glDepthFunc(s_depth_src_prim ? GL_LEQUAL : GL_LESS);
            glDisable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(0, 0);
            break;
    }
}

static int s_draw_fog = 1;
void tgfx_set_draw_fog(int on)
{
    on = on ? 1 : 0;
    if (on == s_draw_fog) return;
    s_draw_fog = on;
    s_bound_valid = 0;   /* same de-dup hazard as G_FOG: the flag is not part of the material key */
}

/* TEXGEN state (see turok_gfx.h): Fast3D publishes `current_lookat_coeffs` here at each native
 * marker, i.e. the SAME two vectors its own vertex path dots the normal against, so the native
 * reflection map cannot drift from the interpreter's. */
void tgfx_native_set_lookat(int enabled, const float coeffs[2][3]) {
    if (!enabled || !coeffs) { s_tg_valid = 0; return; }
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 3; j++)
            s_lookat[i][j] = coeffs[i][j];
    s_tg_valid = 1;
}

/* ---- GBI-free P1 depth parity: the interpreter's X aspect adjustment (see turok_gfx.h) ----
 * An exact transcription of gfx_pc.cpp `gfx_adjust_x_for_aspect_ratio` — same operands, same
 * association, same division — evaluated on the values we just projected. At a 4:3 output the
 * three factors are (ofs 0, scale a, ratio a) for the SAME float a, so the expression reduces to
 * `x*a/a`, which is NOT bitwise `x`: it can differ by 1 ULP for some x. That 1 ULP is all a depth
 * tie needs to flip its winner against another draw, which is exactly the `map` residual. Because
 * the multiply/divide is a no-op VALUE-wise it cannot change a non-tie pixel; it only makes the
 * numbers actually handed to the rasteriser identical to the reference's. */
static float s_ar_ofs = 0.0f, s_ar_scale = 1.0f, s_ar_ratio = 1.0f;
static int   s_ar_fb = 0;
/* ★ WHAT THE DRAW IS ACTUALLY DRAWN WITH — the backend's own published state. The native
 * path's state oracle reports this (not the interpreter's live values), because a draw is
 * submitted against the BACKEND's state: the fog colour, the two combiner facts, the cycle type,
 * the depth state and the X-aspect triple are all consumed from here. The interpreter publishes
 * them at the S2 marker, so reading them back is what makes the two traces comparable. */
void tgfx_get_published_state(TGfxStateSnapshot *snap)
{
    if (!snap) return;
    /* The light state the BACKEND holds — i.e. what the draw is actually drawn with. (The
     * snapshot's lights are in the interpreter's RAW layout: 0..255 colours and the raw
     * coefficients, so the backend's normalised 0..1 colours are converted back.) */
    {
        int n = s_lit_n;
        if (n < 0) n = 0;
        if (n > TGFX_TRACE_MAX_LIGHTS) n = TGFX_TRACE_MAX_LIGHTS;
        snap->lights_n = n;
        for (int i = 0; i < n; i++) {
            snap->lights_coeff[i][0] = s_lit_coeff[i][0];
            snap->lights_coeff[i][1] = s_lit_coeff[i][1];
            snap->lights_coeff[i][2] = s_lit_coeff[i][2];
            snap->lights_col[i][0] = (uint8_t)(s_lit_col[i][0] * 255.0f + 0.5f);
            snap->lights_col[i][1] = (uint8_t)(s_lit_col[i][1] * 255.0f + 0.5f);
            snap->lights_col[i][2] = (uint8_t)(s_lit_col[i][2] * 255.0f + 0.5f);
        }
        /* The AMBIENT lives in its own slot (the backend keeps it separate from the directional
         * colours), and it is the LAST entry of the interpreter's layout. */
        if (n > 0) {
            snap->lights_col[n - 1][0] = (uint8_t)(s_lit_amb[0] * 255.0f + 0.5f);
            snap->lights_col[n - 1][1] = (uint8_t)(s_lit_amb[1] * 255.0f + 0.5f);
            snap->lights_col[n - 1][2] = (uint8_t)(s_lit_amb[2] * 255.0f + 0.5f);
        }
        snap->lookat_enabled = s_tg_valid ? 1 : 0;
        memcpy(snap->lookat, s_lookat, sizeof snap->lookat);
    }
    snap->fog_rgba[0] = (uint8_t)s_fog_rgba[0];
    snap->fog_rgba[1] = (uint8_t)s_fog_rgba[1];
    snap->fog_rgba[2] = (uint8_t)s_fog_rgba[2];
    snap->fog_rgba[3] = (uint8_t)s_fog_rgba[3];
    snap->fog_mul    = s_fog_mul;
    snap->fog_offset = s_fog_off;
    snap->geom_fog   = s_geom_fog;
    snap->draw_fog   = s_draw_fog;
    snap->cycle_2cyc = s_cycle_2cyc;
    snap->depth_test    = s_depth_test;
    snap->depth_update  = s_depth_update;
    snap->depth_compare = s_depth_compare;
    snap->depth_special = s_depth_src_prim;
    snap->zmode         = (int)s_zmode;
    snap->aspect_ofs    = s_ar_ofs;
    snap->aspect_scale  = s_ar_scale;
    snap->aspect_ratio  = s_ar_ratio;
    snap->aspect_fb_active = s_ar_fb;
}

void tgfx_native_set_aspect(float ofs, float scale, float ratio, int fb_active) {
    s_ar_ofs = ofs; s_ar_scale = scale;
    s_ar_ratio = (ratio != 0.0f) ? ratio : 1.0f;   /* the interpreter divides by it; never 0 there */
    s_ar_fb = fb_active ? 1 : 0;
}
/* gfx_pc.cpp:1458-1461 verbatim (a render-to-texture pass skips it). */
static inline float aspect_adjust_x(float x, float w) {
    if (s_ar_fb) return x;
    return (s_ar_ofs * w + x) * s_ar_scale / s_ar_ratio;
}

/* ---- S10 (HUD/2D): an N64 screen PIXEL -> device NDC, exactly as the interpreter builds a
 * texrect's four vertices (gfx_pc.cpp:2801-2816): `x/320 - 1`, `-(y/240) + 1`, then the same X
 * aspect adjustment, then the widescreen 2-D pillarbox (gfx_pc.cpp:1535-1538). Doing it in the
 * backend keeps the two 2-D consumers (the staged quad here and the immediate tgfx_2d_* path)
 * from each re-deriving it, and keeps the game side free of `g_cfg_widescreen` knowledge. */
void tgfx_hud_ndc(float px, float py, float *ox, float *oy) {
    extern int g_cfg_widescreen;
    extern float g_turok_aspect;
    /* ★ The divisor is HALF the screen, not the whole screen: the interpreter's texrect build is
     * `x / (4 * HALF_SCREEN_WIDTH) - 1` with SCREEN_WIDTH = 320, i.e. `pixel_x / 160 - 1`
     * (gfx_pc.cpp:53-54 + :2801-2806). Dividing by 320/240 instead halves every 2-D rect's offset
     * from the centre — the whole HUD shrinks toward the middle of the screen. */
    float x = px * (1.0f / 160.0f) - 1.0f;
    float y = 1.0f - py * (1.0f / 120.0f);
    x = aspect_adjust_x(x, 1.0f);
    if (g_cfg_widescreen && g_turok_aspect > 1.3334f) x *= (4.0f / 3.0f) / g_turok_aspect;
    if (ox) *ox = x;
    if (oy) *oy = y;
}

void tgfx_set_fog(const uint8_t rgba[4], int16_t fm, int16_t fo) {
    /* s_fog_rgba is a float[4]; copy COMPONENT-WISE. A memcpy(s_fog_rgba, rgba, 4) only writes
     * the first float's bytes (r,g,b,a reinterpreted as an IEEE float -> a huge/negative number)
     * and leaves the rest zero, so u_fogColor became garbage and every fogged vertex mixed
     * toward it: the whole world rendered black. (This is the kind of unit bug a
     * "distinct colours > 1" smoke test cannot see - measure a mean/a frame, not a count.) */
    for (int i = 0; i < 4; i++) s_fog_rgba[i] = (float) rgba[i];
    s_fog_mul = fm; s_fog_off = fo;
}

/* Fast3D hands the native path its live per-frame light set (see turok_gfx.h). `n` includes the
 * ambient light at index n-1; 0..n-2 are directional. Stored raw; the shader applies Fast3D's
 * `r = ambient; for i: d = dot(n, coeff[i])/127; if d>0: r += d*col[i]` formula. */
void tgfx_native_set_lights(int n, const float *dir_coeffs, const unsigned char *cols) {
    if (n < 0) n = 0;
    if (n > 8) n = 8;
    s_lit_n = n;
    {
        int ndir = (n > 0) ? n - 1 : 0;
        if (ndir > 8) ndir = 8;
        for (int i = 0; i < ndir; i++) {
            s_lit_coeff[i][0] = dir_coeffs ? dir_coeffs[i * 3 + 0] : 0.0f;
            s_lit_coeff[i][1] = dir_coeffs ? dir_coeffs[i * 3 + 1] : 0.0f;
            s_lit_coeff[i][2] = dir_coeffs ? dir_coeffs[i * 3 + 2] : 0.0f;
            s_lit_col[i][0] = cols ? (float) cols[i * 3 + 0] / 255.0f : 0.0f;
            s_lit_col[i][1] = cols ? (float) cols[i * 3 + 1] / 255.0f : 0.0f;
            s_lit_col[i][2] = cols ? (float) cols[i * 3 + 2] / 255.0f : 0.0f;
        }
        if (n > 0 && cols) {
            int a = (n - 1) * 3;
            s_lit_amb[0] = (float) cols[a + 0] / 255.0f;
            s_lit_amb[1] = (float) cols[a + 1] / 255.0f;
            s_lit_amb[2] = (float) cols[a + 2] / 255.0f;
        } else {
            s_lit_amb[0] = s_lit_amb[1] = s_lit_amb[2] = 0.0f;
        }
    }
}

/* ============================ textures ============================ */
TGfxTex tgfx_tex_create(int w, int h, TGfxTexFmt fmt, const void *texels, uint64_t content_hash) {
    if (!s_inited) tgfx_init();
    TGfxTex h2 = tgfx_tex_lookup(content_hash);
    if (h2 != TGFX_NULL) {
        /* PD-revision 4: dedup hit = another owner on the same GPU object. */
        if (tgfx_owner_adopt(TGFX_RES_TEX, (uint32_t) h2))
            s_textures[(int)h2 - 1].refs++;
        return h2;
    }
    if (getenv("TUROK_TEX_CENSUS")) {
        unsigned sum = 0;
        const unsigned char *bp = (const unsigned char *) texels;
        for (int i = 0; bp && i < w * h * 4; i++) sum = sum * 31u + bp[i];
        fprintf(stderr, "[texcensus] create w=%d h=%d fmt=%d hash=%llx sum=%08x\n", w, h, (int)fmt, (unsigned long long)content_hash, sum);
    }
    /* SKELETON: upload as RGBA8 / 16-bit luminance from the resolved bytes; the exact
     * RGBA16/IA8/I8 decode is S2's texture-loader seam. */
    {
        int id = -1;
        for (int i = 0; i < s_ntex; i++) if (!s_textures[i].used) { id = i; break; }
        if (id < 0) {
            if (s_ntex == s_captex) {
                int nc = s_captex ? s_captex * 2 : 128;
                GlTex *nt = (GlTex *)realloc(s_textures, nc * sizeof(GlTex));
                if (!nt) return TGFX_NULL;
                s_textures = nt; s_captex = nc;
            }
            id = s_ntex++;
        }
        {
            GLuint tex = 0;
            glGenTextures(1, &tex);
            glBindTexture(GL_TEXTURE_2D, tex);
            GLint ifmt = (fmt == TGFX_TF_IA8 || fmt == TGFX_TF_I8) ? GL_R8 : GL_RGBA8;
            GLenum efmt = (fmt == TGFX_TF_IA8 || fmt == TGFX_TF_I8) ? GL_RED : GL_RGBA;
            glTexImage2D(GL_TEXTURE_2D, 0, ifmt, w, h, 0, efmt, GL_UNSIGNED_BYTE, texels);
            /* RDP LOD parity. The GBI path (port/fast3d/gfx_opengl.cpp:725 + :746-758) uploads
             * mipmaps and samples with GL_LINEAR_MIPMAP_LINEAR under its default config
             * (current_filter_mode = FILTER_LINEAR, current_mipmap_filter_mode = MIPMAP_LINEAR,
             * :64-65), because the N64 RDP picks a mip level from screen-space derivatives. With
             * only level 0 + GL_LINEAR the native path aliased every minified surface (rocks/ground
             * at range read as texture noise), which is what the A/B showed as a speckled
             * high-diff field over the textured geometry. Mirror the reference policy.
             * ★ OPEN: the per-draw TEXTFILT bit (other_mode_h & (3<<G_MDSFT_TEXTFILT) == G_TF_POINT,
             * gfx_pc.cpp:1952) selects GL_NEAREST on the GBI path; TGfxMaterialKey has no filter
             * field yet, so a point-sampled draw still gets bilinear here. */
            glGenerateMipmap(GL_TEXTURE_2D);
            /* Guard the sampler to POT textures: a non-POT/odd size would leave the mip chain
             * incomplete and GL then returns (0,0,0,1) for every sample of that texture — a
             * black-draw regression, not a filtering nicety. (textload.c only feeds POT tiles,
             * so this is belt-and-braces for a future/odd texture.) */
            {
                int pot = (w > 0) && (h > 0) && !(w & (w - 1)) && !(h & (h - 1));
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                                pot ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
            }
            /* ★ PROBE (TUROK_NATIVE_MAGFILTER=nearest|<n>): the per-draw TEXTFILT bit is NOT
             * modelled here yet (see the OPEN above), so every native draw is bilinear while the
             * GBI arm honours G_TF_POINT. On a hugely magnified surface (the S6 sky: a 64x64 texture
             * stretched over the whole frame) nearest-vs-bilinear is a per-pixel difference with NO
             * spatial shift, which is exactly the residual's shape. This lever makes the native side
             * sample like a point-filtered draw so the hypothesis is measurable. Diagnostic only. */
            {
                static int s_mag = -2;
                if (s_mag == -2) {
                    const char *e = getenv("TUROK_NATIVE_MAGFILTER");
                    s_mag = (e && *e && *e != '0') ? 1 : 0;
                }
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, s_mag ? GL_NEAREST : GL_LINEAR);
                if (s_mag && getenv("TUROK_NATIVE_MINFILTER_OFF")) {
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                }
            }
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            s_textures[id].tex = tex; s_textures[id].w = w; s_textures[id].h = h;
            s_textures[id].hash = content_hash; s_textures[id].used = 1; s_textures[id].refs = 1;
            {   /* alpha range of the decoded texels (RGBA32: one alpha byte per texel) */
                const unsigned char *b = (const unsigned char *) texels;
                int mn = 255, mx = 0;
                if (b && (fmt == TGFX_TF_RGBA32)) {
                    for (int i = 0; i < w * h; i++) { int a = b[i * 4 + 3];
                        if (a < mn) mn = a; if (a > mx) mx = a; }
                } else { mn = mx = 255; }
                s_textures[id].amin = mn; s_textures[id].amax = mx;
            }
        }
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
int tgfx_tex_alive(TGfxTex h) {
    int i = (int) h - 1;
    return i >= 0 && i < s_ntex && s_textures[i].used;
}
void tgfx_tex_release(TGfxTex t) {
    int i = (int)t - 1;
    if (i < 0 || i >= s_ntex || !s_textures[i].used) return;
    /* PD-revision 4: one owner going away must not destroy an object another live block
     * still references (content-hash dedup shares the GPU object). */
    if (--s_textures[i].refs > 0) return;
    glDeleteTextures(1, &s_textures[i].tex);
    s_textures[i].used = 0; s_textures[i].hash = 0; s_textures[i].refs = 0;
}

/* ============================ meshes ============================
/* ★ RESOURCE LIFECYCLE TRACE (TUROK_NATIVE_MESHTRACE=<slot>). The iter-50 measurement found
 * that three live slots hold a GL buffer whose CONTENTS are not the vertices we uploaded (the
 * readback decodes as float data — `c=0000803f` is 1.0f little-endian — and projects to a
 * screen-filling wedge), which only has one explanation: the GL buffer NAME was deleted while the
 * slot still pointed at it, so glGenBuffers handed the same name to somebody else (Fast3D's own
 * float vertex buffers). This trace prints every create / final release of one slot with the
 * generated name and the owner, so the delete-vs-use ordering is read off the timeline instead
 * of guessed. */
static int mtrace_wanted(int slot)
{
    static int s_slot = -2;
    if (s_slot == -2) { const char *v = getenv("TUROK_NATIVE_MESHTRACE");
                        s_slot = v ? atoi(v) : -1; }
    return s_slot >= 0 && slot == s_slot;
}
static void mtrace(const char *op, int slot, int refs, unsigned vbo, int nv)
{
    static unsigned s_seq;
    if (!mtrace_wanted(slot)) return;
    fprintf(stderr, "[mtrace] n=%u op=%s slot=%d h=%d refs=%d vbo=%u nv=%d\n",
            s_seq++, op, slot, slot + 1, refs, vbo, nv);
}
TGfxMesh tgfx_mesh_create(const TGfxVtxN64 *v, int nv, const uint16_t *idx, int ni, uint64_t content_hash) {
    if (!s_inited) tgfx_init();
    TGfxMesh h = tgfx_mesh_lookup(content_hash);
    if (h != TGFX_NULL) {
        /* PD-revision 4: dedup hit = another owner on the same GPU buffers. */
        if (tgfx_owner_adopt(TGFX_RES_MESH, (uint32_t) h))
            s_meshes[(int)h - 1].refs++;
        return h;
    }
    {
/* PD-revision 4: reuse a freed slot instead of only ever appending, so an evict/reload
 * cycle (the cart cache relocates by design) does not grow this table without bound. */
        int id = -1;
        for (int i = 0; i < s_nmesh; i++) if (!s_meshes[i].used) { id = i; break; }
        if (id < 0) {
            if (s_nmesh == s_capmesh) {
                int nc = s_capmesh ? s_capmesh * 2 : 256;
                GlMesh *nm = (GlMesh *)realloc(s_meshes, nc * sizeof(GlMesh));
                if (!nm) return TGFX_NULL;
                s_meshes = nm; s_capmesh = nc;
            }
            id = s_nmesh++;
        }
        memset(&s_meshes[id], 0, sizeof(s_meshes[id]));
        /* ★ MIXED-MODE HAZARD #2 (iter 50): Fast3D uploads its interleaved vertex stream with
         * `glBufferData(GL_ARRAY_BUFFER, ...)` on **whichever buffer is currently bound**
         * (port/fast3d/gfx_opengl.cpp:897); it binds `opengl_vbo` once at init
         * (port/fast3d/gfx_opengl.cpp:1119-1120) and never rebinds. So a mesh CREATED mid-frame (the
         * cart cache streams a block during play) used to leave OUR static VBO bound, and the
         * interpreter's next upload overwrote it with its float vertex stream: the section then
         * rasterised foreign geometry (measured at warp 8000 / slot 224 — the buffer read back as
         * 168 bytes of floats, `c=0000803f` = 1.0f, a screen-filling 32 718-px fog wedge, while
         * every CPU-side reading of that mesh stayed a 2-px sliver). The draw path already hands the
         * context back exactly as it found it (see tgfx_draw_mesh_mvp); the CREATE path must too.
         * Binding our own VAO around the IBO creation also keeps Fast3D's VAO element binding
         * untouched (ELEMENT_ARRAY_BUFFER is VAO state). */
        GLint cre_vao = 0, cre_abuf = 0;
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &cre_vao);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &cre_abuf);
        glBindVertexArray(s_vao);
        glGenBuffers(1, &s_meshes[id].vbo);
        mtrace("create", id, 1, (unsigned) s_meshes[id].vbo, nv);
        /* ★ NAME-ALIAS GUARD (iter 50): a GL buffer name that two live slots both point at means
         * one of them will delete the other's storage (and a later glGenBuffers hands that name to a
         * different subsystem, which is how a static mesh ends up uploading 168 bytes of somebody
         * else's float vertices into the slot that draws a screen-filling wedge). Cheap enough to
         * leave on: s_nmesh is a few hundred and this runs once per create. */
        for (int j = 0; j < s_nmesh; j++)
            if (j != id && s_meshes[j].used && s_meshes[j].vbo &&
                s_meshes[j].vbo == s_meshes[id].vbo)
                fprintf(stderr, "[vboalias] create slot=%d name=%u already held by live slot=%d (hash=%016llx)\n",
                        id, (unsigned) s_meshes[id].vbo, j, (unsigned long long) s_meshes[j].hash);
        glBindBuffer(GL_ARRAY_BUFFER, s_meshes[id].vbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)nv * sizeof(TGfxVtxN64)), v, GL_STATIC_DRAW);
        if (mtrace_wanted(id)) {   /* does the upload land at once? (separates "bad upload" from
                                    * "someone overwrote the name later") */
            TGfxVtxN64 *rb = (TGfxVtxN64 *) malloc((size_t) nv * sizeof(TGfxVtxN64));
            if (rb) {
                const GLint e0 = (GLint) glGetError();
                glGetBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)((size_t) nv * sizeof(TGfxVtxN64)), rb);
                fprintf(stderr, "[mtrace]   upload verify slot=%d nv=%d match=%d glerr(pre=%d,post=%d)\n",
                        id, nv, memcmp(rb, v, (size_t) nv * sizeof(TGfxVtxN64)) ? 0 : 1, (int) e0, (int) glGetError());
                free(rb);
            }
        }
        {
            GLuint ibo = 0;
            if (ni > 0 && idx) {
                glGenBuffers(1, &ibo);
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
                glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)((size_t)ni * sizeof(uint16_t)), idx, GL_STATIC_DRAW);
            }
            s_meshes[id].ibo = ibo;
        }
        glBindVertexArray((GLuint) cre_vao);
        glBindBuffer(GL_ARRAY_BUFFER, (GLuint) cre_abuf);
        s_meshes[id].index_count = (GLsizei)ni;
        s_meshes[id].hash = content_hash;
        s_meshes[id].used = 1;
        s_meshes[id].refs = 1;
        /* PD-revision 3: keep the CPU copy for the near-clip path (see the GlMesh comment). */
        s_meshes[id].verts = (TGfxVtxN64 *)malloc((size_t)nv * sizeof(TGfxVtxN64));
        s_meshes[id].nverts = s_meshes[id].verts ? nv : 0;
        if (s_meshes[id].verts) memcpy(s_meshes[id].verts, v, (size_t)nv * sizeof(TGfxVtxN64));
        s_meshes[id].indices = NULL; s_meshes[id].nindices = 0;
        if (ni > 0 && idx) {
            s_meshes[id].indices = (uint16_t *)malloc((size_t)ni * sizeof(uint16_t));
            if (s_meshes[id].indices) { memcpy(s_meshes[id].indices, idx, (size_t)ni * sizeof(uint16_t));
                                        s_meshes[id].nindices = ni; }
        }
        /* PD-revision 3: object-space AABB (only the vertices the index list actually references are
         * needed, but the whole array bounds them too and is cheaper). */
        { float mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
          for (int i = 0; i < nv; i++) {
              const float p[3] = { (float)v[i].x, (float)v[i].y, (float)v[i].z };
              for (int k = 0; k < 3; k++) { if (p[k] < mn[k]) mn[k] = p[k]; if (p[k] > mx[k]) mx[k] = p[k]; }
          }
          for (int k = 0; k < 3; k++) { s_meshes[id].mn[k] = mn[k]; s_meshes[id].mx[k] = mx[k]; } }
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
/* Morph destination sections (CGeometry__Morph) blend new positions/normals into the live Vtx
 * array each frame. Refresh the static VBO in place and the CPU copy/AABB the near-clipper uses.
 * Same context discipline as create: Fast3D owns the bindings at rest (MIXED-MODE HAZARD #2). */
void tgfx_mesh_update_verts(TGfxMesh m, const TGfxVtxN64 *v, int nv) {
    int i = (int)m - 1;
    if (!s_inited || i < 0 || i >= s_nmesh || !s_meshes[i].used) return;
    if (!v || nv <= 0 || nv != s_meshes[i].nverts || !s_meshes[i].verts) return;
    {
        GLint cre_vao = 0, cre_abuf = 0;
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &cre_vao);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &cre_abuf);
        glBindVertexArray(s_vao);
        glBindBuffer(GL_ARRAY_BUFFER, s_meshes[i].vbo);
        glBufferSubData(GL_ARRAY_BUFFER, 0,
                        (GLsizeiptr)((size_t)nv * sizeof(TGfxVtxN64)), v);
        glBindVertexArray((GLuint) cre_vao);
        glBindBuffer(GL_ARRAY_BUFFER, (GLuint) cre_abuf);
    }
    memcpy(s_meshes[i].verts, v, (size_t)nv * sizeof(TGfxVtxN64));
    { float mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
      for (int j = 0; j < nv; j++) {
          const float p[3] = { (float)v[j].x, (float)v[j].y, (float)v[j].z };
          for (int k = 0; k < 3; k++) { if (p[k] < mn[k]) mn[k] = p[k]; if (p[k] > mx[k]) mx[k] = p[k]; }
      }
      for (int k = 0; k < 3; k++) { s_meshes[i].mn[k] = mn[k]; s_meshes[i].mx[k] = mx[k]; } }
}
void tgfx_mesh_release(TGfxMesh m) {
    int i = (int)m - 1;
    if (i < 0 || i >= s_nmesh || !s_meshes[i].used) return;
    /* PD-revision 4: refcounted — see tgfx_tex_release. */
    mtrace((s_meshes[i].refs <= 1) ? "release+free" : "release", i, s_meshes[i].refs,
           (unsigned) s_meshes[i].vbo, s_meshes[i].nverts);
    if (--s_meshes[i].refs > 0) return;
    for (int j = 0; j < s_nmesh; j++)
        if (j != i && s_meshes[j].used && s_meshes[j].vbo && s_meshes[j].vbo == s_meshes[i].vbo)
            fprintf(stderr, "[vboalias] release slot=%d name=%u ALSO held by live slot=%d -> deleting its storage\n",
                    i, (unsigned) s_meshes[i].vbo, j);
    glDeleteBuffers(1, &s_meshes[i].vbo);
    if (s_meshes[i].ibo) glDeleteBuffers(1, &s_meshes[i].ibo);
    s_meshes[i].used = 0; s_meshes[i].hash = 0; s_meshes[i].refs = 0;
    s_meshes[i].vbo = s_meshes[i].ibo = 0; s_meshes[i].index_count = 0;
    free(s_meshes[i].verts);    s_meshes[i].verts = NULL;    s_meshes[i].nverts = 0;
    free(s_meshes[i].indices);  s_meshes[i].indices = NULL;  s_meshes[i].nindices = 0;
}

/* PD-revision 4 leak probe (TUROK_NATIVE_RESLOG=1): live handle counts. */
void tgfx_resource_stats(int *mesh_live, int *tex_live) {
    int m = 0, t = 0, i;
    for (i = 0; i < s_nmesh; i++) if (s_meshes[i].used) m++;
    for (i = 0; i < s_ntex; i++) if (s_textures[i].used) t++;
    if (mesh_live) *mesh_live = m;
    if (tex_live)  *tex_live = t;
}

/* PD-revision 3: classify a mesh against the eye plane (see turok_gfx.h). Column-major mp, the
 * same layout the draw submits, so the classification is in the draw's own clip space. */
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
    s_tex_edge = 0;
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
        /* S7 shadow: `G_RM_ZB_XLU_DECAL2` (RM_ZB_XLU_DECAL, gbi.h:849) is Z_CMP|IM_RD|
         * CVG_DST_FULL|FORCE_BL|ZMODE_DEC with blend (IN, A_IN, MEM, 1MA) — an alpha blend with
         * NO depth write, exactly this group. Without the case it fell through to the opaque
         * default, so a native decal shadow wrote depth and rendered solid black. The DEC z-mode's
         * LEQUAL + polygon offset comes from apply_depth_state() (the interpreter's published
         * depth state), not from here. */
        case TGFX_RM_FOG_SHADE_A_ZB_XLU_DECAL:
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

        /* ---- alpha-test masked cutout (CVG_X_ALPHA / TEX_EDGE) ---- */
        case TGFX_RM_FOG_SHADE_A_TEX_EDGE:
        case TGFX_RM_TEX_EDGE:
            glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glEnable(GL_DEPTH_TEST); glDepthMask(GL_TRUE); s_alphaRef = 0.0f; s_tex_edge = 1; break;
        case TGFX_RM_TEX_EDGE_NODEPTH:
            glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glDisable(GL_DEPTH_TEST); glDepthMask(GL_FALSE); s_alphaRef = 0.0f; s_tex_edge = 1; break;
        /* S11 (3DS-7d): the reference's texedge rule makes the surviving fragments OPAQUE
         * (`c.a > 0.19 -> c.a = 1.0`), so the blend it leaves enabled multiplies by 1 and the net
         * result IS an opaque draw. Saying it as "blend off" is the same pixels here, and it is the
         * only form the PICA arm can reproduce (its cutout cannot also force alpha to 1) — see the
         * preset note in turok_gfx.h. The cutout stays (s_tex_edge), so coverage still decides. */
        case TGFX_RM_TEX_EDGE_OPAQUE_NODEPTH:
            glDisable(GL_BLEND);
            glDisable(GL_DEPTH_TEST); glDepthMask(GL_FALSE); s_alphaRef = 0.0f; s_tex_edge = 1; break;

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

/* GBI-free S2 — per-material uniforms that ALSO depend on the interpreter's LIVE light state
 * (the 16-selector combiner row, the LIT flag, and Fast3D's light coefficients/colours). Kept
 * separate from set_frame_uniforms (which owns the MVP) so the native replay can refresh it even
 * when tgfx_bind_material() de-dups the material key and skips the rest. */
static void upload_material_uniforms(const TGfxMaterial *m) {
    if (!m) return;
    /* prim/env are per-MATERIAL, not per-key: two materials can share the dedup key
     * (combine/render/flags + tex + scales) while carrying different prim/env colours,
     * and tgfx_bind_material() only uploads them (in set_frame_uniforms) when the bind
     * is not de-duped. Uploading here — on every draw — keeps a de-duped draw from
     * inheriting the previous draw's prim/env (measured: title logo bevels and the
     * fx6000 boss arena shaded x0.59 by a stale prim (150,113,0) in place of the
     * material's (255,191,0)). */
    if (s_u_prim >= 0) glUniform4f(s_u_prim, m->prim[0] / 255.0f, m->prim[1] / 255.0f, m->prim[2] / 255.0f, m->prim[3] / 255.0f);
    if (s_u_env  >= 0) glUniform4f(s_u_env,  m->env[0] / 255.0f,  m->env[1] / 255.0f,  m->env[2] / 255.0f,  m->env[3] / 255.0f);
    {
        int ov = lit_override();
        if (s_u_lit >= 0)
            glUniform1i(s_u_lit, (ov >= 0) ? ov : ((m->key.flags & TGFX_MF_LIGHTING) ? 1 : 0));
    }
    if (s_u_shadeGain >= 0) glUniform1f(s_u_shadeGain, shade_gain());
    /* Texgen is per-material; the coefficients are per-frame (published by the interpreter at the
     * marker) and re-uploaded here so a de-duped material cannot inherit the previous flag. */
    if (s_u_texgen >= 0)
        glUniform1i(s_u_texgen, ((m->key.flags & TGFX_MF_TEXGEN) && s_tg_valid) ? 1 : 0);
    /* Second texture unit, same reason it lives here rather than in set_frame_uniforms: this runs
     * on EVERY draw, so a de-duped material cannot leave the flag stale for a draw that follows
     * with a one-tile combiner. */
    if (s_u_useTex1 >= 0)
        glUniform1i(s_u_useTex1, (m->key.flags & TGFX_MF_TEX1) ? 1 : 0);
    if (s_u_lookat >= 0 && s_tg_valid)
        glUniform3fv(s_u_lookat, 2, &s_lookat[0][0]);
    {
        int ndir = (s_lit_n > 0) ? s_lit_n - 1 : 0;
        if (ndir > 8) ndir = 8;
        if (s_u_nlights >= 0) glUniform1i(s_u_nlights, ndir);
        if (s_u_ambient >= 0) glUniform3fv(s_u_ambient, 1, s_lit_amb);
        for (int i = 0; i < ndir; i++) {
            if (s_u_lcoeff >= 0) glUniform3fv(s_u_lcoeff + i, 1, s_lit_coeff[i]);
            if (s_u_lcol   >= 0) glUniform3fv(s_u_lcol + i, 1, s_lit_col[i]);
        }
    }
    if (s_u_cc >= 0) {
        GLint ccv[16];
        const unsigned char *row = (m->key.combine < TGFX_CC_COUNT) ? g_turok_cc_selectors[m->key.combine] : NULL;
        for (int i = 0; i < 16; i++) ccv[i] = row ? (GLint) row[i] : 0;
        glUniform1iv(s_u_cc, 16, ccv);
    }
    /* Both alpha-coverage rules live HERE (not in bind()) because this runs on EVERY draw, so a
     * de-duped material still refreshes them, and a mixed frame cannot inherit the previous
     * section's coverage rule. */
    if (s_u_edge >= 0) glUniform1i(s_u_edge, s_tex_edge);
    if (s_u_edgeref >= 0) glUniform1f(s_u_edgeref, native_edge_ref());
    if (s_u_amask >= 0) glUniform1i(s_u_amask, (m->key.flags & TGFX_MF_ALPHA_MASK) ? 1 : 0);
    if (s_u_2cyc  >= 0) glUniform1i(s_u_2cyc, s_cycle_2cyc);
    if (s_u_lod >= 0) glUniform1f(s_u_lod, 0.0f);
    if (s_u_primlod >= 0) glUniform1f(s_u_primlod, m->prim_lod / 255.0f);
}

/* UV quantizer (Fast3D's (tc*factor)>>16). tex_q == 0 disables it (2D/worldless draws).
 * Split out of set_frame_uniforms because the clipped path supplies ALREADY-normalised uv and
 * must clear it per DRAW — a de-duped bind would otherwise leave the previous clipped draw's
 * q=0 in place and collapse a following mesh's texcoords to texel (0,0). */
static void upload_uv_uniforms(const TGfxMaterial *m, float ts, float tt) {
    float qs = m ? m->tex_q_s : 0.0f;
    float qt = m ? m->tex_q_t : 0.0f;
    float ss = ts, st = tt;
    if (!(quant_mask() & 4)) { qs = 0.0f; qt = 0.0f; }   /* A/B: UV quantization off */
    if (qs != 0.0f) ss = ts / qs; else qs = 0.0f;        /* ss == 1/(32*width) */
    if (qt != 0.0f) st = tt / qt; else qt = 0.0f;
    if (s_u_texQ   >= 0) glUniform2f(s_u_texQ,   qs, qt);
    if (s_u_uvStep >= 0) glUniform2f(s_u_uvStep, ss, st);
}

/* HALF-TEXEL CENTRE OFFSET (the shader's u_uvBias). Fast3D adds `u += 0.5f; v += 0.5f;` for every
 * non-rect draw that is not G_TF_POINT filtered (port/fast3d/gfx_pc.cpp:2072-2075) before dividing by
 * the texture size (:2079): the GL convention puts texel CENTRES at k+0.5 while an N64 fixed-point
 * texcoord addresses the texel CORNER. Turok's world always sets G_TF_BILERP (tengine.c:1408) and only
 * the 2-D path (onscrn.c:3003) uses POINT, so the native path applies the bias whenever a texture is
 * bound. Lever TUROK_NATIVE_UVBIAS=0 restores the pre-bias behaviour so it can be A/B'd in place. */
static void uv_bias_for(const TGfxMaterial *m, float *bs, float *bt) {
    static int s_on = -1;
    *bs = 0.0f; *bt = 0.0f;
    if (s_on < 0) { const char *v = getenv("TUROK_NATIVE_UVBIAS"); s_on = (v && v[0] == '0') ? 0 : 1; }
    if (!s_on || !m || m->tex == TGFX_NULL) return;
    {   int ti = (int) m->tex - 1;
        if (ti >= 0 && ti < s_ntex && s_textures[ti].used && s_textures[ti].w > 0 && s_textures[ti].h > 0) {
            *bs = 0.5f / (float) s_textures[ti].w;
            *bt = 0.5f / (float) s_textures[ti].h;
        }
    }
}
static void upload_uv_bias(const TGfxMaterial *m) {
    float bs, bt;
    uv_bias_for(m, &bs, &bt);
    if (s_u_uvBias >= 0) glUniform2f(s_u_uvBias, bs, bt);
}

/* Upload current MVP + common uniforms. */
static void set_frame_uniforms(const TGfxMaterial *m, float texscale_s, float texscale_t, int use_tex) {
    float mvp[16];
    mat_mul(mvp, s_proj, s_mvstack[s_mvdepth]);
    glUseProgram(s_prog);
    s_native_prog_bound = 1;
    if (s_u_texScale >= 0) glUniform2f(s_u_texScale, texscale_s, texscale_t);
    upload_uv_uniforms(m, texscale_s, texscale_t);
    upload_uv_bias(m);
    if (s_u_qlit >= 0) glUniform1i(s_u_qlit, (quant_mask() & 1) ? 1 : 0);
    if (s_u_qfog >= 0) glUniform1i(s_u_qfog, (quant_mask() & 2) ? 1 : 0);
    if (s_u_useTex >= 0) glUniform1i(s_u_useTex, use_tex);
    if (m) {
        if (s_u_prim >= 0) glUniform4f(s_u_prim, m->prim[0] / 255.0f, m->prim[1] / 255.0f, m->prim[2] / 255.0f, m->prim[3] / 255.0f);
        if (s_u_env  >= 0) glUniform4f(s_u_env,  m->env[0] / 255.0f,  m->env[1] / 255.0f,  m->env[2] / 255.0f,  m->env[3] / 255.0f);
    }
    {   /* TEMP diagnostic: TUROK_TGFX_FOGVIS=1 -> fragment output is this backend's fog factor. */
        static int s_on = -1;
        if (s_on < 0) s_on = getenv("TUROK_TGFX_FOGVIS") ? 1 : 0;
        if (s_u_fogvis >= 0) glUniform1i(s_u_fogvis, s_on);
    }
    /* Fog is applied exactly where the interpreter applies it: the section's material says
     * "no shade-alpha fog fold" (TGFX_MF_FOG) AND the display list has G_FOG set right now. Fast3D
     * computes per-vertex fog ONLY under `rsp.geometry_mode & G_FOG` (gfx_pc.cpp:1622); with the bit
     * clear it writes `rdp.fog_color.a` instead, which Turok leaves at 0, i.e. no fog at all.
     * Measured (w0/frame120, mask s1,s2, EGL): painting both paths' fog factor greyscale shows the
     * GBI factor is 0 over the whole near/mid ground band while the ungated native path mixed
     * 0.10-0.28 of the fog colour in - the band's blue over-tint. */
    int fog = (m && (m->key.flags & TGFX_MF_FOG) && s_geom_fog && s_draw_fog) ? 1 : 0;
    {   /* TUROK_NATIVE_FOGGATE=0 restores the ungated behaviour (A/B the fix). */
        static int s_gate = -1;
        if (s_gate < 0) { const char *v = getenv("TUROK_NATIVE_FOGGATE");
                          s_gate = (v && v[0] == '0') ? 0 : 1; }
        if (!s_gate) fog = (m && (m->key.flags & TGFX_MF_FOG)) ? 1 : 0;
    }
    {   /* TEMP diagnostic: TUROK_TGFX_NOFOG=1 disables fog on the native path to separate a
         * transform bug from a fog-factor bug (both show as a uniform fog-coloured frame). */
        static int s_nofog = -1;
        if (s_nofog < 0) s_nofog = getenv("TUROK_TGFX_NOFOG") ? 1 : 0;
        if (s_nofog) fog = 0;
    }
    if (s_u_alphaRef >= 0) glUniform1f(s_u_alphaRef, s_alphaRef);
    if (s_u_opaque >= 0) glUniform1i(s_u_opaque, s_opaque);
    if (s_u_useFog >= 0) glUniform1i(s_u_useFog, fog);
    if (fog) {
        /* Fast3D: d->fog = clamp(z/w * fog_mul + fog_offset, 0, 255) with the RAW G_MOVEMEM values
         * (fog_mul = 128000/(max-min), fog_offset = (500-min)*256/(max-min)); the shader mirrors this. */
        /* TEMP diagnostic (TUROK_TGFX_FOGSCALE=k): scale the native fog multiplier only, to measure
         * the RATIO between the native and the GBI fog factor when the two paths disagree on a
         * distance-gradient surface (a 2x error and a 1.05x error mean different bugs). */
        static float s_fogscale = -1.0f;
        if (s_fogscale < 0.0f) { const char *v = getenv("TUROK_TGFX_FOGSCALE");
                                s_fogscale = v ? (float) atof(v) : 1.0f; if (s_fogscale <= 0.0f) s_fogscale = 1.0f; }
        if (s_u_fogMul >= 0) glUniform1f(s_u_fogMul, (float) s_fog_mul * s_fogscale);
        if (s_u_fogOff >= 0) glUniform1f(s_u_fogOff, (float) s_fog_off);
        if (s_u_fogColor >= 0) glUniform4f(s_u_fogColor, s_fog_rgba[0] / 255.0f, s_fog_rgba[1] / 255.0f, s_fog_rgba[2] / 255.0f, 1.0f);
    }
}

/* N64 tile wrap -> GL. Mirrors what the interpreter's texture cache keeps per (cms, cmt)
 * (gfx_pc.cpp import_texture: G_TX_CLAMP -> clamp, G_TX_MIRROR -> mirror, else repeat). */
static void apply_wrap(const TGfxMaterial *m) {
    GLint ws = (m->key.flags & TGFX_MF_MIRROR_S) ? GL_MIRRORED_REPEAT
             : (m->key.flags & TGFX_MF_CLAMP_S)  ? GL_CLAMP_TO_EDGE : GL_REPEAT;
    GLint wt = (m->key.flags & TGFX_MF_MIRROR_T) ? GL_MIRRORED_REPEAT
             : (m->key.flags & TGFX_MF_CLAMP_T)  ? GL_CLAMP_TO_EDGE : GL_REPEAT;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, ws);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wt);
}

void tgfx_bind_material(const TGfxMaterial *m) {
    if (!m) return;
    if (s_bound_valid
        && memcmp(&s_bound_key, &m->key, sizeof(TGfxMaterialKey)) == 0
        && s_bound_tex == m->tex
        && s_bound_tex1 == m->tex1
        && s_bound_ts == m->tex_scale_s && s_bound_tt == m->tex_scale_t) return;
    s_bound_key = m->key;
    s_bound_tex = m->tex;
    s_bound_tex1 = m->tex1;
    s_bound_ts = m->tex_scale_s;
    s_bound_tt = m->tex_scale_t;
    s_bound_valid = 1;
    apply_render_state((TGfxRender)m->key.render);
    GLuint tex = 0;
    int use_tex = 0;
    int ti = (m->tex != TGFX_NULL) ? (int) m->tex - 1 : -1;
    if (ti >= 0 && ti < s_ntex && s_textures[ti].used) { tex = s_textures[ti].tex; use_tex = 1; }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    if (tex) {
        apply_wrap(m);
        /* Per-draw sampler filter, the native twin of the interpreter's per-draw
         * set_sampler_parameters (port/fast3d/gfx_opengl.cpp:774-789): G_TF_POINT is NEAREST on
         * BOTH filters (the N64 texrect is NOLOD, so there is no mip to pick), the default is the
         * bilinear + mip chain every other native draw mirrors. The flag is part of the material
         * KEY, so a switching frame cannot inherit the previous draw's choice. */
        if (m->key.flags & TGFX_MF_TEX_POINT) {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        } else {
            int pot = (s_textures[ti].w > 0) && (s_textures[ti].h > 0)
                   && !(s_textures[ti].w & (s_textures[ti].w - 1))
                   && !(s_textures[ti].h & (s_textures[ti].h - 1));
            /* ★ G_TL_TILE sections (non-MM16RGBA) sample LEVEL 0: the reference's rdp.tex_lod is
             * OFF there, so set_sampler_parameters picks min_filters[..][0] = GL_LINEAR (no mip)
             * (port/fast3d/gfx_opengl.cpp:782-783). Mirror it — this was the whole `map` residual
             * (findings/s1s2-map-residual-is-the-mip-path.md). MM16RGBA sections keep the mip chain. */
            int no_mip = (m->key.flags & TGFX_MF_NO_MIP) != 0;
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                            (pot && !no_mip) ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        }
        /* Diagnostic sampler levers — applied HERE because this is the call that owns the state
         * (a create-time write is overwritten by the per-draw block above). Defaults are inert. */
        if (native_mag_point()) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        {   int mo = native_min_off();
            if (mo == 1)      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            else if (mo == 2) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); }
        {   float b = native_mip_bias();
            if (b != 0.0f) glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, b); }
    }
    if (s_u_tex >= 0) { glUseProgram(s_prog); glUniform1i(s_u_tex, 0); }
    /* SECOND TEXTURE UNIT (TGFX_MF_TEX1): bind the material's tile1 to unit 1 with the same wrap /
     * filter policy as unit 0 (the RDP applies ONE filter and one wrap mode set to both tiles of a
     * draw). Always re-bind the sampler uniform: the program is shared with every other draw, so a
     * stale unit-1 binding on a draw that does NOT set the flag is unreachable (`u_useTex1` is 0)
     * but a stale TEXTURE is still worth avoiding for the debug paths. */
    if (s_u_tex1 >= 0) glUniform1i(s_u_tex1, 1);
    {
        GLuint tex1 = 0;
        if (m->key.flags & TGFX_MF_TEX1) {
            int t1i = (m->tex1 != TGFX_NULL) ? (int) m->tex1 - 1 : -1;
            if (t1i >= 0 && t1i < s_ntex && s_textures[t1i].used) tex1 = s_textures[t1i].tex;
        }
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, tex1);
        if (tex1) {
            apply_wrap(m);
            if (m->key.flags & TGFX_MF_TEX_POINT) {
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            } else {
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            }
        }
        glActiveTexture(GL_TEXTURE0);
    }
    set_frame_uniforms(m, m->tex_scale_s, m->tex_scale_t, use_tex);
    upload_material_uniforms(m);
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

/* PD-revision 1: Fast3D ⇄ native shared-GPU-state invalidation (turok_gfx.h). The GL backend
 * keeps two shadows of "what I last put on the shared context" — the material key (render state
 * + texture + uniforms) and the native shader program. Fast3D and the native path share one GL
 * context, so any interpreter state it programs (depth/blend/alpha/program/texture) makes those
 * shadows stale. gfx_pc.cpp drops them at the right moments; see gfx_interp_state_invalidate(). */
void tgfx_mat_invalidate(void) { s_bound_valid = 0; }
void tgfx_note_pipeline_lost(void) { s_native_prog_bound = 0; s_bound_valid = 0; }

/* ============================ native draw transport (S2) ============================
 * Render one staged world section using an MVP supplied by the interpreter (Fast3D's live
 * rsp.MP_matrix). mp is a row-major float[4][4] flattened (mp[c*4+r] == MP[c][r]); uploaded
 * with GL_FALSE (column-major) so GLSL sees M[c][r] == MP[c][r] and out[r] = Σ_c MP[c][r]*v[c]
 * — bit-for-bit the same clip-space vertex Fast3D computes (see findings/game-fed-transform-seam). */
int tgfx_native_draw_supported(void) { return 1; }
/* One GL transport serves every seam here (PC acceptance is `tools/golden_capture.sh` over the
 * golden scenes at `TUROK_NATIVE=all`), so the per-path query is the constant. Kept as a real
 * function so the Citro3D backend, where the transports are only partly built, can answer differently
 * without every game call site changing again. */
int tgfx_native_seam_supported(uint32_t seam) { (void) seam; return 1; }

/* TEMP diagnostic (TUROK_NATIVE_BOXLOG=1): print every native draw whose object AABB projects to a
 * LARGE screen area, with the material key, so a giant wedge/shard can be traced to the mesh that
 * produced it. Reports NDC bbox (x/y in [-1,1] = on screen) + the min w over the corners. */
static void boxlog_draw(int i, const TGfxMaterial *mat, const float *mp)
{
    static int s_on = -1; static int s_n = 0;
    float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f, wmin = 1e30f;
    if (s_on < 0) s_on = getenv("TUROK_NATIVE_BOXLOG") ? 1 : 0;
    if (!s_on || !mp || s_n > 6000) return;
    for (int c = 0; c < 8; c++) {
        const float p[3] = { (c & 1) ? s_meshes[i].mx[0] : s_meshes[i].mn[0],
                             (c & 2) ? s_meshes[i].mx[1] : s_meshes[i].mn[1],
                             (c & 4) ? s_meshes[i].mx[2] : s_meshes[i].mn[2] };
        const float x = p[0]*mp[0] + p[1]*mp[4] + p[2]*mp[8]  + mp[12];
        const float y = p[0]*mp[1] + p[1]*mp[5] + p[2]*mp[9]  + mp[13];
        const float w = p[0]*mp[3] + p[1]*mp[7] + p[2]*mp[11] + mp[15];
        if (w < wmin) wmin = w;
        if (w > 1e-6f) { float nx = x / w, ny = y / w;
            if (nx < x0) x0 = nx; if (nx > x1) x1 = nx;
            if (ny < y0) y0 = ny; if (ny > y1) y1 = ny; }
    }
    if (s_on) {
        /* ★ FOG PARITY: Turok's fog is `clamp(z/w * fog_mul + fog_offset, 0, 255)` and its
         * (mul, off) are ~(25600, -25344), i.e. `mul*(z/w - 0.99)`. The factor is therefore a
         * HYPER-SENSITIVE function of z/w near 1 (Δz/w of 1e-3 = 25 fog units = 10 %), so a
         * sub-percent difference in the decoded projection/modelview shows up as a big colour
         * shift on a distance-gradient surface. Print the mesh's own factor range next to the
         * NDC box so it can be compared with TUROK_FOGLOG's interpreter-side range. */
        float f0 = 1e9f, f1 = -1e9f, zw0 = 1e9f, zw1 = -1e9f;
        if (mp && s_meshes[i].verts) {
            for (int k = 0; k < s_meshes[i].nverts; k++) {
                const TGfxVtxN64 *v = &s_meshes[i].verts[k];
                const float pz = (float)v->x*mp[2] + (float)v->y*mp[6] + (float)v->z*mp[10] + mp[14];
                const float pw = (float)v->x*mp[3] + (float)v->y*mp[7] + (float)v->z*mp[11] + mp[15];
                if (pw <= 1e-6f) continue;
                const float zw = pz / pw;
                const float f  = zw * (float)s_fog_mul + (float)s_fog_off;
                if (zw < zw0) zw0 = zw; if (zw > zw1) zw1 = zw;
                if (f  < f0)  f0  = f;  if (f  > f1)  f1  = f;
            }
        }
        s_n++;
        fprintf(stderr, "[box] mesh=%d tris=%d cc=%u rm=%u fl=%08x tex=%u ndc=(%.2f..%.2f, %.2f..%.2f) wmin=%.3f zw=(%.6f..%.6f) fog=(%.1f..%.1f)\n",
                i, (int)s_meshes[i].index_count / 3,
                mat ? mat->key.combine : 0u, mat ? mat->key.render : 0u,
                mat ? mat->key.flags : 0u, mat ? mat->tex : 0u,
                (double)x0, (double)x1, (double)y0, (double)y1, (double)wmin,
                (double)zw0, (double)zw1, (double)f0, (double)f1);
    }
}

/* ★ Per-mesh draw log (TUROK_NATIVE_MESHLOG="8,224"): one line per native draw of the listed
 * mesh INDICES (0-based; the handle is index+1) with the frame, the draw ordinal within the frame,
 * the APPLIED depth state and the transformed AABB. Written for the inter-seam questions a pixel
 * diff cannot answer — e.g. "does enabling seam X change another seam's draw at all, and how?"
 * (findings/s7-shadow-seam-breaks-under-native-world.md). Unlike ALPHALOG it filters, so it does
 * not hit the 4000-line cap while still showing every frame. */
static int meshlog_wanted(int i)
{
    static char s_list[256]; static int s_on = -1;
    char buf[256], *p;
    if (s_on < 0) { const char *v = getenv("TUROK_NATIVE_MESHLOG");
                    s_on = 0; if (v) { snprintf(s_list, sizeof s_list, "%s", v); s_on = 1; } }
    if (!s_on) return 0;
    snprintf(buf, sizeof buf, "%s", s_list);
    for (p = strtok(buf, ","); p; p = strtok(NULL, ","))
        if (atoi(p) == i || atoi(p) < 0) return 1;   /* <0 = "all meshes" (census mode) */
    return 0;
}
static void meshlog_draw(int i, const TGfxMaterial *mat, const float *mp)
{
    static unsigned s_draw, s_framesdraw;
    /* ★ FRAME GATE (finding p1-third-paint-binds-a-different-texture.md §5, probe #2):
     * `s_draw` is CUMULATIVE across the whole run, so a filtered MESHLOG row cannot be aligned with
     * a frame-gated probe (the watch fires at frame N; MESHLOG counts from 0).
     * TUROK_NATIVE_MESHLOG_FRAME=<n> restricts the rows to that native frame ordinal (the same
     * counter `tgfx_native_frame_no()` the watch uses), and prints the IN-FRAME ordinal `f#` so two
     * rows of one frame can be compared in order. */
    static int s_frame = -2;
    if (!meshlog_wanted(i) || !mp) return;
    {
        extern unsigned tgfx_native_frame_no(void);
        if (s_frame == -2) { const char *v = getenv("TUROK_NATIVE_MESHLOG_FRAME");
                             s_frame = (v && *v) ? atoi(v) : -1; }
        if (s_frame >= 0 && (int) tgfx_native_frame_no() != s_frame) return;
        {   static int s_lastfr = -1;
            if ((int) tgfx_native_frame_no() != s_lastfr) { s_lastfr = (int) tgfx_native_frame_no(); s_framesdraw = 0; }
        }
    }
    {
        float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f, wmin = 1e30f, zw1 = -1e30f;
        for (int c = 0; c < 8; c++) {
            const float p[3] = { (c & 1) ? s_meshes[i].mx[0] : s_meshes[i].mn[0],
                                 (c & 2) ? s_meshes[i].mx[1] : s_meshes[i].mn[1],
                                 (c & 4) ? s_meshes[i].mx[2] : s_meshes[i].mn[2] };
            const float x = p[0]*mp[0] + p[1]*mp[4] + p[2]*mp[8]  + mp[12];
            const float y = p[0]*mp[1] + p[1]*mp[5] + p[2]*mp[9]  + mp[13];
            const float z = p[0]*mp[2] + p[1]*mp[6] + p[2]*mp[10] + mp[14];
            const float w = p[0]*mp[3] + p[1]*mp[7] + p[2]*mp[11] + mp[15];
            if (w < wmin) wmin = w;
            if (w > 1e-6f) { const float nx = x / w, ny = y / w;
                if (nx < x0) x0 = nx; if (nx > x1) x1 = nx;
                if (ny < y0) y0 = ny; if (ny > y1) y1 = ny;
                if (z / w > zw1) zw1 = z / w; }
        }
        /* ★ CROSS-CHECK THE AABB AGAINST THE DATA THE GPU ACTUALLY GETS (iter 50). The iter-49
         * measurement left the frame contradicting its own attribution: slot 224 owns 32 718 wedge
         * px while its cached AABB projects to a 2-px sliver. Three independent readings split that
         * contradiction: (a) the AABB recomputed from `verts` NOW (a stale/clobbered mn/mx would
         * differ), (b) the NDC box of the REAL vertices (`verts`), which is a bound on what the
         * draw can cover only if it matches (a), and (c) whether the VBO GL holds is the same bytes
         * as `verts` (a recycled/overwritten buffer name would paint another mesh's geometry while
         * every CPU-side reading stays small), (d) any index >= nv (GL reads past the buffer).
         * NB the whole point is that these are INDEPENDENT of the slot-numbered instruments
         * (IDBUF/SKIPMESH agree with each other by construction). */
        float rmn[3], rmx[3], vx0 = 1e30f, vx1 = -1e30f, vy0 = 1e30f, vy1 = -1e30f;
        int vbehind = 0, maxidx = -1, nbadidx = 0, vbodiff = -1, bmatch = -1, vbo_size = -1;
        float bx0 = 1e30f, bx1 = -1e30f, by0 = 1e30f, by1 = -1e30f;
        rmn[0] = rmn[1] = rmn[2] = 1e30f; rmx[0] = rmx[1] = rmx[2] = -1e30f;
        if (s_meshes[i].verts) {
            for (int k = 0; k < s_meshes[i].nverts; k++) {
                const TGfxVtxN64 *v = &s_meshes[i].verts[k];
                const float p[3] = { (float) v->x, (float) v->y, (float) v->z };
                for (int c = 0; c < 3; c++) { if (p[c] < rmn[c]) rmn[c] = p[c]; if (p[c] > rmx[c]) rmx[c] = p[c]; }
                {
                    const float X = p[0]*mp[0] + p[1]*mp[4] + p[2]*mp[8]  + mp[12];
                    const float Y = p[0]*mp[1] + p[1]*mp[5] + p[2]*mp[9]  + mp[13];
                    const float W = p[0]*mp[3] + p[1]*mp[7] + p[2]*mp[11] + mp[15];
                    if (W > 1e-6f) { const float nx = X / W, ny = Y / W;
                        if (nx < vx0) vx0 = nx; if (nx > vx1) vx1 = nx;
                        if (ny < vy0) vy0 = ny; if (ny > vy1) vy1 = ny; }
                    else vbehind++;
                }
            }
            for (int k = 0; k < s_meshes[i].nindices; k++) {
                const int vi = (int) s_meshes[i].indices[k];
                if (vi > maxidx) maxidx = vi;
                if (vi < 0 || vi >= s_meshes[i].nverts) nbadidx++;
            }
            /* does the GPU-side buffer still hold what we uploaded? */
            if (s_meshes[i].vbo && s_meshes[i].nverts > 0) {
                static TGfxVtxN64 *s_rb; static int s_rbcap;
                const int nv = s_meshes[i].nverts;
                if (nv > s_rbcap) { TGfxVtxN64 *p2 = (TGfxVtxN64 *) realloc(s_rb, (size_t) nv * sizeof(*p2));
                                    if (p2) { s_rb = p2; s_rbcap = nv; } }
                if (s_rb) {
                    GLint prev = 0;
                    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prev);
                    glBindBuffer(GL_ARRAY_BUFFER, s_meshes[i].vbo);
                    glGetBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)((size_t) nv * sizeof(TGfxVtxN64)), s_rb);
                    glGetBufferParameteriv(GL_ARRAY_BUFFER, GL_BUFFER_SIZE, &vbo_size);
                    vbodiff = memcmp(s_rb, s_meshes[i].verts, (size_t) nv * sizeof(TGfxVtxN64)) ? 1 : 0;
                    glBindBuffer(GL_ARRAY_BUFFER, (GLuint) prev);
                    if (vbodiff) {
                        /* WHICH geometry does the GPU actually hold? Project the readback and
                         * find the live slot whose CPU copy it byte-matches: that names the mesh
                         * whose triangles this draw really rasterises. */
                        int k, j;
                        int fd = -1;
                        const int bsz = vbo_size;
                        for (k = 0; k < nv; k++)
                            if (memcmp(&s_rb[k], &s_meshes[i].verts[k], sizeof(TGfxVtxN64))) { fd = k; break; }
                        if (fd >= 0) {
                            const TGfxVtxN64 *a = &s_meshes[i].verts[fd], *b = &s_rb[fd];
                            fprintf(stderr, "[vbodiff] mesh=%d k=%d/%d glerr=%d bufsize=%d want=%d st=(%d,%d,%d s=%d t=%d c=%02x%02x%02x%02x)"
                                            " vb=(%d,%d,%d s=%d t=%d c=%02x%02x%02x%02x)\n",
                                    i, fd, nv, (int) glGetError(), (int) bsz, (int) ((size_t) nv * sizeof(TGfxVtxN64)),
                                    (int) a->x, (int) a->y, (int) a->z, (int) a->s, (int) a->t,
                                    a->cn.rgba[0], a->cn.rgba[1], a->cn.rgba[2], a->cn.rgba[3],
                                    (int) b->x, (int) b->y, (int) b->z, (int) b->s, (int) b->t,
                                    b->cn.rgba[0], b->cn.rgba[1], b->cn.rgba[2], b->cn.rgba[3]);
                        }
                        for (k = 0; k < nv; k++) {
                            const float p[3] = { (float) s_rb[k].x, (float) s_rb[k].y, (float) s_rb[k].z };
                            const float X = p[0]*mp[0] + p[1]*mp[4] + p[2]*mp[8]  + mp[12];
                            const float Y = p[0]*mp[1] + p[1]*mp[5] + p[2]*mp[9]  + mp[13];
                            const float W = p[0]*mp[3] + p[1]*mp[7] + p[2]*mp[11] + mp[15];
                            if (W > 1e-6f) { const float nx = X / W, ny = Y / W;
                                if (nx < bx0) bx0 = nx; if (nx > bx1) bx1 = nx;
                                if (ny < by0) by0 = ny; if (ny > by1) by1 = ny; }
                        }
                        for (j = 0; j < s_nmesh; j++)
                            if (j != i && s_meshes[j].used && s_meshes[j].verts &&
                                s_meshes[j].nverts == nv &&
                                !memcmp(s_meshes[j].verts, s_rb, (size_t) nv * sizeof(TGfxVtxN64)))
                                { bmatch = j; break; }
                    }
                }
            }
        }
        fprintf(stderr, "[mesh] d=%u f#%u mesh=%d hash=%016llx vbo=%u ni=%d nv=%d cc=%u rm=%u"
                        " prim=%02x%02x%02x%02x env=%02x%02x%02x%02x tex=%u"
                        " depth=%d,%d,%d,%d zm=%d ndc=(%.2f..%.2f, %.2f..%.2f) wmin=%.3f zwmax=%.6f"
                        " aabb_re=((%.1f,%.1f,%.1f)..(%.1f,%.1f,%.1f))"
                        " ndc_v=(%.2f..%.2f, %.2f..%.2f) wbehind=%d maxidx=%d nbadidx=%d vbodiff=%d"
                        " vbo_ndc=(%.2f..%.2f, %.2f..%.2f) vbo_src=%d\n",
                s_draw++, s_framesdraw++, i, (unsigned long long) s_meshes[i].hash,
                (unsigned) s_meshes[i].vbo, (int) s_meshes[i].index_count, s_meshes[i].nverts,
                mat ? mat->key.combine : 0u, mat ? mat->key.render : 0u,
                mat ? mat->prim[0] : 0u, mat ? mat->prim[1] : 0u,
                mat ? mat->prim[2] : 0u, mat ? mat->prim[3] : 0u,
                mat ? mat->env[0] : 0u, mat ? mat->env[1] : 0u,
                mat ? mat->env[2] : 0u, mat ? mat->env[3] : 0u,
                mat ? mat->tex : 0u,
                s_depth_test, s_depth_update, s_depth_compare, s_depth_src_prim, (int) s_zmode,
                (double) x0, (double) x1, (double) y0, (double) y1, (double) wmin, (double) zw1,
                (double) rmn[0], (double) rmn[1], (double) rmn[2],
                (double) rmx[0], (double) rmx[1], (double) rmx[2],
                (double) vx0, (double) vx1, (double) vy0, (double) vy1,
                vbehind, maxidx, nbadidx, vbodiff,
                (double) bx0, (double) bx1, (double) by0, (double) by1, bmatch);
    }
}

/* GBI-free S2 draw-ID attribution (TUROK_NATIVE_IDBUF=1). Paint every native draw with its MESH
 * HANDLE encoded in the colour, with blending disabled and depth writes forced on, so a captured
 * frame is a "who drew this pixel" map. It answers the question the pixel diff cannot: when a
 * region of the native frame is wrong, which draw owns it? Pair it with TUROK_NATIVE_BOXLOG=1,
 * which prints that handle's material (cc/rm/flags/tex) — the two together localise a fidelity
 * defect to one material without ablation (and without the hole an ablation always leaves).
 * Encoding: R = handle & 0xff, G = handle >> 8, B = 160 (a constant, so an un-attributable pixel
 * reads as background and not as handle 0). */
static int idbuf_on(void)
{
    static int s_on = -1;
    if (s_on < 0) s_on = getenv("TUROK_NATIVE_IDBUF") ? 1 : 0;
    return s_on;
}

/* ★ PIXEL-WATCH probe (TUROK_NATIVE_WATCH="x,y" [+ _WATCH_FRAME=N, default 200, and
 * _WATCH_SIZE=WxH]): after EVERY draw of ONE frame, read one pixel back and log the draw that
 * CHANGED it — kind (M = staged mesh, D = dynamic), handle, cc/rm/tex, and the before/after RGBA.
 *
 * WHY IT EXISTS. The three existing attribution instruments all report *some* projection of the
 * frame and each has a blind spot the other cannot cover:
 *   - IDBUF paints the whole frame with handle ids, but it forces depth-writes ON and blending
 *     OFF, so a draw that runs with the depth test DISABLED (or depth-write off) is hidden behind
 *     the frontmost depth winner and never shows up as the owner;
 *   - SKIPMESH/ONLYMESH (handle ablations) identify a *set* of draws but leave a hole, and a
 *     handle comparison is invalid across arms (mesh handles are creation-order dependent — see
 *     findings/s7-shadow-seam-breaks-under-native-world.md §45);
 *   - MESHLOG/BOXLOG print a draw's material and projected AABB, which bounds what it *can* cover
 *     but not what it *did*.
 * This probe answers the only question that settles a residual: WHICH DRAW WROTE THIS PIXEL, in
 * draw order, with nothing projected. It is 1 glReadPixels per draw (a pipeline sync) so it is
 * gated by env var AND by frame number — never enabled in a normal run.
 * Cost when armed: ~5.8k readbacks for the watched frame, i.e. seconds, not minutes. */
static int watch_on = -1, watch_x, watch_y, watch_frame = 200, watch_w = 640, watch_h = 480;
static int watch_nlog;
static int watch_proj;              /* this draw took a clip/pre-projection path */
static float watch_lastz = -2.0f;   /* last published depth at the watch pixel */
static unsigned watch_lastz24;      /* the same value as the raw 24-bit depth-buffer code (ULP view) */
static int watch_zdirty;           /* an intervening draw moved the depth value */
static int watch_cov_all;          /* TUROK_NATIVE_WATCH_ALL: cover-probe EVERY mesh, not just the painter */
static void pixwatch_init(void)
{
    const char *v;
    if (watch_on >= 0) return;
    watch_on = 0;
    v = getenv("TUROK_NATIVE_WATCH");
    if (!v || !v[0]) return;
    if (sscanf(v, "%d,%d", &watch_x, &watch_y) != 2) return;
    if ((v = getenv("TUROK_NATIVE_WATCH_FRAME")) && *v) watch_frame = atoi(v);
    if ((v = getenv("TUROK_NATIVE_WATCH_SIZE")) && *v) sscanf(v, "%dx%d", &watch_w, &watch_h);
    if ((v = getenv("TUROK_NATIVE_WATCH_ALL")) && *v) watch_cov_all = (*v != '0');
    watch_on = 1;
    fprintf(stderr, "[watch] armed px=(%d,%d) frame=%d size=%dx%d\n",
            watch_x, watch_y, watch_frame, watch_w, watch_h);
}
typedef struct { float x, y, z, w, u, v; unsigned char c[4]; } ClipVtx;

/* the clipped fan for the draw in progress (set by tgfx_draw_mesh_mvp, consumed by its GL block) */
static ClipVtx *s_clipv;
static int      s_nclip;
/* iter 88: the SAME fan, kept past the draw so the pixel watch can ask which triangle covered the
 * watched pixel. With TUROK_NATIVE_NEARCLIP/pre-projection the submitted geometry is the CPU fan,
 * not mesh+mvp, so a coverage test that recomputed from the mesh would test geometry GL never saw. */
static ClipVtx *s_wclipv;
static int      s_wnclip;

/* ★ iter 88 — THE COVERING-TRIANGLE PROBE (the probe iter 87 named).
 *
 * The two arms have only ever been compared as POPULATIONS: the reference's `[gbiwatch]` prints the
 * barycentric weights of every triangle of a *batch* that contains the pixel, and the native watch
 * prints the whole *mesh*'s uv span. A span over two different populations cannot be compared —
 * Fast3D splits one section mesh into multiple G_VTX-sized batches (the two_wire DL loads ≤32 verts
 * at a time), so "the reference U∈[48..967] and the native U∈[-511..319] are disjoint" (iter 87)
 * is an artefact of the populations, not yet a fact about a texel fetch.
 *
 * This prints, for the covering triangles of the mesh the native arm is about to draw, exactly the
 * reference's datum AND the one it is missing: the barycentric weights plus the PERSPECTIVE-CORRECT
 * interpolated NORMALISED uv (`Σλ·uv/w / Σλ·1/w`) — the two floats the sampler actually consumes.
 * If the reference and the native arm print the same uv at the same pixel, the fetch inputs agree
 * and the residual is inside the texel decode; if they differ, the difference IS the residual's
 * cause and its magnitude says whether it is a partition or a staging bug.
 *
 * Uses the SAME expression the reference uses (gfx_opengl.cpp gfx_opengl_gbiwatch: window coords
 * from clip via the live GL viewport, half-pixel centre, 1e-3 edge slack, perspective-correct z),
 * so a disagreement is a difference in the submitted vertices, not in the probe. */
static void pixwatch_cover(const GlMesh *g, int i, const TGfxMaterial *mat, const float *mp)
{
    if (!g || !g->verts || !g->indices || !mat || !mp) return;
    /* the run in progress may be the CPU clip/project fan, whose vertices are ALREADY clip-space
     * under an identity MVP; otherwise the mesh verts go through mp exactly as the shader does. */
    const int use_clip = (s_wnclip >= 3 && s_wclipv != NULL);
    const int nv_clip = use_clip ? s_wnclip : 0;
    const int ntri = use_clip ? nv_clip / 3 : g->index_count / 3;
    const double sx = watch_x + 0.5, sy = (watch_h - 1 - watch_y) + 0.5;
    int printed = 0;
    for (int t = 0; t < ntri && printed < 4; t++) {
        double cx[3], cy[3], cz[3], uz[3], vz[3], iow[3], nx[3], ny[3];
        int ok = 1;
        for (int k = 0; k < 3; k++) {
            float p[4], nu, nvv;
            if (use_clip) {
                const ClipVtx *q = &s_wclipv[t * 3 + k];
                p[0] = q->x; p[1] = q->y; p[2] = q->z; p[3] = q->w; nu = q->u; nvv = q->v;
            } else {
                const TGfxVtxN64 *q = &g->verts[g->indices[t * 3 + k]];
                float vv[4];
                vv[0] = (float) q->x; vv[1] = (float) q->y; vv[2] = (float) q->z; vv[3] = 1.0f;
                for (int r = 0; r < 4; r++)
                    p[r] = mp[r * 4 + 0] * vv[0] + mp[r * 4 + 1] * vv[1]
                         + mp[r * 4 + 2] * vv[2] + mp[r * 4 + 3] * vv[3];
                nu  = (float) q->s * mat->tex_scale_s;
                nvv = (float) q->t * mat->tex_scale_t;
            }
            const double w = (p[3] != 0.0f) ? (double) p[3] : 1.0;
            cx[k] = s_vp[0] + ((double) p[0] / w * 0.5 + 0.5) * s_vp[2];
            cy[k] = s_vp[1] + ((double) p[1] / w * 0.5 + 0.5) * s_vp[3];
            cz[k] = (double) p[2] / w;
            nx[k] = (double) p[0] / w;
            ny[k] = (double) p[1] / w;
            iow[k] = 1.0 / w;
            uz[k] = (double) nu / w;
            vz[k] = (double) nvv / w;
        }
        const double d = (cy[1] - cy[2]) * (cx[0] - cx[2]) + (cx[2] - cx[1]) * (cy[0] - cy[2]);
        if (d == 0.0) continue;
        const double l0 = ((cy[1] - cy[2]) * (sx - cx[2]) + (cx[2] - cx[1]) * (sy - cy[2])) / d;
        const double l1 = ((cy[2] - cy[0]) * (sx - cx[2]) + (cx[0] - cx[2]) * (sy - cy[2])) / d;
        const double l2 = 1.0 - l0 - l1;
        if (l0 < -1e-3 || l1 < -1e-3 || l2 < -1e-3) continue;
        (void) ok;
        const double iw = l0 * iow[0] + l1 * iow[1] + l2 * iow[2];
        const double zi = (l0 * cz[0] + l1 * cz[1] + l2 * cz[2]) / iw;
        const double uv_u = (l0 * uz[0] + l1 * uz[1] + l2 * uz[2]) / iw;
        const double uv_v = (l0 * vz[0] + l1 * vz[1] + l2 * vz[2]) / iw;
        /* the 3 vertex NDC positions: "same 3 positions" ⇒ the mesh builder staged these verts,
         * "different 3" ⇒ partition/over-draw. Printed because a z/uv match alone cannot tell
         * two coplanar triangles of the same surface apart. */
        fprintf(stderr, "[watch]   cover M%d t%d k=%s n=%d z=%.9f z24=%u l=%.4f/%.4f/%.4f uv=%.6f,%.6f"
                        " ndc=(%.4f,%.4f)(%.4f,%.4f)(%.4f,%.4f)\n",
                i + 1, t, use_clip ? "clip" : "mesh", ntri, zi, (unsigned) (zi * 16777215.0f),
                l0, l1, l2, uv_u, uv_v,
                nx[0], ny[0], nx[1], ny[1], nx[2], ny[2]);
        printed++;
    }
    if (printed == 0) {
        /* the population's own NDC box: a miss is either "the geometry is not here" (box far from
         * the pixel) or "the geometry is here but no triangle contains it" (box covers it). */
        double bx0 = 1e30, bx1 = -1e30, by0 = 1e30, by1 = -1e30;
        const int nvt = use_clip ? nv_clip : g->nverts;
        for (int k = 0; k < nvt; k++) {
            double x, y;
            if (use_clip) {
                const ClipVtx *q = &s_wclipv[k];
                const double w = q->w != 0.f ? (double) q->w : 1.0;
                x = (double) q->x / w; y = (double) q->y / w;
            } else {
                const TGfxVtxN64 *q = &g->verts[k];
                float vv[4]; vv[0] = (float) q->x; vv[1] = (float) q->y; vv[2] = (float) q->z; vv[3] = 1.0f;
                float p[4];
                for (int r = 0; r < 4; r++)
                    p[r] = mp[r * 4 + 0] * vv[0] + mp[r * 4 + 1] * vv[1]
                         + mp[r * 4 + 2] * vv[2] + mp[r * 4 + 3] * vv[3];
                const double w = p[3] != 0.f ? (double) p[3] : 1.0;
                x = (double) p[0] / w; y = (double) p[1] / w;
            }
            if (x < bx0) bx0 = x; if (x > bx1) bx1 = x;
            if (y < by0) by0 = y; if (y > by1) by1 = y;
        }
        fprintf(stderr, "[watch]   cover M%d NONE (ntri=%d nv=%d k=%s vp=%d,%d %dx%d px=%d,%d proj=%d"
                        " ndcbox=(%.4f..%.4f,%.4f..%.4f))\n",
                i + 1, ntri, nvt, use_clip ? "clip" : "mesh", s_vp[0], s_vp[1], s_vp[2], s_vp[3],
                watch_x, watch_y, watch_proj, bx0, bx1, by0, by1);
    }
}

/* iter 99: is the COVER-ALL probe armed for this frame? The per-draw colour/depth trace in
 * pixwatch_draw answers "which draw PAINTED the pixel"; this answers "which draws COVERED it at
 * all", which is a different question whenever the reference arm is blocked by a fragment that
 * leaves the colour alone (an alpha-0 layer under Z_UPD still writes depth and still rejects the
 * layers behind it). Armed separately (TUROK_NATIVE_WATCH_ALL=1) because it prints one block per
 * covering mesh instead of one per change. */
static int pixwatch_covall(void)
{
    extern unsigned tgfx_native_frame_no(void);
    if (watch_on < 0) pixwatch_init();
    if (!watch_on || !watch_cov_all) return 0;
    return (int) tgfx_native_frame_no() == watch_frame;
}

static void pixwatch_draw(char kind, int id, const TGfxMaterial *mat, const float *mp)
{
    static unsigned char last[4];
    static int have;
    unsigned char px[4] = { 0, 0, 0, 0 };
    extern unsigned tgfx_native_frame_no(void);
    if (watch_on < 0) pixwatch_init();
    if (!watch_on) return;
    if ((int) tgfx_native_frame_no() != watch_frame) return;
    if (watch_x < 0 || watch_y < 0 || watch_x >= watch_w || watch_y >= watch_h) return;
    {   /* depth as well as colour: a draw that leaves the colour alone but moves the depth is
         * exactly the case the handle-ablation probes cannot see (a nearer surface turning a later
         * blended draw from visible into depth-rejected). */
        float dz = -1.0f;
        unsigned dz24 = 0xffffffffu;
        glReadPixels(watch_x, watch_h - 1 - watch_y, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &dz);
        glReadPixels(watch_x, watch_h - 1 - watch_y, 1, 1, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, &dz24);
        if (dz != watch_lastz || dz24 != watch_lastz24) { watch_lastz = dz; watch_lastz24 = dz24; watch_zdirty = 1; }
    }
    glReadPixels(watch_x, watch_h - 1 - watch_y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    if (have && px[0] == last[0] && px[1] == last[1] && px[2] == last[2] && px[3] == last[3]
        && !watch_zdirty && kind != 'D')
        return;
    { int zd = watch_zdirty; watch_zdirty = 0;
    {   /* the material's texture, as the native table resolves it RIGHT NOW (a record's tex is a
         * handle captured at STAGE time and resolved at REPLAY time, so this is the number that
         * decides whether the sample is the texture the record meant). */
        unsigned long long thash = 0; int tw = 0, th = 0;
        int ti = (mat && mat->tex != TGFX_NULL) ? (int) mat->tex - 1 : -1;
        if (ti >= 0 && ti < s_ntex && s_textures[ti].used) {
            thash = (unsigned long long) s_textures[ti].hash; tw = s_textures[ti].w; th = s_textures[ti].h;
        }
        /* UV + texscale of the drawn mesh: a huge UV span over a 10px quad is the mipminification
         * signature (coarse mip = flat colour), which is what a missing/different texture also
         * looks like - so both are reported on one line. */
        float s0 = 0, s1 = 0, t0 = 0, t1 = 0;
        /* iter 87: the SAME two numbers the reference's `[gbiwatch] mat ... sc= U=` prints —
         * `sc` is the staged tex_scale*65536 (the gSPTexture scale, since geometry.c:831 stores
         * m_MultU/65536) and `U` is q->s*tex_q_s, the staged twin of the interpreter's
         * (tc*sc)>>16 (tgfx_gl.c:1746 shows the full product the sampler consumes). Comparing
         * them separates "the staging scale is wrong" from "the staged texcoords are wrong". */
        float q0 = 0, q1 = 0, p0 = 0, p1 = 0;
        if (kind == 'M' && id >= 1 && id <= s_nmesh && s_meshes[id - 1].verts && s_meshes[id - 1].indices) {
            const GlMesh *g = &s_meshes[id - 1];
            int first = 1;
            for (int k = 0; k < g->index_count; k++) {
                const TGfxVtxN64 *q = &g->verts[g->indices[k]];
                float u = q->s * mat->tex_scale_s, v = q->t * mat->tex_scale_t;
                float U = q->s * mat->tex_q_s, V = q->t * mat->tex_q_t;
                if (first) { s0 = s1 = u; t0 = t1 = v; q0 = q1 = U; p0 = p1 = V; first = 0; }
                if (u < s0) s0 = u; if (u > s1) s1 = u;
                if (v < t0) t0 = v; if (v > t1) t1 = v;
                if (U < q0) q0 = U; if (U > q1) q1 = U;
                if (V < p0) p0 = V; if (V > p1) p1 = V;
            }
        }
        { GLint dfn = 0; glGetIntegerv(GL_DEPTH_FUNC, &dfn);
        /* ★ prim/env in the SAME RGBA8 form the reference arm prints (finding
         * p1-third-paint-binds-a-different-texture.md §5, probe #1): the two arms' cc/rm share no
         * key space, so prim/env and the texture identity are the only directly comparable
         * material fields — and prim ALPHA is a blend input, which a "different texel" reading has
         * to exclude before it can be believed. */
        fprintf(stderr, "[watch] #%d %c%d cc=%u rm=%u cyc=%d prim=%02x%02x%02x%02x env=%02x%02x%02x%02x fl=%08x tex=%u(%dx%d h=%llx ts=%.6g,%.6g q=%.6g,%.6g uv=%.2f..%.2f,%.2f..%.2f z=%.6f z24=%u%s) fogCol=%u,%u,%u fogMul=%d fogOff=%d fogOn=%d dst=%d,%d,%d,%d,%d glf=0x%x off=%d proj=%d %s -> (%u,%u,%u,%u)\n",
                watch_nlog++, kind, id,
                mat ? mat->key.combine : 0u, mat ? mat->key.render : 0u, s_cycle_2cyc,
                mat ? mat->prim[0] : 0u, mat ? mat->prim[1] : 0u,
                mat ? mat->prim[2] : 0u, mat ? mat->prim[3] : 0u,
                mat ? mat->env[0] : 0u, mat ? mat->env[1] : 0u,
                mat ? mat->env[2] : 0u, mat ? mat->env[3] : 0u,
                mat ? mat->key.flags : 0u, mat ? mat->tex : 0u,
                tw, th, thash,
                mat ? mat->tex_scale_s : 0.0f, mat ? mat->tex_scale_t : 0.0f,
                mat ? mat->tex_q_s : 0.0f, mat ? mat->tex_q_t : 0.0f,
                s0, s1, t0, t1, watch_lastz, watch_lastz24, zd ? "*z" : "",
                (unsigned) s_fog_rgba[0], (unsigned) s_fog_rgba[1], (unsigned) s_fog_rgba[2],
                (int) s_fog_mul, (int) s_fog_off,
                (mat && (mat->key.flags & TGFX_MF_FOG) && s_geom_fog && s_draw_fog) ? 1 : 0,
                s_depth_test, s_depth_update, s_depth_compare, s_depth_src_prim, (int) s_zmode,
                (unsigned) dfn, (int) glIsEnabled(GL_POLYGON_OFFSET_FILL), watch_proj,
                have ? "was" : "init", px[0], px[1], px[2], px[3]);
        /* iter 88: WHICH uv branch this material's draw can take. The reference gates texgen on
         * `geometry_mode & G_TEXTURE_GEN` (gfx_pc.cpp:1679) and computes u from the NORMAL; the
         * native clip path gates it on `key.flags & TGFX_MF_TEXGEN` AND `s_tg_valid`
         * (tgfx_gl.c:2086). If those disagree the two arms fetch different texels from the SAME
         * three vertices — which is exactly what the covering-triangle probe now measures. */
        fprintf(stderr, "[watch]   uvbranch tgflag=%d tgvalid=%d mattexgen=%d\n",
                (mat && (mat->key.flags & TGFX_MF_TEXGEN)) ? 1 : 0, s_tg_valid,
                (mat && (mat->key.flags & TGFX_MF_TEXGEN) && s_tg_valid) ? 1 : 0);
        if (kind == 'M' && id >= 1 && id <= s_nmesh && s_meshes[id - 1].used)
            pixwatch_cover(&s_meshes[id - 1], id - 1, mat, mp);
        /* iter 87: the fetch inputs in the reference's units (`sc=` uint16 gSPTexture scale,
         * `U=` the (tc*sc)>>16 span), so the two arms' UV stages can be diffed numerically. */
        if (mat)
            fprintf(stderr, "[watch]   uvfetch sc=%d,%d U=%.2f..%.2f,%.2f..%.2f (q=%g,%g)\n",
                    (int) (mat->tex_q_s * 65536.0f + (mat->tex_q_s < 0 ? -0.5f : 0.5f)),
                    (int) (mat->tex_q_t * 65536.0f + (mat->tex_q_t < 0 ? -0.5f : 0.5f)),
                    (double) q0, (double) q1, (double) p0, (double) p1,
                    (double) mat->tex_q_s, (double) mat->tex_q_t);
        if (mat && kind == 'M' && id >= 1 && id <= s_nmesh && s_meshes[id - 1].verts && s_meshes[id - 1].indices)
        {   /* the staged SET, same shape as the reference's `uvset`: the mesh's own (q->s*tex_q,
             * q->t*tex_q) for every DISTINCT vertex it draws, so the two arms' texcoords can be
             * compared value-for-value and not only as spans. */
            const GlMesh *g = &s_meshes[id - 1];
            char lb[512]; int off = 0, n = 0;
            for (int k = 0; k < g->index_count && n < 24 && off < (int) sizeof lb - 20; k++) {
                const TGfxVtxN64 *q = &g->verts[g->indices[k]];
                int dup = 0;
                for (int j = 0; j < k; j++)
                    if (g->indices[j] == g->indices[k]) { dup = 1; break; }
                if (dup) continue;
                off += snprintf(lb + off, sizeof lb - off, "(%.0f,%.0f)",
                                (double) (q->s * mat->tex_q_s), (double) (q->t * mat->tex_q_t));
                n++;
            }
            if (off == 0) snprintf(lb, sizeof lb, "none");
            fprintf(stderr, "[watch]   uvset n=%d %s\n", n, lb);
        }
        }
    }
    }
    memcpy(last, px, 4); have = 1;
}

/* TEMP diagnostic: TUROK_NATIVE_SKIPMESH="68,1,2" skips draws of those mesh handles so a single
 * culprit section can be isolated out of a full frame with plain captures. */
static int mesh_list_has(const char *list, int i)
{
    char buf[512], *p;
    snprintf(buf, sizeof buf, "%s", list);
    for (p = strtok(buf, ","); p; p = strtok(NULL, ","))
        if (atoi(p) == i) return 1;
    return 0;
}

/* The COMPLEMENT of SKIPMESH: TUROK_NATIVE_ONLYMESH="101" draws only the listed handles. This is
 * the attribution probe a full-frame pixel diff cannot give — if the isolated draw is still off vs
 * the reference at its own pixels the defect is INSIDE that draw's material/shade; if it matches,
 * the full-frame error is a coverage/winner difference between two draws. */
static int mesh_skipped(int i)
{
    static char s_skip[512], s_only[512]; static int s_on = -1;
    if (s_on < 0) {
        const char *v = getenv("TUROK_NATIVE_SKIPMESH"), *o = getenv("TUROK_NATIVE_ONLYMESH");
        snprintf(s_skip, sizeof s_skip, "%s", v ? v : "");
        snprintf(s_only, sizeof s_only, "%s", o ? o : "");
        s_on = 1;
    }
    if (s_only[0]) return !mesh_list_has(s_only, i);
    if (s_skip[0]) return mesh_list_has(s_skip, i);
    return 0;
}

/* GBI-free S2 alpha audit (TUROK_NATIVE_ALPHALOG=1): one line per native draw with the
 * material key, the PRIM/env alphas of the material, the decoded texel-alpha range of the
 * bound texture, and the render-state decisions the backend will apply. Answers "is this
 * draw's coverage transparency supplied by the texture, by PRIM alpha, or by neither?" */
static void alphalog_draw(int i, const TGfxMaterial *mat, const float *mp)
{
    static int s_on = -1; static long s_n = 0;
    if (s_on < 0) s_on = getenv("TUROK_NATIVE_ALPHALOG") ? 1 : 0;
    if (!s_on) return;
    if (s_n++ > 4000) return;
    {
        int amin = -1, amax = -1, tw = 0, th = 0;
        float fogc = -1.0f;
        if (mat && mat->tex != TGFX_NULL) {
            int ti = (int) mat->tex - 1;
            if (ti >= 0 && ti < s_ntex && s_textures[ti].used) {
                amin = s_textures[ti].amin; amax = s_textures[ti].amax;
                tw = s_textures[ti].w; th = s_textures[ti].h;
            }
        }
        if (mp && i >= 0 && i < s_nmesh) {   /* fog factor range over the AABB corners (shader v_fog) */
            float fmn = 1e30f, fmx = -1e30f;
            for (int c = 0; c < 8; c++) {
                const float q[3] = { (c & 1) ? s_meshes[i].mx[0] : s_meshes[i].mn[0],
                                     (c & 2) ? s_meshes[i].mx[1] : s_meshes[i].mn[1],
                                     (c & 4) ? s_meshes[i].mx[2] : s_meshes[i].mn[2] };
                const float z = q[0]*mp[2] + q[1]*mp[6] + q[2]*mp[10] + mp[14];
                const float w = q[0]*mp[3] + q[1]*mp[7] + q[2]*mp[11] + mp[15];
                if (w > 1e-6f) { float f = z / w * (float) s_fog_mul + (float) s_fog_off;
                                 if (f < 0) f = 0; if (f > 255) f = 255;
                                 if (f < fmn) fmn = f; if (f > fmx) fmx = f; }
            }
            if (fmn <= fmx) fogc = (fmn + fmx) * 0.5f;
        }
        fprintf(stderr, "[alpha] mesh=%d tris=%d cc=%u rm=%u fl=%08x tex=%u %dx%d texA=%d..%d"
                        " prim=%u,%u,%u,%u env=%u,%u,%u,%u opaque=%d ref=%.2f edge=%d amask=%d useTex=%d"
                        " fogMul=%d fogOff=%d fogA=%.0f fogCol=%u,%u,%u\n",
                i, (int) s_meshes[i].index_count / 3,
                mat ? mat->key.combine : 0u, mat ? mat->key.render : 0u,
                mat ? mat->key.flags : 0u, mat ? mat->tex : 0u, tw, th, amin, amax,
                mat ? mat->prim[0] : 0, mat ? mat->prim[1] : 0,
                mat ? mat->prim[2] : 0, mat ? mat->prim[3] : 0,
                mat ? mat->env[0] : 0, mat ? mat->env[1] : 0,
                mat ? mat->env[2] : 0, mat ? mat->env[3] : 0,
                s_opaque, (double) s_alphaRef, s_tex_edge,
                (mat && (mat->key.flags & TGFX_MF_ALPHA_MASK)) ? 1 : 0,
                mat && mat->tex != TGFX_NULL ? 1 : 0,
                (int) s_fog_mul, (int) s_fog_off, (double) fogc,
                (unsigned) s_fog_rgba[0], (unsigned) s_fog_rgba[1], (unsigned) s_fog_rgba[2]);
    }
}

/* ============================ PD-revision 3 consumer: the CPU near-clip ============================
 * ★ THE BUG THIS FIXES (measured, not theorised). A world section whose vertices cross the eye plane
 * (w <= 0) cannot be submitted to GL/PICA as an indexed triangle list: the GPU's clip/cull is defined
 * on the homogeneous volume and a behind-the-eye vertex projects to a "point at infinity", so the two
 * front vertices plus it rasterise as a huge wedge sweeping the whole screen. At warp 0 the worst such
 * section was mesh handle 8 (18 tris, cc=12 rm=9, fogged opaque): its projected AABB is the full screen
 * width with `wmin = -153.8`, and drawing it natively changed 108 481 px of a 640x480 frame - a
 * full-width grey band over sky the interpreter leaves alone. So: on a STRADDLE the triangles are cut
 * on the SAME plane the interpreter cuts them on (TGFX_NEAR_GB, tgfx_clip_near_tri's predicate) and the
 * cut vertices carry interpolated uv/colour; on BEHIND the draw is dropped outright.
 *
 * The clipped vertices go out as CLIP-space positions with the real w and an identity MVP (the vertex
 * stage then does both the perspective divide and the fog factor on the same z/w the interpreter uses),
 * which is why the shader's a_pos is a vec4 and why u_texScale is forced to 1 on this path (the uv is
 * pre-multiplied here). */

static void attribs_clip(void) {
    glEnableVertexAttribArray(0); glEnableVertexAttribArray(1); glEnableVertexAttribArray(2);
    glVertexAttribPointer(0, 4, GL_FLOAT,         GL_FALSE, sizeof(ClipVtx), (void*)0);
    glVertexAttribPointer(1, 2, GL_FLOAT,         GL_FALSE, sizeof(ClipVtx), (void*)16);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE,  sizeof(ClipVtx), (void*)24);
}

static void clipv_lerp(ClipVtx *o, const ClipVtx *a, const ClipVtx *b, float t)
{
    o->x = a->x + t * (b->x - a->x);
    o->y = a->y + t * (b->y - a->y);
    o->z = a->z + t * (b->z - a->z);
    o->w = a->w + t * (b->w - a->w);
    o->u = a->u + t * (b->u - a->u);
    o->v = a->v + t * (b->v - a->v);
    for (int k = 0; k < 4; k++)
        o->c[k] = (unsigned char)((float) a->c[k] + t * ((float) b->c[k] - (float) a->c[k]) + 0.5f);
}

/* Sutherland-Hodgman on one triangle against `d = z + w*(1+GB) >= 0`. Returns 0 (all behind) or 3/4.
 * Deliberately the same predicate AND the same edge walk as tgfx_clip_near_tri (port/src/tgfx_common.c),
 * which the self-test proves; this copy only adds the attribute interpolation that function leaves to
 * the caller. */
static int clipv_tri(const ClipVtx in[3], ClipVtx out[4])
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
            const float t = d[e] / (d[e] - d[e2]);
            clipv_lerp(&out[np], &in[e], &in[e2], t);
            np++;
        }
    }
    return (np >= 3) ? np : 0;
}

/* CPU-side uv for one vertex: the vertex shader's three branches, in C. Both the near-clip path
 * and the pre-projection path need it because BOTH submit pre-scaled uv under u_texScale = 1 —
 * and both must therefore also clear u_texgen for the draw, or the shader's TEXGEN branch (which
 * ignores the attribute entirely) recomputes uv from the live lookat axes with the WRONG scale.
 * ★ That gap was live: with pre-projection on, the world's pass-2 self-illum mesh (TGFX_MF_TEXGEN,
 * flags 0xf) sampled `(d+1)/4` instead of `(d+1)/4 * tex_scale` and its pixel came out (28,29,25)
 * where the reference has (62,52,36). */
static void clipv_uv(ClipVtx *o, const TGfxVtxN64 *v, const TGfxMaterial *mat,
                     float ts, float tt, float qs, float qt, float steps, float stept,
                     float biasS, float biasT)
{
    if (mat && (mat->key.flags & TGFX_MF_TEXGEN) && s_tg_valid) {
        /* mirror the shader: dot(RAW int8 normal, lookat axis) / 127, clamp, (d+1)/4 * tex_scale
         * (gfx_pc.cpp:1560-1602 for the reference, tgfx_gl.c's VS for the shader form).
         * ★ iter 88: `* 65536` for the same reason as the shader — the TEXGEN path has no `>>16`,
         * so the `/65536` baked into tex_scale must be undone here (see the VS comment). */
        const float n0 = (float) v->cn.nrm[0], n1 = (float) v->cn.nrm[1], n2 = (float) v->cn.nrm[2];
        float d0 = (n0 * s_lookat[0][0] + n1 * s_lookat[0][1] + n2 * s_lookat[0][2]) / 127.0f;
        float d1 = (n0 * s_lookat[1][0] + n1 * s_lookat[1][1] + n2 * s_lookat[1][2]) / 127.0f;
        if (d0 < -1.0f) d0 = -1.0f; else if (d0 > 1.0f) d0 = 1.0f;
        if (d1 < -1.0f) d1 = -1.0f; else if (d1 > 1.0f) d1 = 1.0f;
        /* ★ the reference's linear-filter half-texel also applies to the generated uv: it adds
         * `u += 0.5` in U units BEFORE the /width normalisation (gfx_pc.cpp:2187-2191), i.e. a
         * `0.5/texW` bias on the normalised coordinate — `biasS/biasT` are exactly that. */
        o->u = (d0 + 1.0f) * 0.25f * ts * 65536.0f + biasS;
        o->v = (d1 + 1.0f) * 0.25f * tt * 65536.0f + biasT;
        return;
    }
    o->u = ((qs != 0.0f) ? floorf((float) v->s * qs) * steps : (float) v->s * ts) + biasS;
    o->v = ((qt != 0.0f) ? floorf((float) v->t * qt) * stept : (float) v->t * tt) + biasT;
}

/* Transform every vertex once, clip triangle by triangle, fan the results. Returns vertex count. */
static int build_clipped(int i, const TGfxMaterial *mat, const float *mp, ClipVtx **out)
{
    static ClipVtx *s_tv, *s_out;
    static int s_tvcap, s_outcap;
    GlMesh *gm = &s_meshes[i];
    int nv = gm->nverts, ni = gm->nindices, t, nout = 0;
    const float ts = mat ? mat->tex_scale_s : 0.0f, tt = mat ? mat->tex_scale_t : 0.0f;
    /* Fast3D's per-vertex UV truncation (gfx_pc.cpp:1524) must also hold on the clipped path,
     * which computes uv on the CPU: u = floor(s*q)/(32*width) instead of s*tex_scale. */
    const float qs = (mat && (quant_mask() & 4)) ? mat->tex_q_s : 0.0f, qt = (mat && (quant_mask() & 4)) ? mat->tex_q_t : 0.0f;
    const float steps = (qs != 0.0f) ? ts / qs : ts, stept = (qt != 0.0f) ? tt / qt : tt;
    float biasS, biasT;

    uv_bias_for(mat, &biasS, &biasT);

    if (nv <= 0 || ni < 3 || !gm->verts || !gm->indices || !mp) return 0;
    if (nv > s_tvcap) {
        ClipVtx *p = (ClipVtx *) realloc(s_tv, (size_t) nv * sizeof(ClipVtx));
        if (!p) return 0;
        s_tv = p; s_tvcap = nv;
    }
    for (int k = 0; k < nv; k++) {
        const TGfxVtxN64 *v = &gm->verts[k];
        const float px = (float) v->x, py = (float) v->y, pz = (float) v->z;
        ClipVtx *o = &s_tv[k];
        /* P1 depth parity: apply the interpreter's own X aspect adjustment before clipping, so the
         * clip and the depth are computed on the identical x the reference stores. */
        o->x = px * mp[0] + py * mp[4] + pz * mp[8]  + mp[12];
        o->y = px * mp[1] + py * mp[5] + pz * mp[9]  + mp[13];
        o->z = px * mp[2] + py * mp[6] + pz * mp[10] + mp[14];
        o->w = px * mp[3] + py * mp[7] + pz * mp[11] + mp[15];
        o->x = aspect_adjust_x(o->x, o->w);
        clipv_uv(o, v, mat, ts, tt, qs, qt, steps, stept, biasS, biasT);
        memcpy(o->c, v->cn.rgba, 4);
    }
    {   /* worst case: every triangle fans to two, i.e. 6 output vertices per input triangle */
        const int need = (ni / 3) * 6 + 6;
        if (need > s_outcap) {
            ClipVtx *p = (ClipVtx *) realloc(s_out, (size_t) need * sizeof(ClipVtx));
            if (!p) return 0;
            s_out = p; s_outcap = need;
        }
    }
    for (t = 0; t + 2 < ni; t += 3) {
        ClipVtx in[3], cl[4];
        int np, idx[6], nf;
        for (int k = 0; k < 3; k++) {
            const int vi = gm->indices[t + k];
            if (vi < 0 || vi >= nv) { np = 0; break; }
            in[k] = s_tv[vi];
            np = 1;
        }
        if (np != 1) continue;
        np = clipv_tri(in, cl);
        /* ★ FAN, do not append the polygon: a 4-vertex (quad) clip result must become two
         * triangles. Appending 4 vertices into a GL_TRIANGLES list drops half the quad AND
         * shifts every following triangle's vertex alignment by one, so the remainder of a
         * straddling mesh rasterises as garbage (tgfx_clip_fan_indices, turok_gfx.h). */
        nf = tgfx_clip_fan_indices(np, idx);
        for (int k = 0; k < nf; k++) s_out[nout++] = cl[idx[k]];
    }
    *out = s_out;
    return nout;
}

/* ===================== DEPTH PARITY: submit the interpreter's own clip floats =====================
 * ★ MEASURED (docs/gbi-free/findings/p1-map-residual-is-a-depth-tie-not-a-shade-defect.md, iter 63):
 * the `map` residual is TWO draws landing at the SAME depth — the world's second pass (mesh 101,
 * cc=6) and a dynamic draw (D-1, cc=33) both z/w = 0.995425 to six digits — and that tie is decided
 * by ULPs, because the interpreter projects on the CPU (gfx_pc.cpp:1494-1497, a fixed `ob·MP[:,c]`
 * float expression) while the native path hands GL the MVP and lets GL evaluate the same product
 * with its own rounding. Whichever lands marginally smaller wins, so the SAME authored content
 * resolves differently on the two paths — a defect no combiner/blend/LOD work can reach.
 *
 * The cure is to compute the position HERE with the interpreter's exact expression and hand GL the
 * result as a pre-projected clip-space vec4 under an identity MVP: the vertex shader's
 * `u_mvp * a_pos` is then the identity (0*x + a), so gl_Position, the perspective divide, the fog
 * factor (p.z/p.w) and the depth written at every pixel are bit-identical to the reference's. A
 * non-tie pixel cannot change — the same numbers go to the same rasteriser.
 *
 * This is also the shape the PICA backend needs (it already transforms on the CPU) and it is what
 * the CPU near-clipper consumes, so it removes a duplicate transform rather than adding one.
 * `TUROK_NATIVE_PREPROJ=0` restores the object-space + MVP submission (the A/B lever). */
static int preproject_enabled(void) {
    static int s_on = -1;
    if (s_on < 0) { const char *v = getenv("TUROK_NATIVE_PREPROJ"); s_on = (v && v[0] == '0') ? 0 : 1; }
    return s_on;
}

/* Transform + expand a mesh to a pre-projected vertex list (index order preserved, NO clipping).
 * The transform and the uv maths are the same expressions build_clipped uses above. */
static int build_projected(int i, const TGfxMaterial *mat, const float *mp, ClipVtx **out)
{
    static ClipVtx *s_tv, *s_out;
    static int s_tvcap, s_outcap;
    GlMesh *gm = &s_meshes[i];
    const int nv = gm->nverts, ni = gm->nindices;
    const float ts = mat ? mat->tex_scale_s : 0.0f, tt = mat ? mat->tex_scale_t : 0.0f;
    const float qs = (mat && (quant_mask() & 4)) ? mat->tex_q_s : 0.0f, qt = (mat && (quant_mask() & 4)) ? mat->tex_q_t : 0.0f;
    const float steps = (qs != 0.0f) ? ts / qs : ts, stept = (qt != 0.0f) ? tt / qt : tt;
    float biasS, biasT;

    if (nv <= 0 || ni < 3 || !gm->verts || !gm->indices || !mp) return 0;
    uv_bias_for(mat, &biasS, &biasT);
    if (nv > s_tvcap) {
        ClipVtx *p = (ClipVtx *) realloc(s_tv, (size_t) nv * sizeof(ClipVtx));
        if (!p) return 0;
        s_tv = p; s_tvcap = nv;
    }
    if (ni > s_outcap) {
        ClipVtx *p = (ClipVtx *) realloc(s_out, (size_t) ni * sizeof(ClipVtx));
        if (!p) return 0;
        s_out = p; s_outcap = ni;
    }
    for (int k = 0; k < nv; k++) {
        const TGfxVtxN64 *v = &gm->verts[k];
        const float px = (float) v->x, py = (float) v->y, pz = (float) v->z;
        ClipVtx *o = &s_tv[k];
        /* gfx_pc.cpp:1494-1497 verbatim (the association of the sum matters), then the reference's
         * own X aspect adjustment (gfx_pc.cpp:1458) — x = (ofs*w + x) * scale / ratio. */
        o->x = px * mp[0] + py * mp[4] + pz * mp[8]  + mp[12];
        o->y = px * mp[1] + py * mp[5] + pz * mp[9]  + mp[13];
        o->z = px * mp[2] + py * mp[6] + pz * mp[10] + mp[14];
        o->w = px * mp[3] + py * mp[7] + pz * mp[11] + mp[15];
        o->x = aspect_adjust_x(o->x, o->w);
        clipv_uv(o, v, mat, ts, tt, qs, qt, steps, stept, biasS, biasT);
        memcpy(o->c, v->cn.rgba, 4);
    }
    for (int t = 0; t < ni; t++) {
        const int vi = gm->indices[t];
        if (vi < 0 || vi >= nv) return 0;      /* malformed index list: caller falls back */
        s_out[t] = s_tv[vi];
    }
    *out = s_out;
    return ni;
}

/* ===================== PD-revision 3, PC side: depth-clamp beats the CPU clip =====================
 * ★ MEASURED (w0/frame120, mask s1,s2, EGL 640x480). The CPU near-clip (PD-revision 3) exists for the
 * PICA, which has NO `GL_DEPTH_CLAMP` — there, a triangle straddling the eye plane projects a garbage
 * vertex and the GPU hard-clips it, so the triangle must be CUT on the plane first. Desktop GL is the
 * opposite: `gfx_opengl.cpp:1130` enables `GL_DEPTH_CLAMP` for Fast3D and the native path shares that
 * context, so GL renders a straddling triangle correctly WITHOUT any cut — which is exactly what the
 * GBI arm we are diffing against does. Cutting it on PC therefore makes the native path differ from
 * its own reference for no reason: the cut changes BOTH the covered area AND the depth slope, and the
 * later geometry the interpreter lets through then fails the depth test. Measured on the exact draw:
 * staged record #8 = mesh 7 (18 tris, cc=12 rm=9 fl=0x5, `wmin = -153.8`, the near-straddling ground
 * plane) is the ONLY draw that paints the w0 residual band (`RANGE=0,8` alone already reproduces the
 * band's blue at 68.8 vs the reference 46.9), while `ONLYMESH` on that same mesh is pixel-perfect
 * precisely because Fast3D's later geometry then covers it.
 * So: the clip is a per-BACKEND capability, not a policy. GL = 0 (submit the triangles untouched, the
 * same bytes Fast3D submits), PICA = 1. `TUROK_NATIVE_NEARCLIP=1` forces it back on for A/B. */
static int near_clip_enabled(void) {
    static int s_on = -1;
    if (s_on < 0) { const char *v = getenv("TUROK_NATIVE_NEARCLIP"); s_on = (v && v[0] == '0') ? 0 : 1; }   /* DEFAULT ON = today's behaviour; =0 is the A/B lever */
    return s_on;
}

void tgfx_draw_mesh_mvp(TGfxMesh m, const TGfxMaterial *mat, const float *mp) {
    int i = (int)m - 1;
    if (!s_inited) tgfx_init();
    if (!s_prog) return;
    if (mesh_skipped(i)) return;
    watch_proj = 0;
    if (i >= 0 && i < s_nmesh && s_meshes[i].used) boxlog_draw(i, mat, mp);
    if (mat) tgfx_bind_material(mat);   /* render state + texture + prim/env (dedups on key) */
    /* The interpreter's per-draw depth decision, applied per DRAW (not per bind) — see
     * tgfx_set_depth_state in turok_gfx.h. The bind path's depth guess from the render-mode id is
     * then overridden by the reference's own answer (ZMODE/Z_BUFFER are not expressible there). */
    apply_depth_state();
    alphalog_draw(i, mat, mp);          /* after bind: reports THIS material's applied state */
    meshlog_draw(i, mat, mp);           /* filtered per-mesh/per-draw trace, with the depth state */
    /* PD-revision 1: only rebind the program if Fast3D left its own bound (tgfx_note_pipeline_lost).
     * bind_material above already (re)bound it via set_frame_uniforms unless it de-duped. */
    if (!s_native_prog_bound) { glUseProgram(s_prog); s_native_prog_bound = 1; }
    if (idbuf_on()) {
        /* the ID pass must be a painter's algorithm: no blending (it would mix the codes) and
         * depth WRITES on, so the frontmost surface is what the capture reads. */
        glDisable(GL_BLEND);
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        if (s_u_idc >= 0)
            glUniform4f(s_u_idc, (float)(i & 0xff) / 255.0f, (float)((i >> 8) & 0xff) / 255.0f,
                        160.0f / 255.0f, 1.0f);
    } else if (s_u_idc >= 0) {
        glUniform4f(s_u_idc, 0.0f, 0.0f, 0.0f, 0.0f);
    }
    if (s_u_mvp >= 0 && mp) glUniformMatrix4fv(s_u_mvp, 1, GL_FALSE, mp);
    /* Re-upload even when bind() de-duped: the light/fog state is per FRAME, not per key. */
    upload_material_uniforms(mat);
    if (i < 0 || i >= s_nmesh || !s_meshes[i].used) return;
    /* PD-revision 3: classify against the eye plane BEFORE touching the GPU. BEHIND is invisible
     * (drop it - at warp 6000 that was 35 of 126 draws), STRADDLE must be clipped. */
    if (near_clip_enabled()) {
        const int near_state = tgfx_mesh_near_state(m, mp);
        ClipVtx *clipv = NULL;
        int nclip = 0;
        if (near_state == TGFX_NEAR_BEHIND) return;
        if (near_state == TGFX_NEAR_STRADDLE) {
            nclip = build_clipped(i, mat, mp, &clipv);
            if (nclip < 3) return;                 /* nothing survived the clip */
            if (s_u_mvp >= 0) {                    /* clip-space positions -> identity MVP */
                float id[16]; mat_identity(id);
                glUniformMatrix4fv(s_u_mvp, 1, GL_FALSE, id);
            }
            if (s_u_texScale >= 0) glUniform2f(s_u_texScale, 1.0f, 1.0f);
            upload_uv_uniforms(NULL, 1.0f, 1.0f);   /* CPU-computed uv */
            if (s_u_uvBias >= 0) glUniform2f(s_u_uvBias, 0.0f, 0.0f);   /* baked into ClipVtx uv */
            if (s_u_texgen >= 0) glUniform1i(s_u_texgen, 0);            /* uv baked above (clipv_uv) */
        }
        s_clipv = clipv; s_nclip = nclip;
    }
    if (s_nclip < 3 && preproject_enabled() && mp && s_meshes[i].ibo) {
        /* DEPTH PARITY (build_projected above): project on the CPU with the interpreter's own
         * expression and submit clip-space under an identity MVP, so a depth tie against another
         * draw resolves the same way on both paths. */
        ClipVtx *clipv = NULL;
        const int np = build_projected(i, mat, mp, &clipv);
        if (np >= 3) {
            s_clipv = clipv; s_nclip = np; watch_proj = 1;
            if (s_u_mvp >= 0) { float id[16]; mat_identity(id); glUniformMatrix4fv(s_u_mvp, 1, GL_FALSE, id); }
            if (s_u_texScale >= 0) glUniform2f(s_u_texScale, 1.0f, 1.0f);
            upload_uv_uniforms(NULL, 1.0f, 1.0f);
            if (s_u_uvBias >= 0) glUniform2f(s_u_uvBias, 0.0f, 0.0f);   /* baked into ClipVtx uv */
            if (s_u_texgen >= 0) glUniform1i(s_u_texgen, 0);            /* uv baked by clipv_uv */
        }
    }
    if (s_nclip < 3) {
        /* Per-DRAW UV uniforms for the unclipped path: a de-duped bind may have skipped
         * set_frame_uniforms, so the previous draw's quantizer/scale/textgen could still be
         * bound (a clip/project draw above clears u_texgen for the whole draw). */
        float ts = mat ? mat->tex_scale_s : 0.0f, tt = mat ? mat->tex_scale_t : 0.0f;
        if (s_u_texScale >= 0) glUniform2f(s_u_texScale, ts, tt);
        upload_uv_uniforms(mat, ts, tt);
        upload_uv_bias(mat);
        if (s_u_texgen >= 0)
            glUniform1i(s_u_texgen, ((mat && (mat->key.flags & TGFX_MF_TEXGEN) && s_tg_valid) ? 1 : 0));
    }
    /* ★ THE MIXED-MODE HAZARD (TUROK_NATIVE_ONLYMESH proved it): Fast3D's GL backend binds its VAO
     * ONCE and uploads the vertex attribute pointers when each shader program is created
     * (gfx_opengl.cpp:94 `gfx_opengl_vertex_array_set_attribs`, :1088 `glBindVertexArray(opengl_vao)`);
     * its draws never re-bind it. If the native path leaves VAO 0 (or its own s_vao) bound, EVERY
     * later Fast3D draw in the frame has no attribute state and silently emits nothing — measured:
     * one native mesh staged + the rest on the GBI path = a fully BLACK world, while all-native
     * looked fine. So the native draw must give the context back exactly as it found it, the same
     * contract PD enforces with cmdStateInvalidate (../perfect_dark/port/fast3d/gfx_citro3d.cpp).
     * Save/restore covers any interpreter VAO, not just this port's. */
    {
        GLint prev_vao = 0, prev_abuf = 0, box[4];
        GLboolean prev_sc, prev_cull;
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prev_vao);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prev_abuf);
        glGetIntegerv(GL_SCISSOR_BOX, box);
        prev_sc = glIsEnabled(GL_SCISSOR_TEST);
        /* GBI-free S4: own the clip rect (the stored rect equals what Fast3D would apply, so
         * Fast3D's own shadow stays in sync and it re-asserts its state before its next draw). */
        if (s_vp[2] > 0 && s_vp[3] > 0) glViewport(s_vp[0], s_vp[1], s_vp[2], s_vp[3]);
        if (s_sc[2] > 0 && s_sc[3] > 0) { glEnable(GL_SCISSOR_TEST); glScissor(s_sc[0], s_sc[1], s_sc[2], s_sc[3]); }
        else glDisable(GL_SCISSOR_TEST);
        /* BACK-FACE CULLING (reference parity). The mesh builder publishes TGFX_MF_CULL_BACK
         * from the section's MATERIAL_TWO_SIDED bit (geometry.c:850-852 -> turok_gfx.h:199), and
         * until this change NOTHING consumed it: the native path drew every triangle double sided
         * while the reference culls per `rsp.geometry_mode & G_CULL_BOTH` (gfx_pc.cpp:1911-1945).
         * A back face the GBI drops therefore lands as real pixels here -- dark, unlit, and IN
         * FRONT of whatever the GBI shows through (measured on `map` at px (183,18): the reference
         * resolves a texture-gen surface at z24=3200782870 while the native arm resolved a foliage
         * cutout at z24=1619378018).
         *
         * WINDING: the reference tests in NDC -- `cross = (v1-v2)x(v3-v2)` on the /w coordinates,
         * dropping `cross >= 0` for G_CULL_BACK. The clip->window transform flips y, which negates
         * that cross, so the faces the GBI keeps are CCW-positive in window space == GL's DEFAULT
         * front face. So ENABLE + GL_BACK + GL_CCW reproduces the reference's test without touching
         * the vertex order. Measured, not assumed: GL_CW and GL_FRONT were built and A/B'd too
         * (docs/gbi-free/findings/p1-cull-back-is-published-and-never-consumed.md \u00a74). */
        prev_cull = glIsEnabled(GL_CULL_FACE);
        if (mat && (mat->key.flags & TGFX_MF_CULL_BACK)) {
            glEnable(GL_CULL_FACE);
            glCullFace(GL_BACK);
            glFrontFace(GL_CCW);
        } else {
            glDisable(GL_CULL_FACE);
        }
        glBindVertexArray(s_vao);
        if (s_nclip >= 3) {
            /* PD-revision 3 consumer: the CPU-clipped fan, straight from the dynamic VBO. */
            glBindBuffer(GL_ARRAY_BUFFER, s_dyn_vbo);
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t) s_nclip * sizeof(ClipVtx)), s_clipv, GL_STREAM_DRAW);
            attribs_clip();
            glDrawArrays(GL_TRIANGLES, 0, s_nclip);
        } else {
            glBindBuffer(GL_ARRAY_BUFFER, s_meshes[i].vbo);
            attribs_static();
            if (s_meshes[i].ibo) {
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s_meshes[i].ibo);
                glDrawElements(GL_TRIANGLES, s_meshes[i].index_count, GL_UNSIGNED_SHORT, (void*)0);
            }
        }
        s_wclipv = s_clipv; s_wnclip = s_nclip;   /* iter 88: pixwatch_cover reads what was SUBMITTED */
        s_clipv = NULL; s_nclip = 0;
        /* iter 99: list the covering triangle(s) of EVERY mesh drawn on the watch frame (see
         * pixwatch_covall). The union over the frame is the candidate set the pixel's depth stack
         * is built from, in draw order — the missing half of the reference-vs-native comparison.
         * `fl`/`amask`/`edge` are printed with it because the interesting case is a mesh whose
         * covering fragment leaves NO trace (no colour, no depth): that is a discard, and the only
         * two discard rules are the alpha threshold and the edge rule. */
        if (pixwatch_covall()) {
            fprintf(stderr, "[coverall] M%d cc=%u rm=%u fl=%08x amask=%d edge=%d ref=%.3f dst=%d,%d,%d,%d,%d\n",
                    i + 1, mat ? mat->key.combine : 0u, mat ? mat->key.render : 0u,
                    mat ? mat->key.flags : 0u,
                    (mat && (mat->key.flags & TGFX_MF_ALPHA_MASK)) ? 1 : 0, s_tex_edge, s_alphaRef,
                    s_depth_test, s_depth_update, s_depth_compare, s_depth_src_prim, (int) s_zmode);
            pixwatch_cover(&s_meshes[i], i, mat, mp);
        }
        /* hand the context back (VAO restore also restores the element-buffer binding) */
        glScissor(box[0], box[1], box[2], box[3]);
        if (prev_sc) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
        /* hand the cull state back too: Fast3D never enables GL_CULL_FACE (it culls by not
         * submitting), so leaving ours on would silently drop ITS back faces. */
        if (prev_cull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
        glBindVertexArray((GLuint) prev_vao);
        glBindBuffer(GL_ARRAY_BUFFER, (GLuint) prev_abuf);
    }
    pixwatch_draw('M', i, mat, mp);
}

/* ★ S6/S8 consumer: a per-frame dynamic draw staged by tgfx_native_stage_dyn_state() and replayed by
 * the interpreter at its NOOP marker, so it lands at its DL position with the LIVE MVP (same
 * contract as tgfx_draw_mesh_mvp — see the ordering note in turok_gfx.h). The sky fan is the
 * first user: 12 world-space triangles, modelview identity, per-vertex shade carrying the
 * authored opacity in cn[3]. Everything below mirrors the static path (material bind, per-DRAW
 * depth state, context hand-back) minus the near-clip/IBO half, which a dynamic fan cannot use. */
/* TEMP diagnostic (TUROK_NATIVE_DYNLOG=1): one line per dynamic (sky/particle) draw with the
 * material key, its texture's decoded dims/alpha range, the render/depth state the two paths will
 * apply, and the CPU-projected NDC box + z/w range of its vertices. Answers whether a dynamic
 * draw is (a) sampling the right texture, (b) covered by the wrong alpha, or (c) landing at the
 * wrong depth (i.e. it should have been depth-rejected against the world the GBI path rejects it
 * against). */
static void dynlog_draw(const TGfxVtxDyn *v, int nv, const TGfxMaterial *mat, const float *mp)
{
    extern unsigned tgfx_native_frame_no(void);
    static int s_on = -1; static int s_n = 0; static long s_frame = -1; static int s_open = 0;
    if (s_on < 0) {
        s_on = getenv("TUROK_NATIVE_DYNLOG") ? 1 : 0;
        /* ★ FRAME-GATE THE CENSUS (2026-11-30). The old hard cap of 40 lines covered only the FIRST 40
         * dynamic draws of the whole run — i.e. the first few frames — so a question of the form
         * "what does the CAPTURE frame stage?" was unanswerable from this log (the same "the
         * instrument cannot reach the frame being asserted about" defect as iter 87's per-triangle
         * accumulator reset). TUROK_NATIVE_DYNFRAME=<n> logs ONLY frame n, uncapped; unset keeps the
         * first-40 behaviour for the per-draw debugging use. */
        /* "N"  = only frame N;  "N-" = frame N and every frame after (a sweep in ONE run). */
        { const char *fs = getenv("TUROK_NATIVE_DYNFRAME");
          if (fs) { char *end = NULL; s_frame = strtol(fs, &end, 10); s_open = (end && *end == '-'); } }
    }
    if (!s_on || !mp) return;
    if (s_frame >= 0) {
        const long f = (long) tgfx_native_frame_no();
        if (s_open ? (f < s_frame) : (f != s_frame)) return;
    }
    else if (s_n++ > 40) return;
    {
        float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
        float zmin = 1e30f, zmax = -1e30f, wmin = 1e30f, amin = 1e30f, amax = -1e30f;
        int tw = 0, th = 0, tamin = -1, tamax = -1;
        for (int k = 0; k < nv; k++) {
            const TGfxVtxDyn *q = &v[k];
            const float X = q->x*mp[0] + q->y*mp[4] + q->z*mp[8]  + mp[12];
            const float Y = q->x*mp[1] + q->y*mp[5] + q->z*mp[9]  + mp[13];
            const float Z = q->x*mp[2] + q->y*mp[6] + q->z*mp[10] + mp[14];
            const float W = q->x*mp[3] + q->y*mp[7] + q->z*mp[11] + mp[15];
            if (W < wmin) wmin = W;
            if (W > 1e-6f) {
                const float nx = X / W, ny = Y / W, nz = Z / W;
                if (nx < x0) x0 = nx; if (nx > x1) x1 = nx;
                if (ny < y0) y0 = ny; if (ny > y1) y1 = ny;
                if (nz < zmin) zmin = nz; if (nz > zmax) zmax = nz;
            }
            if ((float) q->rgba[3] < amin) amin = (float) q->rgba[3];
            if ((float) q->rgba[3] > amax) amax = (float) q->rgba[3];
        }
        if (mat && mat->tex != TGFX_NULL) {
            const int ti = (int) mat->tex - 1;
            if (ti >= 0 && ti < s_ntex && s_textures[ti].used) {
                tw = s_textures[ti].w; th = s_textures[ti].h;
                tamin = s_textures[ti].amin; tamax = s_textures[ti].amax;
            }
        }
        fprintf(stderr, "[dyn] f=%u nv=%d tex=%u %dx%d texA=%d..%d shadeA=%.0f..%.0f cc=%u rm=%u fl=%08x"
                        " env=%u,%u,%u,%u depth=%d,%d,%d,%d,%d blend=%d opaque=%d"
                        " ndc=(%.2f..%.2f, %.2f..%.2f) wmin=%.3f zw=(%.6f..%.6f)\n",
                tgfx_native_frame_no(), nv, mat ? mat->tex : 0u, tw, th, tamin, tamax, (double) amin, (double) amax,
                mat ? mat->key.combine : 0u, mat ? mat->key.render : 0u,
                mat ? mat->key.flags : 0u,
                mat ? mat->env[0] : 0, mat ? mat->env[1] : 0,
                mat ? mat->env[2] : 0, mat ? mat->env[3] : 0,
                s_depth_test, s_depth_update, s_depth_compare, s_depth_src_prim, (int) s_zmode,
                glIsEnabled(GL_BLEND), s_opaque,
                (double) x0, (double) x1, (double) y0, (double) y1, (double) wmin,
                (double) zmin, (double) zmax);
    }
}

/* ★ S11 automap: the map is drawn with the gspL3DEX line microcode (`gSPLine3D`, map.c:784/823/901
 * …), which the RDP rasterises as a SCREEN-SPACE segment of width (1.5 + wd/2) N64 pixels. So the
 * reference image comes from the interpreter's own expansion, gfx_sp_line3d
 * (port/fast3d/gfx_pc.cpp:2221-2262): each segment becomes a quad whose corners are the two PROJECTED
 * endpoints offset perpendicular to the segment, in screen-pixel space, by half its width. The
 * expansion cannot happen at the emit site — the map's MVP is only live at the marker replay — so it
 * happens here with the same formula, and the quad is submitted in NDC with an identity MVP (x/y/z
 * already divided by w). The map clears G_ZBUFFER (depth test off), so the depth interpolation order
 * (clip vs NDC) is unobservable here.
 * `wd` is 0 at every Turok call site, so the width is the constant 1.5 N64 px, scaled with the viewport
 * height exactly like the reference ((1.5 + wd/2) * 0.5 * height/240).
 * Returns the number of vertices written (a multiple of 3), 0 = nothing to draw. */
static TGfxVtxDyn *s_lnv; static int s_lncap;
static int expand_lines_ndc(const TGfxVtxDyn *v, int nv, const float *mp)
{
    const float vw = (s_vp[2] > 0) ? (float) s_vp[2] : 320.0f;
    const float vh = (s_vp[3] > 0) ? (float) s_vp[3] : 240.0f;
    const float hw = vw * 0.5f, hh = vh * 0.5f;
    const float half_px = 1.5f * 0.5f * (vh / 240.0f);
    int i, n = 0;

    if (((nv / 2) * 6) > s_lncap) {
        const int nc = (nv / 2) * 6 + 64;
        TGfxVtxDyn *nd = (TGfxVtxDyn *) realloc(s_lnv, (size_t) nc * sizeof(*nd));
        if (!nd) return 0;
        s_lnv = nd; s_lncap = nc;
    }
    for (i = 0; i + 1 < nv; i += 2) {
        const TGfxVtxDyn *ea = &v[i], *eb = &v[i + 1];
        float ax, ay, az, aw, bx, by, bz, bw, dx, dy, len, nx, ny;
        /* ★ The four corners MUST live in their own array, not in s_lnv[n..n+3]: the fan-out below
         * writes s_lnv[n..n+5], so an aliased q would have q[3] overwritten by the k=3 write
         * (s_lnv[n+3] = q[tri[3]] = q[1]) BEFORE the k=4 read of q[3], collapsing the reference's
         * second triangle (1,3,2) into (1,1,2) — a degenerate no-area triangle. Every segment then
         * rasterised as HALF its quad, which is why the automap's lines came out ~1px wide instead
         * of 3 and the player marker's solid wedge came out hollow (the S11 A/B residual). */
        TGfxVtxDyn q[4];
        static const float sgn[4] = { 1.0f, -1.0f, 1.0f, -1.0f };
        static const int   tri[6] = { 0, 1, 2, 1, 3, 2 };   /* the reference's two triangles */
        int k;

        ax = ea->x*mp[0] + ea->y*mp[4] + ea->z*mp[8]  + mp[12];
        ay = ea->x*mp[1] + ea->y*mp[5] + ea->z*mp[9]  + mp[13];
        az = ea->x*mp[2] + ea->y*mp[6] + ea->z*mp[10] + mp[14];
        aw = ea->x*mp[3] + ea->y*mp[7] + ea->z*mp[11] + mp[15];
        bx = eb->x*mp[0] + eb->y*mp[4] + eb->z*mp[8]  + mp[12];
        by = eb->x*mp[1] + eb->y*mp[5] + eb->z*mp[9]  + mp[13];
        bz = eb->x*mp[2] + eb->y*mp[6] + eb->z*mp[10] + mp[14];
        bw = eb->x*mp[3] + eb->y*mp[7] + eb->z*mp[11] + mp[15];
        if (aw <= 0.0f || bw <= 0.0f) continue;       /* behind the eye (gfx_sp_line3d) */
        ax /= aw; ay /= aw; az /= aw;
        bx /= bw; by /= bw; bz /= bw;

        dx = (bx - ax) * hw; dy = (by - ay) * hh;
        len = sqrtf(dx * dx + dy * dy);
        if (len < 1e-6f) continue;                    /* degenerate segment */
        nx = (-dy / len) * half_px / hw;
        ny = ( dx / len) * half_px / hh;

        for (k = 0; k < 4; k++) {
            const TGfxVtxDyn *src = (k < 2) ? ea : eb;
            const float px = (k < 2) ? ax : bx, py = (k < 2) ? ay : by, pz = (k < 2) ? az : bz;
            q[k] = *src;
            q[k].x = px + sgn[k] * nx;
            q[k].y = py + sgn[k] * ny;
            q[k].z = pz;
        }
        /* fan the quad out as a triangle LIST (never append a 4-vertex polygon and let a
         * GL_TRIANGLES draw read it — see tgfx_clip_fan_indices' note). */
        for (k = 0; k < 6; k++) s_lnv[n + k] = q[tri[k]];
        n += 6;
    }
    return n;
}

void tgfx_draw_dyn_mvp(const TGfxVtxDyn *v, int nv, const TGfxMaterial *mat,
                       const float *mp, int prim)
{
    int lines = 0;
    int ndc = 0;                     /* caller already supplied NDC (identity-MVP) vertices */
    ClipVtx *dclip = NULL;
    int ndclip = 0;
    if (!s_inited) tgfx_init();
    if (!s_prog || v == NULL) return;
    if (prim == TGFX_PRIM_LINES) { if (nv < 2) return; }
    else if (nv < 3) return;
    watch_proj = 0;
    if (mat) tgfx_bind_material(mat);
    apply_depth_state();
    dynlog_draw(v, nv, mat, mp);
    if (!s_native_prog_bound) { glUseProgram(s_prog); s_native_prog_bound = 1; }
    if (s_u_idc >= 0) glUniform4f(s_u_idc, 0.0f, 0.0f, 0.0f, 0.0f);
    if (s_u_mvp >= 0 && mp) glUniformMatrix4fv(s_u_mvp, 1, GL_FALSE, mp);
    upload_material_uniforms(mat);
    if (s_u_texScale >= 0)
        glUniform2f(s_u_texScale, mat ? mat->tex_scale_s : 0.0f, mat ? mat->tex_scale_t : 0.0f);
    upload_uv_uniforms(mat, mat ? mat->tex_scale_s : 0.0f, mat ? mat->tex_scale_t : 0.0f);
    /* per DRAW (a de-duped bind may have skipped set_frame_uniforms, and the clip/project paths
     * clear it for their whole draw) */
    if (s_u_texgen >= 0)
        glUniform1i(s_u_texgen, ((mat && (mat->key.flags & TGFX_MF_TEXGEN) && s_tg_valid) ? 1 : 0));
    if (prim == TGFX_PRIM_QUADS_NDC) {
        /* S10: the caller's 4 verts ARE the quad, in screen space. Same device as the S11 line
         * expansion: identity MVP, unit UV scale, and no culling (a 2D quad has no facing). The
         * depth/blend behaviour comes from the material's render id (TGFX_RM_*_2D turns depth
         * off), exactly as the immediate tgfx_2d_* path does. */
        glDisable(GL_CULL_FACE);
        if (s_u_mvp >= 0) { float id[16]; mat_identity(id); glUniformMatrix4fv(s_u_mvp, 1, GL_FALSE, id); }
        if (s_u_texScale >= 0) glUniform2f(s_u_texScale, 1.0f, 1.0f);
        upload_uv_uniforms(mat, 1.0f, 1.0f);
        /* NO HALF-TEXEL BIAS: the interpreter applies its `u += 0.5f` corner->centre correction
         * only to NON-rect draws (gfx_pc.cpp:2135-2145, both the `*0.5f` and the `+0.5f` sit
         * inside `if (!is_rect)`), so a texrect — which is what every 2-D quad here is a native
         * copy of — samples the texel CORNER, not the centre. upload_uv_bias() ran for the bound
         * material and would shift the whole quad half a texel, which on the HUD's 1-pixel font
         * strokes is a visible ripple. */
        if (s_u_uvBias >= 0) glUniform2f(s_u_uvBias, 0.0f, 0.0f);
        prim = TGFX_PRIM_STRIP;   /* 4 verts -> the tail's GL_TRIANGLE_STRIP mapping */
        ndc = 1;
    }
    if (prim == TGFX_PRIM_LINES) {
        /* S11: expand the segments to screen-space quads here, then submit them in NDC under an
         * identity MVP (the same device the CPU near-clip path uses for its clip-space vertices).
         * Culling is disabled because a segment's quad has no meaningful facing — the interpreter
         * clears G_CULL_BOTH around its own line quads for the same reason (gfx_pc.cpp:2254). */
        lines = expand_lines_ndc(v, nv, mp);
        if (lines < 3) return;
        v = s_lnv; nv = lines;
        glDisable(GL_CULL_FACE);
        if (s_u_mvp >= 0) { float id[16]; mat_identity(id); glUniformMatrix4fv(s_u_mvp, 1, GL_FALSE, id); }
        if (s_u_texScale >= 0) glUniform2f(s_u_texScale, 1.0f, 1.0f);
        if (s_u_uvBias >= 0) glUniform2f(s_u_uvBias, 0.0f, 0.0f);
        upload_uv_uniforms(NULL, 1.0f, 1.0f);
        ndc = 1;
    }
    /* DEPTH PARITY (see build_projected above). A dyn draw can TIE in depth with a world mesh
     * draw — the `map` residual was exactly that (D-1 vs mesh 101, both z/w = 0.995425) — and the
     * tie is decided by how each path computed that depth. Project here with the interpreter's own
     * float expression and submit clip-space under an identity MVP so both paths hand the
     * rasteriser the identical 4 floats. Skipped when the caller already supplied NDC (the 2-D
     * quad and line expansions above), which carry their own identity-MVP convention. */
    /* A TEXGEN dynamic draw is left on the object-space path: its uv comes from the vertex NORMAL
     * and the live lookat axes, and TGfxVtxDyn carries only a colour (no normal), so the CPU cannot
     * reproduce the shader's TEXGEN branch. */
    if (preproject_enabled() && !ndc && mp
        && !(mat && (mat->key.flags & TGFX_MF_TEXGEN) && s_tg_valid)) {
        static ClipVtx *s_dclip; static int s_dcap;
        const float ts = mat ? mat->tex_scale_s : 0.0f, tt = mat ? mat->tex_scale_t : 0.0f;
        const float qs = (mat && (quant_mask() & 4)) ? mat->tex_q_s : 0.0f, qt = (mat && (quant_mask() & 4)) ? mat->tex_q_t : 0.0f;
        const float steps = (qs != 0.0f) ? ts / qs : ts, stept = (qt != 0.0f) ? tt / qt : tt;
        float biasS, biasT;
        uv_bias_for(mat, &biasS, &biasT);
        if (nv > s_dcap) {
            ClipVtx *p = (ClipVtx *) realloc(s_dclip, (size_t) nv * sizeof(ClipVtx));
            if (p) { s_dclip = p; s_dcap = nv; }
            else nv = s_dcap;                       /* keep the old, smaller capacity */
        }
        if (s_dclip && nv >= 3) {
            for (int k = 0; k < nv; k++) {
                const TGfxVtxDyn *q = &v[k];
                ClipVtx *o = &s_dclip[k];
                /* gfx_pc.cpp:1494-1497 verbatim (the association of the sum matters), then the
                 * reference's X aspect adjustment — see aspect_adjust_x above. */
                o->x = q->x * mp[0] + q->y * mp[4] + q->z * mp[8]  + mp[12];
                o->y = q->x * mp[1] + q->y * mp[5] + q->z * mp[9]  + mp[13];
                o->z = q->x * mp[2] + q->y * mp[6] + q->z * mp[10] + mp[14];
                o->w = q->x * mp[3] + q->y * mp[7] + q->z * mp[11] + mp[15];
                o->x = aspect_adjust_x(o->x, o->w);
                o->u = ((qs != 0.0f) ? floorf(q->u * qs) * steps : q->u * ts) + biasS;
                o->v = ((qt != 0.0f) ? floorf(q->v * qt) * stept : q->v * tt) + biasT;
                memcpy(o->c, q->rgba, 4);
            }
            dclip = s_dclip; ndclip = nv; watch_proj = 1;
            if (s_u_mvp >= 0) { float id[16]; mat_identity(id); glUniformMatrix4fv(s_u_mvp, 1, GL_FALSE, id); }
            if (s_u_texScale >= 0) glUniform2f(s_u_texScale, 1.0f, 1.0f);
            upload_uv_uniforms(NULL, 1.0f, 1.0f);
            if (s_u_uvBias >= 0) glUniform2f(s_u_uvBias, 0.0f, 0.0f);   /* baked into the uv above */
            if (s_u_texgen >= 0) glUniform1i(s_u_texgen, 0);            /* uv baked above */
        }
    }
    {
        GLint prev_vao = 0, prev_abuf = 0, box[4];
        GLboolean prev_sc;
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prev_vao);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prev_abuf);
        glGetIntegerv(GL_SCISSOR_BOX, box);
        prev_sc = glIsEnabled(GL_SCISSOR_TEST);
        if (s_vp[2] > 0 && s_vp[3] > 0) glViewport(s_vp[0], s_vp[1], s_vp[2], s_vp[3]);
        if (s_sc[2] > 0 && s_sc[3] > 0) { glEnable(GL_SCISSOR_TEST); glScissor(s_sc[0], s_sc[1], s_sc[2], s_sc[3]); }
        else glDisable(GL_SCISSOR_TEST);
        glBindVertexArray(s_vao);
        glBindBuffer(GL_ARRAY_BUFFER, s_dyn_vbo);
        if (ndclip >= 3) {
            /* pre-projected clip-space vertices (DEPTH PARITY, see above) */
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t) ndclip * sizeof(ClipVtx)), dclip, GL_STREAM_DRAW);
            attribs_clip();
            glDrawArrays(prim == TGFX_PRIM_STRIP ? GL_TRIANGLE_STRIP : GL_TRIANGLES, 0, ndclip);
        } else {
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t) nv * sizeof(TGfxVtxDyn)), v, GL_STREAM_DRAW);
            attribs_dyn();
            glDrawArrays(prim == TGFX_PRIM_STRIP ? GL_TRIANGLE_STRIP : GL_TRIANGLES, 0, nv);
        }
        glScissor(box[0], box[1], box[2], box[3]);
        if (prev_sc) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
        glBindVertexArray((GLuint) prev_vao);
        glBindBuffer(GL_ARRAY_BUFFER, (GLuint) prev_abuf);
    }
    pixwatch_draw('D', -1, mat, mp);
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
