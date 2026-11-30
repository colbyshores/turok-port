# 3DS-6 / iter 148 — the sampled texel, the CPU prediction, and the pixel map that was mirrored

**Box state: 3DS-6 still OPEN** (device parity `mae 6.0475`, unchanged; this iteration changes no rendered
pixel — the only source edits are a `debug 1`-only census and, at the end, a one-sign correction to a
surveying constant). But three things that every 3DS-6 verdict since iter 142 silently depended on are now
measured rather than assumed, and one of them was wrong.

---

## 1. What iter 147 handed over, and why the probe had to be the sampler's own arithmetic

iter 147 ended with `tpp = 0.85, 0.21` texel per capture pixel on the patch and a self-consistent texcoord
transform (`sc/q = 1/(32·32)`, `bias = 0.5/32`), which retired fetch *quality* on that rect: at ≤1 texel/px
every bilinear tap comes from level 0, so no mip level and no filter choice can lose energy there. What is
left is *which* texel.

The first cut of the probe read the texel at `floor(ts·pw), floor(tt·ph)`. That is the wrong instrument for
this surface, and the device said so immediately:

```
txl=313929@0,0     <- clamp to texel 0
stp=-0.0439,-0.8148
```

The measured texcoord is **negative on both axes** and the surface is **REPEAT-wrapped**
(`[tgfx3ds] wrapc … nonrepeat=0 of 60`), so the sampler reads the wrapped coordinate while an index-space read
reports texel 0 of a texture whose sample actually sits at texel (30,5). An instrument that answers a
different question is exactly the failure this counter family exists to avoid, so the probe was rewritten as
the sampler's own arithmetic (`port/src/tgfx_c3d.c`, `c3d_texel_sample`):

* texel-space centre `ts·pw − 0.5` / `tt·ph − 0.5` (bilinear's half-texel convention),
* a 2×2 tap set, each tap through the Morton tiling inverse (`c3d_texel_word`, `c3d_tile_rgba8`'s order term
  for term, then `c3d_rgba_to_abgr` — its own inverse — to source channel order),
* per-axis wrap by the **plan's own** mode (`c3d_wrap_texel` over `plan.wrap_s/.wrap_t`), so a REPEAT,
  MIRROR or CLAMP material each gets what the RDP asked for,
* a bilinear blend; `0` returned for an ABSENCE (no texture / no GPU image) so a missing sample can never be
  read as black.

Two more lanes ride the same census line, because both were named by earlier iterations and never printed:
`cn` — the interpolated shade lane at the same pixel (the EXPANDED per-vertex `cn` bytes, perspective-correct
on the barycentrics), and `fogc` — `plan.fog_rgba` as `0xRRGGBB`, the colour the appended fog stage mixes
toward (iter 139 named the quantity; `fa == fc` only ever said the two arms agree on the *factor*).

## 2. The measurement

One device boot, frame lock kept (`warp 2000`, `capture_frame 300`, `native s1,s2,s3,s4,s5,s7`,
`nativedrawprobe 0`, `BOOT_OK`). `nativedrawprobe 0` is byte-neutral: the capture is `cmp`-identical to
`/tmp/iter147_B.ppm` and `mae 6.0475` reproduces exactly, so this is the same frame every 3DS-6 number came
from.

```
[tgfx3ds] patchc f=9660 cov=2 rect=0,280,44,320
  0:mat=10/cc=12/lit=0/sh=0.000/z=-0.00324/zw=0.993502/fa=163.6/fc=163.6/fg=1
    /stp=-0.0439,-0.8148->0,0/tpp=0.85,0.21
    /txl=484b39@30,5/pred=4d4e3d/cn=255,255,254/fogc=505040
  1:mat=11/cc=12/lit=0/… (identical: the coplanar pair) … /txl=484b39@30,5/pred=4d4e3d …
```

Reading it:

* **the sample is `0x484b39` = (72,75,57)**, taken at base texel (30,5) of a 32×32 texture with the
  coordinate wrapped — i.e. the decode/tiling/upload path yields a real texel and the wrap now matches the
  sampler;
* **`cn = 255,255,254`**: this pair is unlit and its vertex colour is white, so the draw's output before fog
  IS its texture. There is no shade multiply to hide a difference in;
* **`fogc = 0x505040` = (80,80,64)** and `fa = 163.6` ⇒ the appended stage mixes 64.2 % of the way to that
  colour;
* therefore `pred = 0x4d4e3d` = (77,78,61) — the CPU model of the pixel: bilinear sample × shade, then mixed
  toward `fogc` by `fa`.

## 3. The prediction's first use is a range test, and it kills the rect's attribution

A 64 %-toward-(80,80,64) mix has a hard ceiling: every pixel of that draw satisfies
`out ≤ 0.358·255 + 0.642·80 = 143` in R (and 143 / 127 in G / B). So the model can be tested against an
*image* without any reference image at all:

| capture coord | arm A (Fast3D reference) | arm B (native) | verdict |
|---|---|---|---|
| `(22,300)` — the rect's centre under the iter-142 map | `185,142,91` | `104,63,27` | **A is above the mix ceiling** (185 > 143) ⇒ the reference pixel there cannot be this fogged surface |
| `(218,300)` — the same point mirrored in capture-x | `81,80,64` | `75,73,60` | both within 6 of `pred = 77,78,61` |

The residual's own profile agrees, and says the same thing about which edge is which. Per-column `mae` over
the whole frame (`iter130_A` vs `iter148_B2`):

```
capture x   0- 59 : 10.0 - 12.1      <- the heavy band
capture x  60- 99 :  5.5 -  8.5
capture x 100-195 :  3.6 -  4.8      <- interior
capture x 196-239 :  3.8 -  4.6      <- the edge the census's owners actually cover
```

So the draws the census names as "the band's owners" cover the **quiet** edge, and the heavy edge — the one
every `mae 10.8 / sd 33.6` figure since iter 134 was measured on — has never had an owner named.

## 4. Root cause: one sign in the NDC→capture map, wrong since iter 142

The census projects a draw into capture pixels itself. The map it used was

```
capture_x = (0.5 + 0.5*ny)*240      capture_y = (0.5 + 0.5*nx)*400
```

The `capture_y` half is right; the `capture_x` half is **mirrored**. Two independent derivations:

1. **Source.** `buildTransform` (`port/fast3d/gfx_citro3d.cpp:2496-2501`) sets `out.x = +in.y` and
   `out.y = −in.x`, and `applyViewport` (`:2843-2851`) maps `portrait-X ← landscape-Y` and
   `portrait-Y ← TOP_H − (landscape-X)`. Portrait-x therefore runs *against* `+ndc_y`, so
   `capture_x = (0.5 − 0.5·ny)·240`.
2. **Artefact.** §3: the prediction matches at the mirrored coordinate and is physically impossible at the
   assumed one.

The iter-142 note justified the old sign with "the near-ground band sits at capture x<34, i.e. the bottom 32
rows of the panel, so `capture_x = 0 ↔ ny = −1`". That is an **assumption about which panel edge is near**,
not a measurement, and it is the assumption that is wrong. Corrected in place, with the two derivations
written beside the constant (`port/src/tgfx_c3d.c`, the `C3D_VMRECT_X0` block comment), and the three
projection sites (`c3d_census_patch`'s centre, the band/`vmd` census, the `ownermap` lattice) now all use
`(0.5 − 0.5*ny)`.

**What this re-reads in the record** (contradiction recorded, not overwritten — the earlier notes stand as
written):

* iters 134/139/143-147 measured the residual on rects in *capture* coordinates, which is unaffected — `mae`,
  `sd`, the fog ablation and the stage ablation all stand;
* iters 142/144/145/147 *attributed* those rects to draws, and that attribution is ~180° wrong about the
  screen: the coplanar unlit `mat 10`/`mat 11` pair, the `tpp ≤ 1` measurement, and "the lit pair is off the
  patch" describe draws that cover the quiet edge. They are true statements about *those draws*; they are not
  statements about the heavy band.

## 5. What is retired and what is live

* **Retired (measurement, not argument):** the texel-fetch *content* question on the previously named
  owners — the upload/decode/tiling path returns a real texel through the sampler's own wrap, and the draw's
  pre-fog output is that texel (shade is white). Also retired: the hypothesis that those owners' fog colour or
  factor differ between arms (`fogc` and `fa/fc` are printed and agree).
* **Live, and now correctly aimed:** the heavy edge (`capture x < 60`) has no named owner yet. The corrected
  map puts the patch rect `0,280,44,320` on `ny = +0.8167, nx = +0.5`, i.e. *on that edge*, so the next boot
  is a one-grep test: the new owners' `pred` must land on the pixels actually there.
* **Not claimed:** that the corrected map alone changes any pixel (it does not — no draw state is touched), or
  that the residual's mechanism is now known.

## 6. The lesson worth keeping

A census that projects geometry into *captured* image coordinates is a measuring instrument aimed by a
transform, and a sign error in that aim is invisible in every number it produces: the population counters
still fire, the rect statistics still compute, the owner lines still name *some* draw. It stayed invisible for
seven iterations because each check that was done on it tested something symmetric — "the band is at one
edge", "the cells are at the other edge", "both poles, since the rotation does not name the edge". A
self-predicting probe (predict the pixel's value from the draw's own state, then ask *where* that value is)
is what turns the aim itself into a measurement; do that before attributing any residual to a draw.
