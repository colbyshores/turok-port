# The `map` residual was the MIP PATH — the native arm always sampled the mip chain while the reference honours a per-draw texture-LOD bit

**Status:** RESOLVED. `map` 0.77 / 0.6781 % FAIL → 0.32 / 0.0000 % PASS; full `--mask all`
suite 11/11 PASS with bad_pct = 0.0000 % on every scene. This is a real sampler-parity fix,
not the aliasing MINFILTER probe from iter 92.

## The measurement that located it

Iter 92 left the `map` residual as `mae 0.77 / bad_pct 0.6781 %` (the last scene over the
`mae ≤ 2.0 && bad_pct ≤ 0.5 %` gate) and named the next probe: make the *reference* arm
mip-less as well, behind a lever, and compare against the native no-mip arm.

Two levers were added (both diagnostic, default-inert):

- `TUROK_GBI_NOMIP=1` — `turokGfxInit` calls `gfx_set_mipmap_filter(MIPMAP_DISABLED)`
  (`port/src/turok_gfx.c`, after `gfx_init`). On the GBI arm this collapses the per-draw min
  filter to `GL_LINEAR` (level 0) — `port/fast3d/gfx_opengl.cpp:782-783`
  (`mipmaps = mipmaps && (mode != MIPMAP_DISABLED); mip_idx = mipmaps ? mode : 0`).
- `TUROK_NATIVE_MINFILTER_OFF=2` — extends the native lever to `GL_LINEAR` min (bilinear, no
  mip), the exact twin of the reference's `MIPMAP_DISABLED` min filter (`port/src/tgfx_gl.c`,
  applied at bind). `=1` remains `GL_NEAREST` (the aliasing probe); `=2` is the faithful twin.

**Matched A/A (same binary, both arms bilinear-no-mip):**

| capture | mae | bad_pct | max_delta |
|---|---|---|---|
| baseline `map` (both arms with mips) | 0.77 | 0.6781 % | 102.00 |
| `TUROK_GBI_NOMIP=1 TUROK_NATIVE_MINFILTER_OFF=2` | **0.37** | **0.0000 %** | **12.00** |

`bad_pct` went to **literally zero**. Every visible-difference pixel was a mip-level sample.
Because the fix is bilinear (not nearest), it is faithful — not aliasing.

## Root cause (exact)

The reference's per-draw mip decision is the `G_TL_LOD` bit of `other_mode_h`:

- `port/fast3d/gfx_pc.cpp:3200` — `rdp.tex_lod = (rdp.other_mode_h & G_TL_LOD) != 0;`
- `port/fast3d/gfx_pc.cpp:2088` / `:945` — `set_sampler_parameters(i, linear_filter, cms, cmt, rdp.tex_lod)`
- `port/fast3d/gfx_opengl.cpp:774-789` — min filter = `mipmaps ? min_filters[ft][mip_idx] : GL_LINEAR`;
  with `tex_lod == false` → `GL_LINEAR` (level 0), with `true` → `GL_LINEAR_MIPMAP_LINEAR`.

Turok emits `G_TL_LOD` (mips **on**) ONLY for `MM16RGBA` sections:

- `src/PR/tengine/geometry.c:1103` — `gDPSetTextureLOD((*ppDLP)++, G_TL_LOD);` (inside
  `if (... m_Format == TEXTURE_FORMAT_MM16RGBA)`)
- `src/PR/tengine/geometry.c:1522` — `gDPSetTextureLOD((*ppDLP)++, G_TL_TILE);` (restores LOD **off**
  at the end of that same `MM16RGBA` section)
- `src/PR/tengine/dlists.c:47` — `gsDPSetTextureLOD(G_TL_TILE)`, the startup DLL seeds LOD **off**.

So every non-`MM16RGBA` section draws with `tex_lod == false` → the reference samples **level 0
bilinear**, never a mip level. The native material key (`port/include/turok_gfx.h`) had **no**
LOD field, so `tgfx_bind_material` (`port/src/tgfx_gl.c`) unconditionally set
`GL_LINEAR_MIPMAP_LINEAR` for every textured draw. On any minified, alpha-tested cutout the mip
sample yields a *different alpha* than level 0 → the coverage rule
(`c.a > 0.19`, `port/fast3d/gfx_opengl.cpp:539`) discards a different set of edge fragments →
the one-pixel-wide edge population that iter 73 measured as ~80 % of the failing pixels.

This also reconciles iter 91 ("the residual is the alpha fed to the edge rule, not the rule"):
the alpha *was* wrong — but because it was sampled from a mip level, not because the threshold
was wrong.

## The fix

Publish the LOD bit into the material key and honour it in the native GL backend:

- `port/include/turok_gfx.h` — new `TGFX_MF_NO_MIP = 1u << 12`.
- `src/PR/tengine/geometry.c` (`turokMaterialFromSection`, PLATFORM_PORT) — set
  `TGFX_MF_NO_MIP` when the section's texture format is **not** `TEXTURE_FORMAT_MM16RGBA`
  (mirroring the emit at `geometry.c:1103`/`:1522`; the `dlists.c:47` default makes the resting
  state LOD-off, so the rule is exactly `format != MM16RGBA`).
- `port/src/tgfx_gl.c` (`tgfx_bind_material`) — when `TGFX_MF_NO_MIP`, set min filter to
  `GL_LINEAR` (level 0) instead of `GL_LINEAR_MIPMAP_LINEAR`. `MM16RGBA` sections keep the mip
  chain.

## Full-suite result (same binary, `--mask all`, no levers)

| scene | mae | bad_pct | max_delta | verdict |
|---|---|---|---|---|
| w0 | 0.91 | 0.0000 % | 18.00 | PASS |
| w0-nohud | 0.93 | 0.0000 % | 18.00 | PASS |
| w2000 | 0.95 | 0.0000 % | 12.93 | PASS |
| w6000 | 0.05 | 0.0000 % | 20.10 | PASS |
| w8000 | 1.14 | 0.0000 % | 18.00 | PASS |
| pause | 0.73 | 0.0000 % | 18.00 | PASS |
| map | **0.32** | **0.0000 %** | 13.84 | PASS |
| sun | 0.32 | 0.0000 % | 15.00 | PASS |
| tint | 0.33 | 0.0000 % | 11.98 | PASS |
| fx6000 | 0.04 | 0.0000 % | 1.00 | PASS |
| particles | 1.13 | 0.0000 % | 18.29 | PASS |

11/11 PASS; **bad_pct = 0.0000 % on every scene** — zero pixels differ visibly anywhere.
`diff_pct` (a retired diagnostic) stays 40-79 % — the imperceptible sub-2-LSB per-channel
dithering that Fast3D's float path and Turok's fixed-point shade never match bit-exactly.

## Lessons

1. **A sampler's filter is per-draw state, and it was the last unmodelled per-draw bit.** The
   native path captured texture, combine, render mode, alpha-test, wrap, point-filter — but not
   the *mip/LOD enable*. A Fast3D→native port must mirror `rdp.tex_lod` (the `G_TL_LOD` bit), not
   assume "textured ⇒ mips". It cost the entire P1 world-parity residual.
2. **The honest way to prove a mip hypothesis is a matched no-mip A/A, not a nearest-point
   probe.** Iter 92's `MINFILTER_OFF=1` (nearest) *passed* but by aliasing, which is not a fix.
   Forcing BOTH arms to the same faithful sampler (bilinear-no-mip) and getting `bad_pct = 0.0000 %`
   proves the residual was the mip path and that the bilinear fix is exact.
3. **The emit sites are the contract.** The rule `NO_MIP = (format != MM16RGBA)` is read straight
   off `geometry.c:1103/1522` + `dlists.c:47` — no guessed inheritance state needed, because the
   game only ever toggles LOD within an `MM16RGBA` section and always restores it.
