---
title: Game-fed transform seam — feeding the native HAL the same MVP Fast3D uses
project: turok
branch: experimental/gbi-free
date: 2025-11-28
status: implemented (S3/S4 groundwork); native draw still open
tags: [gbi-free, native-renderer, transform, fast3d, matrix, 3ds]
related:
  - material-mapper-mode-ids.md
  - polystream-vertex-cache-slot-map.md
  - gbi-free-hal-skeleton.md
---

# Game-fed transform seam

## Problem (why S2's draw was blocked)

Turok builds the **entire frame display list first** (`turokGfxRun` → the game emits all
`Gfx` into a buffer) and only then runs Fast3D over it (`gfx_run`). So at
`CGeometry__DrawSection` (the build pass, where S1 already has a `TGfxMesh` in hand) the
`gfx_pc` modelview/projection are **last frame's** — the `gSPMatrix` for this section is
still just bytes in the DL buffer. A native `tgfx_draw_mesh` emitted from `DrawSection`
thus has no correct MVP.

Two designs were on the table:

* **(2a) interpreter-recorded retained draw** — read live matrices *inside* `gfx_pc.cpp`
  while it interprets the DL (perfect_dark / gdx-3ds style). Correct but needs a handoff
  inside the shared, off-limits `gfx_pc.cpp`.
* **(2b) game-fed `tgfx_*mtx` mirror** — the game itself pushes the same matrices into the
  HAL at the `gSPMatrix` emit sites (the spec's stated S3/S4 model), so the HAL stack
  tracks Fast3D's exactly.

**Decision: (2b).** It keeps every edit in `port/` + game source, touches no shared file,
and — crucially — the HAL's own matrix math already reproduces Fast3D's, so no new
semantics are introduced. 2a is revisited only if a later seam (dynamic geometry, occlusion
queries) needs genuinely interpreter-internal state.

## Why 2b is exact, not approximate (the parity proof)

Fast3D (`port/fast3d/gfx_pc.cpp`):

```
MP[i][j] = Σ_k modelview_top[i][k] * P[k][j]        // gfx_matrix_mul(rsp.MP_matrix, mv, P)
out[r]   = Σ_c MP[c][r] * v[c]                      // vertex transform reads MP[c][r]
```

HAL (`port/src/tgfx_gl.c`):

```
mat_mul(t, a, b):  t[c*4+r] = Σ_k a[k*4+r] * b[c*4+k]
mvp = mat_mul(s_proj, s_mv_top)
glUniformMatrix4fv(..., GL_FALSE, mvp)              // column-major upload
```

With `a = P`, `b = modelview` (both stored in Fast3D's `[i*4+j] == matrix[i][j]` layout),
`mat_mul` gives `mvp[i][j] = Σ_k modelview[i][k]·P[k][j] = MP[i][j]`. `GL_FALSE` is
column-major, so GLSL sees `M[c][r] = mvp[c*4+r] = MP[c][r]`, and `out[r] = Σ_c M[c][r]·v[c]`
— **identical** to Fast3D. So the HAL produces the same clip-space vertices as long as
`tgfx_set_projection` / `tgfx_load_n64mtx` receive the *same* projection/modelview numbers
Fast3D received, and the N64 `Mtx` decode matches Fast3D's.

## The N64 `Mtx` decode was wrong (fixed)

The HAL skeleton's `n64mtx_to_float` was a naive `s[i] / 65536` over 16 contiguous words.
An N64 `Mtx` (`libultra PR/gbi.h`) is **not** that: the **first 8 int32 words are the
integer portion, the last 8 are the fraction portion**, two 16-bit elements packed per word
(high half = left element). It also isn't column-major/interleaved the way the naive read
assumed. `CMtxF__ToMtx` (`src/PR/tengine/graphu64.c`) writes exactly this split layout.

The decode is now character-for-character equal to `gfx_sp_matrix`'s
`GBI_FLOATS`-disabled branch (`gfx_pc.cpp:1278-1285`):

```c
int32_t  int_part  = addr[i*2 + j/2];
uint32_t frac_part = addr[8 + i*2 + j/2];
out[i*4+j]     = (int32_t)((int_part & 0xffff0000) | (frac_part >> 16)) / 65536.0f;
out[i*4+j + 1] = (int32_t)((int_part << 16) | (frac_part & 0xffff)) / 65536.0f;
```

Both backends (`tgfx_gl.c`, `tgfx_c3d.c`) share the corrected helper; the naive version was
dead code (no caller), so this is behaviour-neutral until a native draw consumes the stack.

## What landed this iteration

* `turok_gfx.h`: `void tgfx_set_projection_n64mtx(const void *mtx);`
* `tgfx_gl.c` / `tgfx_c3d.c`: corrected `n64mtx_to_float`, added the setter.
* `turok_port.h`: `#include "turok_gfx.h"` in the `PLATFORM_PORT` block so the game source
  can call the HAL from its `#ifdef PLATFORM_PORT` sites (the header is C-clean; the N64
  build never sees it).
* `camera.c:1128` (`CCamera__DisplayListSetup`) — after the projection `gSPMatrix`, mirror
  `pFData->m_mProjection` into the HAL under `TGFX_SEAM_S4`.
* `romstruc.c:2522` (`CGameStaticInstance__Draw` "instance orientation") — after the
  modelview `G_MTX_LOAD`, mirror `pThis->m_mOrientation` under `TGFX_SEAM_S3`. This is the
  world-terrain base (grid static instances); actors extend it via the `DoDraw`
  `MUL`/`PUSH` path (next S3 sub-step).

## Ordering / coexistence (why this is safe next to Fast3D)

Per frame: `gfx_start_frame` (frame open + color/depth clear) → `CEngineApp__UpdateGAME` →
`BuildDispList` (**native draws would land here, after the clear**) → `gfx_run` (Fast3D
draws) → present. A native draw during the build phase therefore composites into the frame
*before* Fast3D's draws, with `gfx_start_frame`'s clear already done — no ordering hazard.
The one caveat is that Fast3D owns viewport/scissor and re-issues them when it interprets
`gSPViewport`/`gDPSetScissor`; feeding those into the HAL **now** (before any native draw)
would perturb the frame Fast3D renders, so viewport/scissor mirroring is deliberately
**deferred** to the native-draw sub-step, where the HAL can apply its own state at draw time
without touching Fast3D's.

## Verification

* PC: `TUROK_OUT=/tmp/turok_ralph tools/build_port.sh` → green.
* Golden parity (inert): `w0` capture with the seam **off** → `e187e8a2…` == MANIFEST; with
  `TUROK_NATIVE=s3,s4` → same hash, rc=0 (the mirror runs but nothing draws).
* 3DS: `tools/ralph_emu_check.sh --shot` → **BOOT_OK**, foggy-temple frame renders.

## Still open

* **S3 remainder:** `CGameObjectInstance__Draw` (romstruc.c:8905) + `DoDraw` node
  `MUL`/`PUSH`/`POP` mirroring so actors keep the HAL stack in lock-step.
* **S2 draw:** `tgfx_bind_material` + `tgfx_draw_mesh` from `DrawSection` (suppressing the
  section `gSPDisplayList`), plus the texture-loader seam (`CTextureLoader__LoadTexture` →
  `tgfx_tex_create`) — all world content is textured, so a visible native pixel needs both.
* **Viewport/scissor** mirroring, applied at draw time (see above).

## Referenced artifacts (paths)

* `../perfect_dark/port/src/pdgfx_c3d.cpp` (PD's native draw: matrices are read inside the interpreter)
* `../perfect_dark/docs/gbi_removal/SPEC.md` (the four gates)
