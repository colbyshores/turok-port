# P1 `map`: the covering triangle is identical on both arms — the residual is the TEXGEN uv, which is off by a factor of 65536 and then by half a texel

**Iteration 88. Seam: S2 (texgen / `MATERIAL_REFLECT_MAP` uv staging). Result: `particles` and
`w6000` cross the coverage gate; `map` improves but does not yet pass.**
One code change (`port/src/tgfx_gl.c`, two sites + the VS text), no game-source edit.

## 1. The probe iter 87 named, built on both arms

Iter 87 ended with a named experiment: *the covering triangle's three vertices on both arms — same
three ⇒ the mesh builder's staged `Vtx.tc` is the bug; different three ⇒ a partition/over-draw
question (9 tris vs 20, coplanar).* That probe now exists on both sides:

| arm | function | what it prints |
|---|---|---|
| reference | `port/fast3d/gfx_opengl.cpp:1006-1036` `gfx_opengl_gbiwatch` | per covering triangle: `z`, `z24`, the three barycentric weights, **the perspective-correct interpolated normalised uv (`v[4],v[5]`)**, and each vertex's NDC |
| native | `port/src/tgfx_gl.c:1715-1815` `pixwatch_cover` | the same five things with the same expressions (live `s_vp`, half-pixel centre, `1e-3` edge slack, `Σλ·q/w / Σλ·1/w`) |

The native probe reads the fan that was **actually submitted** (`s_wclipv`/`s_wnclip`, stashed at
`tgfx_gl.c:2325` before the per-draw reset) rather than recomputing mesh×MVP: with
`TUROK_NATIVE_NEARCLIP`/pre-projection the submitted geometry is the CPU clip fan, so a recomputed
coverage test would test geometry GL never saw. A `NONE` line carries the population's own NDC box so
a miss is localisable ("the geometry is not here" vs "it is here and no triangle contains it").

## 2. The answer: the same three vertices, at the same depth, sampling different texels

`map`, frame 200, px (320,300), 640x480, `TUROK_WARP=0 TUROK_FAKEINPUT=10`
(`TUROK_GBI_WATCH=320,300 TUROK_GBI_WATCH_FRAME=200` / `TUROK_NATIVE_WATCH=…`):

```
reference  #2 t2[z=671.009244541 z24=2667731770 l=0.1905/0.2820/0.5275
                 ndc=(-0.0162,-0.2360)(-0.0035,-0.2946)(0.0107,-0.2352)]  pixel (112,96,68)
native     cover M101 t7 k=clip n=20 z=671.009244541 z24=2667731770
                 l=0.1905/0.2820/0.5275 ndc=(-0.0162,-0.2360)(-0.0035,-0.2946)(0.0107,-0.2352)
```

z to nine decimals, `z24` to the unit, the three barycentric weights and all six NDC coordinates
agree. **It is the same triangle, rasterising at the same pixel.** The partition/over-draw reading of
iter 87 is dead, and so is the "the mesh builder staged a wrong `Vtx.tc`" reading: the positions are
byte-identical, so the staged vertices are the same vertices.

What did *not* agree was the uv interpolated at that pixel:

```
reference  uv=0.854419,0.577403
native     uv=0.000013,0.000009      ← ratio 65536, and the reflect map samples texel (0,0)
```

The material is `fl=0000000f` = `FOG|LIGHTING|CULL_BACK|TEXGEN`, and the probe's new `uvbranch` line
confirms both conditions of the texgen branch are live on the native arm: `tgflag=1 tgvalid=1
mattexgen=1`. The reference's `geo=00072205` has `G_TEXTURE_GEN` (`0x40000`) set
(`lib/ultralib/include/PR/gbi.h:358`), so both arms take their texgen path — they just scale it
differently.

## 3. The defect: `tex_scale` carries a `/65536` that only the texcoord path is entitled to

The material's uv scale is staged as

```c
tex_scale_s = ((float) multU / 65536.0f) / 32.0f / texW;     // geometry.c:829-831
```

with `multU` replaced by `1 << (6 + widthShift)` for a reflect map (`geometry.c:822-827`,
mirroring `DrawSection`'s own override). The `/65536` is correct **for the ordinary texcoord path**,
because the interpreter supplies that factor itself:

```
LoadedVertex.u = (tc * sc) >> 16        // gfx_pc.cpp:1524 — the >>16 IS the /65536
u (normalised) = (u/32 - uls/4 + 0.5) / tex_width     // gfx_pc.cpp:2163-2191
```

The **texgen path has no `>>16`**:

```c
U = (int32_t)(dotx * rsp.texture_scaling_factor.s);   // gfx_pc.cpp:1710-1717
```

`texture_scaling_factor.s` is the raw `multU` (2048 here, printed `sc=2048,2048` at
`gfx_opengl.cpp`'s `mat` line). So the correct normalised reflect-map uv is
`dotx·multU/(32·texW)` = `dotx · tex_scale · 65536`, and the native stage was computing
`dotx · tex_scale` — a factor of 65536 small. On a 32×32 texture every fragment therefore sampled
texel (0,0), which is why iter 86 measured the map surface as *a uniform ~0.54 same-hue scale*: a
radially-falloff texture's dark corner, exactly as the ratio (63/116 = 0.543) said.

The same `<<16`-worth of factor was missing in **two** places, and both had to change because the
clipped/pre-projected path computes uv on the CPU while the ordinary path computes it in the VS:

* VS texgen branch — `port/src/tgfx_gl.c:282-290` (`v_uv = … * 0.25 * u_texScale * 65536.0`)
* `clipv_uv` texgen branch — `port/src/tgfx_gl.c:2086-2100`

The shader's old comment claimed `tex_scale` "already carries the reflect-map `1<<(6+widthShift)`
override". It does — and it also carries `/65536`, which is the part that must not be there.

## 4. The second half: the linear-filter half-texel also applies to generated uv

After the `* 65536` the two arms agreed to a residual of **exactly `0.015625` = `0.5/32`** — half a
texel of a 32-texel texture:

```
reference  uv=0.854419,0.577403
native     uv=0.839301,0.562075      (Δ = 0.015118 / 0.015328)
```

The reference adds `u += 0.5` in U units before the `/width` normalisation whenever the tile is not
point-filtered (`gfx_pc.cpp:2187-2191`) — i.e. a `0.5/texW` bias on the normalised coordinate, which
is exactly what `u_uvBias` / `biasS,biasT` already are (`tgfx_gl.c:227`). The texgen branch of both
paths skipped that bias. Adding `+ u_uvBias` / `+ biasS,biasT` closes it:

```
reference  uv=0.854419,0.577403
native     uv=0.854926,0.577700      (Δ = 5.1e-4 / 3.0e-4, i.e. 1.6% of a texel — rounding)
pixel      (112,96,68) vs native (112,97,68)      ← one unit in green
```

## 5. Measured effect (`tools/golden_ab.sh --only map,particles,w6000 --mask all`)

| scene | before (mae / bad_pct) | after (mae / bad_pct) | gate |
|---|---|---|---|
| `particles` | 1.48 / **0.5804 %** FAIL | 1.37 / **0.2923 %** PASS | mae ≤ 2.0 and bad_pct ≤ 0.5 % |
| `w6000` | 0.66 / **0.5413 %** FAIL | 0.62 / **0.4043 %** PASS | PASS |
| `map` | 0.90 / **0.9756 %** FAIL | 0.77 / **0.6784 %** FAIL | still over |

Two of the three scenes that shared the "self-illuminated world surface" residual family now pass the
visible-coverage gate on a single change, which is the corroboration that the texgen uv was their
common cause (`G_CC_ROB_SELFILLUM_TEXTURE` surfaces are the reflect-mapped ones). `map` improves on
both metrics but keeps a residual that is now a *different*, smaller one (worst pixel is one unit off,
not a 0.54 scale), so it needs a fresh attribution rather than more texgen work.

## 6. What this retires

* **"The two arms sample disjoint uv regions"** (iters 86-87) — the strongest reading of that
  observation is now confirmed but its cause is identified: disjoint because one arm sampled only
  texel (0,0). The spans printed by `uvfetch`/`U=` are the *staged* `Vtx.tc`/`tc*sc>>16`, which a
  texgen draw never uses for the fetch, so those two fields are **not** the fetch input on a
  reflect-mapped material. Printing them side by side against a texgen draw is a category error.
* **"Partition / over-draw in `map`"** — refuted by the identical triangle.
* **the `map`-`particles`-`w6000` coupling** — explained and closed.

## 7. Next (P1)

1. Re-attribute the `map` residual at px (320,300): it is now ONE unit in green at a pixel whose
   material, texture, depth, zw and uv all agree. That is texel-decode / interpolation rounding
   territory, not staging; the `[watch]`/`[gbiwatch]` pair now agree closely enough that the next
   probe should compare the **decoded texel** (`tex=… h=…`) rather than any uv field.
2. Sweep for the same category error elsewhere: any reflect-map surface whose material was built by a
   path that does not go through `geometry.c:822-831` would still be 65536-off. Grep
   `MATERIAL_REFLECT_MAP` consumers.
3. `map` at other frames / the remaining `bad_pct`: check whether the residue is still one draw.
