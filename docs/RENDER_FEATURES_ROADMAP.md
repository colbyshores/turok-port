# Roadmap: 3DS texture formats (16-bit / ETC1 / ETC1A4) and MDK-style effects

Audience: the agent who picks up the renderer-feature series. Read `AGENTS.md` and `CLAUDE.md`
first. This is the sibling of the texture-cache handoff
(`docs/HANDOFF_TEXTURE_ROADMAP.md` and `docs/TEXTURE_CACHE_WARMING_ROADMAP.md`, copied here from
branch `feat/texture-cache-warming` @ `2af5f39`; the code they describe, texwarm and the identity
index, lives on that branch and is **not** on `master`).
That series covers residency, warming, the HD-pack lookup seam (M3) and 512×512 replacements (M4).
This one covers **texture formats** and the **MDK presentation effects**: reflective water, a sun
that casts shadows, and shadow maps.

Written 2026-12-08 from a survey of this tree (`master` a544974) and of the MDK port
(`/mnt/nas/Development/mdk-sdl` at `04f9be1f`, release 1.0.9). Every claim cites a file. Where a
claim is unverified, it says so.

## 0. Order of work (owner decision, 2026-12-08)

1. **R0: Old 3DS at 60 fps first** (branch `perf/o3ds-60fps`). Every effect below costs GPU and
   CPU time. Until the Old-3DS frame budget is known and met, no effect can be judged. The
   HD/effects overhaul starts after R0.
2. **R1: native 16-bit / luminance texture formats.** Lossless, memory and bandwidth only.
3. **R2: ETC1 / ETC1A4**, for the HD pack (with texture-series M3/M4), not for the originals.
4. **R3: sun shadow map**, the MDK single-pass recipe.
5. **R4: reflective water**: new work, since MDK has none.
6. **R5: the rest of the MDK look**: per-triangle lighting, haze, glow. Optional.

Each item is its own branch and its own series of measured commits, behind a `turok.cfg` flag.
Open product question for the owner: whether an effect **defaults on** (MDK ships everything on,
`render_types.h:249-250`) or **vanilla** (this repo's `README.md` roadmap item 3). Decide this per
effect before it merges.

## 1. Rules (inherited, non-negotiable)

- Native renderer only. The F3DEX interpreter stays removed (`tools/check_no_fast3d.sh`).
- PC GL is ground truth. Goldens: `mae <= 2.0`, `bad_pct <= 0.5%`. An effect that is off must be
  **bit-identical** to the build without it. Any A/B must actually stage the feature on both arms
  (see CLAUDE.md, "vacuous A/B").
- Every tested change is its own commit, with Old-3DS appliance data in the message. Verdicts
  must be positive signals only: a fresh boot.log, `SOAK_OK`.
- MDK SPEC rule, adopted here: "the richer backend gets the richer features. The weaker backend
  gets the same picture with the feature missing. Never a different picture" (`mdk-sdl/SPEC.md:330-331`).
  Turning a toggle off skips the pass with one boolean read at pass setup (`SPEC.md:816-818`).
- **The emulator lies about exactly these features**:
  - non-square ETC1 mip chains;
  - native shadow writes (`GPU_FRAGOPMODE_SHADOW`);
  - render-to-texture hazards;
  - stereo (`mdk-sdl/SPEC.md:752-754`).

  Verify them on hardware only.

## 2. Current state (this tree)

| Area | State | Evidence |
|---|---|---|
| Texture decode | Every cart format is expanded to RGBA8 on the ARM11: CI8/CI4 with RGBA16 palettes, CI4 with IA16 palettes, 32-bit RGBA, MM16RGBA | `src/PR/tengine/textload.c:386` (`turokNativeDecodeTexture`), cases at `:525-575`; 5-bit expansion `turokScale5to8` = `v*255/31` at `:207` |
| GPU format | Always `GPU_RGBA8`. RGB565/RGBA4 only via the SD pre-swizzled bake. There is no L8/LA4/LA8/RGBA5551/ETC1 path anywhere | `port/src/tgfx_c3d.c:820-976` (upload), `:862-896` (bake), `:932-941` (RGBA8) |
| Tiling | 8×8 Morton tiling, ABGR byte order, POT padding with edge replicate, max 1024 | `port/include/tgfx_pica_tile.h`, `tgfx_c3d.c:594-620`, `:837-849` |
| Mips | `nativemip` (default 0): RGBA8 box-filtered chain, capped at 256² | `tgfx_c3d.c:746`, `:768-803`, `:900-930` |
| Bake key | `turokNativeTexKey`: FNV-1a 64 over (format, shifts, bitmap, palette) plus raw bytes. This is an input identity; packs must key on it, never on a ROM pointer | `textload.c:261-290` |
| Lighting | Per vertex only (`lights[9]`); no PICA fragment lighting; `tgfx_set_lights` is a no-op, the real entry point is `tgfx_native_set_lights` | `port/fast3d/shaders/tgfx_native.v.pica:64-66,192-207`; `tgfx_c3d.c:479,5905-5931` |
| Level light | One ambient and one directional light per level, read at load from `m_LevelInfo` | `scene.c:1220-1238`, `romstruc.h:1078-1081` |
| Sun | `CSun` is a 2D sprite plus lens flare with a hard-coded direction, unrelated to the level light; only drawn in `REGFLAG_SUN` regions | `sun.c:82-97`, `onscrn.c:1346,1405`, `tengine.c:1072` |
| Shadows | Blob decals: a 16×16 falloff quad, `ZMODE_DEC` with depth bias | `geometry.c:1817-1852,1883`; `tgfx_c3d.c:2128,2479` |
| Water | No water renderer. Water is translucent level geometry; underwater is a fog and tint swap. Per region: `REGFLAG_HASWATER`, `m_WaterElevation`, `m_WaterColor` | `tengine.c:2824-2828,3348-3389`; `regtype.h:43,73`; `romstruc.h:1201-1228` |
| Reflection | `MATERIAL_REFLECT_MAP` becomes sphere-map texgen (`TGFX_MF_TEXGEN`), not a planar reflection | `geometry.c:1017-1018` |
| Render targets | HAL RT functions are stubs. Offscreen VRAM targets exist only in the dormant framebuffer path of `gfx_citro3d.cpp` | `tgfx_c3d.c:6359-6362`; `gfx_citro3d.cpp:3609-3631,4029-4074` |
| Stereo | The right eye replays the same command list with a different transform; `C3D_FrameSplit` between eyes | `gfx_citro3d.cpp:4119-4163` |
| Material bits | `TGFX_MF_*`; free bits start at `1u<<14`. Bits 8-9 are reserved and unused | `port/include/turok_gfx.h:207-263` |
| Cfg plumbing | `g_cfg_*` global + parse line + save line (example: `nativemip`) | `port/src/config.c` |

## 3. R1: native 16-bit and luminance formats (do this before ETC1)

**Why:** every N64 format Turok uses has an exact (or within 1/255) PICA-native equivalent. The
RGBA8 expansion doubles to quadruples texture memory and texture-fetch bandwidth for no visual
gain.

| N64 source (`textload.c`) | PICA format | Exactness |
|---|---|---|
| MM16RGBA, CI4/CI8 with an RGBA16 palette | `GPU_RGBA5551` | Same bits. Only the 5→8 expansion differs: PICA replicates bits, the decoder uses `v*255/31`, a difference of ≤ 1/255 |
| CI4 with an IA16 palette (I8 + A8) | `GPU_LA8` | exact |
| IA8 / IA4 / I8 / I4, if present | `GPU_LA4` / `GPU_L8` / `GPU_L4` | exact (confirm which ones the ROM contains with a census first) |
| 32-bit RGBA | `GPU_RGBA8` | unchanged |

Work items:

1. **Census first.** Count textures, texels and bytes per source format over all levels
   (`TUROK_TEXSTATS`, or extend the `[texcensus]` line). Decide from data, not from the table above.
2. **Swizzle.** Add 16-bit and 8-bit tilers next to `c3d_tile_rgba8`, with the same Morton order
   and the PICA byte order (RGBA5551 is little-endian u16 `RRRRRGGGGGBBBBBA`). Extend
   `tools/bake_tile_gate.sh` so the C and Python tilers stay identical.
3. **Combiner check.** LA formats sample as (L,L,L,A). Confirm every combiner plan that reads
   `TEXTURE0` alpha or colour sees the same values as with RGBA8. Gate: goldens at mae ≈ 0.
4. **Mips:** a mip chain per format (the box filter works per channel).
5. **Byte meter:** `tgfx_tex_bytes_live` (texture branch, `30e0ede`) must price the real format.
6. **Measure** on the Old 3DS: linear-heap free (`linearSpaceFree`), first-use decode ms, and GPU
   time per frame (`C3D_GetDrawingTime`). Texture bandwidth only matters if R0 shows the frame is
   GPU-bound. MDK found VRAM placement gave nothing when CPU-bound
   (vault `30-architecture/patterns/3ds-vram-texture-placement-no-win-when-cpu-bound.md`).

## 4. R2: ETC1 / ETC1A4 (HD pack)

ETC1 is **lossy** (4×4 blocks). Turok's originals are tiny (N64 TMEM, mostly ≤ 64×64), where
block artefacts show the most and the memory saving is smallest. Use ETC1 for the **HD pack**
(texture-series M3/M4), and optionally for large originals (sky) after an owner look-test.

MDK's proven pipeline (`mdk-sdl`):

- **Encoding.** Offline only, with devkitPro `tex3ds`: `-f etc1|etc1a4 -q high -m gaussian -z none`
  (`mdk_3ds/tools/hd_pack_convert.py:130`, `arena_etc1_convert.py:179-181`). `-z none` matters:
  LZ-compressed `.t3x` imported 690 ms against 37 ms raw (`arena_etc1_convert.py:60-65`).
- **ETC1 vs ETC1A4.** Any texel with alpha < 255 → ETC1A4, otherwise ETC1 (`hd_pack_convert.py:124`).
  Before encoding:
  - bleed colour into alpha-0 texels;
  - pad to power of two (do not resample originals);
  - for dithered art, a σ=1 blur.
- **Alpha.** ETC1A4 carries 4 explicit alpha bits per texel, so colour keys of 0/255 survive
  exactly. Draws use an alpha test at "half cover".
- **Block layout** (for host-side decode tests):
  - 8×8 tiles of 2×2 blocks;
  - each block is 8 alpha bytes then 8 colour bytes;
  - alpha nibbles are column-major, low nibble first.

  Source: `mdk_3ds/tools/kurt_etc1_convert.py:130-153`; Forsaken has `tools/texture/t3x2png.py`.
- **Upload.** `Tex3DS_TextureImport` then `C3D_TexFlush`, after checking the header format is 12/13
  (`mdk_3ds/src/render/c3d/04_textures.inc:383-442`).
- **Hardware bug.** On non-square ETC1, cap the sampled mip chain at the level whose short side is
  16 texels: the PICA misreads the 8 level on Old and New 3DS, and the emulator does not
  (`mdk_3ds/src/render/pica_matrix.h:975-993`; vault
  `30-architecture/patterns/pica200-nonsquare-etc1-mip-misread-cap-at-16.md`).
- **The compressed copy replaces the original; it never sits beside it.** MDK's HD pack first
  *added* memory because the RGBA8 original stayed resident (vault
  `10-projects/mdk-sdl/findings/3ds-textures-compressed-replaces-original.md`).
- **One pack file, not hundreds of small `.t3x`.** 408 small RomFS reads added 4.6 s to level
  load in MDK (same note).
- **Key.** Pack entries key on `turokNativeTexKey` (§2) and carry their own dimensions (M4).

### 4.1 Original ↔ HD toggle and the shared asset worker (owner decision, 2026-12-08)

The owner wants a user option to switch between the original textures and the HD pack, on 3DS and
on PC.

- **One asset worker for both jobs.** The perf series (`perf/o3ds-60fps`, plan item 11) moves
  cart-block decompression off the frame onto a worker thread; the original engine was built for
  asynchronous cartridge DMA (`CCartCache__RequestBlock` → `BlockReceived` callback), so late
  arrival is already tolerated. HD page-in is the same pipeline: the worker reads and decodes (on
  3DS it can stage the ready-to-upload ETC1 bytes in linear memory under the linear-heap lock); the
  **main thread** publishes at a defined point in the frame (texture registry insert, handle swap),
  so all Citro3D/GL state stays on one thread (AGENTS.md §9c P2/P3).
  - On 3DS the worker runs at low priority on **core 0**, using the vblank idle time (measured
    6–8 ms per fast frame). It stays off core 1, which is capped at 30% and carries the audio mix.
  - MDK's stream worker (`mdk-sdl` `c95310c9`) and preload/pin (`b767bb75`, `aa6ecd04`) are the
    reference.
- **Replace, never add.** The HD copy replaces the original; both are never resident together.
- **Live toggle without holes.** Use MDK's rule (`mdk-sdl/docs/HD_TEXTURES_3DS_SPEC.md:121-123`):
  - switching off: the HD copies a draw still uses stand in until the original is re-decoded;
  - switching on: the originals stand in until the HD copy lands.
- **Fallback.** Any texture without a pack entry is the original. The pack key is
  `turokNativeTexKey`, the identity of the original input (§2). One index serves both platforms.
- **Formats per platform**, all derived from one lossless **4K master pack** (PNG, textures up to
  4096²). This is the Forsaken precedent: a community 4K pack was the master, and the 3DS got a
  512² ETC1 derivative (`forsaken/tools/texture/regen_hd_textures_4k.sh`).

| Platform | Opaque | With alpha | Max size | Container | Notes |
|---|---|---|---|---|---|
| 3DS | ETC1 (4 bpp) | ETC1A4 (8 bpp) | 512² + **full mip chain** | `.t3x` from `tex3ds -m gaussian -z none`, packed into one file | Owner requirement, as in Forsaken and MDK: mips are faster (texture-cache locality at distance) and look better (no shimmer). §4 rules: bleed, POT pad, non-square mip cap at the 16-texel short side |
| PC | BC7 (8 bpp) | BC7 (8 bpp) | 4096² + full mip chain | KTX2 | Offline build; anisotropic filtering on |
| PC fallback | RGBA8 from PNG | RGBA8 from PNG | small packs only | PNG | For a GPU without BPTC and the headless OSMesa test renderer |

- **3DS mips, lessons from Forsaken** (`forsaken/tools/texture/regen_hd_textures_4k.sh` comments):
  - Use the **gaussian** mip filter. Bilinear mips haloed alpha edges into black rings at distance,
    and Forsaken first had to skip mips on alpha textures.
  - Bleed colour into alpha-0 texels before encoding, so the mip levels don't pull edges toward
    black.
  - Budget the chain at +33% bytes in the residency meter.
  - Prove on hardware that the PICA samples every level, including the non-square cap.
- **Why PC can't use PNG at 4K:**

| One 4096² texture | Size |
|---|---|
| RGBA8 with mips | ≈ 85 MiB (hundreds of textures per level = tens of GB) |
| BC7 with mips | ≈ 21 MiB |

  Decoding a 4096² PNG also costs roughly 0.5 s or more of CPU each. So the PC loads prebuilt BC7.
  Even at BC7, all-4K means several GB per level, so streaming and a VRAM budget are required at 4K.
- **PC quality option:** Original / 1K / 2K / 4K. The loader skips the top mip levels of the same
  KTX2 file at upload, so one shipped pack serves every setting and low-VRAM machines need no
  second pack. A residency budget (bytes priced at the uploaded format) drives the asset worker.

- **Build step:** `tools/` produces both platform packs plus a shared manifest (key, dims, format,
  offset, length) from the PNG master. The Phase-5b bake (`tgfx_texbake`) is the file-format
  precedent.
- **Ordering:** this lands with texture-series M3 (the lookup seam) and M4 (512×512 dims), after R0.

### 4.2 Texture residency architecture (3DS; decided 2026-12-08)

**Why.** On the Old 3DS appliance a 15-minute intro→attract loop exhausted the linear heap: every texture
is uploaded as RGBA8 padded to POT (4–8× the N64 4/8/16-bit source), and a GPU texture lived as long as
its owning cart-cache entry (3DS pool 4 MB vs the N64's 1.45 MB). Uploads failed, draws without a texture
were skipped (world and enemies vanished), and failed decodes were retried every frame. Not a leak: host
ownership is balanced. The 512² HD pack multiplies the pressure, so residency is designed once, for both.

**Memory map.**

| Region | Holds | Notes |
|---|---|---|
| VRAM (6 MB) | Render targets only: top L/R colour + depth, R3 shadow map, R4 water target | `C3D_RenderTargetCreateFromTex` needs VRAM; MDK measured no gain from VRAM textures while CPU-bound. No textures here. |
| Linear heap (FCRAM, GPU-visible) | Fixed: command buffers, streaming VBO. Budgeted: retained meshes (≤ 2 MB, c1b371e), **texture pool** (the rest minus a 2 MB safety reserve) | The PICA reads FCRAM directly; the limit is how much FCRAM the linear heap gets. |
| Main heap / .bss | Game pool (4 MB), audio, malloc | Reclaim the ≈ 5.4 MB of `.bss` that only serves deleted routes (pristine Q2), so it moves to the linear heap. |

Grow the app region: ship the CIA with the extended-memory flag (≈ 80 MB on Old 3DS instead of ≈ 64 MB).
The netload 3dsx keeps working with whatever the stub's memory mode gives; the texture budget is computed
at boot from `linearSpaceFree()`, never hard-coded.

**One residency manager for every GPU texture.** Each entry records:

| Field | Meaning |
|---|---|
| key | `turokNativeTexKey` / content hash (shared by original and HD) |
| source | `ORIG`: rehydrated through the texture loader (it re-supplies texels on every use); `HD`: pack offset per mip |
| class | `evictable` (world textures) or `pinned` (HUD ring, fonts, shadow, render-target textures, self-test) |
| format, resident mip range, bytes | bytes are priced at the uploaded format, chain included (+33 %) |
| last use | render frame of the last staged draw (one store per draw) |

Rules:
1. **Admission by budget.** An upload happens only if it fits the pool. Otherwise evict least-recently-used
   evictable textures (never one stamped this frame or last frame: GPU in flight under SYNCDRAW) until it fits.
2. **Eviction frees only the GPU image.** The slot, handle, owner refs and key stay; the next use re-uploads.
3. **The original is the floor.** A draw is never skipped for lack of a texture: if the HD copy is not
   resident, the original is used; an evicted original is rehydrated synchronously (decode + upload, small).
   A counter of untextured draws must stay 0 in every soak.
4. **HD residency is per mip.** The pack stores each chain smallest-first, so a partial read is already a
   valid, lower-resolution texture. Under pressure, drop the top mip of least-recently-used HD textures
   before evicting anything whole (512² ETC1 + chain ≈ 171 KB; ETC1A4 ≈ 341 KB; one mip down ≈ ¼ of that).
5. **Replace, never add (§4.1).** When an HD texture is resident at its full chain, the original's GPU image
   is freed; its slot stays as the fallback.
6. **Page-in through the shared asset worker (perf item 11 stage C).** The worker reads pack bytes from SD
   into linear staging (ETC1 is pre-tiled, so upload is `C3D_TexInit` + `memcpy`); publication happens on the
   main thread at the frame boundary, like cart blocks.
7. **Formats.** Originals move to R1 16-bit (RGB565 / RGBA5551 / RGBA4 / LA) — half the bytes, after an
   owner look-test. HD stays ETC1 / ETC1A4 with gaussian mips and the non-square cap at 16.
8. **PC mirrors the model** with BC7/KTX2: the same entry fields, a VRAM budget instead of the linear pool,
   and the Original/1K/2K/4K option implemented as a mip-skip at upload.

**Proof and gates.**
- Stress mode: evict every evictable texture not used in the current frame, every frame. Output must be
  identical to normal (rehydration is exact).
- Soak gate before any owner build: 15-minute intro→attract loop from a cold boot, no input, plus 10 minutes
  of scripted gameplay at a heavy warp. Free linear heap returns to the same level each attract cycle (no
  drift), zero failed uploads, zero untextured draws, texture-load time flat across cycles.
- A compact `[memw]` line every 600 frames (free linear, live/GPU textures, retained KB, OOM, evictions).

**Phasing.**

| Step | Content | Status |
|---|---|---|
| T0 | LRU eviction of GPU images + rehydration + stress identity + `[memw]` (perf item 35) | in progress |
| T1 | Fold eviction, pins, byte accounting and the retained-mesh budget into one residency module | next |
| T2 | R1 16-bit originals | after owner look-test |
| T3 | Memory map: `.bss` reclaim (pristine Q2, pulled earlier), CIA extended-memory flag | after T1 |
| T4 | HD pack: smallest-first mip storage, worker page-in, per-mip residency, replace-not-add; PC BC7 path | after 60 fps (§0) |

## 5. R3: sun shadow map (MDK single-pass recipe)

MDK's sun shadow is the reference: vault `30-architecture/patterns/pica200-shadow-texture-folded-into-the-lit-draw.md`,
code in `mdk_3ds/src/render/c3d/03_shadows.inc`, `06_draw.inc:62-127`, `pica_matrix.{h,cpp}`,
`mdk_core/src/render/sun_shadow.cpp:46-90`.

- **Map.** `C3D_TexInitShadow` in VRAM with a render target from `C3D_RenderTargetCreateFromTex`.
  512, falling back to 256/128 if VRAM is short. Border `0xFFFFFFFF` (outside = lit). LINEAR
  sampling gives 2×2 PCF.
- **Casters.** Native `GPU_FRAGOPMODE_SHADOW` + `C3D_FragOpShadow` on hardware. MDK needed a
  depth-ramp fallback for the emulator. Cull back faces on solid casters.
- **Projection.** Orthographic along the sun, a box around the camera, centre snapped to whole
  texels. **For Turok, use the level directional light** (`m_DirectionalLight`/`m_Direction`,
  `scene.c:1220-1238`), not `CSun`'s hard-coded vector.
- **Receive in one pass.** Shadow map on **texture unit 0** (only unit 0 compares), surface on
  unit 1, a small tint lookup on unit 2. `C3D_TexShadowParams(false, 0)`. Combiner stages:
  shadow amount → mix(lit, shadowed) → ×surface → haze.
  - The two-pass receive cost ~24 ms of an 80 ms Old-3DS stereo frame. One pass costs ~8 ms.
  - Map caching (recast at ~15 Hz or on movement) saved another 6.8 ms.
  - Map size made no difference.
- **Turok-specific risks:**
  1. **Moving the surface texture from unit 0 to unit 1 touches every combiner plan.** Today's
     plans use up to 6 stages and fog appends one (`tgfx_c3d.c:1514,1798-1821`). Check the stage
     budget first.
  2. MDK computed flat normals in a **geometry shader**. Turok's shader is vertex-only, and MDK
     records that a non-GS program drawn after a GS program in one command list hung the console
     (MDK `60eead5d`).
  3. citro3d cannot unbind units 1-2; bind an 8×8 white texture instead.
  4. The interaction with the existing blob decals (keep, drop, or fade) is an owner choice.
- **Stereo.** Cast once per frame, shared by both eyes.

## 6. R4: reflective water (new work; MDK has none)

MDK's "mirrors" are prebaked environment cube maps, not reflections (`mdk_core/src/render/mirror_cube.h`).
Turok has per-region water planes (`m_WaterElevation`), so a **planar reflection** is possible:

- **Pass.** Render the scene mirrored about `y = m_WaterElevation` into a VRAM texture target.
  - Use reduced resolution, opaque world sections only, sky optional.
  - `C3D_RenderTargetCreateFromTex` requires VRAM (vault `citro3d-render-target-from-tex-requires-vram`).
- **Clip below the plane.** Verify whether the PICA's clip-plane registers are usable from
  citro3d. If not, clip in the vertex shader by pushing below-plane vertices outside the frustum
  (per-vertex, so tessellation matters).
- **Sample** with projective texcoords and a per-fragment divide (`GPU_TEX_PROJECTION`). Use a
  dedicated water draw that keeps the game's translucent blend. The worked PICA example is vault
  `GX-to-PICA200/73-example-water-reflection.md`.
- **Identify water draws.** No material bit means water today. Add a `TGFX_MF_*` bit, set at
  stage time from the section's region (`REGFLAG_HASWATER`) plus its translucent render mode.
  Prove the classification against a census of water levels first.
- **Hazards.** Render-to-texture can wedge the PICA (`C3D_FrameBegin(SYNCDRAW)` never returns)
  on hardware only. Keep the forward `FrameDrawOn` chain, avoid RGB565 targets and mid-frame
  `GX_MemoryFill`, and keep a runtime-off switch (vault
  `render-to-texture-wedges-the-pica-framebegin-syncdraw-never-returns`).
- **Cost.** This is a second scene pass, so on Old 3DS it is probably the most expensive item.
  Stereo: one shared reflection (the left eye's) is the cheap default.

## 7. R5: other MDK effects (optional)

All measured on the Old 3DS, level 8, stereo (`mdk-sdl/mdk_core/src/render/render_types.h:252-392`):

- **Per-triangle hemisphere + sun lighting** (GS flat normals). Off saves 5.9 ms. Vertex-shader
  lighting measured +7.4 ms.
- **Haze** via `ex2(k·w)` in the shader. The PICA fog unit was rejected: it went nearly black on
  the console.
- **Glow billboards.** The ported bloom costs ~10 ms.
- **Edge smoothing** (2× supersample + display transfer): −4.2 ms when off. Vault
  `pica200-many-pass-frame-is-drawcall-bound-not-fill-bound` says supersampling is nearly free on
  draw-bound frames.

Pitfalls:
- VRAM is 6 MB. In MDK the right eye borrows the left eye's depth buffer at 2×, and the shadow
  map reserves room for glow.
- Release effect targets whenever the eye targets are rebuilt.

## 8. Verification per item

- **Host:** build, goldens (mae/bad_pct), `gbi_census` CLEAN, `check_no_fast3d` PASS. Off must be
  bit-identical to before.
- **Old 3DS appliance:** an A/B of the flag at the same warp and the same scripted input, in mono
  and in stereo. Record `[hwtime]` per-frame CPU/GPU split, linear and VRAM free, and present
  p50/p95. The harness is the `hw-soak` overlay; see the texture handoff §7 and
  `docs/gbi-free/HW_SOAK_HARNESS.md` on `hw-soak`.
- **Owner look-test** on the console for anything lossy (ETC1) or new (shadows, water).
