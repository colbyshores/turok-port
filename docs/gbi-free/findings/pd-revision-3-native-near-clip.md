---
title: "PD-revision 3 — native near-clip: the clipper, the plane, and a measured straddle census"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# PD-revision 3 — native near-clip: the clipper, the plane, and a measured straddle census

## Finding

1. **The clip plane the native path must use is the interpreter's own**: `d = z + w*(1+1e-4) >= 0`
   — *not* `z >= 0`, and emphatically *not* a `z = max(z,-w)` clamp.
2. **A shared, GPU-free clipper now exists** (`tgfx_clip_near_tri`, `port/src/tgfx_common.c`) with a
   falsifiable self-test (`TUROK_NATIVE_CLIPTEST=1`, 5 cases, PASS).
3. **Measured on real Turok world data**, whole-section meshes against the eye plane (8-corner AABB,
   `tgfx_mesh_near_state`): warp 0 `1/357`, warp 2000 `1/363`, **warp 6000 `12/126 straddle +
   35/126 fully behind`** — so a native C3D draw *needs* a near-clip and a "behind ⇒ skip" fast path
   is a free ~28 % draw-count cut in a large level.

## Evidence

### The plane: Turok's clip space is N64/guPerspective, so the eye plane is `z + w >= 0`

`lib/ultralib/src/gu/perspective.c:25-27` gives `m[2][2] = (n+f)/(n-f)`, `m[2][3] = -1`,
`m[3][2] = 2nf/(n-f)` ⇒ `w = -z_view`, `z = a*z_view + b`. For `n=4, f=1024`: `a = -1.0078`,
`b = -8.031`. At `z_view = -near` → `z = +w`; at `z_view = -far` → `z = -w`. The GL/PICA clip volume
is `-w <= z <= w`, i.e. **larger** than Turok's own `near..far` range, so the only vertices that break
on PICA are `w <= 0` ones (behind the eye), where `z/w` is ill-defined and PICA's x/y planes kill the
whole primitive. That is why the interpreter's §29 check
(`port/fast3d/gfx_pc.cpp:1679-1721`) tests `z + w*(1 + NEAR_GB)` with `NEAR_GB = 1e-4`, and why the
native clipper here copies the *predicate* and the guard band verbatim rather than inventing one.

### The dead end PD already paid for: do not clamp z

`../perfect_dark/docs/gbi_removal/44_kill_the_gbi_log.md` §44.95 row 7 + §44.96: a shipped
`z = max(z,-w)` in the PD vertex shader **made hardware worse** — for `w < 0`, `-w` is a large
*positive* number, so every behind-camera vertex was flung ~100× out of range, and writing it into
`outpos.z` corrupted depth *and* moved the near-plane crossing (floor chunks dropped out around the
player). The clamp is only safe **after** a software near-clip has removed every `w < 0` vertex — its
precondition, which is exactly `tgfx_clip_near_tri`. §44.96 also corrects the arithmetic worth
remembering: `|z|` is bounded by `near` for *every* vertex; the unbounded quantity is `z/w`, and it
diverges because `w → 0`.

### The clipper

`tgfx_clip_near_tri` is Sutherland–Hodgman against one plane on 4D clip positions (returning 3 or 4
vertices; the caller fans a quad). It interpolates position only — a caller that needs `u/v/colour/fog`
lerps them with the same `t`, exactly like `gfx_lerp_vtx` (`gfx_pc.cpp:1643-1660`). Kept in
`tgfx_common.c` so `tgfx_gl.c`, `tgfx_c3d.c` and the self-test share one implementation.

Self-test output (`TUROK_NATIVE_CLIPTEST=1`, real projection `n=4/f=1024`, world-sized coords):

```
[cliptest] case 0 np=3 mind=82.32607 maxw=60.00     # all in front → untouched (fast path free)
[cliptest] case 1 np=4 mind=-0.00000 maxw=60.00     # one behind → quad, cut vertex ON the plane
[cliptest] case 2 np=3 mind=0.00000  maxw=45.00     # two behind → triangle
[cliptest] case 4 np=4 mind=-0.00000 maxw=60.00     # vertex exactly at the eye plane
[cliptest] 5 cases, 0 failures -> PASS              # case 3 all-behind → np=0 (dropped)
```
Asserted per case: an in-front triangle is returned bit-identically; every returned vertex has
`d >= 0` **and `w > 0`**; a straddling case has at least one vertex on the plane.

### The census (`TUROK_NATIVE=s1,s2 TUROK_NATIVE_NEARLOG=1`, 40 frames each)

| scene | frame | draws | in front | straddle | behind |
|---|---|---|---|---|---|
| warp 0 | 1 | 98 | 94 | 4 | 0 |
| warp 0 | 31 | 357 | 356 | **1** | 0 |
| warp 2000 | 1 | 69 | 65 | 4 | 0 |
| warp 2000 | 31 | 363 | 362 | **1** | 0 |
| warp 6000 | 1 | 150 | 115 | 15 | 20 |
| warp 6000 | 31 | 126 | 79 | **12** | **35** |

Mesh-AABB based, so `straddle` is *conservative* (a counted mesh may contain no straddling triangle)
and `behind` is exact-enough to skip. Two design consequences:

* **The C3D native draw must clip or fall back per mesh.** 12/126 (≈10 %) straddling sections in the
  Campaigner arena is not a corner case; a GPU-T&L draw with no near-clip would punch holes there.
* **`TGFX_NEAR_BEHIND` is a cheap cull**: 35/126 draws at warp 6000 are wholly behind the eye but are
  still submitted today (Turok draws the visible level with no portal culling — spec §0). Skipping
  them is free on any backend.

### Behaviour neutrality on the shipped path

Default path (`TUROK_NATIVE` unset), warp 0, frame 120: `compare -metric AE golden/w0.png` = **0 px**.
The whole change is additive (the census and the self-test are env-gated; `tgfx_mesh_near_state` is
called only from the replay census, which is off by default).

## Applies to

* **Turok S2 draw / Phase-5 C3D native path**: call `tgfx_mesh_near_state()` at replay; `BEHIND`→skip,
  `STRADDLE`→clip (per-PD §44.100: CPU-clip the affected mesh into a dynamic pool) or leave that mesh
  on the Fast3D `gSPDisplayList` (§43.26's near-cross fallback, PD's precedent — and note PD's trap:
  it must be decided where the *caller* chooses native-vs-GBI, which for us is
  `CGeometry__DrawSection`'s `tgfx_native_draw_supported()` check, not at replay time).
* **Any Fast3D→native port on PICA200**: the plane is the *interpreter's* plane, not `z >= 0`; copy
  the predicate and the guard band. Never clamp `z` as a substitute for clipping.
* **Any N64 port that draws whole sections/rooms (no portal culling)**: measure the straddle/behind
  split before designing the clip — Turok's 10 % straddle / 28 % behind is the opposite of "rare".

## Implications

* PD-revision 3's HAL surface is now in place and hardware-free to validate; the remaining work is
  the C3D draw that consumes it (it lands with the native C3D material/TEV table).
* A per-mesh `BEHIND` skip should be added to `tgfx_draw_mesh_mvp` on GL too — it is a pure win
  (measured 28 % of world draws at warp 6000) and cannot change a pixel. Not done this turn to keep
  the change behaviour-neutral for the golden oracle.
* The census is the instrument to re-run whenever draw distance / LOD changes: straddle counts scale
  with how much geometry sits around the camera.
