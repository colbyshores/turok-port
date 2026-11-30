# 3DS-6 iter 184 — the reference arm now carries a per-draw binding census (`[gbdraw] thb=`), and the two arms finally share one text identity

**Iteration 184. Branch `experimental/gbi-free`. `tgfx_c3d.c.o` + `gfx_citro3d.cpp.o` compile clean on
`arm-none-eabi` (both are 3DS-only TUs; the PC build does not compile them, so it is untouched). No default
changed, no box ticked — this is the *reference-side* half of the instrument iter 183 built the native half of.**

## §1 The two corrections that set this unit (both are iter-183's, restated because they change what "next" means)

Iter 183 §5 named its follow-up as "add the matching `th` to the reference's per-batch line (`[gbiwatch]` in
`gfx_opengl.cpp`), then diff one frame-locked pair's `natdraw th=` vs `gbiwatch th=`". Both halves of that
pointer are wrong for the **3DS-6** residual, which is a 3DS *device* pair:

1. **The reference arm is not `gfx_opengl.cpp`.** The 3DS-6 reference arm is `native 0` = Fast3D **on 3DS** =
   [`gfx_citro3d_draw_triangles`](../port/fast3d/gfx_citro3d.cpp). `gfx_opengl.cpp` is the PC leg — it is not
   compiled into the 3DS build at all ([`Makefile.3ds:136`](../Makefile.3ds) lists
   `gfx_pc.cpp gfx_cc.cpp gfx_citro3d.cpp` as `PORT_CXX`; `gfx_opengl.cpp` is absent). Adding `th` there would
   instrument a binary that never runs on the device under test.
2. **`[gbitx]` does not print a content hash.** Iter 183's phrasing ("the exact identity the reference's
   `[gbiwatch]`/`[gbitex]` pair is diffed against") implied the reference already carried one. It does not:
   `[gbitx]` ([`gfx_citro3d.cpp:1596`](../port/fast3d/gfx_citro3d.cpp)) prints the four per-channel **byte
   sums** (`r= g= b= a=`) of the decoded RGBA32. A sum is not an identity — two different textures with the
   same total red cannot be told apart, and a bound slot cannot be named by a sum at all.

So the reference arm had **no per-draw content identity comparable to `natdraw th=`**, and the unit this
iteration actually had to build was that identity — not a `gfx_opengl.cpp` edit.

## §2 Why the native `th=` could not simply be re-used on the reference side (the real blocker)

Native `th=` = `C3dTex.hash` = the `content_hash` argument passed to
[`tgfx_tex_create`](../port/src/tgfx_c3d.c:942), which is the FNV the **text loader** computed over a key that
includes the source **format** (`m_Format`, `m_WidthShift`, `m_HeightShift`, `nBitmap`, `nPalette`) *and* the
decoded bytes. The reference arm (`gfx_pc.cpp`'s importer → `gfx_citro3d_upload_texture(rgba32,w,h,...)`) never
receives that format key — it gets only the already-decoded RGBA32 and the two dimensions. So it cannot
reproduce the loader's hash *by construction*; an exact match against `natdraw th=` was impossible regardless
of what value was bound.

The fix is a **bytes-only** identity both arms can compute from data they both already hold:

```
FNV-1a 64 over:  w  |  h  |  w*h*4 decoded RGBA32 bytes          (returns 0 for a missing/empty texture)
```

Iter 170/171 already proved both arms decode the retail cart's textures to **byte-identical RGBA32** on the
same device build, so this bytes-only hash is equal **iff the two arms bound the same decoded content to a
draw** — exactly the question iter 182's "56 % fine-band is different content" split put on the table.

## §3 What landed (two files, both surfaced only under `debug 1`, play build byte-identical)

Native ([`port/src/tgfx_c3d.c`](../port/src/tgfx_c3d.c)):
- `C3dTex.bhash` — the bytes-only hash, stored at create via a new `static uint64_t c3d_bytes_hash(w,h,texels)`
  ([`:931`](../port/src/tgfx_c3d.c)). Computed for every created texture (not behind the censuses's `s_txn<1500`
  cap) so the per-draw line always has it.
- `natdraw` now prints `thb=%016llx` beside the existing `th=%016llx` (`:3067`), same `th=0 ⇒ thb=0` no-texture
  convention.

Reference ([`port/fast3d/gfx_citro3d.cpp`](../port/fast3d/gfx_citro3d.cpp)):
- `static uint64_t sTexBHash[TEX_POOL_SIZE]` — parallel to `sTexFiltLinear`, cleared in
  `gfx_citro3d_new_texture` (`:1052`) so a recycled slot cannot carry a stale identity.
- `gfx_citro3d_upload_texture` computes the **same** FNV-1a-64 over `(width,height,rgba32)` and stores it
  (`:1635-1649`), gated on `g_cfg_debug`, *not* capped by the `s_gbn<3000` census — every bound texture needs
  its identity available.
- New `[gbdraw] o= f= tex= tex1= thb= sh=` line in `gfx_citro3d_draw_triangles` (`:1996-2016`): per frame draws
  ordinal `o` = `sCmdCount`, frame clock `f` = `sBakeFrame`, the bound pool ids, `thb` from `sTexBHash[tex0]`,
  and the shader id. Capped at 24 lines/frame via `sGbDrawLog` (reset alongside `sCmdCount` in the frame
  reset, `:3742`), and it fires only when `g_cfg_debug`.

The two hashes are identical functions — verified side-by-side:
`x = 1469598103934665603; x^=w; x*=1099511628211; x^=h; x*=…; for k in 0..w*h*4: x^=byte; x*=…` on both sides
(native casts `w`/`h` through `(uint32_t)`; the reference's `width`/`height` are already `uint32_t`, so the
folded words match for the positive dimensions both call sites use).

## §4 What it makes decidable (and what it does NOT, honestly)

With both arms printing `thb` for the same draw ordinal in a frame-locked pair, the next boot answers one
bounded question per line: **does the reference bind the content the native arm bound to draw #k?**

- `natdraw thb=X` and `[gbdraw] thb=X` at the same draw ⇒ *binding is exonerated for that draw*; any residual
  there is a sampling/state effect, not a wrong texture.
- `thb` differs, or one side is `0` ⇒ *the arms disagree on which texture reached the draw* — the "different
  content" mechanism iter 182 measured becomes a named draw instead of a band statistic.

Two caveats this instrument does **not** resolve, both already known:

1. **Draw-ordinal alignment across the two arms is not proven equal yet.** The native arm batches by material
   and the reference by DL flush; `sCmdCount` and the native `matIdx` are not guaranteed to advance in lockstep.
   The first boot with this census will *show* whether they align draw-for-draw, or whether the comparison has
   to match on `(thb, sh, tex)` multiset per frame instead of on `o`. That is the next measurement, not a
   claim.
2. **It is a Mandarine/device `debug 1` log, not a hardware-oracle verdict.** As with every 3DS-6 finding, the
   instrumentation is admissible; the *parity verdict* still needs the real 3DS. Mandarine remains an
   iteration tool, per the standing rule.

## §5 NEXT (named, one boot)

Boot one frame-locked pair on the device with `debug 1` — arm A `native 0`, arm B `native s1,s2,s3,s4,s5,s7` —
at the standing row (frame 300, `warp 2000`), then align the two logs:

- If `[gbdraw] o=k` and `natdraw`'s k-th line share a `thb` for the world draws ⇒ **binding is exonerated**;
  the residual is the per-draw state/sampling surface (the undeclared `uv_quant`/quadratic-scale interpolant
  named in iter 181 §5 is the standing candidate).
- If they diverge at a specific `o` ⇒ dump the two textures' `[nattx]`/`[gbitx]` census lines for that `thb`
  and identify the content the reference bound where the native bound another — the fine-band mechanism
  becomes a named draw.

Only after either outcome is a default changed; this iteration changed none.
