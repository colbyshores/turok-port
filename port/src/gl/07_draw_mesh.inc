/* === 07_draw_mesh.inc -- part of tgfx_gl.c (SINGLE TRANSLATION UNIT). ===
 * The CPU near clip, pre-projection and tgfx_draw_mesh_mvp.
 * Not a header; the include order in the host file is load-bearing. */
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
    const float qs = mat ? mat->tex_q_s : 0.0f, qt = mat ? mat->tex_q_t : 0.0f;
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
 */

/* Transform + expand a mesh to a pre-projected vertex list (index order preserved, NO clipping).
 * The transform and the uv maths are the same expressions build_clipped uses above. */
static int build_projected(int i, const TGfxMaterial *mat, const float *mp, ClipVtx **out)
{
    static ClipVtx *s_tv, *s_out;
    static int s_tvcap, s_outcap;
    GlMesh *gm = &s_meshes[i];
    const int nv = gm->nverts, ni = gm->nindices;
    const float ts = mat ? mat->tex_scale_s : 0.0f, tt = mat ? mat->tex_scale_t : 0.0f;
    const float qs = mat ? mat->tex_q_s : 0.0f, qt = mat ? mat->tex_q_t : 0.0f;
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

/* Near-plane handling in tgfx_draw_mesh_mvp: a mesh entirely behind the eye is dropped and a
 * straddling one is cut on the plane by the CPU (build_clipped), as the PICA backend must. */

void tgfx_draw_mesh_mvp(TGfxMesh m, const TGfxMaterial *mat, const float *mp) {
    int i = (int)m - 1;
    if (!s_inited) tgfx_init();
    if (!s_prog) return;
    if (mesh_skipped(i)) return;
    watch_proj = 0;
    if (mat) tgfx_bind_material(mat);   /* render state + texture + prim/env (dedups on key) */
    /* The interpreter's per-draw depth decision, applied per DRAW (not per bind) — see
     * tgfx_set_depth_state in turok_gfx.h. The bind path's depth guess from the render-mode id is
     * then overridden by the reference's own answer (ZMODE/Z_BUFFER are not expressible there). */
    apply_depth_state();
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
    {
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
    if (s_nclip < 3 && mp && s_meshes[i].ibo) {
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

