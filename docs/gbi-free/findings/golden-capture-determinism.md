---
title: "Deterministic golden captures need TICK_FPS=0 (real-time interpolation makes renders wall-clock nondeterministic)"
type: finding
status: active
created: 2026-11-28
updated: 2026-11-28
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# Deterministic golden captures need TICK_FPS=0

## Finding
The port decouples render rate (`TUROK_FPS`) from logic rate (`TUROK_TICK_FPS`) and, when the
two differ, interpolates every rendered frame's player/camera transform by a **real-time** alpha
(`turok_render_alpha()` in `port/src/os_shim.c` = elapsed wall-clock / tick interval). That makes
a rendered frame a function of *when* it happened to be presented, so the **same command produces a
different image on every run** if `TUROK_TICK_FPS != 0`. Golden captures for renderer parity are
therefore only reproducible when **`TUROK_TICK_FPS=0`** (and `TUROK_FPS=0`): with a zero tick
interval `turok_render_alpha()` returns `0.0` and logic steps once per render frame, removing all
wall-clock dependence. Under those settings repeated runs are **bit-identical** (verified: raw-pixel
SHA-256 stable across reruns for every scene, including the pause/map/sun/tint overlays).

Concretely: `TUROK_TICK_FPS=30 TUROK_FPS=30` gave two different md5s for the identical command;
`TUROK_TICK_FPS=0 TUROK_FPS=0` gave identical pixels every time.

## Evidence
- `port/src/os_shim.c`: `turok_render_alpha()` returns `0.0f` when `g_tick_interval_ns <= 0`
  (line ~119); the tick clock sets `g_tick_interval_ns = 1000000000/TICK_FPS`, and with `TICK_FPS=0`
  it takes the `else { g_turok_logic_tick=1; g_tick_interval_ns=0; }` branch (line ~294), so the
  interpolated-path alpha is a constant 0.
- Empirical: `TUROK_WARP=0 TUROK_FPS=30 TUROK_TICK_FPS=30 ... CAPTURE_FRAME=150` twice ->
  `465bfb52…` vs `1ad0018f…` (DIFFER). `…TUROK_FPS=0 TUROK_TICK_FPS=0…CAPTURE_FRAME=150` twice ->
  `efe59308…` == `efe59308…` (SAME). Frame 20, 60, 150 all stable.
- This is the same render-interpolation system that caused the "portal to the void" / fall-death
  respawn loop / enemy regen loop bugs (CLAUDE.md §10): those manifest only at `FPS > TICK`. Here the
  same coupling is merely *measurement noise*, not a bug — but it breaks any pixel-diff CI.
- Harness: `tools/golden_capture.sh` pins `TUROK_FPS=0 TUROK_TICK_FPS=0` for every scene; the 9
  goldens under `docs/gbi-free/golden/` reproduce bit-for-bit.

## Applies to
- Phase 0.3 golden captures and every later parity check (S1..S13). Any renderer-parity diff must
  run the capture with `TICK_FPS=0`, or the diff is dominated by sub-frame camera interpolation
  rather than the renderer under test.
- Also relevant to any port of these N64 games whose harness captures frames: **if your port
  interpolates at render rate from a real-time clock, turn interpolation off before diffing frames.**

## Implications
- **Golden capture recipe:** `TUROK_FPS=0 TUROK_TICK_FPS=0 TUROK_WIN_W=640 TUROK_WIN_H=480`
  plus `TUROK_WARP=<n> TUROK_CAPTURE_FRAME=<f> TUROK_CAPTURE_PATH=<out.png>`, headless EGL/GBM.
  One scene ~5s. The EGL PNG writer emits stored (uncompressed) PNG; re-encode with
  `convert -strip -define png:compression-level=9` (~3.5x smaller, lossless).
- **Capture-only QA hooks** the overlay scenes need (instrumentation, env-gated, zero effect unless
  set — recorded here because they live in the working tree, not a committed changeset):
  - `port/src/input.c` ~115: `TUROK_FAKEINPUT=9` (settle then hold START -> pause) and `=10`
    (walk 180f then hold L, no turn -> stable automap). `=8` (committed) sweeps the map and is not
    deterministic-friendly for a still frame.
  - `src/PR/tengine/camera.c` ~780: `TUROK_QA_YAW` / `TUROK_QA_PITCH` add radians to the RENDER
    camera's yaw/pitch. The sun sits high in the sky; without `TUROK_QA_PITCH≈1.0` it is outside the
    default vertical half-FOV, so `TUROK_QA_SUN=1` alone shows nothing (`sun.m_Visible` stays 0).
  - `src/PR/tengine/tengine.c` ~1638: `TUROK_QA_SUN=1` forces `CTurokMovement.InSun=TRUE` so
    `CSun__ReadZDepth`/`COnScreen__DrawSun`/`DrawLensFlare`/glare run. ~1671: `TUROK_QA_TINT="r,g,b,a"`
    overlays a fixed full-screen tint through `CEngineApp__RenderTint` (seam S13).
  - `src/PR/tengine/sched.c` ~238: the port's `scSendCommand` calls `CSunFrameData__RDPComplete` on
    the finished last task (replicating the N64 `__scHandleRDP`, sched.c:626). Without it the
    scheduler thread never runs, `sun.m_Visible` stays FALSE, and the sun/flare NEVER draw on the
    port — a real port bug, not just capture scaffolding.
