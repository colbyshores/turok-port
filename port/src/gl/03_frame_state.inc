/* === 03_frame_state.inc -- part of tgfx_gl.c (SINGLE TRANSLATION UNIT). ===
 * Frame clears, viewport and scissor, the matrix stack, lights, look-at, aspect, HUD mapping and fog state.
 * Not a header; the include order in the host file is load-bearing. */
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

