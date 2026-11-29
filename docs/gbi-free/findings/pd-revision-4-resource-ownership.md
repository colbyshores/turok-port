---
title: "Retained GPU resources need an owner, and the refcount must be per OWNER, not per create call"
type: finding
status: active
created: 2026-08-05
updated: 2026-08-05
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, native-renderer, lifetime, cart-cache, eviction, leak, 3ds]
---

# Retained GPU resources need an owner, and the refcount must be per OWNER, not per create call

## Finding

Removing the GBI interpreter puts the **lifetime** of the GPU objects on us. Fast3D never owned
anything — `gfx_texture_cache_*`/`gfx_sp_tri1` were keyed off the display list, and the game's
cart cache could drop and re-decompress a block at a new address with no consequence. A native
renderer builds **retained** VBO/IBO/texture objects out of that block's bytes, and the block is
guaranteed to go away (`cart.c CCartCache__Alloc → DiscardCacheEntry → DeleteCacheEntry`; the
geometry/texture decompress is a *cache* callback, not a one-time load). So:

1. **Every native object built from a cart block needs an owner and a release at the moment that
   block leaves the cache.** Without it the tables grow for the session — and on 3DS the objects
   are `linearAlloc` (FCRAM), so the same leak is fatal, not merely wasteful.
2. **Free at end of frame, never mid-frame** (PD: `../perfect_dark/port/fast3d/gfx_pc.cpp:8324`
   "free at frame reset (NEVER pdgfxMeshFree mid-frame)"). Turok stages the frame's native draws
   in the build phase and replays them inside the interpreter walk; a mesh freed while the frame's
   staged list still references it is a use-after-free. On 3DS the replay happens twice (stereo).
3. **★ The reference count must be per OWNER, not per create call** — this is the transferable trap.
   A texture is re-*selected* every time the loader's bitmap/palette state changes, so
   `CTextureLoader__LoadTexture` calls `tgfx_tex_create` for the same content many times per frame:
   **measured 24 create-calls/frame at warp 0**, all dedup hits. Counting those inflated the
   refcount (so nothing could ever reach zero) and the ledger (20160 entries and climbing at
   frame 800). Re-adoption must be idempotent per `(owner, handle)`: the first acquisition makes a
   reference, later ones do not.
4. **Content-hash dedup means sharing is normal**, so release has to be refcounted: one block going
   away must not destroy an object another live block still holds.

## Evidence

- `port/include/turok_gfx.h` — the owner API (`tgfx_owner_begin/end/adopt/release`,
  `tgfx_resource_stats`), with the PD citations inline.
- `port/src/tgfx_common.c` — ledger `(owner, kind, handle)`, `tgfx_owner_adopt` idempotency,
  `tgfx_owner_release` → pending queue, `tgfx_owner_flush` called from `tgfx_native_end_frame`
  (after `gfx_end_frame`, i.e. after every stereo eye replayed), plus a periodic
  `[reslog] ledger=… live meshes=… textures=…` line so "is it bounded?" is a measurement.
- `port/src/tgfx_gl.c` / `port/src/tgfx_c3d.c` — `refs` on each table entry, refcounted
  `*_release`, and **freed-slot reuse** in `*_create` (debug-knob style table growth is a second,
  quieter leak: the old code only ever appended).
- `src/PR/tengine/geometry.c` (mesh owner = the geometry `CCacheEntry *`),
  `src/PR/tengine/textload.c` (texture owner = `pThis->m_pceTextureSet`),
  `src/PR/tengine/cart.c` `CCartCache__DeleteCacheEntry` **and** `CCartCache__Empty`.
- **Measurement (PC EGL, warp 0, `TUROK_NATIVE=s1,s2 TUROK_NATIVE_RESLOG=1`, 800 frames):**
  - before the per-owner rule: `f=121 ledger=5694 … f=721 ledger=20094 live meshes=205 textures=96`
    — ledger grows ~24/frame forever while nothing is ever freeable;
  - after: `f=121 … f=721 ledger=303 live meshes=205 textures=96` — flat, and
    303 = 205 + 96 + 2 handles genuinely shared by two entries.
- **Self-test** `TUROK_NATIVE_OWNERTEST=1` (`tgfx_owner_selftest`, called from `turokGfxInit` once a
  backend context exists): 5 checks, **0 failures, PASS** — (a) two owners of one hash = 1 live
  object; (b) releasing one of two keeps it, releasing the last destroys it; (c) three re-adopts by
  one owner = 1 reference and the release reclaims it.
- **Absence is not zero:** a 900-frame quicksave/quickload run (`TUROK_QUICKSAVE_FRAME=200
  TUROK_QUICKLOAD_FRAME=400`) logged **zero** `tgfx_owner_release` calls — the PC build's 32MB cart
  pool never evicts during a level reload, so this run proves the *no-crash/parity* half only. The
  release→free leg is proven by the self-test, not by a live eviction.

## Applies to

- Turok seams S1/S2 (mesh + texture creation) and every later seam that retains an object
  (S6 sky presets, S8/S9 dynamic ring, S10 font atlases, S12 RTs).
- Any N64→native port that streams assets through a cache with address relocation (PD had the
  mirror-image bug: `pdgfxMaterialFree` existed with **zero call sites** while a recompile leaked
  its whole material set on the MAIN heap — `../perfect_dark/port/include/pdgfx.h:487-493`).
- Phase 5b (offline bake) inherits the same rule when the runtime path becomes "lookup + copy".

## Implications

- Design the ownership hook in **at seam 1**, not at cleanup time: retro-fitting owners onto
  already-shipped create sites is easy, but the *per-owner* refcount rule is not discoverable
  without measuring, and a per-create refcount silently converts a leak fix into an immortality bug
  (objects never freed, ledger unbounded) that looks exactly like "the fix did nothing".
- Keep a `tgfx_resource_stats` + periodic `[reslog]` line in the tree. "Live meshes=205 textures=96"
  flat across 800 frames is the cheap falsifiable form of "no leak"; without it, an interpreter
  removal can ship with a monotonic table growth nobody sees until a 3DS linearAlloc OOM hours in.
- **Never** free a retained object between "the game staged this frame's draws" and "the last eye
  replayed them" — the owner queue is drained from `tgfx_native_end_frame` for exactly that reason.
