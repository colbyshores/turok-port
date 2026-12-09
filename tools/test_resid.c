/* test_resid.c -- host test of the residency owner (port/src/tgfx_resid.c); run by tools/test_resid.sh.
 *
 * The C3D backend's texture and retained-span policy runs only on the 3DS, so this drives the module the
 * way tgfx_c3d.c does: slots tracked at create, bytes set at upload and cleared at eviction, uses stamped
 * per frame, a budget trim at every frame boundary, and the level reset releasing every slot the level
 * created. It checks the accounting against an independent model and the eviction rules:
 *   1. totals per kind, class and heap equal the sum of the live slots, after every operation;
 *   2. a trim never evicts a pinned slot or one used within min_age frames, evicts oldest first, and
 *      stops once the budget holds;
 *   3. a multi-level session under a budget smaller than one level's set stays within the budget plus
 *      what min_age protects, and the totals return to the pinned baseline at every level boundary
 *      (no growth with levels visited);
 *   4. per-level peaks restart at tgfx_resid_level().
 * Exit 0 = pass. */
#include "tgfx_resid.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NSLOT 4096
static struct { int live, cls; uint32_t b[TGFX_HEAP_COUNT], last; } m[TGFX_RK_COUNT][NSLOT];
static uint32_t s_now;
static int fails;

#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "test_resid: FAIL %s:%d: ", __func__, __LINE__); \
                                       fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

static void model_check(const char *where)
{
    TGfxResStats rs;
    int k, i, h, c;
    tgfx_resid_stats(&rs);
    for (k = 0; k < TGFX_RK_COUNT; k++) {
        uint32_t want[TGFX_RC_COUNT][TGFX_HEAP_COUNT] = { { 0 } };
        int live = 0;
        for (i = 0; i < NSLOT; i++) if (m[k][i].live) {
            live++;
            for (h = 0; h < TGFX_HEAP_COUNT; h++) want[m[k][i].cls][h] += m[k][i].b[h];
            CHECK(tgfx_resid_class(k, i) == (TGfxResClass) m[k][i].cls, "%s: kind %d slot %d class", where, k, i);
        }
        CHECK(rs.live[k] == live, "%s: kind %d live %d want %d", where, k, rs.live[k], live);
        for (c = 0; c < TGFX_RC_COUNT; c++)
            for (h = 0; h < TGFX_HEAP_COUNT; h++)
                CHECK(rs.bytes[k][c][h] == want[c][h], "%s: kind %d class %d heap %d bytes %u want %u",
                      where, k, c, h, rs.bytes[k][c][h], want[c][h]);
    }
}

static void track(TGfxResKind k, int i, TGfxResClass c)
{
    CHECK(tgfx_resid_reserve(k, i + 1), "reserve");
    tgfx_resid_track(k, i, c);
    memset(&m[k][i], 0, sizeof m[k][i]);
    m[k][i].live = 1; m[k][i].cls = c; m[k][i].last = s_now;
}
static void untrack(TGfxResKind k, int i) { tgfx_resid_untrack(k, i); memset(&m[k][i], 0, sizeof m[k][i]); }
static void set_bytes(TGfxResKind k, int i, TGfxResHeap h, uint32_t b) { tgfx_resid_set_bytes(k, i, h, b); m[k][i].b[h] = b; }
static void use(TGfxResKind k, int i, uint32_t f) { tgfx_resid_use(k, i, f); m[k][i].last = f; }
static void set_now(uint32_t f) { s_now = f; tgfx_resid_set_now(f); }
static uint32_t age(int k, int i) { int32_t a = (int32_t) (s_now - m[k][i].last); return a > 0 ? (uint32_t) a : 0u; }

static int s_evicted[NSLOT], s_nev;
static uint32_t s_min_age;
static void evict_tex(int slot)
{
    CHECK(m[TGFX_RK_TEX][slot].live, "evicted a dead slot %d", slot);
    CHECK(m[TGFX_RK_TEX][slot].cls == TGFX_RC_EVICTABLE, "evicted pinned slot %d", slot);
    CHECK(age(TGFX_RK_TEX, slot) >= s_min_age, "evicted slot %d at age %u < %u", slot, age(TGFX_RK_TEX, slot),
          s_min_age);
    CHECK(m[TGFX_RK_TEX][slot].b[TGFX_HEAP_GPU] > 0, "evicted non-resident slot %d", slot);
    if (s_nev > 0) {
        const int p = s_evicted[s_nev - 1];
        CHECK(age(TGFX_RK_TEX, p) >= age(TGFX_RK_TEX, slot), "eviction order: %d (age %u) before %d (age %u)",
              p, age(TGFX_RK_TEX, p), slot, age(TGFX_RK_TEX, slot));
    }
    s_evicted[s_nev++] = slot;
    set_bytes(TGFX_RK_TEX, slot, TGFX_HEAP_GPU, 0);
    tgfx_resid_note_evict(TGFX_RK_TEX);
}

static void test_rules(void)
{
    int i, n;
    tgfx_resid_reset(); memset(m, 0, sizeof m); set_now(10);
    for (i = 0; i < 16; i++) {
        track(TGFX_RK_TEX, i, (i % 4 == 0) ? TGFX_RC_PINNED : TGFX_RC_EVICTABLE);
        set_bytes(TGFX_RK_TEX, i, TGFX_HEAP_GPU, 1000);
        use(TGFX_RK_TEX, i, (uint32_t) i);          /* slot 0 oldest */
    }
    model_check("rules/setup");
    set_now(20);
    s_nev = 0; s_min_age = 8;
    /* ages are 20 - i: eligible are evictable slots with age >= 8, i.e. i <= 12 */
    n = tgfx_resid_trim(TGFX_RK_TEX, TGFX_HEAP_GPU, 0u, s_min_age, 1000, evict_tex);
    CHECK(n == 9, "trim to 0 evicted %d, want 9 (evictable slots 1..12)", n);
    CHECK(tgfx_resid_total(TGFX_RK_TEX, TGFX_HEAP_GPU) == 7000u, "total after trim %u",
          tgfx_resid_total(TGFX_RK_TEX, TGFX_HEAP_GPU));
    model_check("rules/trim0");
    /* budget stop: refill, then a budget that needs exactly two evictions */
    for (i = 0; i < 16; i++) if (!m[TGFX_RK_TEX][i].b[TGFX_HEAP_GPU]) set_bytes(TGFX_RK_TEX, i, TGFX_HEAP_GPU, 1000);
    s_nev = 0;
    n = tgfx_resid_trim(TGFX_RK_TEX, TGFX_HEAP_GPU, 14000u, s_min_age, 1000, evict_tex);
    CHECK(n == 2 && s_evicted[0] == 1 && s_evicted[1] == 2, "budget trim evicted %d (%d,%d), want slots 1,2",
          n, s_evicted[0], s_evicted[1]);
    /* max_n bound */
    s_nev = 0;
    n = tgfx_resid_trim(TGFX_RK_TEX, TGFX_HEAP_GPU, 0u, s_min_age, 3, evict_tex);
    CHECK(n == 3, "max_n trim evicted %d, want 3", n);
    /* re-pinning moves the bytes to the pinned class and out of the candidates */
    tgfx_resid_set_class(TGFX_RK_TEX, 13, TGFX_RC_PINNED); m[TGFX_RK_TEX][13].cls = TGFX_RC_PINNED;
    model_check("rules/repin");
    {   const int *c; int k;
        n = tgfx_resid_lru(TGFX_RK_TEX, TGFX_HEAP_GPU, 0u, &c);
        for (k = 0; k < n; k++) CHECK(c[k] != 13 && c[k] % 4 != 0, "lru lists pinned slot %d", c[k]); }
    /* a future stamp (build-phase use for the next replay) has age 0 */
    use(TGFX_RK_TEX, 15, 21u);
    CHECK(tgfx_resid_age(TGFX_RK_TEX, 15) == 0, "future stamp age %u", tgfx_resid_age(TGFX_RK_TEX, 15));
    for (i = 0; i < 16; i++) untrack(TGFX_RK_TEX, i);
    model_check("rules/untrack");
    CHECK(tgfx_resid_total(TGFX_RK_TEX, TGFX_HEAP_GPU) == 0, "total after untrack");
}

/* A session: HUD textures pinned for its whole length; each level creates its own textures, meshes and
 * spans (an LCG picks sizes), draws a random subset every frame, and the level reset releases all of it. */
static uint32_t lcg = 12345u;
static uint32_t rnd(uint32_t n) { lcg = lcg * 1664525u + 1013904223u; return (lcg >> 8) % n; }

static void test_session(void)
{
    const uint32_t budget = 3u << 20, min_age = 120u;
    const int nhud = 40, levels = 12, frames = 900;
    uint32_t f = 100, base_tex, base_mesh, level_max = 0;
    int lv, i;
    TGfxResStats rs;
    tgfx_resid_reset(); memset(m, 0, sizeof m); set_now(f);
    for (i = 0; i < nhud; i++) { track(TGFX_RK_TEX, i, TGFX_RC_PINNED); set_bytes(TGFX_RK_TEX, i, TGFX_HEAP_GPU, 4096); }
    base_tex = tgfx_resid_total(TGFX_RK_TEX, TGFX_HEAP_GPU);
    base_mesh = tgfx_resid_total(TGFX_RK_MESH, TGFX_HEAP_GPU);
    for (lv = 0; lv < levels; lv++) {
        const int ntex = 250 + (int) rnd(250), nmesh = 300 + (int) rnd(300);
        int fr;
        for (i = 0; i < ntex; i++)   /* the image is uploaded at the first draw */
            track(TGFX_RK_TEX, nhud + i, TGFX_RC_EVICTABLE);
        for (i = 0; i < nmesh; i++) {
            track(TGFX_RK_MESH, i, TGFX_RC_PINNED);
            set_bytes(TGFX_RK_MESH, i, TGFX_HEAP_GPU, 200 + rnd(2000));
        }
        for (fr = 0; fr < frames; fr++) {
            const int view = (int) rnd((uint32_t) ntex / 2);   /* the area in view drifts across the set */
            int ev, old_left = 0;
            set_now(++f);
            s_nev = 0; s_min_age = min_age;
            ev = tgfx_resid_trim(TGFX_RK_TEX, TGFX_HEAP_GPU, budget, min_age, 32, evict_tex);
            for (i = nhud; i < nhud + ntex; i++)
                if (m[TGFX_RK_TEX][i].b[TGFX_HEAP_GPU] && age(TGFX_RK_TEX, i) >= min_age) old_left++;
            /* the trim contract: within budget, or the per-frame cap was reached, or only young images are left */
            CHECK(tgfx_resid_total(TGFX_RK_TEX, TGFX_HEAP_GPU) <= budget || ev == 32 || old_left == 0,
                  "level %d frame %d: %u bytes over budget %u with %d idle images left after %d evictions",
                  lv, fr, tgfx_resid_total(TGFX_RK_TEX, TGFX_HEAP_GPU), budget, old_left, ev);
            for (i = 0; i < 60; i++) {
                const int s = nhud + (view + (int) rnd((uint32_t) ntex / 2)) % ntex;
                if (!m[TGFX_RK_TEX][s].b[TGFX_HEAP_GPU])   /* upload or rehydrate: 32x32 .. 64x64 RGBA8 */
                    set_bytes(TGFX_RK_TEX, s, TGFX_HEAP_GPU, 4096u << rnd(3));
                use(TGFX_RK_TEX, s, f);
            }
        }
        {   /* steady state: what is over the budget is what min_age protects */
            uint32_t young = 0;
            for (i = nhud; i < nhud + ntex; i++)
                if (age(TGFX_RK_TEX, i) < min_age) young += m[TGFX_RK_TEX][i].b[TGFX_HEAP_GPU];
            CHECK(tgfx_resid_total(TGFX_RK_TEX, TGFX_HEAP_GPU) <= budget + young + base_tex,
                  "level %d end: %u bytes, budget %u, young %u", lv,
                  tgfx_resid_total(TGFX_RK_TEX, TGFX_HEAP_GPU), budget, young);
        }
        model_check("session/level-end");
        tgfx_resid_stats(&rs);
        if (rs.peak[TGFX_RK_TEX][TGFX_HEAP_GPU] > level_max) level_max = rs.peak[TGFX_RK_TEX][TGFX_HEAP_GPU];
        /* the level reset: every slot the level created leaves */
        for (i = 0; i < ntex; i++) untrack(TGFX_RK_TEX, nhud + i);
        for (i = 0; i < nmesh; i++) untrack(TGFX_RK_MESH, i);
        tgfx_resid_level();
        CHECK(tgfx_resid_total(TGFX_RK_TEX, TGFX_HEAP_GPU) == base_tex, "level %d: textures %u after reset, want %u",
              lv, tgfx_resid_total(TGFX_RK_TEX, TGFX_HEAP_GPU), base_tex);
        CHECK(tgfx_resid_total(TGFX_RK_MESH, TGFX_HEAP_GPU) == base_mesh, "level %d: meshes after reset", lv);
        tgfx_resid_stats(&rs);
        CHECK(rs.peak[TGFX_RK_TEX][TGFX_HEAP_GPU] == base_tex, "level %d: peak not restarted (%u)", lv,
              rs.peak[TGFX_RK_TEX][TGFX_HEAP_GPU]);
        CHECK(rs.levels == (unsigned) lv + 1, "level count %u", rs.levels);
    }
    tgfx_resid_stats(&rs);
    printf("test_resid: session %d levels, texture budget %u KB, highest level peak %u KB, evictions %u, "
           "tables %u KB\n", levels, budget >> 10, level_max >> 10, rs.evicted[TGFX_RK_TEX], rs.table_bytes >> 10);
    CHECK(rs.evicted[TGFX_RK_TEX] > 0, "the session never reached its budget (the test proves nothing)");
}

int main(void)
{
    test_rules();
    test_session();
    if (fails) { printf("test_resid: FAIL (%d)\n", fails); return 1; }
    printf("test_resid: PASS\n");
    return 0;
}
