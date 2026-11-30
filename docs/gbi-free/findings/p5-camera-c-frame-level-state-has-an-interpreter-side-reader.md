---
title: "P5 camera.c: a frame-level emit has a reader in the INTERPRETER's own draw path, so 'the native mirror is right beside it' is not the test"
type: finding
status: active
created: 2026-12-06
updated: 2026-12-06
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, camera, state-authority]
---
# P5 `camera.c`: the eleventh file, and the first one where a "pure emit" really wasn't

## Finding

`src/PR/tengine/camera.c` has five GBI sites, all in `CCamera__DisplayListSetup`
(`src/PR/tengine/camera.c:1068`). The instinct — encouraged by the previous ten files — is that the
frame's projection/viewport/scissor are **pure emits**, because each is mirrored into the native HAL from
the *same* game-computed source a few lines later:

| emit | native mirror, same values |
|---|---|
| `gSPMatrix(PROJECTION, &m_mProjection)` (`:1141`) | `tgfx_set_projection_n64mtx(&pFData->m_mProjection)` (`:1149`) |
| `gSPPerspNormalize(m_PerspNorm)` (`:1156`) | **none — no consumer on either arm** |
| `gSPViewport(&CameraVp[even_odd])` (`:1163`) | `tgfx_set_viewport(vpr…)` (`:1179`) |
| `gDPSetScissor(…)` (`:1165`) | `tgfx_set_scissor(scr…)` (`:1181`) |
| `gSPLookAt(&m_LookAt)` (`:1192`) | none directly — it is the marker's live-lookat *source* |

**Gating all four "mirrored" emits broke the native arm.** Measured, whole tree, `TUROK_NATIVE=all`, w0
frame 120, headless EGL: gate 1 vs gate 0 → **mae 44.54, bad_pct 88.6%** (a wholesale viewport/projection
shift, not a shading residual). The reason is the one thing the native mirror cannot cover: **the
interpreter is still drawing.** `P5` deletes file by file, and `src/PR/tengine/tengine.c` (74 sites) is the
*last* file in the series — so every Fast3D draw it still emits in this same frame consumes the projection,
the viewport and the scissor. A mirror that feeds the *native* backend does nothing for those.

Isolating one variable (gate only `gSPPerspNormalize`, leave the other three) restores neutrality:
**gate 1 vs gate 0 at `TUROK_NATIVE=all` = mae 0.0000, bad_pct 0.000%**, deterministic across repeats
(run1-vs-run2 mae 0.0000 on both binaries). So `camera.c` contributes exactly **one** deletable emit today;
the other four are authority and leave **with** the interpreter.

`gSPPerspNormalize` is dead on both arms for a source-level reason, not a lucky one: it expands to a bare
`G_MOVEWORD(G_MW_PERSPNORM)`, and Fast3D's `gfx_sp_moveword` (`port/fast3d/gfx_pc.cpp:2661-2678`) has cases
only for `G_MW_NUMLIGHT` / `G_MW_FOG` / `G_MW_SEGMENT` — no persp-norm case, no default write — so the
interpreter drops it. Its only consumer on the real N64 was the RSP's own near-clipping, and `m_PerspNorm`
is written by `guPerspectiveF` (`src/PR/tengine/camera.c:950`, `:958`) purely to be emitted here.

**A trap inside the measurement protocol.** The cross-build **GBI arm** pair (`TUROK_NATIVE=0`, gate 1 vs
gate 0) reads **mae 32.57, bad_pct 75.1%, non-black coverage 95.8% vs 37.9%** — and that number is *not*
evidence about this file. `TUROK_GBI_DL=0` is a **whole-tree** gate: it also removes the ten already-
converted files' emits (world sections, particles, HUD, sky, map, tint…), so the gate-0 GBI arm is a
structurally broken configuration by construction. Use the GBI-arm pair only as "the delete is live
somewhere", never as a per-file control; the per-file control here is the *isolation* A/B (gate one emit,
re-measure).

## Evidence

- `src/PR/tengine/camera.c:1134-1192` — the converted function: a banner explaining why the three
  frame-level emits stay (`:1134-1141`), `#if TUROK_GBI_DL` around `gSPPerspNormalize` only
  (`:1151-1157`), the ungated `gSPViewport`/`gDPSetScissor` (`:1163-1167`), and the ungated `gSPLookAt`
  with its authority comment (`:1185-1192`). The `CameraVp[even_odd].vp.vscale` writes stay ungated because
  they are the viewport *source* for the native mirror.
- **Isolation A/B (the decisive one)**: gate 4 emits → `mae 44.54 / bad_pct 88.6%`; gate 1 emit → `mae
  0.0000 / bad_pct 0.000%`; both at `TUROK_NATIVE=all`, w0 frame 120, 320x240 headless EGL, deterministic
  (each binary run twice, mae 0.0000).
- **Code really leaves**: PC `camera.o` `.text` 8255 → 8241 B; ARM (`arm-none-eabi-gcc -O2`, PLATFORM_3DS
  flags) 10264 → 10224 B.
- Both gate values compile and link on PC (`TUROK_OUT=/tmp/tu_egl1` and `…/tu_egl0` `GFX=egl
  tools/build_port.sh`, rc=0 each) and the TU compiles on ARM both ways.
- Reader proof for the three: `port/fast3d/gfx_pc.cpp:2661-2678` (persp norm absent), and the frame's
  remaining `tengine.c` emits — `grep -c 'gS[PD]' src/PR/tengine/tengine.c` = 74 sites, still ungated.

## Applies to

Phase 5 (`P5 cleanup`), the `camera.c` row; and it **refines** the implication in
`docs/gbi-free/findings/p5-scene-c-draw-emits-are-only-the-sky-the-rest-is-state-authority.md` that
"`camera.c` … (6 sites …) are authority-only" — authority-*plus-one-dead-emit*, and the "authority" part is
now measured rather than argued. Generalizes to any GBI-removal port that deletes emits file by file: the
**read set of an emit is not only the native marker's read set** — while the interpreter still draws the
frame, its own draws read the frame-level state too, so frame-level emits (projection / viewport / scissor /
cycle type) are the LAST removal regardless of how faithfully the native path mirrors them. Test it by
isolation (gate one emit, re-measure), never by whole-tree differencing, and never read the cross-build
GBI-arm mae as a per-file signal.

## Implications

- The remaining `P5` draw-emit set is `tengine.c` (74 sites: S4/S13 fills + the frame setup) and
  `romstruc.c` (26) — and `tengine.c` must go **before** the frame-level state in `camera.c` can follow it,
  or the residual Fast3D draws lose their projection. Note this ordering in `PROGRESS.md`.
- `gSPLookAt` joins `mantis.c`'s `gSPSetLights1` in the "not gateable, it feeds the marker" class
  (`gate-a-gbi-emit-by-what-the-native-marker-reads.md`); the three frame-level ones join a *new* class the
  pattern did not cover: **readers inside the interpreter's own remaining draws**.
- A `TUROK_GBI_DL=0` endgame therefore needs a per-frame assertion, not a per-file one: while any GBI draw
  remains, at least one file must keep emitting the frame state.
