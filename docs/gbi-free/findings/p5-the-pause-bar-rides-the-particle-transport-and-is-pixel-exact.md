---
title: "P5 pause.c converted: the pause selection bar rides the particle transport and is PIXEL-EXACT against the GBI emit, with the bar proven to own 2.33 % of the frame"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, pause, s10]
---
# P5 `pause.c` converted: the pause selection bar rides the particle transport and is pixel-exact

## Finding

`CPause__DrawBar` (`src/PR/tengine/pause.c:1682`) — the pause / title menu **selection bar**, the one
P5 draw that iter 292 backed out because its staged marker appeared never to replay — is now a native
draw, and its GBI body (`gSPVertex` + 3 × `gSP2Triangles`, 18 triangles / 54 staged vertices,
`src/PR/tengine/pause.c:2013`-`src/PR/tengine/pause.c:2032`) is gated by `TUROK_GBI_DL`.

It needed **no new HAL primitive**. The bar is `G_CC_SHADE` geometry — rgb *and* alpha from the
per-vertex `cn` — under the pause ortho, which is exactly what `TGFX_PRIM_TRIS` (the S8/S9 particle
transport, `tgfx_native_stage_dyn`, `port/src/tgfx_common.c:818`) replays under the interpreter's LIVE
MP. The two matrix loads that make that MP the pause ortho are in `CPause__InitPolygon`
(`src/PR/tengine/pause.c:1649`) and stay ungated (MVP authority, the same rule `map.c`'s PROJECTION
load established). The material NAMES its state literally, because the prologue sets the render mode
with a **direct** `gDPSetRenderMode` that never passes through `CGeometry__SetRenderMode` — so the
engine's `current_render_mode` is stale here and must not be copied:
`TGFX_CC_SHADE` + `TGFX_RM_XLU_SURF`, no texture, no lighting/fog/cull flags
(`src/PR/tengine/pause.c:1974`-`src/PR/tengine/pause.c:1985`).

**The iter-292 inference "the marker never reaches the interpreter's replay" is retracted; the
transport replays.** On a frame that contains the pause overlay, the staged draw appears in the
dynamic census exactly once per bar emit: `[dyn] f=200 nv=54 tex=0 0x0 texA=-1..-1 shadeA=0..255
cc=28 rm=14 … ndc=(-0.51..0.52, 0.20..0.36) wmin=32.0`, and `TUROK_PAUSEBARLOG=1` counts **80
stages** in the capture run at the bar's own rect `(78.0,78.0 164.0x18.0)`. That reading could not be
taken on the frame iter 292 used because that frame had **no pause overlay in it at all**
(`docs/gbi-free/findings/the-pause-golden-scene-was-a-world-frame.md`), so staging, deleting or
mis-drawing the bar all produced the same picture. `wmin=32.0` is the second confirmation: the
replay inherited the pause projection (a precision-scaled ortho), not the world's perspective.

## Evidence

All measurements `GFX=egl`, 640x480, `TUROK_WARP=0 TUROK_FAKEINPUT=9 TUROK_FPS=0 TUROK_TICK_FPS=0`,
capture frame 200 (the pose the `pause` golden scene uses), `tools/ppm_ab.py`:

| pair | mae | bad_pct | max_delta | identical |
|---|---|---|---|---|
| native bar (`TUROK_NATIVE=all`) **vs** the same native arm with the bar forced back onto GBI (`+TUROK_PAUSEBAR_GBI=1`) | **0.0000** | 0.0000 % | 0 | **yes** |
| … same pair, with `TUROK_BARALPHA=255` (bar forced fully opaque) | **0.0000** | 0.0000 % | 0 | **yes** |
| `TUROK_GBI_DL=1` **vs** `=0`, both `TUROK_NATIVE=all` | **0.0000** | 0.0000 % | 0 | **yes** |
| … same pair with `TUROK_BARALPHA=255` | **0.0000** | 0.0000 % | 0 | **yes** |
| reference (`TUROK_NATIVE=0`) **vs** native (`all`), bar visible | 0.7401 | 0.2350 % | 18 | no |
| the bar's own coverage control: `TUROK_BARALPHA=0` **vs** `=255` on the native arm | 0.8067 | **2.3294 %** | 89 | no |

The first row alone would be a vacuous A/B if the bar drew nothing (the vault's
`30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`).
The last row is what makes it admissible: the same alpha lever moves **2.33 %** of the frame on this
pose, so the arms *do* render this draw, and the GBI and native bars then agree on every one of those
pixels — including at full opacity, where the bar is a 164x18 solid fill rather than a mostly
alpha-0 fade.

Gate neutrality is therefore real rather than "the draw left the frame": `TUROK_GBI_DL=0` compiles the
`gSPVertex`/`gSP2Triangles` block out (`src/PR/tengine/pause.c:2013`) and the frame does not move, at
either alpha.

3DS: `tools/ralph_emu_check.sh --shot` → `VERDICT: BOOT_OK` (boot.log reaches the game loop). The
device arm renders the bar through `TGFX_PRIM_TRIS` too (S10 is supported there since 3DS-7c), which
is the same transport 3DS-7b validated for particles; a device look at the pause overlay itself is
still un-taken (the emu gate boots warp 0 unpaused).

## Applies to

P5 (`pause.c`), S10, and any Fast3D→native port converting a hand-written menu display list:
(a) a menu bar built from `G_CC_SHADE` vertex colours is the *easiest* possible native transport —
     per-vertex colour, no texture, no lighting — and needs only the project's existing dynamic
     primitive path plus the DL-position marker;
(b) a draw whose state is set **directly** (`gDPSetRenderMode`) leaves the engine's mode globals
     stale, so the native material must name the render mode literally instead of copying it;
(c) the marker-replay question is answerable only on a frame that contains the draw — the same
     vacuous-scene trap `map` and `s9 verts=0` hit, and the reason `the-pause-golden-scene-was-a-
     world-frame.md` now pins frame 200.

## Implications

- `pause.c` is now **fully converted**: prologue emits gated (`src/PR/tengine/pause.c:1624`), the two
  matrix loads kept as authority, the combine decision kept, and the bar's draw gated with its
  transport in place.Every file in the P5 sweep is therefore converted except the emits classified as
  having **no native transport** on purpose (`tengine.c`'s pen-and-ink `G_RM_VISCVG` full-screen fill,
  under `CHEATFLAG_PENANDINKMODE`) — the P5 cleanup box's remaining half is the *build* flag
  (Fast3D compiled only in debug), not more file work.
- The `TUROK_PAUSEBAR_GBI` and `TUROK_BARALPHA`/`TUROK_BARLOG` capture-only levers stay in the tree as
  the scene-ownership instruments for this draw; defaults are inert.
