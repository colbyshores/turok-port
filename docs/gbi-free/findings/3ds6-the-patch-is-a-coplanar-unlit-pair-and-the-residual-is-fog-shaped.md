---
title: "3DS-6 — the patch's depth winner is a COPLANAR UNLIT PAIR (mat 10/11, exact z tie) and the residual's form is a fog mix, not a lit amplitude"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 145
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, fog, depth, census, instrument]
---

# 3DS-6 — the patch is a coplanar unlit pair, and the residual is fog-shaped

**Box still NOT ticked** (device parity `mae 5.9146` at iter 144, unchanged; no image arm was taken this
iteration). What this iteration buys is the answer to iter 144 §5's *named* question — **which draw owns the
patch `0,280,44,320` at the depth-test winner** — and, with it, the retirement of the last mean-fitted family
and a form-matched replacement that comes with a decisive one-boot probe.

## 1. The probe (one boot, and its line is stable across the whole run)

iter 144 §5 asked for "a second rect on the `vmrect` census printing the owning material of every draw whose box
covers it". The box was never the question: five materials' bboxes cover the rect, so a bbox test cannot name a
winner. **The triangles can.** The census already walks the EXPANDED per-index vertex array (`s_exp`, stride 10,
`tgfx_c3d.c:2943-2953`), so a triangle's three corners are consecutive and a point-in-triangle/barycentric test of
the rect's centre is available with no new state — and `z_ndc`, which the hardware interpolates linearly in window
space (GL spec), decides the winner exactly as the PICA's compare will.

Built as `c3d_census_patch` (`tgfx_c3d.c:2790-2845`), noting the four nearest *covering* materials
(`c3d_patch_note`, `:2757-2788`), and reported on a new `patchc` line (`:2988-3010`) beside the per-draw shade the
same draw's `c3d_census_shade` call just computed — so iter 144 §5's two branches are decidable in one boot.

One boot (`turok.cfg` `warp 2000`, `capture_frame 300`, `debug 1`, `BOOT_OK`, `tools/ralph_emu_check.sh
--no-build --capture-out /tmp/iter145_A.ppm`) — **identical on every census of the run** (`f=9060 … 9900`, 15
report lines, no exceptions):

```
[tgfx3ds] patchc f=9840 cov=4 rect=0,280,44,320
   0:mat=10/cc=12/lit=0/sh=0.000/z=-0.00324  1:mat=11/cc=12/lit=0/sh=0.000/z=-0.00324
```

and on a neighbouring frame, with the same two owners and the same z:

```
[tgfx3ds] vmrect f=9840 vm=6 of 60 native draws (capture px x 0..48 y 280..344 of 240x400)
[tgfx3ds] vmd #0 mat=10 cc=12 nst=3 fog=1 blend=0 at=0 lit=0 ... px=-20..47,153..676 verts=144 flags=00000005 t1=18600048
[tgfx3ds] vmd #1 mat=11 cc=12 nst=3 fog=1 blend=0 at=0 lit=0 ... px=-20..47,153..676 verts=144 flags=00000005 t1=18600048
[tgfx3ds] vmd #3 mat=34 cc=13 nst=3 fog=1 blend=0 at=0 lit=1 shade=0.477 ... px=7..59,229..466  verts=192 flags=00001007 t1=15138656
```

## 2. What that decides

1. **iter 144 §5's branch resolves to `lit=0`.** The patch's centre is covered by **two unlit** draws. The lit
   materials (`mat 34/35`, `cc=13`, `lit=1`, `shade≈0.48`) whose *bounding boxes* cover the rect **do not cover
   its centre** — no triangle of theirs passes the point test. So iter 141's "the shade is the ambient alone"
   story and iter 144's "if the owner is `mat 34` the suspect is the lit path's amplitude" are both **off the
   patch**: the lit path does not paint those pixels. This closes the family opened at iter 141.
2. **The two owners are the same geometry, staged twice.** `mat 10` and `mat 11` agree on px bbox
   (`-20..47,153..676`), NDC bbox, vertex count (144), texture handle (`t1=18600048`) and flags (`0x5` =
   `TGFX_MF_FOG|TGFX_MF_CULL_BACK`, i.e. fog on, no lighting, no clamp/mirror/texgen/point/alpha-mask) — they
   differ only in the material index. A coplanar duplicate: a border/overlap between two grid sections of the
   same ground surface, or the same section staged under two materials.
3. **The tie is EXACT, so the winner is draw ORDER, not depth.** z agrees to five decimals (`-0.00324`) for
   both, in every frame of the run. This matters because it makes the pair interchangeable: a divergence in draw
   order, or in the compare's tie-break, would flip the winner wholesale. Both arms use `GPU_LESS` for opaque
   (`tgfx_c3d.c:1519` `p->depth_func = dp_cmp ? GPU_LESS : GPU_ALWAYS`; reference
   `gfx_citro3d.cpp:2610-2618` "OPA/XLU (default) → LESS … so coplanar opaque surfaces keep the first-drawn
   pixel"), so **the tie is not flipped** and the residual is a *value* difference on the same surface — which is
   what iters 143/144 measured (means agree to 0.1-0.5, `sd` 33.6 vs 28.5).
4. **And the frame's fog is the PER-VERTEX path on 100 % of draws.** Same boot:
   `natfogc f=60 pervertex=60 perdraw=0 off=0 pre=60` (and `13/13`, `9/9` on the next two censuses). So the band
   is not the shade-alpha-fog fallback (`perDrawFog`); its fog factor rides `PRIMARY.a` from
   `tgfx_native.v.pica:209-216`.

## 3. The form-match: a fog mix with a slightly wrong factor explains the statistic exactly

iter 144 §4's statistic is: **means agree to 0.1-0.5 per channel while `sd` is 15.4 vs 17.1 in the band and
28.5 vs 33.6 in its worst corner.** Every retired hypothesis was mean-fitted, and none could produce that. One
mechanism produces exactly that ratio, for free:

```
out = mix(texel, fogColour, f)     ⇒  mean shifts by f·(fogColour − mean),  sd scales by (1 − f)
```

* band: `sd_B/sd_A = 15.4/17.1 = 0.900` ⇒ `f ≈ 0.10`
* worst corner: `28.5/33.6 = 0.848` ⇒ `f ≈ 0.15`
* the means stay put because the fog colour is within a few luma of that surface's own mean. The interpreter's
  ambient for the same frame is `ambc=4d4428` (77/68/40) and the patch is warm (101/70/36) — the same family, and
  a mix toward a colour 1-5 luma away moves the mean under the measured noise while cutting the contrast.

**And `tgfx_gl.c:1606-1613` already wrote down why the factor is that fragile:** Turok's fog is
`clamp(z/w · fog_mul + fog_offset, 0, 255)` with `(mul, off) ≈ (25600, −25344)`, i.e. `25600·(z/w − 0.99)`, so
**Δ(z/w) = 1e-3 = 25.5 fog units = 10 %** — the measured contrast loss to three digits. That note exists because
a sub-percent `z/w` difference is *normal* between two arms that reach the same matrix by different routes (the
native arm gets it from `dp4 mvp` in `tgfx_native.v.pica:105`; the reference gets `d->fog` from gfx_pc's CPU
clip-space z/w), and the fog is the one place where such a difference is amplified 25600×.

This is the first hypothesis whose *predicted form* matches the measured statistic (a pure contrast scale with a
pinned mean) rather than fitting the cells, and it is consistent with the oldest measurement in this file: iter 139
found the fog stage carries ~6 luma of the band, and iter 143's `sp2` (fog stage neutralised) made the band
*worse* (8.17 → 18.58) — i.e. fog's presence is right and its *amount* is the open variable.

The `natfogc`/`natshade` censuses do **not** cover this: `natshade` counts `lit` draws only, so an unlit draw's
shade (a colour, not a normal) is invisible to every census in the file — which is precisely why the fog factor
on the band's unlit owners has never been measured.

## 4. What is now ruled out, collectively

The patch's residual has now survived, in order: the mip chain (136, 144), fog *placement* and per-draw factoring
(139/140), the mix's second unit (142/143, unreachable by flags), per-stage algebra (143, ablation raises `mae` at
every stage), the edge band and cull (133/134), filter/sampling and image-space displacement (144 §2/§3), the lit
path (145 — it does not cover the patch centre at all), and a depth-tie flip (145 — both arms are `GPU_LESS` and
the order is the frame's). What remains is the **value of the per-vertex fog factor on a small set of unlit
near-field draws**.

## 5. Next probe (named, cheap, one boot)

Publish the fog factor the native arm actually applies for the patch's owners, beside the interpreter's own
factor for the same draw — the second is already computed on the CPU in the GL arm
(`tgfx_gl.c:1620-1633` walks the mesh's vertices through `mp` and prints `fog=(min..max)`; the C3D arm has the
same vertices and `mp` in `c3d_census_patch`'s caller). Two columns on the existing `patchc` line:

```
... 0:mat=10/.../z=-0.00324/zw=%.6f/fogapplied=%.1f/fogcpu=%.1f
```

* **If `fogcpu` sits ~25 units below `fogapplied`** (or the `zw` the shader will use differs by ~1e-3 from the
  CPU's), the mechanism is confirmed and the fix is local: feed the shader the same `z/w` the reference's CPU
  path uses, or compute the factor on the CPU and hand it over as the per-draw constant (`plan.fog_off` already
  carries a per-draw factor for the shade-alpha case — the same channel serves here).
* **If they agree to a unit**, the fog is exonerated for these draws and the residual is the unlit shade multiply
  (the `cn`-as-colour lane the shader takes at `tgfx_native.v.pica:193-195`), which then needs the same
  CPU-vs-shader column treatment on the colour triple.

**Instrument note.** Every number above is re-derivable without hardware from this boot's `boot.log`
(`vmrect`/`patchc`/`vmd`/`natfogc`/`natshade` lines) and from the two PPMs already in `/tmp`. The census is
`debug 1`-only and computes nothing in a play build.
