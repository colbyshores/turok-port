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

/* ---------- the PRE-SWIZZLED payload (Phase 5b wiring step 2) ----------
 *
 * `tools/bake_3ds.py --emit-swz PREFIX` writes `PREFIX.tswz.idx` + `PREFIX.tswz.bin`: the SAME
 * keys as the linear bake, but the texels are already PICA-tiled (real texels placed in
 * `c3d_tile_rgba8`'s 8x8/Morton order, ABGR in memory, POT-padded by edge CLAMP) in exactly the
 * layout `C3D_TexInit` allocates. A hit is therefore `C3D_TexInit(fmt)` + one `memcpy` — no
 * per-texel tile, no ABGR shuffle, and on the 16-bit tier no RGBA8->RGB565/RGBA4 repack either.
 *
 * ★ The row carries `pw ph fmt`, not just `off len`. `pw`/`ph` are the PADDED dimensions the
 *   consumer must give `C3D_TexInit`, and `fmt` is the PAYLOAD's format — a property of how the
 *   bake was made (`--swz16`), NOT of the key (the key hashes the cart's format word). A reader
 *   inferring the tier from the payload length could `memcpy` 2-byte texels into a 4-byte
 *   allocation, and the resulting garbage would read as a decode bug.
 *
 * ★ This is a SEPARATE table and file from the linear bake (both may be open at once): the linear
 *   payload is what `turokNativeDecodeTexture` compares against and hashes, the swizzled one is
 *   what a GPU upload consumes. They are the same image in different layouts, never alternatives
 *   for the same call site.
 *
 * Views differ from the linear half with `tgfx_bake_textures_close()`: this table is opened and
 * dropped by the 3DS backend's own upload path, so it has its own close.
 */
#define TGFX_SWZ_RGBA8   1   /* 4 bytes/texel  -> GPU_RGBA8  */
#define TGFX_SWZ_RGB565  2   /* 2 bytes/texel  -> GPU_RGB565 */
#define TGFX_SWZ_RGBA4   3   /* 2 bytes/texel  -> GPU_RGBA4  */

/* Open `prefix`.tswz.idx / `prefix.tswz.bin`. `prefix == NULL` resolves $TUROK_BAKE_SWZPFX,
 * else the same default as the linear half. Idempotent. Returns 1 if a swizzled bake loaded. */
int tgfx_bake_textures_open_swz(const char *prefix);

/* 1 if a swizzled bake is loaded, else 0. */
int tgfx_bake_textures_swz_active(void);

/* Look `key` up in the swizzled table and copy its payload into `dst`. `cap` is the caller's
 * BYTE capacity (`pw * ph * bpp`) and must equal the row's length EXACTLY — a count-vs-bytes
 * mismatch is the defect that made the mesh bake silently fall back once, so it is refused here
 * rather than copied. On a hit returns the length and fills `*pw`, `*ph`, `*fmt` (TGFX_SWZ_*);
 * on a miss / tier mismatch / read failure returns -1 and writes nothing. */
int tgfx_bake_textures_read_swz(unsigned long long key, void *dst, int cap,
                                int *pw, int *ph, int *fmt);

/* Row metadata WITHOUT copying the payload: fills `*pw`/`*ph`/`*fmt`/`*len` and returns 1 on a
 * hit, 0 on a miss / no table. This exists because `read_swz`'s capacity contract is EXACT
 * (bytes == `pw*ph*bpp`), and the consumer cannot know the bake's tier or padding until it has
 * asked: the three values it must allocate for are precisely the three the row carries. Asking
 * first also means a consumer never calls `C3D_TexInit` on a guess and has to tear it down again. */
int tgfx_bake_textures_swz_info(unsigned long long key, int *pw, int *ph, int *fmt, int *len);

/* ★ Phase 5b wiring step 3 — the bridge from the DECODE site to the UPLOAD site.
 *
 * `tgfx_tex_create` is handed the CONTENT hash (FNV over the decoded RGBA8) and the bake index is
 * keyed by the INPUT identity (FNV over the raw cart bytes + format word — see
 * `tools/bake_3ds.py:91`), and the two are not derivable from each other (iter 329: the content
 * hash is computed on the far side of the decode the bake exists to skip). `CTextureLoader__Load`
 * therefore sets this to the key it already computed, immediately before `tgfx_tex_create`, and
 * the 3DS upload consumes-and-clears it. A backend with no pre-swizzled bake ignores it, and a
 * stale value cannot survive a create: the upload clears it, and the decode site clears it too
 * after the call. */
extern unsigned long long g_tgfx_pending_bake_key;

/* Release the swizzled table and payload file. Safe to call when not open. */
void tgfx_bake_textures_close_swz(void);

/* Release the index table and the payload file. Safe to call when not open. */
void tgfx_bake_textures_close(void);

#endif /* TGFX_TEXBAKE_H */
