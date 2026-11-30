/*
 * tgfx_pica_tile.h — the PICA200 texture TILE LAYOUT, as one implementation with two users.
 *
 * ★ WHY THIS IS A HEADER AND NOT FOUR STATICS IN THE BACKEND (Phase 5b wiring step 5).
 * The pre-swizzled texture bake (`tools/bake_3ds.py --emit-swz`) ships a payload that the runtime
 * copies into `C3D_TexInit`'s allocation with a bare `memcpy` (port/src/tgfx_c3d.c:866-899): the
 * upload no longer runs the tile pass, so the payload's tile order IS the one the GPU reads. The
 * order in the tool is a Python port of the C below, and a wrong order round-trips through its own
 * inverse — every byte-count check and every "un-tile and compare" check still passes, because they
 * un-tile with the same wrong order. The only non-tautological host-side instrument is to run the
 * SHIPPED C and the Python against each other on the same image, which requires the C to be
 * compilable outside the 3DS backend (this file has no platform dependency — plain C99).
 * `tools/bake_tile_gate.sh` is that instrument; it compiles THIS header, not a copy of it, so the
 * bytes it blesses are the bytes the backend executes.
 *
 * The four properties below were each measured elsewhere in this project before being written here:
 *
 *  ★ PICA stores textures TILED: 8x8 texel tiles walked row-major over (pw/8, ph/8), and inside a
 *    tile the 64 texels sit in MORTON order (the 16 4x4 sub-blocks in a 2x2 arrangement, each 2x2
 *    within). The sampler does not rearrange; the uploader must. The order is identical for every
 *    format, which is what makes the 16-bit tier a pure per-texel repack with no re-swizzle
 *    (CLAUDE.md §"CIA MEMORY MODE", and `tile_tex16` in the bake tool relies on the same fact).
 *  ★ A GPU_RGBA8 texel is ABGR IN MEMORY, not RGBA. The source contract (textload.c) is R,G,B,A,
 *    so every texel is reordered on the way in.
 *  ★ C3D_TexInit needs POWER-OF-TWO dimensions, not merely multiples of 8 (PICA's size register is
 *    log2). Turok's world textures are POT; the HUD/2D set is not, so a size rounds UP with the
 *    edge row/column REPLICATED, not zero-filled, so a bilinear tap that reaches a pad texel filters
 *    the edge instead of bleeding to black. The excess is absorbed by a uv scale, never by
 *    resampling.
 *  ★ 16-bit (RGB565 / RGBA4) stores little-endian u16 words, R in the HIGH bits, and is produced by
 *    repacking the already-tiled RGBA8 word in place (`gfx_citro3d.cpp:1115-1121`) — same slot, so
 *    no plan is needed for it at runtime; `c3d_pack16`/`c3d_tile16` here exist so the bake's
 *    from-linear path can be compared against the same packing bits.
 */
#ifndef TGFX_PICA_TILE_H
#define TGFX_PICA_TILE_H

#include <stdint.h>

/* PICA's texture size register is log2, so powers of two only; floor of 8 (the smallest tile). */
static inline uint32_t c3d_next_pot(uint32_t v)
{
    if (v < 8) return 8;
    if (!(v & (v - 1))) return v;
    return 1u << (32 - __builtin_clz(v - 1));
}

/* The 4x4 sub-block permutation inside an 8x8 Morton tile. */
static const int c3d_tile_order[16] = { 0,1,4,5, 2,3,6,7, 8,9,12,13, 10,11,14,15 };

/* RGBA (R low byte) -> ABGR (A low byte), the byte order a GPU_RGBA8 texel has in memory.
 * Its own inverse, which is why the texel probe can use it to read back. */
static inline uint32_t c3d_rgba_to_abgr(uint32_t c) {
    return ((c & 0xFFu) << 24) | (((c >> 8) & 0xFFu) << 16) |
           (((c >> 16) & 0xFFu) << 8) | (c >> 24);
}

/* Linear RGBA8 (one u32 per texel, R in the low byte) -> PICA-tiled ABGR8 of size pw x ph.
 * Source reads are CLAMPED to [0,w) x [0,h), which IS the padding: the pad band repeats the last
 * real row/column, and no scratch buffer is needed (the destination is the GPU allocation itself). */
static inline void c3d_tile_rgba8(const uint32_t *src, uint32_t *dst,
                                  uint32_t w, uint32_t h, uint32_t pw, uint32_t ph)
{
    uint32_t offs = 0, x, y;
    for (y = 0; y < ph; y += 8)
        for (x = 0; x < pw; x += 8) {
            int i;
            for (i = 0; i < 64; i++) {
                int x2 = i & 7, y2 = i >> 3;
                uint32_t sx = x + (uint32_t) x2, sy = y + (uint32_t) y2;
                int pos = c3d_tile_order[(x2 & 3) + ((y2 & 3) << 2)]
                        + ((x2 >> 2) << 4) + ((y2 >> 2) << 5);
                if (sx >= w) sx = w - 1;
                if (sy >= h) sy = h - 1;
                dst[offs + pos] = c3d_rgba_to_abgr(src[sy * w + sx]);
            }
            offs += 64;
        }
}

/* The inverse, used by the backend's self-tests and the texel probe. A tile order
 * that cannot be undone is unverifiable, and a permutation that is not a bijection silently
 * drops/repeats texels (a checkerboard tint that reads as "the art is wrong", days later). */
static inline void c3d_untile_rgba8(const uint32_t *src, uint32_t *dst,
                                    uint32_t pw, uint32_t ph)
{
    uint32_t offs = 0, x, y;
    for (y = 0; y < ph; y += 8)
        for (x = 0; x < pw; x += 8) {
            int i;
            for (i = 0; i < 64; i++) {
                int x2 = i & 7, y2 = i >> 3;
                int pos = c3d_tile_order[(x2 & 3) + ((y2 & 3) << 2)]
                        + ((x2 >> 2) << 4) + ((y2 >> 2) << 5);
                dst[(y + (uint32_t) y2) * pw + x + (uint32_t) x2] = src[offs + pos];
            }
            offs += 64;
        }
}

/* RGB565 (opaque) / RGBA4, from an RGBA texel with R in the LOW byte — the packing bits
 * `gfx_citro3d.cpp:1115-1121` writes and `tools/bake_3ds.py`'s `_pack16` mirrors. */
static inline uint16_t c3d_pack16(uint32_t c, int opaque)
{
    uint32_t r = c & 0xFFu, g = (c >> 8) & 0xFFu, b = (c >> 16) & 0xFFu, a = (c >> 24) & 0xFFu;
    if (opaque) return (uint16_t) (((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    return (uint16_t) (((r >> 4) << 12) | ((g >> 4) << 8) | ((b >> 4) << 4) | (a >> 4));
}

/* Linear RGBA8 -> PICA-tiled 16-bit payload, the same plan as `c3d_tile_rgba8` with a per-texel
 * pack instead of a byte shuffle. The runtime does not need this (it repacks the tiled word in
 * place); it exists so the bake's from-linear emit can be checked against the shipped packing. */
static inline void c3d_tile16(const uint32_t *src, uint16_t *dst,
                              uint32_t w, uint32_t h, uint32_t pw, uint32_t ph, int opaque)
{
    uint32_t offs = 0, x, y;
    for (y = 0; y < ph; y += 8)
        for (x = 0; x < pw; x += 8) {
            int i;
            for (i = 0; i < 64; i++) {
                int x2 = i & 7, y2 = i >> 3;
                uint32_t sx = x + (uint32_t) x2, sy = y + (uint32_t) y2;
                int pos = c3d_tile_order[(x2 & 3) + ((y2 & 3) << 2)]
                        + ((x2 >> 2) << 4) + ((y2 >> 2) << 5);
                if (sx >= w) sx = w - 1;
                if (sy >= h) sy = h - 1;
                dst[offs + pos] = c3d_pack16(src[sy * w + sx], opaque);
            }
            offs += 64;
        }
}

#endif /* TGFX_PICA_TILE_H */
