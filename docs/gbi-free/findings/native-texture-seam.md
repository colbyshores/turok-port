# Native texture seam (S2, texture half) + the frame-clear ordering blocker

Iteration 6. Two outcomes: (1) the S2 **texture seam** landed and is verified inert; (2) a
**critical ordering constraint** for the S2 *draw* was established that corrects an earlier
claim. Both are documented here so the next turn does not re-derive them.

## 1. What landed — S2 texture seam

`CTextureLoader__LoadTexture` (`src/PR/tengine/textload.c`) now decodes the resolved texture set
to RGBA8 and hands it to the HAL. Result published through a new global `g_turok_native_tex`,
read by `CGeometry__DrawSection` immediately after its own load (`geometry.c` S2 block) and
written into `TGfxMaterial.tex`.

- `static void turokNativeDecodeTexture(CIndexedSet *pisTextureSet, int nBitmap, int nPalette)`
  (`textload.c`, `PLATFORM_PORT`) — decodes `CROMTextureFormat.m_Format` for all five retail
  formats and calls `tgfx_tex_create(w, h, TGFX_TF_RGBA32, rgba, content_hash)`.
- Called only when the engine's **own** texture cache says the bitmap/palette changed (the
  `loadBitmap || loadPalette` gate), so the decode runs **once per texture change**, not per
  section per frame — reusing the exact gate Fast3D's `gDPLoadTextureBlock` cost is gated on.
- `CTextureLoader__InvalidateTextureCache()` also nulls `g_turok_native_tex` so a reload
  re-decodes rather than reusing a stale handle.
- `tgfx_gl.c tgfx_tex_create` gained a one-line `TUROK_TEX_CENSUS` diagnostic (backend-agnostic
  HAL, already had `TUROK_MAT_CENSUS`).

### Parity mapping (mirrors `gfx_pc.cpp` exactly, so native texels == interpreter texels)

| Format (romstruc.h) | Fast3D source | Native decode |
|---|---|---|
| `CI8_RGBA` (0) | `import_texture_ci8` | `idx = bitmap[y*w+x]` |
| `CI4_RGBA` (1) | `import_texture_ci4` | linear `i=y*w+x`, `byte=bitmap[i>>1]`, nibble `(i&1)?low:high` |
| `CI4_IA` (3) | `import_texture_ci4` + `G_TT_IA16` | same nibble; palette low byte = intensity, high byte = alpha |
| `32_RGBA` (2) | `import_texture_rgba32` | 4 bytes copied **verbatim** (N64 RGBA32 is `[R,G,B,A]`) |
| `MM16RGBA` (4) | `import_texture_rgba16` | base level `= (b[2i]<<8)|b[2i+1]` (big-endian 16-bit) |

- Palette: `gfx_dp_load_tlut` stores `rdp.palette[i] = PD_BE16(src)`; native does `turokSwap16`.
- 5→8 scaling: `SCALE_5_8(v) == (v*255)/31`; RGBA16 alpha = bit0 → `a ? 255 : 0`.
- Content hash = FNV-1a over `(format, WidthShift, HeightShift, nBitmap, nPalette)` **plus the
  decoded RGBA8 bytes** — stable across cart-cache relocation (same bytes ⇒ same hash ⇒
  `tgfx_tex_lookup` dedups), so a relocated block does not re-upload.

## 2. Verification

- **PC build green** (`TUROK_OUT=/tmp/turok_ralph tools/build_port.sh`, sdl2 + egl).
- **Inert / regression-free:** with `TUROK_NATIVE=s2` vs `=0`, warp-0 at 640×480 →
  **byte-identical PNG** (`md5 69133bb0…` both). The texture upload only touches GL texture
  objects Fast3D re-binds before it draws; nothing native is drawn yet.
- **Textures decode + dedup:** `TUROK_TEX_CENSUS=1 TUROK_NATIVE=s2` over warps 0/2000/6000/8000
  → 146/66/99/78 unique `tgfx_tex_create` calls, all `fmt=1` (`CI4_RGBA`) at these capture
  points, **rc=0, zero UNMAPPED**, captures written.
- **3DS:** `tools/ralph_emu_check.sh` → **BOOT_OK** (`texOOM=0`, `linFreeKB=43939`).
- **Not yet exercised by data:** CI8/32RGBA/CI4_IA/MM16RGBA paths (the reviewed warps are all
  CI4 at frame 120). Correct by construction from the table above but should be confirmed when a
  scene that uses them is captured.

## 3. ★★ The frame-clear ordering blocker (corrects the iter-5 finding)

**`game-fed-transform-seam.md` (iter 5) claimed a `tgfx_draw_mesh` emitted from
`CGeometry__DrawSection` lands "after the clear". That is FALSE for the *draw*.** Established by
tracing the frame pipeline:

1. `CreateGraphicsTask` → `BuildDispList` builds the **whole** frame's DL (world → sky →
   instances → water/flash/tint → HUD → text), calling `CGeometry__DrawSection` along the way.
2. `SendGraphicsTask` → `scSendCommand` → `osSpTaskStartGo` → `turokGfxRun` → `gfx_run`.
3. The **colour+depth clear happens inside `gfx_run`** (`gfx_pc.cpp` ~:3449, on the *first*
   `gfx_run` of a presented frame). `gfx_start_frame` (`turok_gfx.c`, called at present time)
   only sets `s_bk_frame_clear_pending=true`.
4. `osViSwapBuffer` presents.

So a native draw issued from `DrawSection` (step 1) is submitted **before** step 3's clear and is
**wiped by it**. Flushing recorded draws after `gfx_run` instead would composite them over the
**HUD** (the HUD is drawn in the same DL, text last) — also wrong.

**Consequence:** the chosen design **(b) game-fed mirror** correctly feeds the transform
(`camera.c` projection, `romstruc.c` modelview) but **cannot place/interleave the draw**. The S2
draw needs one of:

- **(a) interpreter-side hook** — a retained draw recorded at the world positions and replayed by
  `gfx_pc.cpp` between the clear and the HUD (PD/gdx-3ds style: a `G_NOOP`/`gDPNoOpTag` marker
  protocol; precedent already exists at `gfx_pc.cpp:2942/2952` for phase/bottom-screen markers),
  capturing MVP + mesh + material at record time; **or**
- **move the clear to frame-open** (`gfx_pc.cpp` edit) so native draws during the build phase land
  after it — but native draws are still *before* the world Fast3D draws in emission order, so
  interleaving with un-suppressed geometry remains wrong; this only works if S2 also **suppresses**
  the Fast3D world `gSPDisplayList`.

Either way the gdx-3ds reuse table's "no marker protocol needed" is **falsified for the draw**.

**3DS caveat:** if S2 suppresses the Fast3D `gSPDisplayList` while `tgfx_c3d.c`'s draw is still a
no-op (as it is now), the world vanishes. Any suppression must be gated on a backend
native-draw-capability query (e.g. `tgfx_native_draw_supported()`), not on the S2 bit alone.

## 4. Next

Implement the **marker/replay draw** (option (a)): a `G_NOOP` marker emitted in `DrawSection`
(under S2) that `gfx_pc.cpp` decodes at record time, capturing the live MVP + the section's
`m_tgfxMesh` + `TGfxMaterial`, and replays it in world order on the native backend; add the
backend capability query so suppression is safe on 3DS.
