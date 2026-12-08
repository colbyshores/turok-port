/* === 05_material.inc -- part of tgfx_gl.c (SINGLE TRANSLATION UNIT). ===
 * Render state per render mode, vertex attributes, material and UV uniforms, tgfx_bind_material and tgfx_draw_mesh.
 * Not a header; the include order in the host file is load-bearing. */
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
    if (s_u_lit >= 0) glUniform1i(s_u_lit, (m->key.flags & TGFX_MF_LIGHTING) ? 1 : 0);
    if (s_u_shadeGain >= 0) glUniform1f(s_u_shadeGain, 1.0f);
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
    if (s_u_edgeref >= 0) glUniform1f(s_u_edgeref, TGFX_GL_EDGE_REF);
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
 * bound. */
static void uv_bias_for(const TGfxMaterial *m, float *bs, float *bt) {
    *bs = 0.0f; *bt = 0.0f;
    if (!m || m->tex == TGFX_NULL) return;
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
    if (s_u_qlit >= 0) glUniform1i(s_u_qlit, 0);
    if (s_u_qfog >= 0) glUniform1i(s_u_qfog, 0);
    if (s_u_useTex >= 0) glUniform1i(s_u_useTex, use_tex);
    if (m) {
        if (s_u_prim >= 0) glUniform4f(s_u_prim, m->prim[0] / 255.0f, m->prim[1] / 255.0f, m->prim[2] / 255.0f, m->prim[3] / 255.0f);
        if (s_u_env  >= 0) glUniform4f(s_u_env,  m->env[0] / 255.0f,  m->env[1] / 255.0f,  m->env[2] / 255.0f,  m->env[3] / 255.0f);
    }
    if (s_u_fogvis >= 0) glUniform1i(s_u_fogvis, 0);
    /* Fog is applied exactly where the interpreter applies it: the section's material says
     * "no shade-alpha fog fold" (TGFX_MF_FOG) AND the display list has G_FOG set right now. Fast3D
     * computes per-vertex fog ONLY under `rsp.geometry_mode & G_FOG` (gfx_pc.cpp:1622); with the bit
     * clear it writes `rdp.fog_color.a` instead, which Turok leaves at 0, i.e. no fog at all.
     * Measured (w0/frame120, mask s1,s2, EGL): painting both paths' fog factor greyscale shows the
     * GBI factor is 0 over the whole near/mid ground band while the ungated native path mixed
     * 0.10-0.28 of the fog colour in - the band's blue over-tint. */
    int fog = (m && (m->key.flags & TGFX_MF_FOG) && s_geom_fog && s_draw_fog) ? 1 : 0;
    if (s_u_alphaRef >= 0) glUniform1f(s_u_alphaRef, s_alphaRef);
    if (s_u_opaque >= 0) glUniform1i(s_u_opaque, s_opaque);
    if (s_u_useFog >= 0) glUniform1i(s_u_useFog, fog);
    if (fog) {
        /* Fast3D: d->fog = clamp(z/w * fog_mul + fog_offset, 0, 255) with the RAW G_MOVEMEM values
         * (fog_mul = 128000/(max-min), fog_offset = (500-min)*256/(max-min)); the shader mirrors this. */
        if (s_u_fogMul >= 0) glUniform1f(s_u_fogMul, (float) s_fog_mul);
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

