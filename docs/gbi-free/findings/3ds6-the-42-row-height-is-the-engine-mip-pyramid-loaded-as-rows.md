---
title: "3DS-6 iter 189 — the 32x42 is the engine's own mip pyramid loaded as rows: a hard-coded gsDPLoadBlock(1372) in mip_map_dl spans base + 5 mip levels, and the interpreter divides that span by the line size"
type: finding
status: active
created: 2026-12-05
updated: 2026-12-05
source: ralph
iteration: 189
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, instrument, texture-decode, mipmap, reference-owned]
---

# 3DS-6 — the substituted pairs' extra rows are the MIP LEVELS, and the arm that invents them is the reference

**Iteration 189. Branch `experimental/gbi-free`. One instrument added, no default changed, no box ticked.**
This closes iter 188 §5's named unit (print the reference's load/import state for the three contents and
decide *which side owns the height*). The answer is neither of the two branches iter 188 offered: the 42 rows
are not an over-read past the bitmap block and they are not the engine's height — they are **the base level
plus its five mip levels**, laid out contiguously in TMEM by a **hard-coded** `gsDPLoadBlock` in the engine's
own precompiled mip display list, and turned into 42 *rows* by the interpreter's
`height = size_bytes / line_size_bytes` derivation.

## §1 What landed (one file, `debug 1` only, proven pixel-neutral)

The **import-state census** `[gbimp]` — one line per `import_texture` call, at
[`port/fast3d/gfx_pc.cpp:1370`](../port/fast3d/gfx_pc.cpp) (the emission at
[`:1396`](../port/fast3d/gfx_pc.cpp)), carrying the state that fully determines what the importer will upload:

```
[gbimp] f= n= tile= ft= lod= fmt= siz= tsiz= orig= size= line= fline= tline= tw= th= uls= ult= lrs= lrt=
```

`tsiz` is `rdp.texture_to_load.siz` (the LOAD_BLOCK size, the value that scales `lrs` into bytes),
`size`/`line` are the `LoadedTexture` span and stride, and `tline`/`tw`/`th` are the **render** tile's line
width and declared width/height — i.e. `size / tline` is exactly the importer's height.

Two engineering notes, both paid for in this iteration:

1. **It is the first 96 imports of the process, not the capture frame's.** The first cut gated the line on
   `turokGfxRenderFrame() == g_cfg_capture_frame` and printed **nothing** on either arm: a texture is created
   on its *first bind* and the address cache serves every later frame, so by render frame 300 there is no
   import left to observe. All 96 lines are `f=1` — the boot that creates the world's textures. (The census
   is explicitly "creation", not "this frame's draw".)
2. **On the 3DS it must be `plat3dsBootLog`, not `fprintf(stderr)`.** gfx_pc.cpp includes `<cstdio>`, so
   `stderr` there resolves to newlib's macro, which does **not** carry the boot.log redirect that the port's
   `extern void *stderr` seam ([`port/src/stderr_3ds.c`](../port/src/stderr_3ds.c)) installs. The first
   `fprintf` version compiled, ran, and produced zero lines while `[gbitx]` (which uses the seam) logged
   normally — the channel, not the condition, was wrong. `plat3dsBootLog` is declared at
   [`port/include/turok_port.h:38`](../port/include/turok_port.h) and defined at
   [`port/src/sys_3ds.c:126`](../port/src/sys_3ds.c).

**Null, proven:** arm A (`native 0`) booted `VERDICT: BOOT_OK` and reproduced its standing reference md5
`d1faf4ce184ad37ca05fdeff03834481` (`docs/gbi-free/ab/AB-3DS.md`). An instrument that moves no pixel is the
correct null, and it also re-confirms arm-A determinism across boots.

## §2 The read (one frame-locked device boot, `warp 2000`, `tick 0`, `fps 0`, `capture_frame 300`, `debug 1`)

96 `[gbimp]` rows, 16 distinct states. Computed through each importer's own arithmetic
(`rgba16: w = tline/2, h = size/tline`), the multi-slice lane is:

| tile | lod | fmt/siz | `size` | `tline` | importer w×h | rows in that state |
|---|---|---|---|---|---|---|
| 0 | **1** | RGBA / 16b | **2746** | 64 | **32 × 42** | **23** |
| 1 | 1 | RGBA / 16b | 2048 | 64 | 32 × 32 | 23 |

23 — the same count as the reference arm's recorded cmds (`[gbdraw] o=0..24`, iter 187 §"23 rows"), and the
same count as the aggregate `natfogref … of 23 fast3d cmds`. So this is not three textures that happen to
disagree: **every mip-mapped world texture in the frame is uploaded as 32 × 42 by the reference arm**, and the
three that iter 187/188 found on-panel were merely the ones whose draws reached the panel.

The remaining importer population carries **four distinct non-power-of-two heights** on this same frame
(counted straight out of the reference's own `[gbitx]` upload census):
`h=64 ×12, h=11 ×10, h=42 ×6, h=32 ×5, h=20 ×4, h=22 ×2`.

## §3 The mechanism, named at the site that produces it

`2746` is not a texture size. It is the byte span of a **mip pyramid**, produced by a **constant** in the
engine's precompiled mip display list:

```
src/PR/tengine/dlists.c:61   Gfx mip_map_dl[] = {
src/PR/tengine/dlists.c:64       gsDPSetTile(0, 2, 0, 0, G_TX_LOADTILE, 0, 0, 0, 0, 0, 0, 0),
src/PR/tengine/dlists.c:65       gsDPLoadBlock(G_TX_LOADTILE, 0, 0, 1372, 0),
src/PR/tengine/dlists.c:68-79    // 6 mip-map levels: tile sizes 31..0, TMEM at 0 / 256 / 320 / 336 / 340 / 342
```

The six levels' TMEM bases give the pyramid's exact extent: `256 + 64 + 16 + 4 + 2 + 1 = 343` words = **2744 B**
for a 32×32 RGBA16 base. One `gDPLoadBlock` with `lrs` **hard-coded to 1372** loads the whole pyramid.

Fast3D turns that constant into bytes at
[`port/fast3d/gfx_pc.cpp:2771`](../port/fast3d/gfx_pc.cpp) —
`orig_size_bytes = (lrs + 1) << rdp.texture_to_load.siz >> 1` — with `siz = 2` (LOAD_BLOCK is `G_IM_SIZ_16b`
for every CI/RGBA load block, `src/PR/tengine/u64inc/gbi.h:361-363`), giving `(1372 + 1) * 2 = 2746` bytes, which is exactly the
`size=2746` the census measured on all 23 base-level imports.

Then the upload's height is derived as
[`port/fast3d/gfx_pc.cpp:2106`](../port/fast3d/gfx_pc.cpp) `tex_height[i] = tex_size_bytes / line_size` with
`line_size = rdp.texture_tile[tile].line_size_bytes` (`:2100`) — and the RGBA16 importer uses the same
quotient (`import_texture_rgba16` at [`port/fast3d/gfx_pc.cpp:1022`](../port/fast3d/gfx_pc.cpp), same quotient at `:1047`). `2746 / 64 = 42` (integer division).
The upload therefore reads `42 × 64 = 2688` of the 2746 loaded bytes and treats rows 32…41 as texture rows —
and they are *picture-like* rows, because they are mip levels of the same image. That is precisely the
subtraction iter 188 §2 performed (surplus-row means just below each texture's own mean).

**Why the engine's format cannot be the source of 42:** `CROMTextureFormat` carries only
`m_WidthShift`/`m_HeightShift`, and the engine's emitter is literally
`(1 << pFormat->m_WidthShift, 1 << pFormat->m_HeightShift)`
([`src/PR/tengine/textload.c:239-240`](../src/PR/tengine/textload.c) for the native decode,
[`:471`/`:494`/`:517`/`:540`](../src/PR/tengine/textload.c) for the corresponding `gDPLoadTextureBlock` calls).
For `TEXTURE_FORMAT_MM16RGBA` the engine does not call those macros at all — it sets the texture image and
runs the precompiled DL ([`src/PR/tengine/textload.c:556`](../src/PR/tengine/textload.c) → `gSPDisplayList(pDL)`,
[`:604-607`](../src/PR/tengine/textload.c) `gSPTexture(..., 5, G_TX_RENDERTILE, G_ON)` — max LOD 5, which is
also why the census shows `lod=1` for exactly this lane and `lod=0` elsewhere).

## §4 The internal control that makes the reading decisive

The *same* texture's other tile is imported in the same list, one line apart: `tile=1, lod=1, size=2048,
tline=64 → 32 × 32`. That path never sees the 2746, because it takes the `!loaded_texture.addr` catch-all,
which computes `size = line_size_bytes * rdp.texture_tile[tile].height` (`gfx_pc.cpp:1352-1357`) from the
**tile's declared height** (32) rather than from a byte span.

So the correct height is *present in the same frame, for the same texture*, one line away. The defect is
strictly the **quotient at `:2106`** (and its siblings inside the importers), not any missing information —
which is what makes this a reference-side fix rather than a spec question.

## §5 Verdict for 3DS-6, and what it is not

- **The native arm is the faithful arm here.** Its `w = 1 << m_WidthShift, h = 1 << m_HeightShift`
  ([`src/PR/tengine/textload.c:239-240`](../src/PR/tengine/textload.c)) is the height the artist shipped and
  the height the N64 RDP samples (it never reads past the base level's `lrs`).
- **The reference arm's 32 × 42 is a decode artifact of the interpreter**, and it is *reference-owned*: it
  changes what arm A samples (V is divided by 42, so the reference compresses the base level into 76 % of its
  V extent and paints the remaining 24 % with mip rows). Every earlier "the reference carries more fine
  detail / the native attenuates it" observation (iter 180 §2, 181 §3, 182 §2) now has a per-texel mechanism,
  on the A side, and it is not a native soften.
- **Therefore iter 187/188's "three-way texture substitution" is retracted as a *native* defect.** Iter 187
  §4's observation (order-preserving bijection, identical engine event stream) and iter 188 §2's arithmetic
  (per-texel means agree to 0.8–2.2 %, ratio = texel count) both stand — they were correct measurements of a
  difference whose *owner* was the other arm.
- **It is not a null result:** 4 of the 6 heights the reference uploads on this frame are non-power-of-two
  (`42, 22, 20, 11`), which no `1 << shift` engine format can produce, so the derivation is wrong across
  several lanes and not only the mip one.

## §6 NEXT (one shared-file change + one A/A measurement, named)

`tex_height[i] = tex_size_bytes / line_size` must yield the **base level's** height when the loaded span
covers more than one level. The catch-all at `:1352-1357` already shows the shape:
`height = rdp.texture_tile[tile].height`.

1. Change the height derivation (and the per-importer quotients that mirror it) to prefer the tile's declared
   height, falling back to the byte-span quotient only when the tile height is absent — a **reference-arm**
   change in a shared file, so it must be A/A-tested on **both** platforms. The 3DS test is the standing pair
   above; the PC test is `tools/golden_ab.sh --mask all`, because the PC arm A shares this importer and the
   PC `w2000` scene may not contain a mip-DL section at its captured view (the 3DS frame does — 23 of them).
2. Only if the reference's heights then match the native's on all four lanes is the *residual* a sampler /
   combiner question again; until then `mae 6.0475` prices a dimension mismatch, not a shading one.

Neither step changed a default this iteration.

## §7 Reusable lessons

1. **A byte-span quotient is not a dimension.** `size / line` is only the height when the load is exactly one
   level. Any load that spans several levels (a mip pyramid), several slices, or a second unit's stale tile
   yields a non-power-of-two "height" — and a non-POT height in a renderer whose format struct carries only
   `1 << shift` is a *proof* that the height was invented downstream. Treat non-POT as the anomaly detector
   (`h=42/22/20/11` were all visible in one boot's census).
2. **Find the constant.** The mechanism is a literal `1372` in a precompiled display list, not a computation —
   so no amount of arithmetic on the engine's declared dimensions could have derived it. When a measured span
   does not match any legal dimension, grep the *display lists* for hard-coded load sizes, not just the C
   emitters.
3. **Gate a creation-time instrument on identity, not on the capture frame.** A texture's state exists once,
   at first bind; a capture-frame gate silently prints nothing and looks like "the probe never ran". Print the
   first N and let the frame number be a field.
4. **On the 3DS, `fprintf(stderr)` is not the trace channel.** Anything compiled with `<cstdio>` gets newlib's
   macro; only the port's `extern void *stderr` seam reaches boot.log. Use `plat3dsBootLog` from C++ TUs.
5. **When a pair differs, ask which arm can even produce the observation.** A dimension neither could legally
   compute is owned by the arm that *derives* it; the arm that reads the declared format is the control.
