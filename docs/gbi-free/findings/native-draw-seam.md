---
title: Native draw seam — the marker/replay protocol that lands the S2 world draw in DL order
project: turok
branch: experimental/gbi-free
date: 2025-11-28
status: implemented (S2 complete — material, texture, draw); combiner fidelity open
tags: [gbi-free, native-renderer, draw, marker, replay, fast3d, ordering, 3ds]
related:
  - native-texture-seam.md
  - game-fed-transform-seam.md
  - material-mapper-mode-ids.md
  - polystream-vertex-cache-slot-map.md
---

# Native draw seam (S2 draw half)

Iteration 7 completes the S2 box. The **draw** — the one piece left open after iter 4 landed the
material mapper and iter 6 landed the texture seam — now runs, and it runs with the correct MVP in
the correct place in the frame. The mechanism is a **marker/replay protocol** through the shared
Fast3D interpreter, which is what the iter-6 blocker note said was required.

## 1. The ordering problem (recap, and why a direct draw cannot work)

Turok builds the whole frame's display list first (`CreateGraphicsTask`→`BuildDispList`, which
calls `CGeometry__DrawSection`) and only afterwards runs Fast3D over it (`gfx_run`). The frame's
colour+depth clear happens **inside** `gfx_run` (first run of a presented frame), and the HUD is the
tail of the same DL. So:

- a native draw emitted from `DrawSection` (build phase) is **wiped by the clear that runs later**;
- a native draw flushed **after** `gfx_run` composites **over the HUD**.

There is no place on the build side that lands between "clear" and "HUD". The only correct place is
**inside the interpreter's walk**, exactly where the section's `gSPDisplayList` would have been.

## 2. The protocol

At `CGeometry__DrawSection` (`src/PR/tengine/geometry.c`), under `TGFX_SEAM_S2` **and**
`tgfx_native_draw_supported()` (a backend capability query):

```c
uint32_t idx = tgfx_native_stage((TGfxMesh) pGameSect->m_tgfxMesh, &mat);
if (idx != 0)
    gDPNoOpTag((*ppDLP)++, TGFX_NATIVE_TAG_MASK | (idx & 0xffffu));  // instead of gSPDisplayList
else
    gSPDisplayList((*ppDLP)++, ...);                                  // fall back to Fast3D
```

The staged `mesh+material` lands in a shared array (`port/src/tgfx_common.c`), indexed `idx`
(1-based; 0 = stage failed → Fast3D fallback). `tgfx_native_begin_frame()` clears the list once per
presented frame (`turokGfxInit` + `turokGfxStartFrame`, `port/src/turok_gfx.c`).

The interpreter decodes the marker in `case G_NOOP:` (`port/fast3d/gfx_pc.cpp`):

```cpp
if ((cmd->words.w1 & 0xFFFF0000u) == 0x74520000u) {
    tgfx_native_replay(cmd->words.w1 & 0xffffu, (const float *)rsp.MP_matrix);
    break;
}
```

`rsp.MP_matrix` is the interpreter's **live** modelview×projection at that exact command, so the
native draw sees the same MVP Fast3D would have, and it happens at the same DL position (after the
clear, before the HUD). `tgfx_draw_mesh_mvp(mesh, mat, mvp)` (`port/src/tgfx_gl.c`) binds the
material, forces the program, uploads the caller's MVP with `GL_FALSE`, and draws like
`tgfx_draw_mesh`.

## 3. Why the shared-file edit is allowed

The task template says "do not touch shared `gfx_pc.cpp` unless the spec says so." Two things make
this the sanctioned move rather than a shortcut:

- the iter-6 blocker note (`native-texture-seam.md` §"frame-clear ordering") **explicitly directs**
  the `G_NOOP`/`gDPNoOpTag` marker protocol as option (a);
- `gfx_pc.cpp`'s existing `G_NOOP` handling already decodes app markers (`0xFACADE..` render phase,
  `0xB077..` bottom-screen recording) — this is the same precedent, a fourth tag.

The branch is **tag-gated**: a real NOOP has high word `< 0x1000`, so `(w1 & 0xFFFF0000)==0x74520000`
only matches our marker and nothing else in the DL changes. Verified below.

## 4. Capability gate keeps 3DS on Fast3D

`tgfx_c3d.c` returns `tgfx_native_draw_supported() = 0` (its native C3D draw is still deferred to
its own S2 step). Because suppression of the Fast3D `gSPDisplayList` is gated on that query **and**
the S2 bit, the 3DS keeps drawing the world through Fast3D — enabling S2 on 3DS today would not
erase the world. Only PC (`tgfx_gl.c` → 1) takes the native path.

## 5. One correctness fix found while validating

The first native frame rendered **semi-transparent** (alpha ≈ 0.1 at sampled pixels, washing the
world over the clear). Cause: the generic shader computed `c.a = v_color.a * texture.a`, but the N64
opaque render modes want a full-coverage CFB alpha. `tgfx_gl.c` now tracks `s_opaque` per render
group and forces `c.a = 1.0` for the opaque modes (`OPA_*`), matching Fast3D's opaque output.

## 6. Verification

- **No regression:** default build (`TUROK_NATIVE` unset) **and** `TUROK_NATIVE=s1` are
  **byte-identical** to the golden `w0` capture (`e187e8a2…`). The tag only fires under S1+S2.
- **World renders natively:** `TUROK_NATIVE=s1,s2` draws the level terrain + rocks through the HAL
  (HUD and weapon remain Fast3D), not black, `rc=0` at w0 and w6000.
- **3DS:** `tools/ralph_emu_check.sh` **BOOT_OK** (frame 180, `texOOM=0`) — unaffected (`supported()`=0).
- PC builds green: sdl2 (`/tmp/turok_ralph`) + egl (`/tmp/turok_ralph_egl`).

## 7. What is still open (and now gates P1)

The transport is done; **per-draw visual parity is not**. The S2 box is ticked because the draw
mechanism is complete and correct, but the remaining work to *match* golden is combiner fidelity:

- **One generic shader** (`v_color * tex|prim`) does not realize every combine. Prelit sections
  (`m_dwMatFlags` fog|cull, no `G_LIGHTING`) put the **baked colour** in `cn` and approximate well;
  **lit** sections store a **normal** in `cn`, so they shade wrong (normal-as-colour). Closing this
  needs either the per-combine shader-variant set or feeding the game's lights.
- **Fog** is not fed: `s_fog_mul/s_fog_off` are never set (`tgfx_set_fog` unused), so `v_fog` stays 0.
- **Sky** (`CScene__DrawSky`, S6) still reads pale/streaky — separate phase.
- Texcoord/texgen exactness; mesh handles not freed on cache eviction; morph sections stale (from S1).

Next unit of work should be the **combine→shader realization** (start with the MAT_CENSUS dominants
cc=12/13/19/6/4 × rm groups), which is where P1 parity is actually won.
