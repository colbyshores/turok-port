/*
 * tgfx_texbake.h — Phase 5b texture-bake runtime lookup.
 *
 * `tools/bake_3ds.py --emit PREFIX` writes `PREFIX.idx` (one tab-separated row per
 * (bitmap, palette) pair) and `PREFIX.bin` (the decoded RGBA8 payloads, concatenated).
 * The key is an INPUT identity — FNV-1a 64 over the format word and the exact raw bytes
 * the decoder reads — NOT the runtime content hash, which is computed after the decode it
 * would have to skip (docs/gbi-free/findings/phase5b-the-bake-key-cannot-be-the-content-hash-
 * and-the-mesh-blob-bakes-runtime-light.md).
 *
 * The payload is the same bytes `turokNativeDecodeTexture` (src/PR/tengine/textload.c)
 * produces, so a hit is a seek+read instead of palette resolution + the per-texel decode
 * (and, on 3DS, the 16-bit repack + Morton swizzle). A miss falls back to the C decode, which
 * is the correct behaviour for the three stale-block decodes the equality gate found
 * (docs/gbi-free/findings/phase5b-the-texture-bake-matches-the-runtime-byte-for-byte-except-
 * three-stale-decodes.md).
 *
 * Everything here fails soft: no bake file, a short read, a size mismatch or no memory all
 * leave the lookup inactive and the decoder untouched.
 */
#ifndef TGFX_TEXBAKE_H
#define TGFX_TEXBAKE_H

/* Open `prefix`.idx / `prefix.bin`. `prefix == NULL` resolves $TUROK_BAKE_TEXTEX, else the
 * platform default (3DS: sdmc:/3ds/turok/texbake ; host: ./texbake). Idempotent: a second
 * call returns the state of the first attempt. Returns 1 if a bake is loaded. */
int tgfx_bake_textures_open(const char *prefix);

/* 1 if a bake is loaded (open() succeeded), else 0. */
int tgfx_bake_textures_active(void);

/* Look `key` up and copy its payload into `dst` (capacity `cap` bytes). Returns the payload
 * length on a hit, or -1 on a miss / size mismatch / read failure (the caller then decodes). */
int tgfx_bake_textures_read(unsigned long long key, void *dst, int cap);

/* Release the index table and the payload file. Safe to call when not open. */
void tgfx_bake_textures_close(void);

#endif /* TGFX_TEXBAKE_H */
