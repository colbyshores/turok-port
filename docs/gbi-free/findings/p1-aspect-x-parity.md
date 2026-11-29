# The interpreter's X aspect adjust is now mirrored on the native CPU projection — and it is measurably inert, so it is *not* the `map` residual

- status: landed, measured — **`map` unchanged (mae 0.92, bad_pct 0.9775%, identical to iter 64 to every
  printed digit)**; the "missing `gfx_adjust_x_for_aspect_ratio` costs an ULP on x and flips a shared-edge
  pixel" hypothesis, which was the named next probe of iter 64, is **refuted by measurement**
- date: 2026-11-29 (iter 65)
- seams: S2 (mesh/mat draw) + S6/S8 (dynamic draws), `port/src/tgfx_gl.c`, `port/fast3d/gfx_pc.cpp`
- continues [findings/p1-depth-parity-preprojection.md](p1-depth-parity-preprojection.md) (iter 64), which in turn
  continues [findings/p1-map-residual-is-a-depth-tie-not-a-shade-defect.md](p1-map-residual-is-a-depth-tie-not-a-shade-defect.md) (iter 63)

## What landed (no lever needed — it is not a behaviour toggle, it is parity)

Fast3D applies `x = (aspect_ofs*w + x) * aspect_scale / aspect_ratio` to **every** vertex it transforms
(`port/fast3d/gfx_pc.cpp:1458-1461`), *after* the MVP and *before* the vertex is stored, clipped or
rasterised. The native path's CPU pre-projection computed the MVP product and stopped. Iter 64 named the
gap as the next probe on the theory that the reference's x differs from ours by an ULP, which decides the
fill rule for a pixel sitting on a triangle edge shared between the two draws of the depth tie.

So the interpreter's expression is now published with the other per-marker state and applied in all three
CPU-projection sites:

- `tgfx_native_set_aspect(ofs, scale, ratio, fb_active)` (`port/include/turok_gfx.h`), a real consumer in
  `port/src/tgfx_gl.c` and a stub in `port/src/tgfx_c3d.c` (no C3D consumer yet — the same shape as
  `tgfx_native_set_lookat`);
- published at the native marker next to `MP_matrix`/lookat/depth
  (`port/fast3d/gfx_pc.cpp`, `tgfx_native_set_aspect(rsp.aspect_ofs, rsp.aspect_scale,
  gfx_current_dimensions.aspect_ratio, fbActive ? 1 : 0)`);
- applied as `o->x = aspect_adjust_x(o->x, o->w)` in `build_projected` (static mesh), the dynamic
  projection in `tgfx_draw_dyn_mvp`, and — because the reference x-adjusts *before* storing the vertex —
  in `build_clipped` **before** `clipv_tri`, so the near-clip plane test and the clipped x use the same
  numbers the interpreter used.

Defaults are the exact identity (`ofs 0`, `scale 1`, `ratio 1`, `fb_active 0`), so a frame that never
publishes keeps the previous behaviour, and `fb_active` reproduces the interpreter's skip on a
render-to-texture pass.

## Measurement

`tools/golden_ab.sh --only map,w0,w0-nohud --no-build --bin /tmp/turok_ralph_egl/turok` (EGL, 640x480,
`TUROK_FPS=0 TUROK_TICK_FPS=0`):

| scene | mae | bad_pct (>10/255) | max_delta | iter 64 |
|---|---|---|---|---|
| `map` | 0.92 | 0.9775% | 102 | 0.92 / 0.978% / 102 | **identical**
| `w0` | 1.23 | 0.1898% | 87 | 1.23 / 0.1898% / 87 | **identical**
| `w0-nohud` | 1.27 | 0.1898% | 87 | — | non-regressive

Identical to every printed digit on both the failing scene and the passing ones. That is the honest
result: at a 4:3 output the three published factors are `(0, a, a)` for the *same* float `a`, so the
expression collapses to `x*a/a` and `fl(fl(x*a)/a) == x` for every vertex value in this frame. **The
reference and the native path already agreed on x to the last bit** — so the shared-edge coverage theory
is dead, and the `map` residual is neither depth-computation nor x-coverage.

## What this rules out, and what it leaves

Ruled out for the `map` residual, in total now: (a) combiner/blend/LOD (iter 61-62), (b) *how* each path
computes the tie depth (iter 64 — bit-identical clip floats), (c) the depth *function* (iter 64 — each
draw carries the interpreter's own published `ZMODE`), (d) x-coverage via the aspect factor (this note).

What is left is the thing iter 64 called the next instrument and did not build: an **interpreter-side
(GBI-arm) pixel watch**. Every instrument in the tree watches the native draw
(`pixwatch_draw('M'|'D', …)` fires inside `tgfx_draw_mesh_mvp`/`tgfx_draw_dyn_mvp`). Nothing reports what
the **Fast3D** arm did to the watched pixel — so "the reference's pixel is D-1's colour" is inferred from
the final PNG, not observed. Build the GBI-arm watch (in `gfx_sp_tri1`, on the projected screen-space
vertices, printing draw ordinal + covering-triangle identity + interpolated z/w) before another
hypothesis: the previous three were each refuted by measurement, which is the right direction, but each
cost a turn that a two-sided watch would have answered directly.

## Lessons

1. **Publish-and-apply parity state is cheap and worth landing even when it measures zero.** The
   expression had to exist for the PICA path anyway (it transforms on the CPU and must match the
   reference's clip floats), and having it in `build_clipped` closed a latent divergence there (the clip
   plane was tested against an un-adjusted x). But call it a **negative** result, not a fix.
2. **A factor that "must be ≈1 but not exactly 1" can be exactly 1.** The iter-64 reasoning was that
   `x*a/a` differs from `x` by an ULP *sometimes* — true in general, false for the values this frame
   contains. Predicted 1-ULP effects need a measurement that can see 1 ULP (a raw bit compare of the two
   paths' clip x), not an inference from "float maths is inexact".
3. **When three successive single-sided probes refute their own hypothesis, the harness is the problem.**
   The shape of this investigation — `findings/p1-map-residual-is-a-depth-tie-not-a-shade-defect.md`
   (iter 63, depth), `findings/p1-depth-parity-preprojection.md` (iter 64, pre-projection) and this note
   (iter 65, aspect) — is one side of a two-sided question measured three ways. Instrument the *other* arm.
