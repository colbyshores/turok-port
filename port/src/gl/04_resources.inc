/* === 04_resources.inc -- part of tgfx_gl.c (SINGLE TRANSLATION UNIT). ===
 * Texture and mesh objects: create, lookup, update, release, resource stats and the near-plane classifier.
 * Not a header; the include order in the host file is load-bearing. */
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
    if (turokEnv(TENV_TEX_CENSUS)) {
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
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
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

/* ============================ meshes ============================ */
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

