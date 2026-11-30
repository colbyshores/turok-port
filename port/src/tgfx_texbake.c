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

/* ============================================================================
 * The PRE-SWIZZLED payload (Phase 5b wiring-list step 2)
 *
 * `tools/bake_3ds.py --emit-swz PREFIX` emits `PREFIX.tswz.idx` rows
 *   key  pw  ph  fmt  off  len
 * (`fmt` is a NAME — RGBA8 / RGB565 / RGBA4 — because it is a bake-time choice, not a property
 * of the key) and `PREFIX.tswz.bin`, the PICA-tiled payloads. The reader's whole job is to hand
 * the consumer three things it cannot infer: the padded dimensions `C3D_TexInit` needs, the
 * payload format, and the bytes. Everything else (search, seek, read) mirrors the linear half.
 *
 * The failure that made this worth writing carefully is on record: the mesh bake's first reader
 * compared a row length in BYTES against a caller count, so every lookup quietly fell back and
 * the equality gate could not see it (docs/gbi-free/findings/
 * phase5b-the-mesh-bake-reader-and-the-gate-that-could-not-see-a-dead-lookup.md). Here the
 * capacity is bytes on both sides and a mismatch is a refusal, with the refusal counted.
 * ========================================================================== */

typedef struct {
    unsigned long long key;
    unsigned long      off;
    unsigned long      len;
    unsigned short     pw, ph;
    unsigned char      fmt;   /* TGFX_SWZ_* */
} TgfxSwzRow;

static FILE        *s_swz_bin;
static TgfxSwzRow  *s_swz_rows;
static int          s_swz_nrows;
static int          s_swz_tried;
static int          s_swz_hits;
static int          s_swz_misses;

static int swz_cmp(const void *pa, const void *pb)
{
    const TgfxSwzRow *a = (const TgfxSwzRow *) pa;
    const TgfxSwzRow *b = (const TgfxSwzRow *) pb;
    if (a->key < b->key) return -1;
    if (a->key > b->key) return  1;
    return 0;
}

static const char *swz_default_prefix(void)
{
    const char *env = getenv("TUROK_BAKE_SWZPFX");
    if (env && *env) return env;
    return bake_default_prefix();
}

static int swz_fmt_id(const char *name)
{
    if (strcmp(name, "RGBA8")  == 0) return TGFX_SWZ_RGBA8;
    if (strcmp(name, "RGB565") == 0) return TGFX_SWZ_RGB565;
    if (strcmp(name, "RGBA4")  == 0) return TGFX_SWZ_RGBA4;
    return 0;
}

static int swz_bpp(int fmt)
{
    return (fmt == TGFX_SWZ_RGBA8) ? 4 : (fmt ? 2 : 0);
}

int tgfx_bake_textures_swz_active(void)
{
    return (s_swz_bin != NULL && s_swz_rows != NULL && s_swz_nrows > 0) ? 1 : 0;
}

int tgfx_bake_textures_open_swz(const char *prefix)
{
    char  idx_path[512], bin_path[512], line[192];
    FILE *fi;
    int   cap = 1024, refused = 0;

    if (s_swz_tried)
        return tgfx_bake_textures_swz_active();
    s_swz_tried = 1;

    if (!prefix) prefix = swz_default_prefix();
    snprintf(idx_path, sizeof idx_path, "%s.tswz.idx", prefix);
    snprintf(bin_path, sizeof bin_path, "%s.tswz.bin", prefix);

    fi = fopen(idx_path, "r");
    if (!fi) {
        fprintf(stderr, "[texbake] no swizzled index at %s (swz lookup inactive)\n", idx_path);
        return 0;
    }

    s_swz_rows = (TgfxSwzRow *) malloc((size_t) cap * sizeof(TgfxSwzRow));
    while (s_swz_rows && fgets(line, sizeof line, fi)) {
        unsigned long long key;
        char               fmtname[16];
        int                pw, ph, off, len, fmt;

        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r')
            continue;
        if (sscanf(line, "%llx %d %d %15s %d %d", &key, &pw, &ph, fmtname, &off, &len) != 6)
            { refused++; continue; }
        fmt = swz_fmt_id(fmtname);
        /* A row this reader cannot honour must not become a miss at 60 Hz: it would look exactly
         * like "the bake made different choices" forever. Refuse it here and report the count. */
        if (!fmt || pw <= 0 || ph <= 0 || pw > 1024 || ph > 1024 ||
            (pw & (pw - 1)) || (ph & (ph - 1)) ||
            off < 0 || len <= 0 || (unsigned long) len != (unsigned long) pw * (unsigned long) ph *
                                                              (unsigned long) swz_bpp(fmt))
            { refused++; continue; }
        if (s_swz_nrows == cap) {
            TgfxSwzRow *n = (TgfxSwzRow *) realloc(s_swz_rows, (size_t) (cap * 2) * sizeof(TgfxSwzRow));
            if (!n) break;
            s_swz_rows = n;
            cap *= 2;
        }
        s_swz_rows[s_swz_nrows].key = key;
        s_swz_rows[s_swz_nrows].off = (unsigned long) off;
        s_swz_rows[s_swz_nrows].len = (unsigned long) len;
        s_swz_rows[s_swz_nrows].pw  = (unsigned short) pw;
        s_swz_rows[s_swz_nrows].ph  = (unsigned short) ph;
        s_swz_rows[s_swz_nrows].fmt = (unsigned char) fmt;
        s_swz_nrows++;
    }
    fclose(fi);

    if (!s_swz_rows || s_swz_nrows <= 0) {
        fprintf(stderr, "[texbake] swizzled index at %s has no usable rows (inactive)\n", idx_path);
        free(s_swz_rows);
        s_swz_rows = NULL;
        return 0;
    }

    qsort(s_swz_rows, (size_t) s_swz_nrows, sizeof(TgfxSwzRow), swz_cmp);

    s_swz_bin = fopen(bin_path, "rb");
    if (!s_swz_bin) {
        fprintf(stderr, "[texbake] no swizzled payload at %s (inactive)\n", bin_path);
        free(s_swz_rows);
        s_swz_rows = NULL;
        return 0;
    }

    fprintf(stderr, "[texbake] swz active: %d keys from %s (%d row(s) refused)\n",
            s_swz_nrows, bin_path, refused);
    return 1;
}

unsigned long long g_tgfx_pending_bake_key;

int tgfx_bake_textures_swz_info(unsigned long long key, int *pw, int *ph, int *fmt, int *len)
{
    int lo = 0, hi = s_swz_nrows - 1;

    if (!tgfx_bake_textures_swz_active())
        return 0;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        if (s_swz_rows[mid].key == key) {
            if (pw)  *pw  = s_swz_rows[mid].pw;
            if (ph)  *ph  = s_swz_rows[mid].ph;
            if (fmt) *fmt = s_swz_rows[mid].fmt;
            if (len) *len = (int) s_swz_rows[mid].len;
            return 1;
        }
        if (s_swz_rows[mid].key < key) lo = mid + 1;
        else                           hi = mid - 1;
    }
    return 0;
}

int tgfx_bake_textures_read_swz(unsigned long long key, void *dst, int cap,
                                int *pw, int *ph, int *fmt)
{
    int lo = 0, hi = s_swz_nrows - 1;

    if (!tgfx_bake_textures_swz_active() || !dst || cap <= 0)
        return -1;

    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        if (s_swz_rows[mid].key == key) {
            unsigned long len = s_swz_rows[mid].len;
            /* BYTES on both sides (see the header): the row's length is the allocation the
             * consumer must have — `pw * ph * bpp`. A call with a different capacity means the
             * consumer's idea of the tier or the padding disagrees with the bake's, so refuse
             * rather than copy a payload into an allocation it does not fit. */
            if ((unsigned long) cap != len) {
                s_swz_misses++;
                return -1;
            }
            if (fseek(s_swz_bin, (long) s_swz_rows[mid].off, SEEK_SET) != 0)
                { s_swz_misses++; return -1; }
            if (fread(dst, 1, (size_t) len, s_swz_bin) != (size_t) len)
                { s_swz_misses++; return -1; }
            s_swz_hits++;
            if (pw) *pw = s_swz_rows[mid].pw;
            if (ph) *ph = s_swz_rows[mid].ph;
            if (fmt) *fmt = s_swz_rows[mid].fmt;
            if (getenv("TUROK_BAKE_LOG") && (s_swz_hits % 1000) == 0)
                fprintf(stderr, "[texbake] swz %d hit (%d miss) last key=0x%016llx\n",
                        s_swz_hits, s_swz_misses, s_swz_rows[mid].key);
            return (int) len;
        }
        if (s_swz_rows[mid].key < key) lo = mid + 1;
        else                           hi = mid - 1;
    }

    s_swz_misses++;
    return -1;
}

void tgfx_bake_textures_close_swz(void)
{
    if (s_swz_bin) fclose(s_swz_bin);
    free(s_swz_rows);
    s_swz_rows = NULL;
    s_swz_bin  = NULL;
    s_swz_nrows = 0;
    s_swz_hits = s_swz_misses = 0;
    s_swz_tried = 0;
}

/* ============================================================================
 * Host self-test (compile with -DTGFX_TEXBAKE_SELFTEST):
 *
 *     cc -O2 -DTGFX_TEXBAKE_SELFTEST -Iport/include port/src/tgfx_texbake.c \
 *        -o /tmp/tswz_check && /tmp/tswz_check <prefix>
 *
 * What it proves, and with which authority:
 *   A  payload equality — for EVERY row the reader answers, the bytes it copies equal a direct
 *      `fread` of the offset the INDEX names. Authority: `tools/bake_3ds.py`'s own index, so a
 *      row-format drift between the tool and this reader fails here rather than as a miss at
 *      60 Hz on a device.
 *   B  the capacity is BYTES and an exact match (call with len+4 must be refused) — the defect
 *      that once made the mesh bake silently fall back.
 *   C  an unknown key is refused.
 *   D  the reader actually reads the payload FILE: the same key served from a deliberately
 *      corrupted copy must return DIFFERENT bytes. A stale buffer, a stale file handle or a
 *      reader that echoes its caller would make that comparison equal, which is the class of
 *      "green gate over a dead lookup" this project has hit twice.
 * ========================================================================== */
#ifdef TGFX_TEXBAKE_SELFTEST

typedef struct { unsigned long long key; int pw, ph, fmt; long off, len; } SelRow;

static int sel_read_idx(const char *path, SelRow **out, int *nout)
{
    FILE *f = fopen(path, "r");
    char  line[192];
    int   n = 0, cap = 1024;
    SelRow *rows;
    if (!f) return 0;
    rows = (SelRow *) malloc((size_t) cap * sizeof(SelRow));
    while (rows && fgets(line, sizeof line, f)) {
        unsigned long long key;
        char fmt[16];
        int pw, ph, off, len;
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
        if (sscanf(line, "%llx %d %d %15s %d %d", &key, &pw, &ph, fmt, &off, &len) != 6) continue;
        if (n == cap) {
            SelRow *r = (SelRow *) realloc(rows, (size_t) (cap * 2) * sizeof(SelRow));
            if (!r) break;
            rows = r; cap *= 2;
        }
        rows[n].key = key; rows[n].pw = pw; rows[n].ph = ph;
        rows[n].off = off; rows[n].len = len; rows[n].fmt = swz_fmt_id(fmt);
        n++;
    }
    fclose(f);
    *out = rows; *nout = n;
    return 1;
}

int main(int argc, char **argv)
{
    char     idx[512], bin[512], sidx[512], sbin[512];
    SelRow  *rows = NULL;
    int      n = 0, i, bad = 0, checked = 0, tool_rows = 0;
    unsigned char *got = NULL, *want = NULL;
    unsigned long maxlen = 0;
    const char *prefix = (argc > 1) ? argv[1] : NULL;

    if (!prefix) { fprintf(stderr, "usage: %s <bake-prefix> [corrupt-prefix]\n", argv[0]); return 2; }
    snprintf(idx, sizeof idx, "%s.tswz.idx", prefix);
    snprintf(bin, sizeof bin, "%s.tswz.bin", prefix);
    snprintf(sidx, sizeof sidx, "%s.tswz.idx", (argc > 2) ? argv[2] : "/tmp/texbake_swz_selftest");
    snprintf(sbin, sizeof sbin, "%s.tswz.bin", (argc > 2) ? argv[2] : "/tmp/texbake_swz_selftest");

    if (!sel_read_idx(idx, &rows, &n) || n <= 0) { fprintf(stderr, "FAIL: no rows in %s\n", idx); return 1; }
    tool_rows = n;
    for (i = 0; i < n; i++) if ((unsigned long) rows[i].len > maxlen) maxlen = (unsigned long) rows[i].len;
    got  = (unsigned char *) malloc(maxlen);
    want = (unsigned char *) malloc(maxlen);
    if (!got || !want) { fprintf(stderr, "FAIL: no memory\n"); return 1; }

    if (!tgfx_bake_textures_open_swz(prefix)) { fprintf(stderr, "FAIL: reader did not open %s\n", prefix); return 1; }
    if (!tgfx_bake_textures_swz_active())     { fprintf(stderr, "FAIL: swz_active() 0 after open\n"); return 1; }

    /* A — every row: the reader's bytes == a direct read at the index's own offset. */
    {
        FILE *fb = fopen(bin, "rb");
        if (!fb) { fprintf(stderr, "FAIL: cannot open %s\n", bin); return 1; }
        for (i = 0; i < n; i++) {
            int pw = 0, ph = 0, fmt = 0, len;
            len = tgfx_bake_textures_read_swz(rows[i].key, got, (int) rows[i].len, &pw, &ph, &fmt);
            if (len != (int) rows[i].len || pw != rows[i].pw || ph != rows[i].ph || fmt != rows[i].fmt) {
                fprintf(stderr, "  ! row %d key 0x%016llx answered len=%d pw=%d ph=%d fmt=%d "
                        "(index says %ld/%d/%d/%d)\n", i, rows[i].key, len, pw, ph, fmt,
                        rows[i].len, rows[i].pw, rows[i].ph, rows[i].fmt);
                bad++;
                continue;
            }
            if (fseek(fb, rows[i].off, SEEK_SET) != 0 || fread(want, 1, (size_t) rows[i].len, fb) != (size_t) rows[i].len) {
                fprintf(stderr, "  ! row %d key 0x%016llx: index offset %ld unreadable in %s\n",
                        i, rows[i].key, rows[i].off, bin);
                bad++;
                continue;
            }
            if (memcmp(got, want, (size_t) rows[i].len) != 0) {
                fprintf(stderr, "  ! row %d key 0x%016llx: payload differs from the index's own offset\n",
                        i, rows[i].key);
                bad++;
                continue;
            }
            checked++;
        }
        fclose(fb);
    }

    /* B — capacity is bytes and exact. */
    if (tgfx_bake_textures_read_swz(rows[0].key, got, (int) rows[0].len + 4, NULL, NULL, NULL) != -1) {
        fprintf(stderr, "FAIL: a %ld+4 byte capacity was ACCEPTED for a %ld byte payload\n",
                rows[0].len, rows[0].len);
        bad++;
    }

    /* C — an unknown key is a miss. */
    if (tgfx_bake_textures_read_swz(0xFFFFFFFFFFFFFFFFULL, got, (int) rows[0].len, NULL, NULL, NULL) != -1) {
        fprintf(stderr, "FAIL: an impossible key was ACCEPTED\n");
        bad++;
    }

    /* D — the corrupted provider: same key, different payload bytes. */
    {
        FILE *fb = fopen(bin, "rb"), *fo;
        SelRow keep = rows[0];
        int    len;
        if (!fb) { fprintf(stderr, "FAIL: cannot reopen %s for the corruption test\n", bin); return 1; }
        if (fseek(fb, keep.off, SEEK_SET) != 0 || fread(want, 1, (size_t) keep.len, fb) != (size_t) keep.len) {
            fprintf(stderr, "FAIL: cannot read row 0 for the corruption test\n");
            return 1;
        }
        fclose(fb);
        want[0] ^= 0x55;
        fo = fopen(sbin, "wb");
        if (!fo || fwrite(want, 1, (size_t) keep.len, fo) != (size_t) keep.len) {
            fprintf(stderr, "FAIL: cannot write %s\n", sbin);
            return 1;
        }
        fclose(fo);
        fo = fopen(sidx, "w");
        if (!fo) { fprintf(stderr, "FAIL: cannot write %s\n", sidx); return 1; }
        fprintf(fo, "# selftest provider\n0x%016llx\t%d\t%d\t%s\t0\t%ld\n", keep.key, keep.pw, keep.ph,
                keep.fmt == TGFX_SWZ_RGBA8 ? "RGBA8" : (keep.fmt == TGFX_SWZ_RGB565 ? "RGB565" : "RGBA4"),
                keep.len);
        fclose(fo);

        tgfx_bake_textures_close_swz();
        if (!tgfx_bake_textures_open_swz((argc > 2) ? argv[2] : "/tmp/texbake_swz_selftest")) {
            fprintf(stderr, "FAIL: reader did not open the corrupted provider\n");
            return 1;
        }
        len = tgfx_bake_textures_read_swz(keep.key, got, (int) keep.len, NULL, NULL, NULL);
        if (len != (int) keep.len || memcmp(got, want, (size_t) keep.len) != 0) {
            fprintf(stderr, "FAIL: the reader did not return the corrupted payload — the lookup is not "
                            "reading the file it claims to (len=%d, want %ld)\n", len, keep.len);
            bad++;
        }
        tgfx_bake_textures_close_swz();
        remove(sidx);
        remove(sbin);
    }

    free(got); free(want); free(rows);

    printf("rows in index %d, reader answered %d, failures %d\n", tool_rows, checked, bad);
    if (bad) { printf("FAIL: see the rows above\n"); return 1; }
    printf("PASS: every index row's payload is byte-identical through the reader, the capacity is "
           "enforced in bytes, an unknown key misses, and a corrupted payload is visible\n");
    return 0;
}

#endif /* TGFX_TEXBAKE_SELFTEST */
