---
title: "The near-clip consumer landed, and it is NOT the worst-mesh error: bare-AE parity metrics are dominated by per-pixel noise, use a fuzz mask to localize"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# The near-clip consumer landed, and it is NOT the worst-mesh error

## Finding

Two results, one negative and one methodological.

1. **PD-revision 3's consumer now exists** (`port/src/tgfx_gl.c`, `tgfx_draw_mesh_mvp`): a native draw is
   classified with `tgfx_mesh_near_state(mesh, mp)` **before** touching the GPU — `TGFX_NEAR_BEHIND` returns
   without a draw (sound for an AABB: if all 8 corners are behind the plane, every vertex inside is too), and
   `TGFX_NEAR_STRADDLE` is CPU-clipped triangle-by-triangle with `clipv_tri()` — a copy of
   `tgfx_clip_near_tri`'s predicate (`d = z + w*(1+TGFX_NEAR_GB) >= 0`, `port/src/tgfx_common.c:118`) that also
   lerps uv/colour across the cut edge. The clipped fan is submitted as **clip-space positions with the real
   `w` and an identity `u_mvp`**, so the vertex stage still does the perspective divide and the fog factor on the
   same `z/w` the interpreter uses. That required one shader change: `in vec3 a_pos` → `in vec4 a_pos`
   (`port/src/tgfx_gl.c:128`), with the static/dynamic attribute pointers left at 3 components (w defaults to 1)
   so the fast path is untouched. Mesh CPU copies (`GlMesh.verts/indices`) are now retained for the clipper and
   freed in `tgfx_mesh_release`.

2. **That is NOT what makes the worst mesh wrong.** Mesh handle 8 (internal idx 7; 18 tris, `cc=12 rm=9`,
   `flags=0x5`, 32x32 opaque texture) is the largest single-mesh error at warp 0 — 108 481 px changed with bare
   AE. Its projected AABB is the full frame width at a constant `ndc y = -0.16` with **`wmin = -153.8`**, i.e. it
   looks exactly like a behind-the-eye sweep, and that is why the near-clip was the standing hypothesis. Measured
   after landing the clipper: **AE is unchanged (108 481 → 108 479)**. The AABB straddles, but no *triangle* does:
   `build_clipped` returns the triangles untouched, so the vertex data is bit-identical and the band remains.
   `TUROK_TGFX_NOFOG=1` also leaves it unchanged (108 481 → 108 459), so the band is not the fog factor either.
   Per-pixel sampling inside the band (`320,280`, `320,250`, `320,310`) shows the native and GBI pixels within
   1-6 LSB of each other — the band is a large *small-magnitude* difference, not a colour swap.

## Evidence

Warp 0, `TUROK_TICK_FPS=0 TUROK_FPS=0`, 640x480, EGL/GBM, frame 120, retail ROM, `TUROK_NATIVE_ONLYMESH`
(stages exactly one mesh natively, everything else on `gSPDisplayList`).

- `TUROK_NATIVE_BOXLOG=1` for the culprit: `[box] mesh=7 tris=18 cc=12 rm=9 fl=00000005 tex=8
  ndc=(-1.02..1.02, -0.16..-0.16) wmin=-153.834` — full-width, single-row AABB, negative `w` corner.
- Per-mesh AE (handle space, i.e. `ONLYMESH=<handle>`; the box/alpha logs print the *internal* index =
  handle − 1): handle 8 → 108 481, 17 → 27 258, 14 → 7 123 (3 733 after the clip landed), 15 → 3 343,
  118 → 639, 185 → 1.
- The clipper is inert on that mesh: AE 108 481 → 108 479, and `NOFOG` 108 481 → 108 459.
- **Metric behaviour** (reference = `TUROK_NATIVE=0`, test = `TUROK_NATIVE=s1,s2`, whole frame):
  bare AE 284 985 px, `MAE` 0.046 (out of 255) — i.e. 93 % of the frame "differs" while the mean error is
  4.6/10000. With `-fuzz`: 1 % → 207 923 px, 2 % → 137 750, 4 % → 77 614. The 4 %-fuzz mask, thresholded,
  is a clean **horizontal band** through the middle of the frame plus a lower-right patch: the same mesh-8
  band. So the fuzz-thresholded mask is what turns AE into a *localizing* instrument.

## Applies to

- PD-revision 3 / S2 native draw in any Fast3D→native port: the clipper must be consumed where the draw is
  submitted, and an AABB near-state is conservative in BOTH directions — a straddling AABB with no straddling
  triangle costs a CPU clip pass that produces identical output, so an unchanged image after landing the
  clipper is expected, not a bug in the clipper. PD states the reason the seam exists at all
  (`../perfect_dark/port/src/pdgfx_c3d.cpp:562-566`): a *retained, cull-free* native mesh is the whole room,
  so it submits straddling triangles "the INTERPRETER never does — gfx_sp_tri1 software-near-clips them first
  (§29, which exists because the PICA has no GL_DEPTH_CLAMP)". Our clipper restores that interpreter-side
  property inside the native draw, which is why landing it changes nothing where the geometry was already
  clean and only matters for meshes that really straddle (warp 6000).
- PD-revision 3 / S2 in any Fast3D→native port: keep the `BEHIND ⇒ skip` leg and treat the straddle leg as
  parity work, per
  `30-architecture/patterns/gl-depth-clamp-parity-is-n64-wrong-for-cutscene-cameras.md` — the vault scopes the
  all-behind-near fall-through to gameplay (cutscene cameras are *meant* to pass through geometry); Turok's
  measurement below is about the straddle leg only and does not speak to that scoping rule.
- **Parity instruments**: a percentage-of-differing-pixels metric is unusable as a seam gate for this port.
  Turok's render modes are `AA`/`RA` (random-dither / coverage-AA) variants and the port's N64 emulation of the
  coverage bits is not bit-exact, so nearly every pixel differs by 1-6 LSB while the mean absolute error is
  ~0.05/255. `docs/gbi-free/PROGRESS.md`'s 0.5 % `diff_pct` threshold is therefore unreachable *by
  construction* for a correct renderer — the vault already warns about this shape
  (`50-tooling/a-check-whose-threshold-is-orders-of-magnitude-from-its-value-is-unreachable-not-passing.md`).
  Use `mae` + `max_delta` as the gate, and a fuzz-thresholded difference mask as the *locator*.
- Next lead for the band: the mesh sits *exactly* at eye level (constant `ndc y`, full width) — that is a flat
  surface seen edge-on, and `rm=9` is `FOG_SHADE_A + G_RM_RA_ZB_OPA_INTER2`, the *interpenetrating* mode whose
  N64 blend is `FORCE_BL | (A_IN, 1MA)` (blend enabled against the CFB alpha) rather than plain opaque. The
  native backend maps every `OPA_*` to "no blend, alpha = 1". If the CFB alpha in that band is not 1 (the
  interpreter leaves coverage there), the two arms' pixels will differ in exactly that band — a measurable
  prediction about a per-draw blend term, not a transform defect — and that is the next thing to instrument.

## Implications

1. Do not re-open "the band is a behind-the-eye sweep" — measured false.
2. Switch the seam gate to `mae`/`max_delta` before doing more combiner work; `diff_pct` cannot be driven to
   0.5 % and a turn spent chasing it is a turn lost (this turn's headline number moved 284 985 → 284 985 px
   while `mae` stayed 0.046).
3. Keep the clipper: `BEHIND ⇒ skip` is a free ~28 % draw cut at warp 6000 (`TUROK_NATIVE_NEARLOG=1`:
   `12/126 straddle + 35/126 fully behind`) even though warp 0 shows no benefit.
