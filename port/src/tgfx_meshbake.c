/*
 * tgfx_meshbake.c — Phase 5b mesh-bake runtime lookup (see port/include/tgfx_meshbake.h).
 *
 * The bake is the section vertex array + index list that `turokNativeBuildSectionMesh`
 * (src/PR/tengine/geometry.c) would have produced, EXCEPT that the shade bytes are left as the
 * cart stored them (the load-time light bake still writes them) and the payload is keyed on the
 * RAW decoder inputs rather than on the post-decode content hash.
 *
 * The payload file is kept OPEN and read per hit: the whole set is ~1.95 MiB deduped (iter 338)
 * which is small enough to ship but not something to hold in RAM on a handheld for no reason.
 * A hit is one fseek + one fread of one mesh (32 B - 3 KB), replacing the byte-plane transpose,
 * 6*n byte swaps and the slot-map index build.
 *
 * Everything fails soft: a missing/unparsable index, an unopenable payload file, a short read,
 * a size mismatch or no memory leaves the bake inactive and every section built by C.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tgfx_meshbake.h"

typedef struct {
    unsigned long long key;
    int                nv;
    int                ni;
    unsigned long      off;
    int                vlen;
    int                ilen;
} TgfxMeshBakeRow;

static FILE           *s_bin;
static TgfxMeshBakeRow *s_rows;
static int             s_nrows;
static int             s_tried;      /* the open() attempt already ran (successful or not) */
static int             s_hits;
static int             s_misses;

static int bake_cmp(const void *pa, const void *pb)
{
    const TgfxMeshBakeRow *a = (const TgfxMeshBakeRow *) pa;
    const TgfxMeshBakeRow *b = (const TgfxMeshBakeRow *) pb;
    if (a->key < b->key) return -1;
    if (a->key > b->key) return  1;
    return 0;
}

static unsigned long long bake_fnv(unsigned long long h, const void *pv, int n)
{
    const unsigned char *p = (const unsigned char *) pv;
    int i;

    for (i = 0; i < n; i++) { h ^= (unsigned long long) p[i]; h *= 1099511628211ULL; }
    return h;
}

unsigned long long tgfx_bake_meshes_key(int nv, int nf,
                                        const void *vert_raw, const void *facets_host)
{
    unsigned char hdr[8];
    unsigned long long h = 1469598103934665603ULL;   /* FNV-1a 64 offset basis */

    /* The header is big-endian so the identity does not depend on host endianness; the two
     * payloads are hashed as the runtime holds them (raw cart bytes; host-order WORDs). See
     * tools/bake_3ds.py:mesh_sections — the tool must hash the same two slices. */
    hdr[0] = (unsigned char) (nv >> 24); hdr[1] = (unsigned char) (nv >> 16);
    hdr[2] = (unsigned char) (nv >>  8); hdr[3] = (unsigned char)  nv;
    hdr[4] = (unsigned char) (nf >> 24); hdr[5] = (unsigned char) (nf >> 16);
    hdr[6] = (unsigned char) (nf >>  8); hdr[7] = (unsigned char)  nf;
    h = bake_fnv(h, hdr, 8);
    h = bake_fnv(h, vert_raw, nv * 16);
    h = bake_fnv(h, facets_host, nf * 2);
    return h;
}

/* $TUROK_BAKE_MESHPFX wins; otherwise the platform default (3DS SD card, host cwd). The bake is
 * NOT shipped inside the ROM/CIA yet — the flash-size decision is still open, so this is a
 * dev/host lever until then (the same status the texture half had). */
static const char *bake_default_prefix(void)
{
    const char *env = getenv("TUROK_BAKE_MESHPFX");
    if (env && *env) return env;
#ifdef PLATFORM_3DS
    return "sdmc:/3ds/turok/meshbake";
#else
    return "./meshbake";
#endif
}

int tgfx_bake_meshes_active(void)
{
    return (s_bin != NULL && s_rows != NULL && s_nrows > 0) ? 1 : 0;
}

int tgfx_bake_meshes_open(const char *prefix)
{
    char  idx_path[512], bin_path[512], line[200];
    FILE *fi;
    int   cap = 1024;

    if (s_tried)
        return tgfx_bake_meshes_active();
    s_tried = 1;

    if (!prefix) prefix = bake_default_prefix();
    snprintf(idx_path, sizeof idx_path, "%s.idx", prefix);
    snprintf(bin_path, sizeof bin_path, "%s.bin", prefix);

    fi = fopen(idx_path, "r");
    if (!fi) {
        fprintf(stderr, "[meshbake] no index at %s (bake inactive)\n", idx_path);
        return 0;
    }

    s_rows = (TgfxMeshBakeRow *) malloc((size_t) cap * sizeof(TgfxMeshBakeRow));
    while (s_rows && fgets(line, sizeof line, fi)) {
        unsigned long long key;
        int                nv, ni, off, vlen, ilen;

        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r')
            continue;
        if (sscanf(line, "%llx %d %d %d %d %d", &key, &nv, &ni, &off, &vlen, &ilen) != 6)
            continue;
        if (vlen <= 0 || ilen < 0 || off < 0 || vlen != nv * 16 || ilen != ni * 2)
            continue;
        if (s_nrows == cap) {
            TgfxMeshBakeRow *n = (TgfxMeshBakeRow *)
                realloc(s_rows, (size_t) (cap * 2) * sizeof(TgfxMeshBakeRow));
            if (!n) break;
            s_rows = n;
            cap *= 2;
        }
        s_rows[s_nrows].key  = key;
        s_rows[s_nrows].nv   = nv;
        s_rows[s_nrows].ni   = ni;
        s_rows[s_nrows].off  = (unsigned long) off;
        s_rows[s_nrows].vlen = vlen;
        s_rows[s_nrows].ilen = ilen;
        s_nrows++;
    }
    fclose(fi);

    if (!s_rows || s_nrows <= 0) {
        fprintf(stderr, "[meshbake] index at %s has no usable rows (bake inactive)\n", idx_path);
        free(s_rows);
        s_rows = NULL;
        return 0;
    }

    /* The rows are written in cart-walk order; sort so a hit is a binary search, not a scan. */
    qsort(s_rows, (size_t) s_nrows, sizeof(TgfxMeshBakeRow), bake_cmp);

    s_bin = fopen(bin_path, "rb");
    if (!s_bin) {
        fprintf(stderr, "[meshbake] no payload at %s (bake inactive)\n", bin_path);
        free(s_rows);
        s_rows = NULL;
        return 0;
    }

    fprintf(stderr, "[meshbake] active: %d keys from %s\n", s_nrows, bin_path);
    return 1;
}

int tgfx_bake_meshes_read(unsigned long long key, void *vtx, int vtx_cap,
                          void *idx, int idx_cap, int *pnv, int *pni)
{
    int lo = 0, hi = s_nrows - 1;

    if (!tgfx_bake_meshes_active() || !vtx || !idx || vtx_cap <= 0 || idx_cap <= 0)
        return 0;

    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        if (s_rows[mid].key == key) {
            if (s_rows[mid].vlen != vtx_cap || s_rows[mid].ilen > idx_cap) {
                /* A key match with the wrong shape means the bake and the runtime disagree
                 * about the section — refuse it and let the C path run (a wrong-length copy
                 * would silently render a different mesh). */
                s_misses++;
                return 0;
            }
            if (fseek(s_bin, (long) s_rows[mid].off, SEEK_SET) != 0)
                { s_misses++; return 0; }
            if (fread(vtx, 1, (size_t) s_rows[mid].vlen, s_bin) != (size_t) s_rows[mid].vlen)
                { s_misses++; return 0; }
            if (s_rows[mid].ilen > 0 &&
                fread(idx, 1, (size_t) s_rows[mid].ilen, s_bin) != (size_t) s_rows[mid].ilen)
                { s_misses++; return 0; }
            if (pnv) *pnv = s_rows[mid].nv;
            if (pni) *pni = s_rows[mid].ni;
            s_hits++;
            if (getenv("TUROK_BAKE_LOG") && (s_hits % 500) == 0)
                fprintf(stderr, "[meshbake] %d hit (%d miss) last key=0x%016llx\n",
                        s_hits, s_misses, s_rows[mid].key);
            return 1;
        }
        if (s_rows[mid].key < key) lo = mid + 1;
        else                       hi = mid - 1;
    }

    s_misses++;
    return 0;
}

void tgfx_bake_meshes_dump(unsigned long long key, const void *vtx, int nv,
                           const void *idx, int ni)
{
    static const char *s_dir = NULL;
    static int         s_init = 0;
    char               path[512];
    FILE              *fp;

    if (!s_init) { s_dir = getenv("TUROK_BAKE_MESH_DUMP"); s_init = 1; }
    if (!s_dir || !*s_dir) return;

    snprintf(path, sizeof path, "%s/%016llx.mesh", s_dir, key);
    fp = fopen(path, "wb");
    if (!fp) return;
    if (nv > 0) fwrite(vtx, 1, (size_t) nv * 16, fp);
    if (ni > 0) fwrite(idx, 1, (size_t) ni * 2, fp);
    fclose(fp);
}

void tgfx_bake_meshes_close(void)
{
    if (s_bin) fclose(s_bin);
    free(s_rows);
    s_rows = NULL;
    s_bin  = NULL;
    s_nrows = 0;
    s_hits = s_misses = 0;
    s_tried = 0;
}
