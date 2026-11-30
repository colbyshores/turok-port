---
title: "P5: DrawSection's RDP-state emits are gated (record kept, word gone) — and geometry mode is the one boundary the gate cannot cross without a gfx_pc change"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5]
---
# P5: DrawSection's RDP-state emits are gated (record kept, word gone) — and geometry mode is the one boundary the gate cannot cross without a gfx_pc change

## Finding

The iter-310 hand-off named the remaining P5 work as geometry.c's "interpreter state authority"
emits — `gDPSetPrimColor` / `gSPSetGeometryMode` / `gDPSetAlphaCompare` / `gSPTexture` in
`CGeometry__DrawSection`, "whose words the native material and the C3D plan read back". That
premise splits cleanly in two once each word is traced to its actual consumer:

1. **Five of the six have no native consumer at all**, and their state is either already published
   directly or derived independently by the material builder. They are gateable **today** with the
   state half kept. Under `TUROK_GBI_DL=0` they expand to `((void)0)` through new one-line wrappers
   (`turokEmitTexLod`, `turokEmitTextureOff`, `turokEmitPipeSync`, `turokEmitBlendColor`,
   `turokEmitAlphaCompare`, `src/PR/tengine/geometry.c:254-266`), and the two capture wrappers
   `turokEmitPrimColor`/`turokEmitEnvColor` lose only their `gDPSet*` line while keeping their
   `turokRecord*` call (`geometry.c:110-127`) — the record IS the material's input.
2. **`gSPSetGeometryMode`/`gSPClearGeometryMode` are the real state-authority pair and must stay.**
   Their word lands in `rsp.geometry_mode`, and the native-draw marker handler *reads it on both
   arms*: `G_FOG` → `tgfx_set_geom_fog` and `G_TEXTURE_GEN` → `rsp.lookat_enabled` → the lookat-axis
   publish (`port/fast3d/gfx_pc.cpp:3470` and `:3492`). Gating them needs a direct geometry-mode
   publication into the marker path — a `gfx_pc.cpp` change the spec's §5 ground rules exclude from a
   seam turn — not a gate.

That is the deliverable of this turn: **the last gateable population in this file is gated, and the
file's terminal boundary is named and justified rather than left as an unexamined "state authority"
label.**

## Evidence

**Consumer map (each traced, not assumed):**

| emit | native consumer | why it is not this word |
|---|---|---|
| `gDPSetTextureLOD` | `TGFX_MF_NO_MIP` | derived from the texture FORMAT (`geometry.c:1008-1011`: only `MM16RGBA` samples mips); consumed at `port/src/tgfx_gl.c:1538` / `port/src/tgfx_c3d.c:1886` |
| `gSPTexture(…, G_OFF)` | the material's `TGFX_NULL` handle | the builder's `hasTexture` argument, not `rdp.texture` |
| `gDPSetPrimColor` | `s_turokSecPrim`, `pOut->prim_lod` | record at the emit site (`geometry.c:110-116`) and `m_pFormat->m_Effect` (`geometry.c:876`) |
| `gDPSetBlendColor` | none | no HAL material flag or C3D plan field encodes a blend colour |
| `gDPSetAlphaCompare` | `s_dl_ac_thresh` | written DIRECTLY at both sites (`geometry.c:1515`, `:1665`) — the pre-existing publication that sets `TGFX_MF_ALPHA_MASK` |
| `gDPPipeSync` | none | the marker handler calls `gfx_flush()` itself (`gfx_pc.cpp:3484`) |
| `gSPSetGeometryMode` / `gSPClearGeometryMode` | `tgfx_set_geom_fog`, `rsp.lookat_enabled` | **read back by the marker on both arms — stays** |

Gate neutrality, **same scene / same binary except the gate**, `TUROK_NATIVE=all`, `GFX=egl`
640x480, `TUROK_FPS=0 TUROK_TICK_FPS=0` (`tools/golden_capture.sh`'s scene table), compared with
`tools/ppm_ab.py`:

| scene | frame | mae (`=1` vs `=0`) | max_delta | px > 10/255 |
|---|---|---|---|---|
| `w0` | 120 | **0.0000** | 0 | 0 |
| `pause` | 90 | **0.0000** | 0 | 0 |
| `map` | 200 | **0.0000** | 0 | 0 |
| `tint` | 60 | **0.0000** | 0 | 0 |
| `w6000` | 120 | 0.0706 | 1 | **0** |

The `w6000` row is the pre-existing ±1-LSB dither residual (identically `0.0706 / max 1 / 0 px` in
iters 304, 305 and 310) — not this change; the gate is compile-time and both arms run the same
native draws there.

**Attribution controls** (an identical pair falsifies nothing unless the arms render differently —
vault `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`):

| control | mae | reading |
|---|---|---|
| `TUROK_NATIVE=0`, `w0`, `=1` vs `=0` | **52.93** | the gated emits were LIVE in the interpreter arm (they are compiled out now) |
| `=0` binary, `w0`, `TUROK_NATIVE=all` vs `TUROK_NATIVE=0` | **53.03** | the `=0` build's frame really is the native arm |

Both numbers reproduce iter 310's isolated-TU controls (`45.10`/`53.03` shapes, same magnitudes),
so the neutrality claim above is against a pair whose arms demonstrably render differently.

Compilation, both gate values on both targets (the 3DS make keys objects by path, not by defines, so
the ARM objects were compiled by hand from the identical flags):

| target | `TUROK_GBI_DL=1` | `=0` |
|---|---|---|
| PC (`tools/build_port.sh release`, `GFX=egl`) | links (77 game + 105 libaudio TUs) | links |
| ARM `geometry.o` (`arm-none-eabi-gcc -O2`) | 16 656 B text | 14 046 B text (**−2 610 B**) |

3DS emulator gate on the default build: `tools/ralph_emu_check.sh --shot /tmp/p5_state.png` →
**`BOOT_OK`** (reached the game loop; last `boot.log` line a `[gbdraw]` native-draw record).

## Applies to

- P5 cleanup (geometry.c's DrawSection), S2/S1, and any Fast3D→native port deleting per-draw RDP
  state emits.
- The reusable rule this turn adds to the series: **when a hand-off says "the native side reads this
  word back", trace the word to a `file:line` before deciding.** Two of the four named words were
  read back; the other four were labeled by association with the file. The publish/don't-publish
  decision is per WORD, not per function.

## Implications

- `TUROK_GBI_DL=0` now carries, in `geometry.c`: the geometry-mode pair (with the reason written at
  the gate), the `gDPNoOpTag` native markers, the gated `gSPDisplayList` fallback, and the MVP/state
  loads the native plan needs. Nothing else in the file emits GBI.
- **Next P5 steps**, in order of what the measurement now bounds: (a) `pause.c`'s
  `CPause__DrawBar` — still a GBI emit in both arms, blocked on the bar's staged marker never being
  replayed (the named next probe at `pause.c:1660`), so it must be diagnosed before it can be gated;
  (b) geometry mode, which needs a direct publication into the marker path (a `gfx_pc.cpp` change,
  therefore a spec-level decision rather than a seam turn); (c) then P5 acceptance —
  `TUROK_NATIVE=all` over the whole golden set with `TUROK_GBI_DL=0`, plus the 3DS release build with
  Fast3D unlinked.
