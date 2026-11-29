---
title: "P1 map: the UV scale staging is CORRECT (sc=2048) — and the batch-span probe was really reading one triangle"
project: turok
kind: finding
phase: 1
iteration: 87
status: instrument-fixed + one hypothesis refuted
created: 2026-12-05
tags: [gbi-free, phase1, probe, uv, texcoord, map]
---

# Summary

Two results, one of them a **refutation** of the hypothesis iter 86 named as the highest-value
next step, one of them a **defect in the probe itself** (found while trying to measure it).

1. **REFUTED — the S2 `tex_scale` staging is not wrong.** For the draw that owns the `map`
   residual pixel the interpreter's `gSPTexture` scale is `sc.s = 2048`, and the native
   material's `tex_q_s` is `0.03125` = `2048/65536`. They are the *same number in two encodings*
   (`geometry.c:831` stores `m_MultU/65536`; `gfx_sp_texture` at `gfx_pc.cpp:2592` stores the raw
   uint16). So iter 86's "if `sc.s` for the M101 batch is not 2048 then the S2 staging is wrong and
   one fix moves `map` + `particles` + `w6000`" resolves to **it is 2048** — no UV-scale bug, and
   no one-fix-moves-three through that door.
2. **The batch-span accumulators were per-TRIANGLE, not per-batch.** `fogmn/fogmx`,
   `uvmn_s/uvmx_s/uvmn_t/uvmx_t` were reset at the top of `gfx_sp_tri1` (per triangle) while the
   probe that prints them (`gfx_opengl_gbiwatch`) runs once per **batch** from
   `draw_triangles`. Every `[gbiwatch] ... fogByte=/uv=` row ever printed was therefore the span of
   the batch's **last triangle only**. Fixed by moving the reset into `gb_material_snapshot`
   (batch start). This invalidates the *comparison* in iter 86 §4 (it set a whole native **mesh**
   span against a single reference **triangle**), though not its conclusion — see §4.

Scene: `map|200|240|TUROK_WARP=0 TUROK_FAKEINPUT=10`, 640x480, `TUROK_FPS=0 TUROK_TICK_FPS=0`,
Path B (retail ROM @ `0x1F00`), watch pixel `(320,178)` frame 200 — the same fixture as iters 84–86.

## 1. What was built (reference arm)

The native watch already printed the fetch inputs in GBI units (`ts=`, `q=`, `uv=`); the reference
arm printed the *normalised* `uv=` span but not the numbers that produce it. Added, in the same
units, on both arms:

* `port/fast3d/gfx_pc.cpp:354` — `g_gbiflush_sc_s/sc_t` (raw `rsp.texture_scaling_factor`),
  `g_gbiflush_shifts/shiftt/uls/ult` (the tile descriptor's own UV transform), and
  `g_gbiflush_Umn/Umx/Vmn/Vmx` + `g_gbiflush_uvlist[48]`: the span **and the set** of the raw
  `(U,V)` handed to the sampler, i.e. `(tc * sc) >> 16` (`gfx_pc.cpp:1640`, stored at `:1721`),
  before the `/32/width` normalisation and the tile shifts at `gfx_pc.cpp:2165-2183`.
* `snapshot` in `gb_material_snapshot` (`gfx_pc.cpp:397`), not at flush — the same one-combiner-ahead
  attribution hazard iter 74 fixed for the material word.
* printed on the existing `[gbiwatch] mat ...` line and a new `[gbiwatch] uvset` line
  (`gfx_opengl.cpp:1064-1088`).
* native twin: `[watch] uvfetch sc= U=` (sc recovered as `tex_q*65536`) and `[watch] uvset`
  (each distinct vertex's `q->s*tex_q`) — `port/src/tgfx_gl.c:1781-1804`.

The point of the pair is that `sc` answers "is the staged *scale* right" and the `(U,V)` **set**
answers "are the staged *texcoords* right", which a span cannot: a span answers "same range".

## 2. The measurement (after the per-triangle defect was fixed)

Reference arm (`TUROK_NATIVE=0`), the batch that owns the pixel:

```
[gbiwatch] #2 flush tris=9 ... cover=1 t2[z=690.349711551 ...] depth=0.995587766 -> (116,100,74,255)
[gbiwatch]   mat cc=d000d00001088000 cm=001ff1fffef93fff cyc=1 rm=c8112478 prim=e3f517ff
             tex=3fdf5279 32x32 fmt=0200 bytes=512 fogByte=28..35
             uv=0.062..0.960,0.151..0.775 sc=2048,2048 sh=0,0 uls=0,0 U=48..967,139..778
[gbiwatch]   uvset n=24 (535,778)(786,182)(227,139)(48,716)(535,778)(227,139)(963,617) ...
```

Native arm (`TUROK_NATIVE=all`), the mesh that owns the pixel:

```
[watch] #3 M101 cc=6 rm=8 cyc=1 prim=e3f517ff ... tex=59(32x32 ...) ts=3.05176e-05 q=0.03125
        z=0.995588 ... -> (63,54,39,255)
[watch]   uvfetch sc=2048,2048 U=-511.34..318.91,-512.00..245.22 (q=0.03125,0.03125)
[watch]   uvset n=24 (61,245)(64,146)(110,239)(23,239)(114,123)(154,213) ... (-64,-320)(64,-512) ...
```

Read field by field:

| field | reference | native | verdict |
|---|---|---|---|
| combiner | `cm=001ff1fffef93fff` → `G_CC_ROB_SELFILLUM_TEXTURE` (native `cc=6`) | `cc=6` | agree (iter 86) |
| render mode | `rm=c8112478` → `rm=8` | `rm=8` | agree |
| prim | `e3f517ff` | `e3f517ff` | agree |
| texture dims | 32x32 | 32x32 | agree |
| **`sc.s` / `tex_q_s`** | **2048** | **0.03125 = 2048/65536** | **agree — the S2 scale staging is correct** |
| tile shift / uls | 0,0 / 0,0 | (native applies none) | agree |
| depth | 0.995587766 | 0.995588 | agree to 6 digits |
| **texcoord set** | `U∈[48..967]`, `V∈[139..778]` | `U∈[-511..319]`, `V∈[-512..245]` | **disjoint — no vertex in common** |
| pixel | (116,100,74) | (63,54,39) | the residual (ratio ≈0.54, iter 86) |

## 3. Why the scale had to be checked first, and why it is now closed

`gSPTexture`'s `s,t` are 16.16 with the *integer part* surviving into `w1`
(`lib/ultralib/include/PR/gbi.h:2758-2766`, the `#else`/F3DEX-1.x `gSPTexture` Turok actually uses —
`_SHIFTL((s),16,16)`; the `F3DEX_GBI_2` twin at `:2718-2726` is not the microcode in play), so
`rsp.texture_scaling_factor.s` is the uint16 scale and the interpreter's
normalisation is `(tc*sc >> 16) / 32 / texW` (`gfx_pc.cpp:2163-2248`). The native material stores
`tex_scale_s = (m_MultU/65536)/32/texW` (`geometry.c:826`) with `m_MultU` the *same* uint16 that
`textureLoader__LoadTexture` passes to `gSPTexture` (`geometry.c:1096-1102`, `textload.c:558-570`).
The two are algebraically identical *iff* `tex_q_s*65536 == sc`, which is exactly what `uvfetch`
prints: **2048 == 2048**. So no scale factor is missing, doubled or 65536-off, and the earlier
reading that a UV-scale error could explain `map`+`particles`+`w6000` together is dead.

## 4. What survives iter 86 and what does not

* **Survives:** the disjointness. It was produced by comparing a *per-triangle* reference span
  against a *whole-mesh* native span, which is not a like-for-like population — but with the
  population defect removed the reference's full 9-tri batch (`U∈[48..967]`) still does not overlap
  the native mesh's whole vertex span (`U∈[-511..319]`). The correction made the comparison
  *methodologically sound*; the conclusion did not change.
* **Does not survive:** any reading of `fogByte=` on previous `[gbiwatch]` rows as a batch fog
  range (it was three vertices), and any inference drawn from "the reference's 9-tri batch has uv
  span X" in iterations ≤86 (`X` was one triangle).

## 5. Where the residual now stands

Same material, same texture dimensions, same scale, same depth to six digits, and a texcoord set
with **no value in common**. Two candidates remain, and they are distinguishable with one more
probe each:

1. **The native mesh's staged `Vtx.tc` are wrong** for this section. The mesh stores the raw `Vtx`
   array (`geometry.c:1842` passes `newVertices` straight to `tgfx_mesh_create`, and
   `port/include/turok_gfx.h:70-76` is layout-identical to `Vtx`, so no per-field copy exists to get
   wrong) — which is *why* this is surprising rather than obvious, and why it needs the covering
   triangle identified rather than a span.
2. **The two arms are drawing different triangles that happen to be coplanar.** Reference batch #2
   is 9 triangles; native M101 is one mesh of 20. Identical depth to 1e-6 argues for the same
   surface, but a shared plane (a wall and its lintel/trim, or a two-sided surface) would produce
   that too.

The discriminating datum is the **covering triangle's vertices on both arms**: the reference has the
barycentric weights already (`gfx_opengl.cpp:1010`, `l0/l1/l2` for the covering `t2`) so it can
name which of its 3 vertices are nearest the pixel; the native watch must do the same (it currently
only observes the pixel *changed*). If the two arms name the same 3 positions, candidate 1 is proven
and the mesh builder's `tc` handling is the bug; if not, candidate 2 is proven and this is a
partition/over-draw question, not a texcoord one.

Do **not** reach for another lever on the fetch path first: `UVBIAS=0` (3.62), `NOFOG` (17.21) and
`MAGFILTER=nearest` (2.7x worse) have all already been measured as load-bearing-and-correct, and
`MINFILTER_OFF`/`QUANT=0`/`LITOVERRIDE` were all byte-identical (iter 85).

## 6. Cost

One PC build (green), two headless capture runs per measurement round (~40 s each at this frame
count), no 3DS run. No seam behaviour changed: every edit is inside an env-gated probe
(`TUROK_GBI_WATCH` / `TUROK_NATIVE_WATCH`) except the accumulator-reset *move*, which changes only
the numbers a probe prints.
