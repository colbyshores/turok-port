/* === 08_draw_dyn.inc -- part of tgfx_gl.c (SINGLE TRANSLATION UNIT). ===
 * Dynamic-draw log, line expansion, tgfx_draw_dyn_mvp, dynamic geometry, 2-D quads and render-target stubs.
 * Not a header; the include order in the host file is load-bearing. */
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
        s_on = turokEnv(TENV_NATIVE_DYNLOG) ? 1 : 0;
        /* ★ FRAME-GATE THE CENSUS (2026-11-30). The old hard cap of 40 lines covered only the FIRST 40
         * dynamic draws of the whole run — i.e. the first few frames — so a question of the form
         * "what does the CAPTURE frame stage?" was unanswerable from this log (the same "the
         * instrument cannot reach the frame being asserted about" defect as iter 87's per-triangle
         * accumulator reset). TUROK_NATIVE_DYNFRAME=<n> logs ONLY frame n, uncapped; unset keeps the
         * first-40 behaviour for the per-draw debugging use. */
        /* "N"  = only frame N;  "N-" = frame N and every frame after (a sweep in ONE run). */
        { const char *fs = turokEnv(TENV_NATIVE_DYNFRAME);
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
    if (!ndc && mp
        && !(mat && (mat->key.flags & TGFX_MF_TEXGEN) && s_tg_valid)) {
        static ClipVtx *s_dclip; static int s_dcap;
        const float ts = mat ? mat->tex_scale_s : 0.0f, tt = mat ? mat->tex_scale_t : 0.0f;
        const float qs = mat ? mat->tex_q_s : 0.0f, qt = mat ? mat->tex_q_t : 0.0f;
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

