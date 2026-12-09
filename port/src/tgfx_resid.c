/* tgfx_resid.c -- the residency owner (see tgfx_resid.h). Shared by the GL and C3D backends. */
#include "tgfx_resid.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    uint32_t last_use;
    uint32_t bytes[TGFX_HEAP_COUNT];
    uint8_t  cls;
    uint8_t  live;
} ResRec;

typedef struct {
    ResRec  *rec;
    int      cap;
    int      live;
    uint32_t bytes[TGFX_RC_COUNT][TGFX_HEAP_COUNT];
    uint32_t peak[TGFX_HEAP_COUNT];
    unsigned evicted;
} ResKind;

static ResKind  s_kind[TGFX_RK_COUNT];
static uint32_t s_now;
static unsigned s_levels;
static int     *s_cand;
static int      s_ncand_cap;

static ResRec *rec_at(TGfxResKind k, int slot)
{
    if ((unsigned) k >= TGFX_RK_COUNT || slot < 0 || slot >= s_kind[k].cap) return NULL;
    return &s_kind[k].rec[slot];
}

int tgfx_resid_reserve(TGfxResKind k, int nslots)
{
    ResKind *t;
    ResRec *r;
    int nc;
    if ((unsigned) k >= TGFX_RK_COUNT) return 0;
    t = &s_kind[k];
    if (nslots <= t->cap) return 1;
    nc = t->cap ? t->cap : 128;
    while (nc < nslots) nc *= 2;
    r = (ResRec *) realloc(t->rec, (size_t) nc * sizeof *r);
    if (!r) return 0;
    memset(r + t->cap, 0, (size_t) (nc - t->cap) * sizeof *r);
    t->rec = r; t->cap = nc;
    return 1;
}

static void bytes_add(TGfxResKind k, ResRec *r, TGfxResHeap h, uint32_t b)
{
    ResKind *t = &s_kind[k];
    uint32_t tot;
    t->bytes[r->cls][h] += b;
    tot = t->bytes[0][h] + t->bytes[1][h];
    if (tot > t->peak[h]) t->peak[h] = tot;
}

void tgfx_resid_track(TGfxResKind k, int slot, TGfxResClass c)
{
    ResRec *r;
    if (!tgfx_resid_reserve(k, slot + 1)) return;
    r = rec_at(k, slot);
    if (r->live) tgfx_resid_untrack(k, slot);
    memset(r, 0, sizeof *r);
    r->cls = (uint8_t) c;
    r->live = 1;
    r->last_use = s_now;
    s_kind[k].live++;
}

void tgfx_resid_untrack(TGfxResKind k, int slot)
{
    ResRec *r = rec_at(k, slot);
    int h;
    if (!r || !r->live) return;
    for (h = 0; h < TGFX_HEAP_COUNT; h++) s_kind[k].bytes[r->cls][h] -= r->bytes[h];
    memset(r, 0, sizeof *r);
    s_kind[k].live--;
}

int tgfx_resid_tracked(TGfxResKind k, int slot)
{
    const ResRec *r = rec_at(k, slot);
    return r && r->live;
}

void tgfx_resid_set_class(TGfxResKind k, int slot, TGfxResClass c)
{
    ResRec *r = rec_at(k, slot);
    int h;
    if (!r || !r->live || r->cls == (uint8_t) c) return;
    for (h = 0; h < TGFX_HEAP_COUNT; h++) {
        s_kind[k].bytes[r->cls][h] -= r->bytes[h];
        s_kind[k].bytes[c][h] += r->bytes[h];
    }
    r->cls = (uint8_t) c;
}

TGfxResClass tgfx_resid_class(TGfxResKind k, int slot)
{
    const ResRec *r = rec_at(k, slot);
    return (r && r->live) ? (TGfxResClass) r->cls : TGFX_RC_PINNED;
}

void tgfx_resid_set_bytes(TGfxResKind k, int slot, TGfxResHeap h, uint32_t bytes)
{
    ResRec *r = rec_at(k, slot);
    if (!r || !r->live || (unsigned) h >= TGFX_HEAP_COUNT) return;
    s_kind[k].bytes[r->cls][h] -= r->bytes[h];
    r->bytes[h] = 0;
    bytes_add(k, r, h, bytes);
    r->bytes[h] = bytes;
}

uint32_t tgfx_resid_bytes(TGfxResKind k, int slot, TGfxResHeap h)
{
    const ResRec *r = rec_at(k, slot);
    return (r && r->live && (unsigned) h < TGFX_HEAP_COUNT) ? r->bytes[h] : 0u;
}

void tgfx_resid_use(TGfxResKind k, int slot, uint32_t frame)
{
    ResRec *r = rec_at(k, slot);
    if (r && r->live) r->last_use = frame;
}

uint32_t tgfx_resid_last_use(TGfxResKind k, int slot)
{
    const ResRec *r = rec_at(k, slot);
    return (r && r->live) ? r->last_use : 0u;
}

void tgfx_resid_set_now(uint32_t frame) { s_now = frame; }

static uint32_t rec_age(const ResRec *r)
{
    int32_t a = (int32_t) (s_now - r->last_use);
    return a > 0 ? (uint32_t) a : 0u;
}

uint32_t tgfx_resid_age(TGfxResKind k, int slot)
{
    const ResRec *r = rec_at(k, slot);
    return (r && r->live) ? rec_age(r) : 0u;
}

int tgfx_resid_live(TGfxResKind k)
{
    return (unsigned) k < TGFX_RK_COUNT ? s_kind[k].live : 0;
}

uint32_t tgfx_resid_total(TGfxResKind k, TGfxResHeap h)
{
    if ((unsigned) k >= TGFX_RK_COUNT || (unsigned) h >= TGFX_HEAP_COUNT) return 0;
    return s_kind[k].bytes[TGFX_RC_PINNED][h] + s_kind[k].bytes[TGFX_RC_EVICTABLE][h];
}

static TGfxResKind s_sort_kind;
static int cand_cmp(const void *a, const void *b)
{
    const ResRec *ra = &s_kind[s_sort_kind].rec[*(const int *) a];
    const ResRec *rb = &s_kind[s_sort_kind].rec[*(const int *) b];
    uint32_t ga = rec_age(ra), gb = rec_age(rb);
    if (ga != gb) return ga < gb ? 1 : -1;                        /* oldest first */
    return *(const int *) a - *(const int *) b;                   /* then by slot: a total order */
}

int tgfx_resid_lru(TGfxResKind k, TGfxResHeap h, uint32_t min_age, const int **out)
{
    ResKind *t;
    int i, n = 0;
    *out = s_cand;
    if ((unsigned) k >= TGFX_RK_COUNT || (unsigned) h >= TGFX_HEAP_COUNT) return 0;
    t = &s_kind[k];
    if (s_ncand_cap < t->cap) {
        int *c = (int *) realloc(s_cand, (size_t) t->cap * sizeof *c);
        if (!c) return 0;
        s_cand = c; s_ncand_cap = t->cap;
        *out = s_cand;
    }
    for (i = 0; i < t->cap; i++) {
        const ResRec *r = &t->rec[i];
        if (r->live && r->cls == TGFX_RC_EVICTABLE && r->bytes[h] && rec_age(r) >= min_age)
            s_cand[n++] = i;
    }
    s_sort_kind = k;
    if (n > 1) qsort(s_cand, (size_t) n, sizeof *s_cand, cand_cmp);
    return n;
}

int tgfx_resid_trim(TGfxResKind k, TGfxResHeap h, uint32_t target, uint32_t min_age, int max_n,
                    void (*evict)(int slot))
{
    const int *c;
    int n, i, done = 0;
    if (tgfx_resid_total(k, h) <= target || max_n <= 0) return 0;
    n = tgfx_resid_lru(k, h, min_age, &c);
    for (i = 0; i < n && done < max_n && tgfx_resid_total(k, h) > target; i++) {
        evict(c[i]);
        done++;
    }
    return done;
}

void tgfx_resid_note_evict(TGfxResKind k)
{
    if ((unsigned) k < TGFX_RK_COUNT) s_kind[k].evicted++;
}

void tgfx_resid_level(void)
{
    int k, h;
    s_levels++;
    for (k = 0; k < TGFX_RK_COUNT; k++)
        for (h = 0; h < TGFX_HEAP_COUNT; h++) s_kind[k].peak[h] = tgfx_resid_total((TGfxResKind) k, h);
}

void tgfx_resid_stats(TGfxResStats *s)
{
    int k, c, h;
    memset(s, 0, sizeof *s);
    for (k = 0; k < TGFX_RK_COUNT; k++) {
        s->live[k] = s_kind[k].live;
        s->evicted[k] = s_kind[k].evicted;
        for (c = 0; c < TGFX_RC_COUNT; c++)
            for (h = 0; h < TGFX_HEAP_COUNT; h++) s->bytes[k][c][h] = s_kind[k].bytes[c][h];
        for (h = 0; h < TGFX_HEAP_COUNT; h++) s->peak[k][h] = s_kind[k].peak[h];
        s->table_bytes += (uint32_t) s_kind[k].cap * (uint32_t) sizeof(ResRec);
    }
    s->table_bytes += (uint32_t) s_ncand_cap * (uint32_t) sizeof(int);
    s->levels = s_levels;
}

void tgfx_resid_reset(void)
{
    int k;
    for (k = 0; k < TGFX_RK_COUNT; k++) {
        free(s_kind[k].rec);
        memset(&s_kind[k], 0, sizeof s_kind[k]);
    }
    free(s_cand); s_cand = NULL; s_ncand_cap = 0;
}
