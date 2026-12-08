/* === 02_program.inc -- part of tgfx_gl.c (SINGLE TRANSLATION UNIT). ===
 * Shader compilation, the native GLSL program (build_program), tgfx_init and tgfx_shutdown.
 * Not a header; the include order in the host file is load-bearing. */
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
        /* u_qlit / u_qfog select integer shade / fog truncation; both are always 0. The UV
         * quantiser (u_texQ) is always on: tex_scale carries the RDP tile shift. */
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
        /* TEX_EDGE discard threshold (TGFX_GL_EDGE_REF). */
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
        /* u_fogvis: nonzero paints the fog factor as greyscale; the host always uploads 0. */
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
