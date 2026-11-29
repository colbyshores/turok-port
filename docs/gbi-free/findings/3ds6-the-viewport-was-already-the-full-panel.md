---
title: "3DS-6 — the viewport was already the full panel (the game publishes 0,0,400,240 and the native arm now carries it)"
type: finding
status: accepted
created: 2026-11-29
updated: 2026-11-29
source: session
iteration: 132
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, viewport, scissor, s4, parity, 3ds-6]
---

# 3DS-6 — the viewport was already the full panel (iter 132)

**Box NOT ticked.** The residual is unchanged: `warp 2000`, frame 300, native arm vs Fast3D reference reads
`mae 6.05 / max_delta 98 / 7118 unique colours`, on artifacts identical to iter 130's pair. The iteration
closed the **last named per-draw divergence** in the 3DS-6 residual list (iter 130 §5 candidate 1, "the
scissored/rotated per-cmd viewport") — and closed it the useful way: by making the native draw carry a clip
rect it did not carry before, and then measuring that on this scene the rect is the full panel in both arms.

---

## 1. The defect was real: the seam existed on both arms and only one consumed it

The `S4` seam is the game's own clip rect, converted by the *interpreter's* N64→backend function so there is
never a second implementation:

* `src/PR/tengine/camera.c:1160-1166` — under `TGFX_SEAM_S4`, `CCamera__DisplayListSetup` calls
  `turok_gfx_viewport_rect(vscale, vtrans, vpr)` / `turok_gfx_scissor_rect(...)` and hands the results to
  `tgfx_set_viewport` / `tgfx_set_scissor`.
* `port/fast3d/gfx_pc.cpp:2524` (`turok_gfx_viewport_rect`) and `:2536` (`turok_gfx_scissor_rect`) are that
  conversion — the same `gfx_adjust_viewport_or_scissor` (`gfx_pc.cpp:2467`) the RDP push uses at `:2511`.
* `port/src/tgfx_gl.c:2540-2542` consumes the stored rect at draw time (and `:618` says why: the interpreter
  pushes viewport/scissor **lazily**, at its first triangle, i.e. *after* the world's native markers).
* `port/src/tgfx_c3d.c` **stored it and consumed nothing** — its own comment said so out loud: *"the 3DS native
  draw is still deferred, so nothing consumes these yet"*, and `tgfx_draw_mesh_mvp` queued `vp 0,0,0,0`, which
  is `applyViewport`'s full-panel default (`gfx_citro3d.cpp:2836-2837`).

So a native world draw in a **letterboxed cinematic** (Turok's death/key cutscenes clip the world to a band via
`gDPSetScissor`, `camera.c:1151`) would have painted over the band edges while every Fast3D cmd beside it was
clipped. That is a latent defect independent of this scene's residual, and it is exactly the "border-shaped"
class the residual shape suggested.

## 2. What was added (one seam, end to end)

* `gfx_citro3d_native_queue` gained a `const int *sc` (NULL = no scissor); it fills the `DrawCmd`'s
  `scX/scY/scW/scH/scissorOn` — the *same* fields the Fast3D record path fills (`gfx_citro3d.cpp:2432-2434`) and
  the *same* `applyViewport` applies at replay (`:2828` defined, `:3217` called per cmd). One implementation, both arms.
* `tgfx_draw_mesh_mvp` passes `s_vp` when the mask published it (and falls back to `0,0,0,0` when it did not, so
  a mask without `s4` is byte-identical to before — the arm cannot change silently).
* One boot-log line names the resolved rect so the next reader does not have to infer it:
  `[tgfx3ds] natvp vp=0,0,400,240 sc=0,0,400,240 (S4)`.

## 3. The measurement: the rect is the full panel, on this scene, in both arms

Device, `warp 2000`, `capture_frame 300`, top panel 240×400, `native s1,s2,s3,s4,s5,s7`:

```
[tgfx3ds] natvp vp=0,0,400,240 sc=0,0,400,240 (S4)
```

`camera.c` feeds `tgfx_set_viewport` from the camera's own `vscale`/`vtrans`, and for Turok's world camera that
converts to the full 400×240 logical panel — and so does the scissor. The native arm's previous `0,0,0,0` was
therefore the *same* rect by a different route; the interpreter's world cmds carry the same numbers. The pixel
result is the same as iter 130's: `mae 6.05`, `7118` colours, identical to `iter130_B.ppm`.

⇒ **Candidate 1 is measured out.** Not because the rule was wrong (it was, and is now fixed for the cinematics),
but because on an uncropped gameplay frame "the clip rect" and "the full panel" are the same rectangle.

## 4. The residual, with a sign this time

The iter 129/130 description was shape-only. Adding signed per-cell means (40 px cells, `B − A`, `B` = native)
says the border bands are **B brighter, not shifted**:

| portrait region | landscape meaning | mean (B−A) |
|---|---|---|
| `x ∈ [0,40]`, all `y` | one full-height world edge band | **+5 … +10** (every cell) |
| `y ∈ [0,80]`, all `x` | the opposite edge band | ±1…2 mean, **|Δ| 5–10** |
| `y ∈ [320,400]` | | ±1…6 mean, **|Δ| 8–13** |
| interior `x ≳ 80, y ∈ [80,280]` | | 0–1, **|Δ| 0–3** |

So it is directional: one edge band is systematically **brighter by ~11 %** and the other two are
**zero-mean noise of ±10**. A sub-pixel shift and a colour-scale error are both excluded by the interior being
exact (iter 129 measured the shift minimum at (0,0) already), and a wrap/clamp difference is excluded by iter 130.
What remains is consistent with **one draw that covers an edge band and is realized differently** — a candidate
class the mask makes testable in one boot: `s6` (sky) and `s13` (tint) are *not* in the arm, so the sky is
Fast3D on both sides, which leaves the **translucent overlay** draws over the world (fade/tint, `S13`) and the
per-vertex-fog rounding of the geometry near the frame edge.

## 5. Metric integrity (third iteration, same lesson)

`bad_pct` on this pair under `max-channel |Δ| > 10` is **27.39 %**, `mean-channel` 21.24 %, `sum>10` 51.23 %,
all-three 14.27 %; `diff_pct` is 77.46 %. iter 129's remembered `3.66 %` is not reproducible from any of them and
iter 130 already stopped trying to match it. **The number that decided every verdict in 3DS-6 so far is `mae`**,
which reproduces to two decimals across boots and artifacts; the coverage figure is quoted with its definition
or not at all.

## 6. Files

* `port/src/tgfx_c3d.c` — the `s_vp`/`s_sc` comment (now consumed), the `natvp` line, the queue call's rect,
  `sc` on both probe call sites (NULL).
* `port/fast3d/gfx_citro3d.cpp` — `gfx_citro3d_native_queue(..., const int *sc, int matIdx)` filling
  `scX/scY/scW/scH/scissorOn`.
* `turok.cfg` (device, not tracked as source): the arm now carries `s4`, which is required for the game to
  publish the rect at all (`camera.c:1160` gates on the seam bit).
