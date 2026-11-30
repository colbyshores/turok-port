/*
 * tgfx_meshbake.h — Phase 5b mesh-bake runtime lookup.
 *
 * `tools/bake_3ds.py --emit-mesh PREFIX` writes `PREFIX.idx` (one tab-separated row per
 * section: key, nv, ni, off, vlen, ilen) and `PREFIX.bin` (the UNLIT `TGfxVtxN64` array
 * followed by the `u16` index triples, concatenated).
 *
 * The key is an INPUT identity — FNV-1a 64 over nVerts/nFacets + the RAW cart vertex block
 * (byte-plane interleaved and big-endian, exactly as `CUnindexedSet__GetBasePtr` exposes it)
 * + the decoded facet words in host order (the runtime has already ORDERBYTES'd them in place
 * by the time the build pass runs). It is NOT the runtime content hash, which is computed over
 * the transposed, byte-swapped vertices AFTER the transpose this lookup exists to skip
 * (docs/gbi-free/findings/phase5b-the-bake-key-cannot-be-the-content-hash-and-the-mesh-blob-
 * bakes-runtime-light.md).
 *
 * The payload is deliberately UNLIT: the light bake (`geometry.c`, PRELIT sections) still runs
 * per instance/level at load time, so the 90/180/270 version rotation, the level light and the
 * live `purdycolors` cheat all keep working
 * (docs/gbi-free/findings/phase5b-the-mesh-blob-keeps-shade-at-load-time.md). A hit therefore
 * skips the byte-plane transpose, the six-s16 swap and the slot-map index build, not the shade.
 *
 * Everything fails soft: no bake file, a short read, a size mismatch or no memory leave the
 * lookup inactive and the C path untouched.
 */
#ifndef TGFX_MESHBAKE_H
#define TGFX_MESHBAKE_H

/* Open `prefix`.idx / `prefix.bin`. `prefix == NULL` resolves $TUROK_BAKE_MESHPFX, else the
 * platform default (3DS: sdmc:/3ds/turok/meshbake ; host: ./meshbake). Idempotent: a second
 * call returns the state of the first attempt. Returns 1 if a bake is loaded. */
int tgfx_bake_meshes_open(const char *prefix);

/* 1 if a bake is loaded (open() succeeded), else 0. */
int tgfx_bake_meshes_active(void);

/* The bake key for one section. `facets_host` is the WORD array after the in-place ORDERBYTES
 * swap (host byte order), `vert_raw` the untouched cart vertex block, `nv * 16` bytes. */
unsigned long long tgfx_bake_meshes_key(int nv, int nf,
                                        const void *vert_raw, const void *facets_host);

/* Look `key` up. On a hit copies the vertex payload into `vtx` (must be exactly nv*16 bytes),
 * the index payload into `idx`, and sets *pnv / *pni. Returns 1 on a hit, 0 on a miss /
 * size mismatch / read failure (the caller then builds the mesh from the decoded stream). */
int tgfx_bake_meshes_read(unsigned long long key, void *vtx, int vtx_cap,
                          void *idx, int idx_cap, int *pnv, int *pni);

/* Equality instrument (`TUROK_BAKE_MESH_DUMP=<dir>`): write `<dir>/<key>.mesh` = the vertex
 * array followed by the index array, exactly the bake payload layout. Inert unless the
 * variable is set. Call with the FINAL (post-light-bake) vertices so the checker's masked
 * compare — cn[0..2] are overwritten by the load-time light bake — is the only tolerance. */
void tgfx_bake_meshes_dump(unsigned long long key, const void *vtx, int nv,
                           const void *idx, int ni);

/* Release the index table and the payload file. Safe to call when not open. */
void tgfx_bake_meshes_close(void);

#endif /* TGFX_MESHBAKE_H */
