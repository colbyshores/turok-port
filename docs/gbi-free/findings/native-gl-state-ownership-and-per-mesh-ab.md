---
title: "A native draw that leaves GL state behind silently kills every later Fast3D draw in the frame (VAO ownership) — plus a per-mesh A/B instrument that found it"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# A native draw that leaves GL state behind silently kills every later Fast3D draw in the frame (VAO ownership)

## Finding

**The native (S2) draw in `tgfx_gl.c` left VAO 0 bound. Fast3D's GL backend binds its own VAO
exactly ONCE and uploads the vertex-attribute pointers at shader-program creation; its draws never
re-bind it. So after the first native draw, every remaining Fast3D draw in the frame had no
attribute state and emitted nothing.** A whole Quadrant of the world (and the HUD/weapon, when the
world was native) was silently missing. Measured cost on the parity oracle: **`mae` 0.0976 → 0.0439
(−55 %) at warp 0** (`diff_pct` 99.68 → 92.79), with the default GBI path still byte-identical.

The fix is to give the context back exactly as it was found: `tgfx_draw_mesh_mvp()` now saves and
restores `GL_VERTEX_ARRAY_BINDING`, `GL_ARRAY_BUFFER_BINDING`, the scissor box and
`GL_SCISSOR_TEST` enable around the native draw (`port/src/tgfx_gl.c`, the `TGfxMesh`-draw block).

Two hypotheses the same measurements **refute**, so do not re-chase them:

1. **The card/foliage texel alpha is not the wedge** (iter-15 hypothesis). The audit logged the
   decoded texel-alpha range per draw: the alpha-card family (mesh handle 185, `cc=4 rm=1 fl=3`)
   decodes to `texA=0..255` — real per-texel transparency, through the same
   `TEXTURE_FORMAT_CI4_RGBA` palette path Fast3D uses (`gfx_pc.cpp:1080 palette_to_rgba32`,
   mirrored in `textload.c` `turokNativeDecodeTexture`). `SKIPMESH=185` changes only ~790 px of the
   frame, i.e. the "pale wedge" is no longer a dominant artifact once the frame is not missing
   whole geometry.
2. **The fog factor and fog colour are already interpreter-exact.** Per-draw the native path
   reports `fogMul=25600 fogOff=-25344 fogCol=72,88,120`; the interpreter's own per-batch fog dump
   reports the same triple for the same frame. Both apply `clamp(z/w*mul+off,0,255)/255` to the
   post-combiner colour (`gfx_pc.cpp:1612`, `gfx_opengl.cpp:518`), so the formula, the clamp, the
   units and the application point match.

## Evidence

Everything below is warp 0, `TUROK_TICK_FPS=0 TUROK_FPS=0`, 640x480, EGL/GBM, frame 120, retail ROM.

- **The mixed-mode black-out (the bug):** with `TUROK_NATIVE=s1,s2 TUROK_NATIVE_ONLYMESH=3` (one
  section native, every other section on its `gSPDisplayList`) the captured frame was **pure black**
  (`mean=0.0`), even though the one native mesh projects to `ndc x=-7.6..3.4, y=-1.4..23.6` — i.e.
  entirely off screen, so it cannot paint anything itself. Selecting a nonexistent handle
  (`ONLYMESH=999`) gave `mean=52.94`, **byte-identical to the pure-GBI frame**: the damage starts at
  the first native draw, not from the S2 texture-decode path.
- **The mechanism:** `port/fast3d/gfx_opengl.cpp:88` `gfx_opengl_vertex_array_set_attribs()` uploads
  the attrib pointers once per program, and `:1088` `glBindVertexArray(opengl_vao)` runs at init;
  no draw path re-binds a VAO, so whatever the native backend leaves bound is what Fast3D draws with.
- **After the fix:** `ONLYMESH=3` renders (`mean=53.10` vs GBI `52.94`), full native `mae` 0.0439,
  `GLI/default` path `compare -metric AE` = **0 px** vs the pre-change GBI capture (seam is inert
  when `TUROK_NATIVE=0`, so nothing regressed).

Instrumentation added this turn (all env-gated, default off, keep them):

- `TUROK_NATIVE_ALPHALOG=1` (`port/src/tgfx_gl.c`): one line per native draw —
  `mesh, tris, cc, rm, flags, tex, WxH, texA=min..max (decoded texel alpha), prim/env RGBA,
  opaque, alphaRef, useTex, fogMul, fogOff, fogA (fog factor range over the AABB corners),
  fogCol`. This is the "is the coverage supplied by the texture, PRIM alpha, or neither?" probe.
- `TUROK_FOGLOG=1` (`port/fast3d/gfx_pc.cpp`): per-batch fog-factor range + `rdp.fog_color` +
  `rsp.fog_mul/fog_offset` accumulated in `gfx_sp_vertex` and printed at `gfx_flush` — the
  interpreter's side of the same comparison.
- `TUROK_NATIVE_ONLYMESH="h1,h2"` (`port/src/tgfx_common.c` `tgfx_native_mesh_selected`): stages a
  native draw **only** for the listed mesh handles and lets every other section fall through to
  `gSPDisplayList`, so a single mesh's native rendering is A/B-able against the interpreter's
  rendering of the SAME mesh with the rest of the frame held identical. Per-mesh AE at warp 0
  (native-of-that-mesh vs pure GBI): mesh idx 0 → 36 202 px, idx 6 → 22 880 px, idx 7 → 108 481 px,
  idx 47 → **0 px**. That is the per-draw parity metric the combiner work should be driven by —
  far sharper than a whole-frame `diff_pct`.

## Applies to

- Turok S2/S4 native draw (`port/src/tgfx_gl.c`) and **any** port that keeps a Fast3D/GBI
  interpreter live next to a native renderer in the same GL context: the interpreter's GL objects
  (VAO/VBO, and by the same argument FBO, program, texture-unit bindings) are *implicitly bound*
  state that the native path must restore, not just "invalidate". Note this is the mirror image of
  PD-revision 1: invalidation fixes the *interpreter's shadow of the state it programs*; it does
  nothing for state the interpreter never re-asserts because it assumes it never changed.
- Also applies to the 3DS side when the C3D native draw lands (Citro3D has no VAO, but the
  `C3D_AttribBuffer`/attribute-config binding has the same "set once" shape).
- The `TUROK_NATIVE_ONLYMESH` instrument is the per-subject A/B the vault's
  `a-per-subject-check-consumed-at-its-first-marker-misreads-a-subject-rendered-twice-per-frame.md`
  warns about — keying it by mesh handle (a stable content-hash-derived handle) rather than by
  staged-record index is what makes it usable across frames.

## Implications

1. Any "native + GBI mixed frame" must be proven by a mixed-mode capture, not just an all-native
   one. An all-native frame hides interpreter breakage because almost nothing renders through the
   interpreter; the tell is that HUD/weapon/overlay draws vanish.
2. Re-measure every earlier seam's A/B numbers: the iter-12/15 baselines (`mae` ~0.0976) were
   measured with the interpreter partially blind, so they overstate the native path's error.
3. Next parity work should use `TUROK_NATIVE_ONLYMESH` to rank meshes by per-mesh AE and fix the
   worst material/combiner family first (idx 7 is the current worst at 108 k px). Keep the whole-
   frame `golden_ab.sh` numbers as the headline, but drive the work per mesh.

## Referenced artifacts (paths)

* PD-revision 1 — `findings/pd-revision-1-shared-state-invalidation.md`
* `../perfect_dark/port/fast3d/gfx_citro3d.cpp` (`cmdStateInvalidate`)
