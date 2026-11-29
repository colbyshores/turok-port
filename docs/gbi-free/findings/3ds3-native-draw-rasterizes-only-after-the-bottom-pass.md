# A native draw rasterizes only where citro3d's global state was last installed

**Iteration:** 114 · **Seam:** 3DS-3 (`C3D_BufInfo` + the draw) · **Verdict:** partial — pipeline proven,
top-screen placement not achieved.

## The result, in one line

The same `C3D_DrawElements` call through the native PICA program produces 65,536 correctly-tagged
fragments when issued after the bottom-screen pass, and **zero** fragments when issued between the
top-screen replay and the bottom pass — with the render target, depth handling, TEV stages and geometry
all varied to rule those out.

## What is now proven

Everything 3DS-3b does not have to re-invent:

- the compiled vshader runs (848 B shbin, all uniforms located);
- the **integer attribute layout works on hardware**: `s16x3` position, `s16x2` UV, `u8x4`
  colour/normal, accepted by citro3d and fetched correctly;
- a retained `C3D_BufInfo` over the game's own 16-byte `TGfxVtxN64` stride works, when built as
  **three separate `BufInfo_Add` rows** (`base+0` perm 0, `base+8` perm 1, `base+12` perm 2). A single
  packed 3-attribute row would declare 14 B and silently misread every attribute after position by 2 B,
  because `TGfxVtxN64` has a pad at +6;
- `C3D_DrawElements` with the game's own 16-bit index list;
- the MVP compose: `mp` is column-major and PICA uniform rows are row-major, so transpose, then
  `out.x = G.row1`, `out.y = -G.row0`, `out.z = 0.5*(G.row2 - G.row3)`, `out.w = G.row3`
  (the `0.5*(z-w)` is the N64 `z-w`/2 convention folded with PICA's `[-w,0]` clip range).

## The measurement, and the three false negatives that had to be cleared first

1. `AttrInfo_AddLoader()` returns the **assigned attribute index** (0, 1, 2). Testing `== 0` reported
   `attr layout REJECTED` for a valid layout. → log the raw return values.
2. `C3D_TexEnvColor()` is **ABGR8**: `0xFF00FFFF` is *yellow*. The pixel check looking for magenta was
   therefore looking for a colour the probe never drew.
3. citro3d's **default TEV stage is MODULATE(TEXTURE0, PREVIOUS, ...)** — on a target whose texture
   units still hold scene content, the tag colour gets multiplied into the scenery and reads as "no
   probe". Stages 1..5 must be forced to `GPU_REPLACE(GPU_PREVIOUS)`.

Each of those would have been an unexamined "it doesn't work" conclusion.

## Why the top target still shows nothing (leading hypothesis)

The probe **swaps citro3d state blocks mid-frame**: it installs its own `C3D_AttrInfo` and
`C3D_BufInfo` via `C3D_SetAttrInfo` / `C3D_SetBufInfo`, draws, then restores the game's. That is
precisely the operation the two known 3DS hazards describe:

- `citro3d-bufinfo-edits-after-the-first-draw-are-never-sent`
- `citro3d-vertex-buffer-lazy-read-no-mid-frame-overwrite`

The Fast3D backend, by contrast, never swaps blocks — it mutates the single global
`C3D_GetAttrInfo()` / `C3D_GetBufInfo()` once at init and leaves them alone. If `Set*Info` is
effectively send-once, our draw executes with the *game's* attribute format against *our* 16-byte
s16 buffer → garbage positions → entirely clipped.

Not confirmed (it needs citro3d's source, which is not in devkitPro — headers + `.a` only), and the
bottom-screen success argues part of the state does reach the GPU, so treat this as the leading
hypothesis with one unexplained half.

## Consequence for design (this is the useful part)

3DS-3b must not swap state blocks, and must not draw at record time:

- **append** native vertices to gfx_citro3d's own VBO (`sVbo`) and reuse the **single global** AttrInfo
  and BufInfo, rather than installing private ones;
- **queue** the native draw as an entry in the `DrawCmd` stream so `replayRange` executes it in order.
  `gfx_pc.cpp:3433` calls `tgfx_native_replay(...)` during *record*, so a `C3D` draw issued there lands
  before every replayed Fast3D command — native world geometry would sit under the sky and HUD.

That is why `tgfx_native_draw_supported()` stays 0: an ordering reason, not a capability reason.

## Also worth keeping

The probe is a *shape*, not a screenshot: a **full-screen quad cannot test rotation direction** (it maps
onto itself under any 90° rotation), so the probe draws a **half-screen band** — `x_obj ∈ [-1024,0]`
must appear as the top half. One run then tests the compose and the viewport mapping together.

Tag colour, z placement and stage pass-through live in `tgfx_c3d_probe_draw()`
(`port/src/tgfx_c3d.c`), armed only by `turok.cfg nativedrawprobe 1`.
