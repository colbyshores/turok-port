/* tgfx_matreg.h - the word hash behind the native plan pool's key lookup (tgfx_c3d.c c3d_plan_intern).
 *
 * ARM11 (AGENTS.md section 9c): R1/R11 - one 32-bit multiply per 32-bit word, no 64-bit multiply, no byte
 * loop, no divide. The hash is only a PREFILTER: callers must still memcmp-confirm, so a collision costs a
 * wasted compare, never a wrong share. Kept in its own header so a host test (tools/test_matreg.c) compiles
 * the exact same code as tgfx_c3d.c (which is 3DS-only). Regions hashed must be 4-byte aligned and a
 * multiple of 4 bytes (checked with _Static_assert at the call site).
 */
#ifndef TGFX_MATREG_H
#define TGFX_MATREG_H
#include <stdint.h>

#define MATREG_SEED 0x811C9DC5u

static inline uint32_t matreg_hash_words(uint32_t h, const void *p, unsigned nbytes)
{
    const uint32_t *w = (const uint32_t *) p;
    unsigned n = nbytes >> 2;
    while (n--) { h = (h ^ *w++) * 0x9E3779B1u; h ^= h >> 15; }
    return h;
}

/* fold in the one non-struct input and avalanche (low bits index the table, high 16 are the tag) */
static inline uint32_t matreg_finish(uint32_t h, uint32_t extra)
{
    h = (h ^ extra) * 0x9E3779B1u;
    h ^= h >> 16;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    return h;
}
#endif
