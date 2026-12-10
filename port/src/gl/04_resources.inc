/* === 04_resources.inc -- part of tgfx_gl.c (SINGLE TRANSLATION UNIT). ===
 * Texture and mesh objects: create, lookup, update, release, resource stats and the near-plane
 * classifier.
 * Not a header; the include order in the host file is load-bearing. */
/* ============================ textures ============================ */
/* Bytes of a w x h RGBA8 (or R8) image with its full mip chain (glGenerateMipmap). */
static uint32_t gl_tex_price(int w, int h, int bpp) {
    uint32_t b = 0;
    for (;;) {
        b += (uint32_t) (w * h * bpp);
        if (w <= 1 && h <= 1) return b;
        if (w > 1) w >>= 1;
        if (h > 1) h >>= 1;
    }
}
TGfxTex tgfx_tex_create(int w, int h, TGfxTexFmt fmt, const void *texels, uint64_t content_hash) {
    /* This backend keeps every texture resident; the class is still recorded, for the accounting. */
    const int evictable = g_tgfx_tex_evictable;
    g_tgfx_tex_evictable = 0;
    if (!s_inited) tgfx_init();
    TGfxTex h2 = tgfx_tex_lookup(content_hash);
    if (h2 != TGFX_NULL) {
        /* dedup hit: another owner of the same GPU object */
        if (!evictable) tgfx_resid_set_class(TGFX_RK_TEX, (int) h2 - 1, TGFX_RC_PINNED);
        if (tgfx_owner_adopt(TGFX_RES_TEX, (uint32_t) h2))
            s_textures[(int)h2 - 1].refs++;
        return h2;
    }
    if (!texels) return TGFX_NULL;   /* NULL texels = "name an existing hash only"; a miss creates nothing (matches the C3D backend) */
    if (turokEnv(TENV_TEX_CENSUS)) {
        unsigned sum = 0;
        const unsigned char *bp = (const unsigned char *) texels;
        for (int i = 0; bp && i < w * h * 4; i++) sum = sum * 31u + bp[i];
        fprintf(stderr, "[texcensus] create w=%d h=%d fmt=%d hash=%llx sum=%08x\n", w, h, (int)fmt, (unsigned long long)content_hash, sum);
    }
    /* Uploads RGBA8 / 16-bit luminance from the resolved bytes; the RGBA16/IA8/I8 decode belongs to
     * the texture loader. */
    {
        int id = -1;
        for (int i = 0; i < s_ntex; i++) if (!s_textures[i].used) { id = i; break; }
        if (id < 0) {
            if (s_ntex == s_captex) {
                int nc = s_captex ? s_captex * 2 : 128;
                GlTex *nt;
                if (!tgfx_resid_reserve(TGFX_RK_TEX, nc)) return TGFX_NULL;
                nt = (GlTex *)realloc(s_textures, nc * sizeof(GlTex));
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
            /* RDP LOD parity: the RDP picks a mip level from screen-space derivatives, so the texture gets a
             * mip chain and GL_LINEAR_MIPMAP_LINEAR minification. With level 0 and GL_LINEAR only, every
             * minified surface aliases (ground at range reads as texture noise).
             * Not modelled: the per-draw TEXTFILT bit (G_TF_POINT) selects GL_NEAREST on the N64;
             * TGfxMaterialKey has no filter field, so a point-sampled draw still gets bilinear here.
             * (vault: turok/findings/native-texture-lod-parity) */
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
            tgfx_resid_track(TGFX_RK_TEX, id, evictable ? TGFX_RC_EVICTABLE : TGFX_RC_PINNED);
            tgfx_resid_set_bytes(TGFX_RK_TEX, id, TGFX_HEAP_GPU, gl_tex_price(w, h, ifmt == GL_R8 ? 1 : 4));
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
uint64_t tgfx_tex_hash(TGfxTex t) {
    int i = (int) t - 1;
    return (i >= 0 && i < s_ntex && s_textures[i].used) ? s_textures[i].hash : 0;
}
uint64_t tgfx_mesh_hash(TGfxMesh m) {
    int i = (int) m - 1;
    return (i >= 0 && i < s_nmesh && s_meshes[i].used) ? s_meshes[i].hash : 0;
}
void tgfx_tex_release(TGfxTex t) {
    int i = (int)t - 1;
    if (i < 0 || i >= s_ntex || !s_textures[i].used) return;
    /* One owner going away must not destroy an object another live block still references
     * (content-hash dedup shares the GPU object). */
    if (--s_textures[i].refs > 0) return;
    glDeleteTextures(1, &s_textures[i].tex);
    tgfx_resid_untrack(TGFX_RK_TEX, i);
    s_textures[i].used = 0; s_textures[i].hash = 0; s_textures[i].refs = 0;
}

/* ============================ meshes ============================ */
TGfxMesh tgfx_mesh_create(const TGfxVtxN64 *v, int nv, const uint16_t *idx, int ni, uint64_t content_hash) {
    if (!s_inited) tgfx_init();
    TGfxMesh h = tgfx_mesh_lookup(content_hash);
    if (h != TGFX_NULL) {
        /* dedup hit: another owner of the same GPU buffers */
        if (tgfx_owner_adopt(TGFX_RES_MESH, (uint32_t) h))
            s_meshes[(int)h - 1].refs++;
        return h;
    }
    {
/* Reuse a freed slot instead of only appending, so an evict/reload cycle (the cart cache
 * relocates by design) does not grow this table without bound. */
        int id = -1;
        for (int i = 0; i < s_nmesh; i++) if (!s_meshes[i].used) { id = i; break; }
        if (id < 0) {
            if (s_nmesh == s_capmesh) {
                int nc = s_capmesh ? s_capmesh * 2 : 256;
                GlMesh *nm;
                if (!tgfx_resid_reserve(TGFX_RK_MESH, nc)) return TGFX_NULL;
                nm = (GlMesh *)realloc(s_meshes, nc * sizeof(GlMesh));
                if (!nm) return TGFX_NULL;
                s_meshes = nm; s_capmesh = nc;
            }
            id = s_nmesh++;
        }
        memset(&s_meshes[id], 0, sizeof(s_meshes[id]));
        /* Save and restore the VAO and array-buffer bindings around the create: a mesh created mid-frame
         * (the cart cache streams blocks during play) must not leave the static VBO bound for another
         * renderer's next glBufferData, which would overwrite it with foreign vertices and draw a
         * screen-filling wedge. The draw path hands the context back as found (see
         * tgfx_draw_mesh_mvp); the create path does too. Binding our own VAO around the IBO creation
         * also leaves the other VAO's element binding untouched (ELEMENT_ARRAY_BUFFER is VAO state).
         * (vault: turok/findings/s7-wedge-is-a-foreign-vbo-upload) */
        GLint cre_vao = 0, cre_abuf = 0;
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &cre_vao);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &cre_abuf);
        glBindVertexArray(s_vao);
        glGenBuffers(1, &s_meshes[id].vbo);
        /* Name-alias guard: a GL buffer name held by two live slots means one of them will delete the
         * other's storage, and a later glGenBuffers hands that name to a different user. Cheap enough
         * to leave on: s_nmesh is a few hundred and this runs once per create. */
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
        /* keep the CPU copy for the near-clip path (see the GlMesh comment) */
        s_meshes[id].verts = (TGfxVtxN64 *)malloc((size_t)nv * sizeof(TGfxVtxN64));
        s_meshes[id].nverts = s_meshes[id].verts ? nv : 0;
        if (s_meshes[id].verts) memcpy(s_meshes[id].verts, v, (size_t)nv * sizeof(TGfxVtxN64));
        s_meshes[id].indices = NULL; s_meshes[id].nindices = 0;
        if (ni > 0 && idx) {
            s_meshes[id].indices = (uint16_t *)malloc((size_t)ni * sizeof(uint16_t));
            if (s_meshes[id].indices) { memcpy(s_meshes[id].indices, idx, (size_t)ni * sizeof(uint16_t));
                                        s_meshes[id].nindices = ni; }
        }
        /* object-space AABB (only vertices the index list references are needed, but bounding the whole
         * array is cheaper and still correct) */
        { float mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
          for (int i = 0; i < nv; i++) {
              const float p[3] = { (float)v[i].x, (float)v[i].y, (float)v[i].z };
              for (int k = 0; k < 3; k++) { if (p[k] < mn[k]) mn[k] = p[k]; if (p[k] > mx[k]) mx[k] = p[k]; }
          }
          for (int k = 0; k < 3; k++) { s_meshes[id].mn[k] = mn[k]; s_meshes[id].mx[k] = mx[k]; } }
        tgfx_resid_track(TGFX_RK_MESH, id, TGFX_RC_PINNED);
        tgfx_resid_set_bytes(TGFX_RK_MESH, id, TGFX_HEAP_GPU,
                             (uint32_t) ((size_t) nv * sizeof(TGfxVtxN64) + (size_t) ni * sizeof(uint16_t)));
        tgfx_resid_set_bytes(TGFX_RK_MESH, id, TGFX_HEAP_MAIN,
                             (uint32_t) ((size_t) s_meshes[id].nverts * sizeof(TGfxVtxN64)
                                         + (size_t) s_meshes[id].nindices * sizeof(uint16_t)));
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
/* Morph destination sections (CGeometry__Morph) blend new positions and normals into the live
 * Vtx array each frame. Refresh the static VBO in place, and the CPU copy and AABB the
 * near clipper uses, under the same context discipline as create. */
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
    /* refcounted, see tgfx_tex_release */
    if (--s_meshes[i].refs > 0) return;
    for (int j = 0; j < s_nmesh; j++)
        if (j != i && s_meshes[j].used && s_meshes[j].vbo && s_meshes[j].vbo == s_meshes[i].vbo)
            fprintf(stderr, "[vboalias] release slot=%d name=%u ALSO held by live slot=%d -> deleting its storage\n",
                    i, (unsigned) s_meshes[i].vbo, j);
    glDeleteBuffers(1, &s_meshes[i].vbo);
    if (s_meshes[i].ibo) glDeleteBuffers(1, &s_meshes[i].ibo);
    tgfx_resid_untrack(TGFX_RK_MESH, i);
    s_meshes[i].used = 0; s_meshes[i].hash = 0; s_meshes[i].refs = 0;
    s_meshes[i].vbo = s_meshes[i].ibo = 0; s_meshes[i].index_count = 0;
    free(s_meshes[i].verts);    s_meshes[i].verts = NULL;    s_meshes[i].nverts = 0;
    free(s_meshes[i].indices);  s_meshes[i].indices = NULL;  s_meshes[i].nindices = 0;
}

/* leak probe (TUROK_NATIVE_RESLOG=1): live handle counts */
void tgfx_resource_stats(int *mesh_live, int *tex_live) {
    int m = 0, t = 0, i;
    for (i = 0; i < s_nmesh; i++) if (s_meshes[i].used) m++;
    for (i = 0; i < s_ntex; i++) if (s_textures[i].used) t++;
    if (mesh_live) *mesh_live = m;
    if (tex_live)  *tex_live = t;
}

/* Classify a mesh against the eye plane (see turok_gfx.h). mp is column-major, the layout the
 * draw submits, so the classification is in the draw's own clip space. */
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

int tgfx_mesh_bounds(TGfxMesh m, float mn[3], float mx[3]) {
    int i = (int)m - 1;
    if (i < 0 || i >= s_nmesh || !s_meshes[i].used || s_meshes[i].nverts <= 0) return 0;
    memcpy(mn, s_meshes[i].mn, sizeof s_meshes[i].mn);
    memcpy(mx, s_meshes[i].mx, sizeof s_meshes[i].mx);
    return s_meshes[i].nverts;
}

