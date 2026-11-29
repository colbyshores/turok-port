# `map` residual: the alpha-150 draw exists in *both* arms — measured on a pixel both arms paint

- status: **active** (iter 68) — retracts the texture-binding reading of
  [findings/p1-third-paint-binds-a-different-texture.md](p1-third-paint-binds-a-different-texture.md) (iter 67)
  and replaces it with a measured **material** difference on a draw both arms issue, at a pixel the two arms
  demonstrably both cover.
- date: 2026-11-30 (iter 68)
- seams: S7 (the blob shadow, `geometry.c` `turokNativeStageShadow`), S2 (`turokMaterialFromSection`), the two
  pixel probes (`port/src/tgfx_gl.c` `pixwatch_draw`, `port/fast3d/gfx_opengl.cpp` `gfx_opengl_gbiwatch`)
- continues (iter 67) ← `p1-aspect-x-parity.md` (65) ← `p1-depth-parity-preprojection.md` (64) ←
  `p1-map-residual-is-a-depth-tie-not-a-shade-defect.md` (63)

**Scene.** `map` — `TUROK_WARP=0 TUROK_FAKEINPUT=10`, frame 200, 640×480, `TUROK_NATIVE=all` (the only P1
scene still failing: `mae 0.92`, `bad_pct 0.9775%`, `max_delta 102`).

---

## 1. Instrument (two additions, both in the probe only)

1. **`prim`/`env` published by the NATIVE probe** (`pixwatch_draw`, [port/src/tgfx_gl.c:1642](../../../port/src/tgfx_gl.c))
   from `TGfxMaterial.prim[]`/`.env[]` ([port/include/turok_gfx.h:209](../../../port/include/turok_gfx.h)) — the
   same RGBA8 fields the reference probe already printed, so the two material rows are comparable field for
   field (iter 67 §5 probe #1). `cc`/`rm`/`fl` remain *not* comparable (`preset id` vs `shader_id0` /
   `other_mode_l` / GBI geometry mode).
2. **`MESHLOG` frame-gated** (`TUROK_NATIVE_MESHLOG_FRAME=<n>`, and the row now carries `f#` = the in-frame
   draw ordinal plus `prim`/`env`) so a filtered row can be aligned with a frame-gated probe (iter 67 §5 probe
   #2 — its cumulative `d=` ordinal was why the log could not be reached for frame 200).

## 2. First measurement — `(320,300)`, the pixel iter 67 named

| arm | 3rd paint | material |
|---|---|---|
| reference | `(112,96,68)` | `prim=ffffff96` (**α=150**) `env=ffffff64`, `geo=00010205` (**no** `G_LIGHTING`), tile **16×16 `fmt=0401` IA16**, `rm=c8104e50` |
| native | `(62,52,36)` | `M101 cc=6 rm=8 prim=`**`e3f517ff`** (α=255, **opaque**) `env=ffffffff`, tile **32×32**, `q=0.03125` |

Depth after the 3rd paint is **identical** in both arms (`z24 4275317502`) — the fourth confirmation of depth
parity, unchanged.

**And the native arm does contain the reference's material.** A frame-gated census of *every* native draw at
frame 200 (`TUROK_NATIVE_MESHLOG=-1 TUROK_NATIVE_MESHLOG_FRAME=200`, 404 draws) contains **16 draws with
`prim=ffffff96`** — all of them `mesh=36` (`ni=6 nv=4`, `depth_write=0`, `zm=3`, `cc=34 rm=24`, tile = the
16×16 `shadow_texture` created at [src/PR/tengine/geometry.c:1567](../../../src/PR/tengine/geometry.c), mesh at
[:1581](../../../src/PR/tengine/geometry.c)), i.e. **the S7 blob shadow**. **None of the 16 covers `(320,300)`**
— their projected boxes are 1–2 px slivers or off-screen (`ndc_v` from the real `shadow_vtxs` 4 verts, not the
object AABB: a 2×2-unit ground quad at 650–670 units is ~1.5 px wide, so this is geometry, not a mis-projection).

⇒ **The iter-67 reading is retracted.** Native is not missing the 16×16/α-150 material and M101 is not
"binding the wrong texture": the two arms are landing *different draws* on that pixel (native = the opaque S2
world mesh, reference = the α-150 unlit draw). Whether M101's own material is right is a question the pixel
cannot answer — and `ONLYMESH=101` (byte-identical to the reference, iter 63) already said it is.

## 3. Second measurement — `(320,399)`, a pixel *both* arms paint with the α-150 material

Chosen from the census (a native `mesh=36` box covers `ndc x∈[-0.03,0.04], y∈[-0.67,-0.66]`). Both arms stack
**three** α-150 quad draws at the same depth — S7 **coverage parity confirmed** — and then diverge:

| step | reference | native |
|---|---|---|
| world paint | `#1 (55,65,53)` (16 tris) | `#1 M13 (56,66,54)` ✅ Δ≤1 |
| α-150 draw 1 | `#2 → (26,31,27) α=193` | `#2 M36 → (38,44,37) α=196` |
| α-150 draw 2 | `#3 → (15,17,17) α=162` | `#3 M36 → (33,38,32) α=171` |
| α-150 draw 3 | `#4 → (14,16,16) α=151` | `#4 M36 → (29,33,29) α=152` |

Same prim (`ffffff96`), same stack depth, same depths — **but the native shadow darkens ~15 LSB less**
(effective first-blend factor `0.473` on the reference vs `0.679` on native, against a nominal
`1 − α = 0.412`). The native shadow's **source colour is brighter than black**, which is exactly what
`TGFX_MF_FOG` does to it: the interpreter mixes the shadow's black rgb toward the fog colour
(`gfx_pc.cpp:1858`), and the S7 finding already recorded that this is why the blob is nearly invisible where
the fog factor is high ([findings/s7-shadow-decal-seam.md](s7-shadow-decal-seam.md)). Both arms carry the fog
bit (`fl=00000031` ↔ `geo=00072205` with `G_FOG`), so the divergence is **the fog term the S7 material
applies**, not its presence.

## 4. What this does NOT say

- It does **not** say the `map` residual is *all* shadows: 16 shadow quads cannot own 0.98 % of the frame.
  It says a *measured, reproducible* ~15-LSB material divergence exists on the α-150/blended class, and that
  the pixel iter 67 chose is a **coverage** disagreement, not a material one.
- It does not say the reference's `(320,300)` draw is a shadow either — at that pixel the reference's α-150
  draw is a 7-tri flush binding a 16×16 IA16 tile, while at `(320,399)` the α-150 quads are 2-tri flushes.
  Two different draws share the α-150 material class; the *class* is what is comparable, not the identity.

## 5. Next probe (named)

Print the **fog term applied to the shadow draw** on both arms: in `tgfx_gl.c` the shadow draw's
`TGFX_MF_FOG` handling reduces to `mix(src, s_fog_colour, s_fog_factor)`; the reference's equivalent is
`gfx_pc.cpp:1858`. Publish `s_fog_colour` + the per-vertex `s_fog_factor` range for `mesh=36` in the native arm
(`MESHLOG` already computes `fog=(f0..f1)` in `BOXMESH`) and the flush-level `geo`/fog-uniform in the reference
arm, then decide whether the S7 material should keep fog at all (the seam's open art question) or whether the
**fog factor** fed to the native path is wrong for small ground quads.

## Lessons (generalizable)

1. **"Missing from the frame" and "present but covering a different pixel" are different bugs, and only a
   census of *all* draws in the frame distinguishes them.** One frame-gated `MESHLOG=-1` (404 rows) retracted a
   conclusion that a pass/fail pixel diff could not: the material was there the whole time.
2. **To compare two draws' materials you must find a pixel *both* arms paint with that material.** `(320,300)`
   was chosen because it *differed*, which is precisely why it could not be used to compare state: the two arms
   landed different draws on it. Picking a coverage-parity pixel (from the native census' projected boxes) is
   what turned "different texture" into a measurable 15-LSB blend difference.
3. **A blend factor is not the framebuffer alpha channel.** The α read back from `glReadPixels` (193/196) is the
   accumulated destination alpha; the effective darkening has to be derived from the colour delta of the *first*
   blend in the stack (`dst_new/dst_old`), which is the number that exposed the fog term.
