---
title: "S12: the sun's z-read is replaced by a region-graph ray, not by a depth readback"
project: turok
branch: experimental/gbi-free
date: 2026-11-29
status: finding
confidence: high
tags: [gbi-free, s12, sun, occlusion, ray, region-graph, parity]
related:
  - "[p1-shadow-already-covers-the-third-paint](p1-shadow-already-covers-the-third-paint.md)"
  - "[reference-maturity-perfect-dark-c3d](reference-maturity-perfect-dark-c3d.md)"
---

# The premise: the port had no occlusion data at all

`CSun__ReadZDepth` (`src/PR/tengine/sun.c:307`) does not read the z-buffer as memory. It points the
RDP **colour image** at an off-screen buffer and copies an 8×1 z-block into it with a
`gSPTextureRectangle`, then the scheduler's RDP-complete callback
(`CSunFrameData__RDPComplete`, `src/PR/tengine/sun.c:33`, called from
`src/PR/tengine/sched.c:644`) counts samples still at the far value and derives
`sun.m_Opacity = v/10`, weighting the sun's own pixel 3×.

Fast3D does not honour that colour-image redirect, so the port's `PLATFORM_PORT` branch skipped the
whole readback and hard-coded every sample to `0xffff` — i.e. **the sun was never occluded**. Any
geometry between the player and the sky still showed the full lens flare. That is what was left in
S12 (`docs/gbi-free/PROGRESS.md`, Phase 5): the sun *draws* (`COnScreen__DrawSun`,
`src/PR/tengine/onscrn.c:1395`, and `COnScreen__DrawLensFlare`, `:1433`) were already at parity via
the S10 2-D path; the measurement was dead.

# Why not a one-pixel depth readback (spec §4.7 option 2)

On the PC it would be trivial. On the target it is the wrong instrument: the PICA has no cheap
depth-texture copy, so a single-pixel readback is a GPU sync in the middle of the frame. §4.7
prefers option 1 — a CPU ray — precisely because it is deterministic, sync-free and **identical on
both targets**, and this seam is the one place where the naive port (read the GPU) and the honest
port (model the question) diverge.

# What the ray asks

March from the eye along the sun direction and compare the ray's `y` against the **ground plane of
the region the sample is standing over**. If the ray dips below the ground surface, a ridge/hill/
cliff is in front of the sun.

The region for each sample is carried by hopping `CGameRegion::m_pNeighbors[3]` — decoded by
`CGameRegion__TakeFromROMRegion` (`src/PR/tengine/romstruc.c:283`), so the point on the far side of a
ridge is compared against *that* ridge's height instead of the player's. This matters: using only
the player's region would extrapolate one plane across the whole level and never see the ridge.

**It deliberately does not call `CScene__NearestRegion`.** That function is an O(nRegions) scan of
every region in the level (`src/PR/tengine/scene.c:4552`); the per-frame version of exactly that scan
is what made the 3DS key-cinematic run in slow motion (`CLAUDE.md` §10, the key-pickup entry). A
neighbour hop is O(1)-ish per sample, so the test costs the same on a 153-region level and a
5786-region one.

Shape of the measurement (all in `src/PR/tengine/sun.c`, `#ifdef PLATFORM_PORT`):

* `Sun__SampleBlocked` — hop the neighbour graph until the region contains the sample's XZ, then
  `y < CGameRegion__GetGroundHeight(region, x, z)`.
* `Sun__RayClear` — geometric march, first sample 8 units out, ×1.25 per step, ≤40 steps, capped at
  4096 units (`SUN_RAY_MAX_DIST`).
* `Sun__NativeOpacity` — 9 rays on a 3×3 cluster spanning the RDP block's angular footprint
  (`SUN_RAY_ANGLE` = 3 px at the engine's 47.5° vertical FOV, `src/PR/tengine/scaling.h`), centre
  weighted 3× like the original, `opacity = Σw/11`.
* `CSunFrameData__RDPComplete` returns early under the seam: `m_DepthData` is never filled, so the
  z-block would be stale.

Gated on `tgfx_native_seam(TGFX_SEAM_S12)` (`port/include/turok_gfx.h:44`); the `#else` branch is the
original GBI path, byte-unchanged.

# Falsifiable instrument, because "opacity = 1.00" is also what a dead path prints

`TUROK_NATIVE_SUNTEST=1` casts three rays once the player exists and reports:

```
[suntest] down=blocked (MUST be blocked) up=clear slant=blocked -> PASS
```

`down` is the hard gate — a ray from the eye straight down *must* hit the ground the player is
standing on, so an inert implementation prints `down=clear` and `FAIL`. `slant` (ascends… descends
256 over 128 units of travel) leaves the player's own region, which is what proves the neighbour hop
runs; `up` is informational. Measured at warp 0, `TUROK_WARP=0`, on the EGL/GBM build.

`TUROK_NATIVE_SUNLOG=1` prints the per-frame opacity and sun screen position for scene work:

```
[sun] native opacity=1.00 sun=(-7107,7942,-7808) screen=(324,112)
```

# Parity, measured

`tools/golden_ab.sh --only sun --mask s12` — the `sun` scene exists for exactly this
(`tools/golden_capture.sh`, `TUROK_QA_SUN=1 TUROK_QA_PITCH=1.0`; the lever is
`src/PR/tengine/tengine.c:1676`, the pitch lever `src/PR/tengine/camera.c:801`):

| arm | mae | bad_pct (>10/255) | max_delta |
|---|---|---|---|
| `--mask s12` alone | **0.00** | **0.0000 %** | 0.00 |
| `--mask all` (whole native path) | 0.32 | 0.0000 % | 15 |

Isolated, the seam is **pixel-identical** to the GBI arm: at the warp-0 spawn the sun ray is clear
(opacity 1.00), which is the same value the old hard-coded `0xffff` produced, so the replacement
cannot be told from the band-aid by a pixel and had to be proved by the self-test instead. The
`--mask all` row is the pre-existing S10 2-D residual level, unchanged by this seam.

# Limits, stated rather than hidden

1. **Ground surfaces only.** A pure overhang spanning the ray with ground still below it is not
   detected (the sample is above the ground plane).
2. **Past 4096 units it stops looking** — the ray is already ~3000 units above the eye there, above
   any Turok terrain in the shipped levels.
3. Both limits **fail open** (report "not occluded"), i.e. towards the old behaviour, so a missed
   occluder degrades to the previous build and never invents a black sun.

# Reusable lesson

A GPU-readback seam looks like it needs a smaller version of the same readback on the new
hardware — and on a tile GPU that is the one operation to avoid. Reformulate it as the **game-space
question** it was really asking ("is level geometry between me and that point?") and answer it from
data the game already keeps resident. Two traps in that reformulation, both hit here: (a) the
obvious query, "nearest region to this point", is O(nRegions) and is already a documented 3DS
slow-motion source — use the neighbour graph that the region decode already populates; (b) the
replacement will usually reproduce the band-aid's answer on the *captured* scene, so a parity number
alone cannot distinguish "implemented" from "still dead" — add a ray with a **known** answer
(straight down) and let it fail loudly.
