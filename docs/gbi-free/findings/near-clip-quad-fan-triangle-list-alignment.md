---
title: "Native near-clip consumer emitted the clipped POLYGON into a triangle list — a quad must be fanned, or every following triangle in the mesh is mis-assembled"
type: finding
status: validated
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, near-clip, triangle-list, citro3d, depth]
---

# The near-clip consumer appended a polygon to a triangle list

## Finding

The PD-revision-3 near-clip (`tgfx_clip_near_tri`, `port/src/tgfx_common.c:119`) returns a
**POLYGON** of 3 or 4 vertices. Its GL consumer (`build_clipped`,
`port/src/tgfx_gl.c:1204-1253`) appended `cl[0..np-1]` **verbatim** into a flat vertex buffer
that is later submitted as `glDrawArrays(GL_TRIANGLES, 0, nclip)` (`port/src/tgfx_gl.c:1330`).
A 4-vertex polygon is a **quad**, so that is two bugs in one line:

1. **Half the quad is never rasterised.** `GL_TRIANGLES` consumes vertex triples, so 4 verts give
   one triangle; the quad's other half (68.5 % of the covered area in the measured case) simply
   disappears — a hole in a surface the camera is hugging, i.e. the far geometry behind it shows
   through.
2. **Every SUBSEQUENT triangle in that mesh is mis-assembled.** The 4th polygon vertex is consumed
   as the *first* vertex of the next triangle, and every triple after it is off by one, so the rest
   of the mesh rasterises as connecting-unrelated-vertices garbage from the first straddling
   triangle onward. This is not a seam: it corrupts geometry that was never near the plane.

Fixed by a shared, backend-agnostic fan — `tgfx_clip_fan_indices(np, idx[6])`
(`port/src/tgfx_common.c:145`, declared in `port/include/turok_gfx.h:404`) which returns 3 indices
for a triangle and 6 for a quad (`0,1,2` + `0,2,3`), i.e. **always a multiple of 3**. The GL
consumer now emits `cl[idx[k]]` (`port/src/tgfx_gl.c:1244-1253`). The helper lives in
`tgfx_common.c` (not the backend) so the future C3D consumer and the self-test cannot drift — the
same "one implementation" rule PD applies with `cmdStateInvalidate`.

## Evidence

**Falsifiable self-test** (`TUROK_NATIVE_CLIPTEST=1`, extends the existing §29 corpus in
`tgfx_nearclip_selftest`, `port/src/tgfx_common.c:225-273`): clip a section-sized triangle whose
third vertex is past the plane (⇒ quad), fan it, then compare the fanned triangles' total area with
the polygon's own shoelace area and require `emitted % 3 == 0`.

```
[cliptest] case 5 fan np=4 indices=6 tris=2 area 263.1104/263.1104 -> OK
[cliptest] 6 cases, 0 failures -> PASS
```

The OLD emission, computed with the same numbers (`/tmp/fanold.c`, a standalone copy of the clip +
shoelace math):

```
np=4 OLD: emitted 4 verts into a triangle list -> 1 triangle(s), area 180.26 of 263.11 (68.5% covered)
```

so the test is falsifiable in both directions: it fails the multiple-of-3 rule *and* the area rule
without the fan.

**A/B, same binary, arm A `TUROK_NATIVE=0` vs arm B `TUROK_NATIVE=s1,s2`**
(`tools/golden_ab.sh --mask s1,s2 --only w0,w2000,w6000 --keep`, EGL 640×480, frame 120):

| scene | mae before | mae after | max_delta | diff_pct |
|---|---|---|---|---|
| w0    | 5.47  | **4.81** | 87 (was 103) | 86.93 % |
| w2000 | 4.80  | **3.63** | 55 (was 55)  | 94.30 % |
| w6000 | 32.30 | **4.01** | 202 (was 203)| 67.44 % |

w6000 is the *only* scene with many straddling draws (iter 13's AABB census: 12/126 straddle +
35/126 fully behind, vs 1/357 at w0), and it went from the **worst** scene by an order of magnitude
to the same order as the others — exactly the signature of "the clip path corrupts the mesh it is
applied to". `diff_pct` stays high at every scene and is not a usable gate (AA/RA coverage dither,
see `near-clip-consumer-and-ae-vs-mae.md`); the residual to chase next is now per-material, not
per-mesh.

## ★ Second, transferable trap: a self-test can manufacture a failure

The first cut of the self-test called `fabsf`/`fabs` in `tgfx_common.c`, which does **not** include
`<math.h>`; both were implicitly declared as `int f(...)`, so `in[2].w = fabsf(-5.0f)` returned
garbage and the test reported `np=3` (no quad) for a case that provably clips to a quad. This is
CLAUDE.md's documented `fmodf` ABI trap, now hit in a *test* rather than in render code. The test
was rewritten with explicit comparisons (`port/src/tgfx_common.c:241-243`) and the file carries a
comment saying why `<math.h>` is deliberately absent. **An implicit float function in a test does
not "just warn" — it reports a confident, wrong measurement.**

Also corrected: the `turok_gfx.h` / `tgfx_common.c` near-clip prose claimed Turok's near plane is at
`z = +w`. Reading `lib/ultralib/src/gu/perspective.c:27-32` with N64's row-vector convention gives
`w = -z_view`, `z = -w` at near and `z = +w` at far — the ordinary `-w..w` volume, so `-w <= z`
*is* the near plane and the predicate `z + w*(1+GB) >= 0` is simply that plane plus a guard band.
No code change (the predicate was already right); only the rationale is now correct.

## Applies to

* **S2 / PD-revision 3** (native near-clip consumer) — the fix.
* Every GBI-removal port that CPU-clips a retained mesh and submits it as a **triangle list**
  (gdx-3ds' `gdx3ds_mesh.cpp` retained lists, PD's `pdgfx_c3d.cpp` dynamic clip pool): a
  Sutherland-Hodgman result is `3..n` vertices and MUST be fanned, and the emission must be kept a
  multiple of 3 even when mixing clipped and unclipped triangles in one buffer.
* Diagnostic methodology: assert the *count invariant* (`% 3`) as well as the geometric one (area)
  — the count check is what catches the alignment corruption that area alone can miss on a
  degenerate quad.

## Implications

The PD-revision-3 item is still not "done": this was the consumer's correctness bug, and the two
open questions from `near-clip-consumer-and-ae-vs-mae.md` (a straddling mesh's *depth* vs GL's
`GL_DEPTH_CLAMP`, and the TRILERP/`MM16RGBA` detail residual) survive. But w6000's 8× `mae`
improvement means the C3D native draw can now be built on the same fan (the helper is already in
`tgfx_common.c`) without inheriting this class. One straddling draw at w0/w2000 each also
improved, so the fix is not scene-specific.

## Referenced artifacts (paths)

* PD-revision 3 — `findings/pd-revision-3-native-near-clip.md`
* `../perfect_dark/port/src/pdgfx_c3d.cpp:4493` (PD's near-clip helpers, §44.100)
