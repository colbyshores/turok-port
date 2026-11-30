/*
 * tgfx_texbake.c — Phase 5b texture-bake runtime lookup (see port/include/tgfx_texbake.h).
 *
 * The bake is the decoded RGBA8 `turokNativeDecodeTexture` (src/PR/tengine/textload.c) would
 * have produced, keyed by an INPUT identity (FNV-1a 64 over the format word + the raw bitmap
 * and palette bytes). `tools/bake_3ds.py --emit PREFIX` writes the two files; the equality
 * gate (`tools/bake_check.py`) proves the payloads are the runtime's own output.
 *
 * The payload file is kept OPEN and read per hit rather than loaded into RAM: the whole set is
 * 34.6 MiB of RGBA8 (iter-330 census), which is not something to spend on a handheld. A hit is
 * one fseek + one fread of one texture (2 KiB - 16 KiB), still far below a palette resolve plus
 * a per-texel decode and, on 3DS, the 16-bit repack and Morton swizzle.
 *
 * Everything fails soft: a missing/unparsable index, an unopenable payload file, a short read
 * or no memory leaves the bake inactive and every decode falls back to C.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tgfx_texbake.h"

typedef struct {
    unsigned long long key;
    unsigned long      off;
    unsigned long      len;
} TgfxBakeRow;

static FILE       *s_bin;
static TgfxBakeRow *s_rows;
static int         s_nrows;
static int         s_tried;      /* the open() attempt already ran (successful or not) */
static int         s_hits;
static int         s_misses;

static int bake_cmp(const void *pa, const void *pb)
{
    const TgfxBakeRow *a = (const TgfxBakeRow *) pa;
    const TgfxBakeRow *b = (const TgfxBakeRow *) pb;
    if (a->key < b->key) return -1;
    if (a->key > b->key) return  1;
    return 0;
}

/* $TUROK_BAKE_TEXTEX wins; otherwise the platform default (3DS SD card, host cwd). The bake is
 * NOT shipped inside the ROM/CIA yet — the flash-size decision (34.6 MiB RGBA8 / ~17 MiB 16-bit
 * for the whole game) is an open product decision, so this is a dev/host lever until then. */
static const char *bake_default_prefix(void)
{
    const char *env = getenv("TUROK_BAKE_TEXTEX");
    if (env && *env) return env;
#ifdef PLATFORM_3DS
    return "sdmc:/3ds/turok/texbake";
#else
    return "./texbake";
#endif
}

int tgfx_bake_textures_active(void)
{
    return (s_bin != NULL && s_rows != NULL && s_nrows > 0) ? 1 : 0;
}

int tgfx_bake_textures_open(const char *prefix)
{
    char  idx_path[512], bin_path[512], line[160];
    FILE *fi;
    int   cap = 1024;

    if (s_tried)
        return tgfx_bake_textures_active();
    s_tried = 1;

    if (!prefix) prefix = bake_default_prefix();
    snprintf(idx_path, sizeof idx_path, "%s.idx", prefix);
    snprintf(bin_path, sizeof bin_path, "%s.bin", prefix);

    fi = fopen(idx_path, "r");
    if (!fi) {
        fprintf(stderr, "[texbake] no index at %s (bake inactive)\n", idx_path);
        return 0;
    }

    s_rows = (TgfxBakeRow *) malloc((size_t) cap * sizeof(TgfxBakeRow));
    while (s_rows && fgets(line, sizeof line, fi)) {
        unsigned long long key;
        int                fmt, w, h, off, len;

        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r')
            continue;
        if (sscanf(line, "%llx %d %d %d %d %d", &key, &fmt, &w, &h, &off, &len) != 6)
            continue;
        if (len <= 0 || off < 0)
            continue;
        if (s_nrows == cap) {
            TgfxBakeRow *n = (TgfxBakeRow *) realloc(s_rows, (size_t) (cap * 2) * sizeof(TgfxBakeRow));
            if (!n) break;
            s_rows = n;
            cap *= 2;
        }
        s_rows[s_nrows].key = key;
        s_rows[s_nrows].off = (unsigned long) off;
        s_rows[s_nrows].len = (unsigned long) len;
        s_nrows++;
    }
    fclose(fi);

    if (!s_rows || s_nrows <= 0) {
        fprintf(stderr, "[texbake] index at %s has no usable rows (bake inactive)\n", idx_path);
        free(s_rows);
        s_rows = NULL;
        return 0;
    }

    /* The rows are written in cart-walk order; sort so a hit is a binary search, not a scan. */
    qsort(s_rows, (size_t) s_nrows, sizeof(TgfxBakeRow), bake_cmp);

    s_bin = fopen(bin_path, "rb");
    if (!s_bin) {
        fprintf(stderr, "[texbake] no payload at %s (bake inactive)\n", bin_path);
        free(s_rows);
        s_rows = NULL;
        return 0;
    }

    fprintf(stderr, "[texbake] active: %d keys from %s\n", s_nrows, bin_path);
    return 1;
}

int tgfx_bake_textures_read(unsigned long long key, void *dst, int cap)
{
    int lo = 0, hi = s_nrows - 1;

    if (!tgfx_bake_textures_active() || !dst || cap <= 0)
        return -1;

    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        if (s_rows[mid].key == key) {
            unsigned long len = s_rows[mid].len;
            if ((int) len != cap) {
                /* A key match with the wrong size means the bake and the decoder disagree
                 * about the payload — refuse it and let the C decode run (a wrong-length
                 * copy would corrupt the texture silently). */
                s_misses++;
                return -1;
            }
            if (fseek(s_bin, (long) s_rows[mid].off, SEEK_SET) != 0)
                { s_misses++; return -1; }
            if (fread(dst, 1, (size_t) len, s_bin) != (size_t) len)
                { s_misses++; return -1; }
            s_hits++;
            if (getenv("TUROK_BAKE_LOG") && (s_hits % 1000) == 0)
                fprintf(stderr, "[texbake] %d hit (%d miss) last key=0x%016llx\n",
                        s_hits, s_misses, s_rows[mid].key);
            return (int) len;
        }
        if (s_rows[mid].key < key) lo = mid + 1;
        else                       hi = mid - 1;
    }

    /* A miss is expected for the three stale-block decodes the equality gate found: their
     * inputs are not in the cartridge, so the C decode stays the fallback for them. */
    s_misses++;
    return -1;
}

void tgfx_bake_textures_close(void)
{
    if (s_bin) fclose(s_bin);
    free(s_rows);
    s_rows = NULL;
    s_bin  = NULL;
    s_nrows = 0;
    s_hits = s_misses = 0;
    s_tried = 0;
}
