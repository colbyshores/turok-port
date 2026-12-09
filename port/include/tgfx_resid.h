/* tgfx_resid.h -- the residency owner for native renderer resources (docs/RENDER_FEATURES_ROADMAP.md
 * section 4.2, step T1).
 *
 * One record per backend slot and kind: whether the resource may be dropped (class), what it costs in each
 * heap, and the frame it was last used. The backends own the objects (GL names, C3D_Tex images, linear
 * allocations); this module owns the accounting and the eviction order:
 *   - a create tracks the slot, an upload or eviction sets its bytes, a release untracks it;
 *   - a use stamps the frame;
 *   - tgfx_resid_trim() evicts the least recently used evictable slots of a kind until its bytes in a
 *     heap are within a budget, through the backend's evict callback.
 * Lifetime is the owner ledger's job (tgfx_owner_*): a level reset releases the previous scene's
 * resources (tgfx_owner_release_span), which untracks them here, and marks a level boundary
 * (tgfx_resid_level) so the per-level peaks can be read back.
 * Slots are 0-based (handle - 1). Bookkeeping only: no GPU calls, no allocation outside the tables. */
#ifndef TGFX_RESID_H
#define TGFX_RESID_H

#include <stdint.h>

typedef enum {
    TGFX_RK_TEX = 0,   /* texture image */
    TGFX_RK_MESH,      /* static mesh source: vertices + indices (the only copy; lives as long as its owners) */
    TGFX_RK_SPAN,      /* retained de-indexed expansion of a mesh (3DS; slot = mesh slot) */
    TGFX_RK_COUNT
} TGfxResKind;

typedef enum { TGFX_RC_PINNED = 0, TGFX_RC_EVICTABLE = 1, TGFX_RC_COUNT } TGfxResClass;
typedef enum { TGFX_HEAP_MAIN = 0, TGFX_HEAP_GPU = 1, TGFX_HEAP_COUNT } TGfxResHeap;   /* GPU = linear on 3DS */

typedef struct {
    int      live[TGFX_RK_COUNT];
    uint32_t bytes[TGFX_RK_COUNT][TGFX_RC_COUNT][TGFX_HEAP_COUNT];
    uint32_t peak[TGFX_RK_COUNT][TGFX_HEAP_COUNT];   /* highest total since the last level boundary */
    unsigned evicted[TGFX_RK_COUNT];
    unsigned levels;                                 /* level boundaries seen */
    uint32_t table_bytes;                            /* this module's own tables (main heap) */
} TGfxResStats;

/* Make room for slots [0, nslots) of kind `k`. 0 = out of memory: the backend refuses the create. */
int      tgfx_resid_reserve(TGfxResKind k, int nslots);
void     tgfx_resid_track(TGfxResKind k, int slot, TGfxResClass c);     /* bytes 0, used now */
void     tgfx_resid_untrack(TGfxResKind k, int slot);                   /* its bytes leave the totals */
int      tgfx_resid_tracked(TGfxResKind k, int slot);
void     tgfx_resid_set_class(TGfxResKind k, int slot, TGfxResClass c);
TGfxResClass tgfx_resid_class(TGfxResKind k, int slot);
void     tgfx_resid_set_bytes(TGfxResKind k, int slot, TGfxResHeap h, uint32_t bytes);
uint32_t tgfx_resid_bytes(TGfxResKind k, int slot, TGfxResHeap h);
void     tgfx_resid_use(TGfxResKind k, int slot, uint32_t frame);
uint32_t tgfx_resid_last_use(TGfxResKind k, int slot);

/* The frame ages are measured against; the backend advances it at its frame boundary. */
void     tgfx_resid_set_now(uint32_t frame);
uint32_t tgfx_resid_age(TGfxResKind k, int slot);   /* frames since the last use; 0 for a future stamp */
uint32_t tgfx_resid_total(TGfxResKind k, TGfxResHeap h);   /* both classes */
int      tgfx_resid_live(TGfxResKind k);

/* Evictable slots of kind `k` resident in heap `h` (bytes > 0) unused for at least `min_age` frames,
 * oldest first. The array is the module's and stays valid until the next call. */
int      tgfx_resid_lru(TGfxResKind k, TGfxResHeap h, uint32_t min_age, const int **out);
/* Evict LRU candidates (tgfx_resid_lru order) until the kind's bytes in `h` are <= target, at most
 * `max_n` of them. `evict` must free the slot's image, set its bytes in `h` to 0 (or untrack it) and
 * count the eviction (tgfx_resid_note_evict) if the kind reports one. Returns the count. */
int      tgfx_resid_trim(TGfxResKind k, TGfxResHeap h, uint32_t target, uint32_t min_age, int max_n,
                         void (*evict)(int slot));
void     tgfx_resid_note_evict(TGfxResKind k);   /* counted in TGfxResStats.evicted */

void     tgfx_resid_level(void);   /* a level boundary: the per-level peaks restart */
void     tgfx_resid_stats(TGfxResStats *s);
void     tgfx_resid_reset(void);   /* drop every table (backend shutdown) */

#endif
