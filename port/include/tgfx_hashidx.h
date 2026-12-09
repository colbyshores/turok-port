/* tgfx_hashidx.h — content-hash -> slot index for the backend texture registries.
 *
 * WHY (roadmap M2b-1, docs/TEXTURE_CACHE_WARMING_ROADMAP.md): tgfx_tex_lookup was a linear scan
 * over every registry slot, and it runs on every texture switch (each tgfx_tex_create, ~200 per
 * rendered frame on 3DS). Its cost is O(live textures) per switch. Measured on host (warp 0,
 * 3000-frame patrol): ~810 slot visits/frame with texwarm 0 but ~8,500 with the M2 warm, because
 * the textures that become visible while the player moves sit at registry slots BEHIND the ~1400
 * warmed ones. Any warm of ~1000 textures pays this every frame for the rest of the level.
 *
 * Chained buckets with a per-slot `next` link: insert when a slot becomes used with a nonzero
 * hash (the backend's create), remove when it stops being used (the backend's release), reset at
 * shutdown. A nonzero hash names at most ONE used slot (create always looks up first), so the
 * index answers exactly what the scan answered. Pure bookkeeping: no GPU state, no policy.
 * Static-inline so the C3D and GL backends each own an instance without a new TU.
 */
#ifndef TGFX_HASHIDX_H
#define TGFX_HASHIDX_H

#include <stdint.h>
#include <stdlib.h>

#define TGFX_HIDX_BUCKETS 2048   /* power of two; ~1-2.5K live textures per level -> load ~1 */

typedef struct {
    int      head[TGFX_HIDX_BUCKETS];   /* 1-based slot, 0 = empty bucket */
    int     *next;                      /* per slot: 1-based next slot in its chain */
    uint64_t *key;                      /* per slot: the hash it was inserted under */
    unsigned char *in;                  /* per slot: currently linked */
    int      cap;
} TGfxHashIdx;

static inline unsigned tgfx_hidx_bucket(uint64_t k)
{
    return (unsigned) ((k ^ (k >> 29) ^ (k >> 47)) & (TGFX_HIDX_BUCKETS - 1));
}

static inline int tgfx_hidx_grow(TGfxHashIdx *x, int slot)
{
    int nc, *nn; uint64_t *nk; unsigned char *ni;
    if (slot < x->cap) return 1;
    nc = x->cap ? x->cap : 128;
    while (nc <= slot) nc *= 2;
    nn = (int *) realloc(x->next, (size_t) nc * sizeof *nn);
    if (!nn) return 0;
    x->next = nn;
    nk = (uint64_t *) realloc(x->key, (size_t) nc * sizeof *nk);
    if (!nk) return 0;
    x->key = nk;
    ni = (unsigned char *) realloc(x->in, (size_t) nc);
    if (!ni) return 0;
    x->in = ni;
    for (int i = x->cap; i < nc; i++) { x->next[i] = 0; x->key[i] = 0; x->in[i] = 0; }
    x->cap = nc;
    return 1;
}

static inline void tgfx_hidx_remove(TGfxHashIdx *x, int slot)
{
    int *pp;
    if (slot < 0 || slot >= x->cap || !x->in[slot]) return;
    pp = &x->head[tgfx_hidx_bucket(x->key[slot])];
    while (*pp) {
        if (*pp - 1 == slot) { *pp = x->next[slot]; break; }
        pp = &x->next[*pp - 1];
    }
    x->next[slot] = 0; x->in[slot] = 0; x->key[slot] = 0;
}

/* Returns 0 only on allocation failure; the backend then keeps working through its fallback
 * scan (tgfx_tex_lookup's verification path), so an OOM here cannot break a lookup. */
static inline int tgfx_hidx_insert(TGfxHashIdx *x, int slot, uint64_t k)
{
    unsigned b;
    if (k == 0 || slot < 0) return 1;
    if (!tgfx_hidx_grow(x, slot)) return 0;
    tgfx_hidx_remove(x, slot);
    b = tgfx_hidx_bucket(k);
    x->key[slot] = k; x->in[slot] = 1;
    x->next[slot] = x->head[b];
    x->head[b] = slot + 1;
    return 1;
}

/* First linked slot carrying `k`, or -1. `*steps` counts chain links visited (the instrument). */
static inline int tgfx_hidx_find(const TGfxHashIdx *x, uint64_t k, unsigned *steps)
{
    int s = x->head[tgfx_hidx_bucket(k)];
    while (s) {
        (*steps)++;
        if (x->key[s - 1] == k) return s - 1;
        s = x->next[s - 1];
    }
    return -1;
}

static inline void tgfx_hidx_reset(TGfxHashIdx *x)
{
    for (int i = 0; i < TGFX_HIDX_BUCKETS; i++) x->head[i] = 0;
    for (int i = 0; i < x->cap; i++) { x->next[i] = 0; x->key[i] = 0; x->in[i] = 0; }
}

#endif /* TGFX_HASHIDX_H */
