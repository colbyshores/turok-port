---
title: "The w8000/S7 wedge: a mesh CREATE left the native VBO bound, so Fast3D's next glBufferData overwrote it with its float vertex stream"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, s7, mixed-mode, gl-state, ab-parity, instrument]
---
# The wedge was a shared-context buffer-binding leak in the create path, not a shading bug

## Finding

The iter-44/45/49 `w8000` regression under `--mask …,s7` (`mae 6.99`, a 32 718-px hard-edged
fog-coloured wedge) is **fixed**: the native `tgfx_mesh_create` bound its new VBO to
`GL_ARRAY_BUFFER` and **never restored the previous binding**. Fast3D uploads its interleaved vertex
stream with

```c
// port/fast3d/gfx_opengl.cpp:897 (gfx_opengl_draw_triangles)
glBufferData(GL_ARRAY_BUFFER, sizeof(float) * buf_vbo_len, buf_vbo, GL_STREAM_DRAW);
```

on **whichever buffer is currently bound** — it binds `opengl_vbo` **once**, at init
(`port/fast3d/gfx_opengl.cpp:1119-1120`), and never rebinds. So every mesh created *mid-frame* (the
cart cache streams a block during play) handed Fast3D's next upload a **native static mesh VBO as its
destination**. That section then rasterised foreign geometry: the draw is legitimate, its indices are
in range, its own vertices project to a 2-px sliver, but the *buffer contents* are `buf_vbo_len`
floats — 168 bytes in the measured case, whose first vertex decoded as `(26214,-16346,-30583)` with
`c=0000803f` (= `1.0f` little-endian) and projected to a screen-spanning polygon. That is why every
CPU-side reading agreed with the reference while the frame did not: **the instrument was reading the
slot, the GPU was reading somebody else's data.**

## Evidence

1. **Cross-check instrument** (`TGfxVtxN64` readback, added to `meshlog_draw`,
   `port/src/tgfx_gl.c`): recompute the AABB from `verts`, project the REAL vertices, check every
   index against `nv`, then `glGetBufferSubData` the slot's VBO and `memcmp` it against `verts`.
   Iter-49's "recompute the AABB" would have been a no-op — the AABB *was* being recomputed
   identically; the disagreements were in the buffer.
2. **Census at w8000/frame 120, `TUROK_NATIVE_MESHLOG=-1`**: 41 191 draws `vbodiff=0`, **356
   `vbodiff=1`, confined to exactly three slots (224, 76, 80)** — i.e. structural, not noise.
   `[vbodiff] mesh=224 … glerr=0 bufsize=168 want=112 st=(3,13,2 s=6774 t=11430 c=1c3470ff)
   vb=(26214,-16346,-30583 s=0 t=-16512 c=0000803f)`.
3. **The upload was correct at create time**: `TUROK_NATIVE_MESHTRACE=224` →
   `op=create slot=224 … vbo=451 nv=7` + `upload verify … match=1 glerr(pre=0,post=0)`, and **no
   release of that slot ever happened** → the data was corrupted *after* a successful, verified
   upload — by another subsystem writing the same GL object.
4. **Name aliasing ruled out**: a `[vboalias]` guard on every create AND every final release
   (compare `vbo` across all live slots) printed nothing, and the full census showed name 451 owned
   only by slot 224. So the object was never deleted-and-reused by this module; it was written
   through.
5. **The only writer that uses the ambient binding** is Fast3D's `gfx_opengl_draw_triangles`
   (above). `glGenBuffers`/`glDeleteBuffers` appear exactly once / zero times in
   `port/fast3d/gfx_opengl.cpp` and nowhere else in `port/fast3d`.
6. **Fix + measurement** (one change, `port/src/tgfx_gl.c` `tgfx_mesh_create`: save
   `GL_VERTEX_ARRAY_BINDING` + `GL_ARRAY_BUFFER_BINDING`, bind this module's own VAO for the create,
   restore both afterwards — the same "hand the context back exactly as you found it" contract the
   draw path already documents for VAO 0):

   | arm (same binary, EGL 640×480, frame 120) | before | after |
   |---|---|---|
   | `--mask s1,s2,s7 --only w8000` | mae 6.99 / max_delta 84 | **mae 1.14 / max_delta 28 (PASS)** |
   | `--mask s1,s2,s3,s5,s6,s7 --only w8000` | mae 7.28 (FAIL) | **mae 1.50 / max_delta 28 (PASS)** |

   (The tool's default `max_delta<=32` still flags `w0` at 1.23/87; per the P1 note `mae` is the
   gate and `max_delta` on AA edges is structurally large — unchanged by this fix.)
   Post-fix census: **41 547/41 547 draws `vbodiff=0`, 0 aliases.**

## Applies to

- The S7 row / P1 acceptance of `docs/gbi-free/PROGRESS.md`; the w8000 wedge is closed.
- **Every GBI-removal port that keeps Fast3D live while adding a native path in the same GL context**
  (`../perfect_dark/port/fast3d/gfx_citro3d.cpp` solves the same class with `cmdStateInvalidate`;
  the vault pattern is
  `30-architecture/patterns/gbi-interpreter-native-gpu-migration-seams.md`, Seam 1/2 context
  hand-back). The lesson generalizes past VAO/program/texture: **buffer bindings are context state
  too, and an interpreter that assumes its own binding survives (GL fixed-function interpreters
  almost always do — the binding is captured once at init) will be silently corrupted by any other
  code path that binds a buffer.**
- The instrument set: `TUROK_NATIVE_MESHLOG` now carries the only *independent* check
  (VBO readback vs CPU copy); `IDBUF`/`SKIPMESH` remain slot-keyed and agree by construction.

## Implications

- **A native draw that renders foreign geometry with a correct CPU-side AABB is a shared-context
  binding leak, not a transform bug.** Check the buffer *contents*, not the mesh description: add
  `glGetBufferSubData` + `memcmp` (and `GL_BUFFER_SIZE` vs the size you allocated) to the per-mesh
  log. The size mismatch is the tell — Fast3D re-specifies the store every draw, so the clobbered
  buffer's size becomes `4 * buf_vbo_len` for the last upload.
- Treat **create** paths as state-mutating exactly like draw paths. This file already had the rule
  for VAO 0 on the draw side (the "mixed-mode hazard" note near `tgfx_draw_mesh_mvp`); the create
  side was the half that was missed.
- Remaining P1 work is now only `sun` (S12, Phase 5) — the world pass, S6 sky and S7 shadows are all
  inside the imperceptible band against the GBI on the same binary.
