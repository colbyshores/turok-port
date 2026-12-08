/* === 06_diag.inc -- part of tgfx_gl.c (SINGLE TRANSLATION UNIT). ===
 * Native draw capability answers and the host instruments: mesh log, id buffer, pixel watch, mesh select.
 * Not a header; the include order in the host file is load-bearing. */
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

/* ★ Per-mesh draw log (TUROK_NATIVE_MESHLOG="8,224"): one line per native draw of the listed
 * mesh INDICES (0-based; the handle is index+1) with the frame, the draw ordinal within the frame,
 * the APPLIED depth state and the transformed AABB. Written for the inter-seam questions a pixel
 * diff cannot answer — e.g. "does enabling seam X change another seam's draw at all, and how?"
 * (findings/s7-shadow-seam-breaks-under-native-world.md). */
static int meshlog_wanted(int i)
{
    static char s_list[256]; static int s_on = -1;
    char buf[256], *p;
    if (s_on < 0) { const char *v = turokEnv(TENV_NATIVE_MESHLOG);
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
        if (s_frame == -2) { const char *v = turokEnv(TENV_NATIVE_MESHLOG_FRAME);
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
 * region of the native frame is wrong, which draw owns it? Pair it with
 * TUROK_NATIVE_MESHLOG, which prints that handle's material (cc/rm/flags/tex); together they
 * localise a fidelity defect to one material without ablation.
 * Encoding: R = handle & 0xff, G = handle >> 8, B = 160 (a constant, so an un-attributable pixel
 * reads as background and not as handle 0). */
static int idbuf_on(void)
{
    static int s_on = -1;
    if (s_on < 0) s_on = turokEnv(TENV_NATIVE_IDBUF) ? 1 : 0;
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
 *   - MESHLOG prints a draw's material and projected AABB, which bounds what it *can* cover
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
    v = turokEnv(TENV_NATIVE_WATCH);
    if (!v || !v[0]) return;
    if (sscanf(v, "%d,%d", &watch_x, &watch_y) != 2) return;
    if ((v = turokEnv(TENV_NATIVE_WATCH_FRAME)) && *v) watch_frame = atoi(v);
    if ((v = turokEnv(TENV_NATIVE_WATCH_SIZE)) && *v) sscanf(v, "%dx%d", &watch_w, &watch_h);
    if ((v = turokEnv(TENV_NATIVE_WATCH_ALL)) && *v) watch_cov_all = (*v != '0');
    watch_on = 1;
    fprintf(stderr, "[watch] armed px=(%d,%d) frame=%d size=%dx%d\n",
            watch_x, watch_y, watch_frame, watch_w, watch_h);
}
typedef struct { float x, y, z, w, u, v; unsigned char c[4]; } ClipVtx;

/* the clipped fan for the draw in progress (set by tgfx_draw_mesh_mvp, consumed by its GL block) */
static ClipVtx *s_clipv;
static int      s_nclip;
/* The same fan, kept past the draw so the pixel watch can ask which triangle covered the watched
 * pixel. With near clipping and pre-projection the submitted geometry is the CPU fan, not mesh+mvp,
 * so a coverage test that recomputed from the mesh would test geometry GL never saw. */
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
        const char *v = turokEnv(TENV_NATIVE_SKIPMESH), *o = turokEnv(TENV_NATIVE_ONLYMESH);
        snprintf(s_skip, sizeof s_skip, "%s", v ? v : "");
        snprintf(s_only, sizeof s_only, "%s", o ? o : "");
        s_on = 1;
    }
    if (s_only[0]) return !mesh_list_has(s_only, i);
    if (s_skip[0]) return mesh_list_has(s_skip, i);
    return 0;
}

