---
title: "The `pause` golden scene was a plain world frame — every pause A/B row measured the world, and the iter-292 'marker never replays' reading came from that vacuous frame"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, golden-scene, instrument]
---
# The `pause` golden scene was a plain world frame — every pause A/B row measured the world, and the iter-292 "marker never replays" reading came from that vacuous frame

## Finding

The `pause` golden scene (`tools/golden_capture.sh`, row `pause|90|150|TUROK_WARP=0
TUROK_FAKEINPUT=9`) captured **render frame 90**, but the pause overlay is not up yet at that
frame. The capture is **byte-identical** — `mae 0.0000`, `diff_pct 0.0000 %`, `max_delta 0`,
`identical yes` — to the same frame captured with **no fake input at all**. So the stored
`docs/gbi-free/golden/pause.png` was a plain warp-0 world frame, and every `pause` row in
`docs/gbi-free/ab/AB-REPORT.md` (the standing `mae 0.88 / bad_pct 0.0000 / max_delta 18` row) has
been a **world-scene** measurement wearing a pause label. `bad_pct 0.0000 %` was the tell that was
already in the report: a frame containing an overlay drawn by a seam under test cannot be
pixel-neutral across seam masks.

Two consequences, one of which retracts an inference:

1. **The scene is fixed.** At **frame 200** the menu *is* up: `mae 15.83 / bad_pct 42.20 % /
   diff_pct 43.83 / max_delta 250` against the identical no-input frame. The `pause` row now reads
   `pause|200|300|` and `docs/gbi-free/golden/pause.png` was regenerated from that pose
   (`sha e43aa460216f01c676cfe17a58462f0a5b08370a975831850df271dac3804bcc`).
2. **The iter-292 pause-bar conclusion is withdrawn as an inference (the observation stands).**
   iter 292 tried a `TGFX_PRIM_TRIS` stage of `CPause__DrawBar`'s 18 triangles, saw the `pause` A/B
   row stay byte-identical *including `diff_pct`*, and concluded the NOOP marker "is not reaching
   the interpreter's G_NOOP replay at all for this DL". That reading cannot follow from that
   measurement: **the frame had no bar in it**, so staging it, deleting it, or drawing it wrong all
   produce the same picture. Nothing was falsified.

**On a frame that actually contains the bar, the bar owns real pixels.** Forcing its vertex alpha
from the emitted `0` to `255` (`TUROK_BARALPHA=255`, the new scene-ownership lever) moves the
frame by `mae 0.81 / bad_pct 2.33 % / max_delta 89`. So the draw is live and visible, it must not
be gated blind, and the transport question ("does the marker replay, now that the bar is in the
frame") is **open and measurable** rather than closed.

## Evidence

Scene vacuity, `GFX=egl`, 640x480, `TUROK_FPS=0 TUROK_TICK_FPS=0`, `tools/ppm_ab.py`:

| pair | mae | bad_pct | max_delta | identical |
|---|---|---|---|---|
| `TUROK_WARP=0` @ frame 90 **vs** `TUROK_WARP=0 TUROK_FAKEINPUT=9` @ frame 90 | **0.0000** | 0.0000 % | 0 | **yes** |
| `TUROK_WARP=0` @ frame 200 **vs** same + `TUROK_FAKEINPUT=9` @ frame 200 | 15.83 | 42.20 % | 250 | no |
| frame 200 pause, `TUROK_BARALPHA=0` **vs** `=255` | 0.81 | 2.33 % | 89 | no |
| frame 90 pause, `TUROK_BARALPHA=0` **vs** `=255` (the vacuous pose) | **0.0000** | 0.0000 % | 0 | **yes** |

The last row is the mechanism in one line: on the old pose the alpha lever is inert, on the new
pose it is not — so the pose, not the draw, was the problem.

- `src/PR/tengine/pause.c:1889-1925` — the two capture-only probes: `TUROK_BARALPHA` (overwrite the
  bar's vertex alpha; the scene-ownership lever) and `TUROK_BARLOG` (per-emit rect, vertex count,
  `m_Alpha`). `TUROK_BARLOG=1` at frame 200 reports **80 emits** in a capture run, `poly=16`,
  `rect=(78.0,78.0 164.0x18.0)` — i.e. the bar is drawn 80 times before the capture.
- `src/PR/tengine/pause.c:1657-1681` — the block comment above `CPause__DrawBar`, rewritten to
  carry this measurement and to withdraw the iter-292 inference explicitly.
- `tools/golden_capture.sh` — the `pause` row (`200|300`) plus the note beside the scene table.
- `docs/gbi-free/PROGRESS.md` — the note under P5 cleanup that said "the bar's staged marker never
  replays" is superseded by this measurement.

## Applies to

P5 cleanup (pause.c) here; and to any port whose renderer A/B is driven from a scripted scene
table: **a scene row is a claim that the feature is on screen, and that claim needs its own
measurement.** The reusable check costs one extra capture: run the scene with and without the input
that is supposed to arm the feature and require them to DIFFER. A feature scene that is
byte-identical to the un-armed frame is measuring nothing.

## Implications

- **Next P5 step on `pause.c`** is now cheap and falsifiable: re-add the `TGFX_PRIM_TRIS` stage (it
  never failed a test), then A/B the new frame-200 pose `TUROK_NATIVE=all` vs `TUROK_NATIVE=0` — if
  the staged bar lands, `mae` falls toward the world residual; if it does not, `TUROK_NATIVE_DYNLOG=1`
  on this pose (which now has 80 bar emits) answers the marker question directly. Only then gate
  `CPause__DrawBar`'s emit under `TUROK_GBI_DL`.
- Two other scenes share the same shape and should be re-checked the same way before their rows are
  trusted again: `map` (already documented vacuous,
  `findings/the-golden-map-scene-does-not-contain-the-map.md`, and now `map|200|240`) and `sun`
  (`TUROK_QA_SUN=1`, `sun|60|120`) — the `sun` row is the largest residual in the report
  (`mae 2.09`), which is exactly what a scene that does not contain the effect would look like.
- Method note for the loop: this is the third time a golden scene was found vacuous (`map`, `s9
  verts=0`, now `pause`). The scene table needs an "is the feature in this frame" assertion, not
  just a frame number — the cheapest form is the input-ablation capture above.
