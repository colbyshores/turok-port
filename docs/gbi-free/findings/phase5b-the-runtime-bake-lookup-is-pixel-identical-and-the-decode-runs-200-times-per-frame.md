---
title: "Phase 5b: the runtime bake lookup ships — pixel-identical on 3 scenes, and it removes ~200 texture decodes per rendered frame (not 3 per level load)"
type: finding
status: active
created: 2026-12-05
updated: 2026-12-05
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, phase5b, bake, texture, runtime-lookup]
---
# Phase 5b: the bake lookup, wired

## Finding

The iter-331 note closed the *payload* question (the bake equals the runtime's own decode) and
named two remaining acceptance halves: the runtime lookup behind a flag, and the flash-size
decision. This turn implemented and gated the lookup:

- `port/src/tgfx_texbake.c` + `port/include/tgfx_texbake.h` read `<prefix>.idx` / `<prefix>.bin`
  (the `tools/bake_3ds.py --emit` pair) once, sort the rows and answer a hit with one
  `fseek`+`fread` of one texture. The payload file stays **on disk**: the whole set is 34.6 MiB of
  RGBA8, so loading it into RAM would be the wrong trade on a handheld.
- `src/PR/tengine/textload.c` `turokNativeDecodeTexture` computes the **input-identity** key
  through the same helper the dump instrument uses (`turokNativeTexKey`, extracted this turn so
  there is one key formula), tries the bake into the already-allocated `rgba[]`, and only runs the
  C decode switch on a miss.
- Lever: `turok.cfg bake_textures <0|1>` (default **0** — the 34.6 MiB population is still an open
  flash-size decision, so this stays a dev/host lever until that is made), with the port's
  env-over-config idiom `TUROK_BAKE_TEXTURES=1` and `TUROK_BAKE_TEXTEX=<prefix>` for a path. 3DS
  default prefix is `sdmc:/3ds/turok/texbake`; the flag is inert there because the bake is not
  shipped.

**The end-to-end gate is now stronger than the dump census, and it passes outright.** Same binary,
`TUROK_NATIVE=all`, same frame, `bake_textures 0` vs `1` (the only difference is where the texels
come from): **`mae 0.0000`, 0 differing pixels** on `w0`, `w2000` and `particles` (640x480, retail
ROM). That follows from the iter-331 result but proves more: a *miss* falls back to the C decode,
so the three stale-block keys cannot perturb the frame either. It also means every row of
`AB-REPORT.md` applies unchanged to the bake arm — the bake-on frame is byte-identical to the
bake-off native frame the report already measured.

**★ The measurement that changes what Phase 5b is for.** The code comment above the seam says the
decode "runs once per texture change, not per section per frame". Counted, it does not:

| scene | frames | bake hits + misses |
|---|---|---|
| w0 | 20 / 120 | **~4 000 / >32 000** (117 misses over the 120) |
| w6000 | 20 | ~1 000+ (0 misses) |

The engine's change gate (`loadBitmap || loadPalette`, `textload.c:594-603`) is a last-used cache
of **one** (`rp_current_textureset`/`currentBitmap`/tile flags), so a world pass that alternates
between sections' textures re-decodes on nearly every section draw: **~200 decodes per rendered
frame at warp 0, ~50 at warp 6000**. Each decode is a palette resolve plus `n*4` per-texel work
(and on 3DS, afterwards, an RGBA8→16-bit repack and a Morton swizzle inside `tgfx_tex_create`).

So Phase 5b is not a *download-size* optimization that happens to save I/O; it removes a
**per-frame** cost that the Fast3D arm does not pay (the decode is inside
`g_turok_native & TGFX_SEAM_TEXTURE_USERS`). That is exactly the shape of an Old-3DS lever, and
it re-frames the flash-size decision: the 34.6 MiB is buying frame time, not load time.

The misses also read differently now. Across a 120-frame warp-0 run there are **117 misses**, not
3: they are the *same* one or two stale-block keys being re-decoded every frame (the 3 distinct
keys in the iter-331 census were distinct *keys*, deduped by the dump file's existence). So a
stale pointer at the decode site is a persistent per-frame waste, not a one-off — which makes the
named probe (`pThis->m_pceTextureSet` vs the cart cache's current address) more worthwhile than
the census implied.

## Evidence

- `port/src/tgfx_texbake.c` — `tgfx_bake_textures_open/read/close`; open line
  `[texbake] active: 4745 keys from /tmp/texbake.bin`; 4723 unique keys but 4745 rows because the
  emit writes one row per (bitmap, palette) pair and duplicates share an offset/length.
- `src/PR/tengine/textload.c` — `turokNativeBitmapBytes` (the offline `bitmap_nbytes` formula,
  now shared by the dump and the key), `turokNativeTexKeyPrefix`/`turokNativeTexKey` (one key
  formula for the bake, the dump and the offline tool), and the hit path in
  `turokNativeDecodeTexture`.
- `port/src/config.c` — `g_cfg_bake_textures` + `bake_textures` parse/save (the loader↔saver
  parity rule from the earlier UX batch).
- Gate run: `python3 tools/bake_3ds.py --emit /tmp/texbake` (4745 pairs / 4723 keys / 34.63 MiB,
  exit 0), then 6 captures (`TUROK_NATIVE=all`, 640x480, `TUROK_TICK_FPS=0 TUROK_FPS=0`) and
  `compare -metric MAE/AE` → `mae=0 (0)` / `differing_px=0` on all three scenes.
- Builds: PC `tools/build_port.sh` (`GFX=egl`) green; 3DS `make -f Makefile.3ds` green
  (`build_3ds/turok.3dsx`).

## Applies to

Phase 5b, and any port baking a decoded asset behind a runtime lookup. Three transferable rules:

1. **A decoded-asset bake is only worth its flash if the decode is hot.** Measure the *call rate*
   before sizing the bake: this engine's texture-change gate is a one-entry cache, so the decode
   was per-section-draw, not per-level-load, and that inverted the cost model (a per-frame cost,
   not an I/O saving).
2. **Gate the lookup by pixels against the decode, not just by the dump.** Same binary, same
   frame, flag off vs on: a miss must fall back, so a `mae 0` result also proves the fallback path
   (here the stale-block keys) cannot corrupt the frame — a strictly stronger claim than the
   key-by-key payload comparison.
3. **Keep the payload on disk.** A 34.6 MiB bake that is only consulted a few hundred times a
   second wants `fseek`+`fread`, not residency; the index (75 KiB) is the only thing that needs to
   be in RAM.

## Implications

- Phase 5b's texture half is now **implemented and gated**; what remains in the box is the
  **flash-size decision** (34.6 MiB RGBA8 / ~17 MiB at RGBA5551-RGB565 / a per-level subset) and
  the **mesh half**, which is still blocked on the iter-329 decision (`Vtx_t.cn` carries runtime
  light × `CACHE_BLOCK_GETVERSION` × `CHEATFLAG_PURDYCOLORS`).
- The device half of the win is unmeasured: PC wall time is 4.03 s vs 3.99 s over 400 frames (both
  dominated by EGL + level load), so the ~200 decodes/frame cost there is noise. Quantifying it on
  an ARM11 is a P0.2 PROF job (`renderstub` lever already exists) and is **BLOCKED on hardware**.
- The per-frame stale-decode waste (117 misses / 120 frames) is a named, separate runtime probe:
  instrument `pThis->m_pceTextureSet` against the cart cache's block address at the decode site.
