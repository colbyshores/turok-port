---
title: "P5 options.c: the gate carries a MISSING STATE HALF — a file-local ENV latch means an emit in another TU silently lost its tint on the native arm"
type: finding
status: active
created: 2026-12-05
updated: 2026-12-05
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# P5 `options.c`: the gate carries a missing state half

## Finding

`src/PR/tengine/options.c` is the tenth file in the P5 series and the first one where the conversion is
**not a pure delete**: gating its emit alone would have frozen a native-arm bug in place, because the
state half of that emit did not exist anywhere in the port.

Its five GBI sites split three ways:

1. **Two `gDPNoOpTag` markers — the native bottom-screen protocol, NOT gateable.**
   `gDPNoOpTag((*ppDLP)++, 0xB0770001u)` / `...0xB0770000u` (`src/PR/tengine/options.c:1190` and
   `src/PR/tengine/options.c:1203`, both inside
   `#ifdef PLATFORM_3DS`) bracket the rebind touch buttons that `port/fast3d/gfx_pc.cpp` decodes into
   `cmd->bottom` for the citro3d backend. They are the marker bridge itself; they leave with the
   interpreter, not before it. (Same class as the `TGFX_NATIVE_TAG_MASK` tags in `onscrn.c`.)
2. **One `gDPPipeSync` + two `gDPSetEnvColor` in `DrawLevelKeys` (`src/PR/tengine/options.c:2117-2127` after
   the conversion; the same loop before it) — GATEABLE, but
   only after publishing their state half.** This function tints the eight level-key icons: white when the
   key is held, `(55,55,255,200a)` when locked.
3. Nothing else.

**The state half was missing.** The native S10 arm does not read the display list's ENV at its marker; it
reads a **file-local static** — `s_on16_env` (`src/PR/tengine/onscrn.c:221`), written by `on16_env()`
(`src/PR/tengine/onscrn.c:223`) — which is folded into the precombined texels by `on16_tex()` and, through
the live ENV, into the texture cache key (`on16_hash`, `src/PR/tengine/onscrn.c:3290`). The file says so
itself (`src/PR/tengine/onscrn.c:3268-3273`:
*"the live ENVIRONMENT colour is latched in s_on16_env at every `gDPSetEnvColor` that can precede a staged
block"*), and **every `gDPSetEnvColor` inside `onscrn.c` obeys that**: each emit is followed on the next
line by its `on16_env(...)` pair under `#ifdef PLATFORM_PORT` (`src/PR/tengine/onscrn.c:1537`, `:1560`,
`:1609`, `:1618`, `:3193`, `:3221`, `:3837`). `DrawLevelKeys` is the **one `gDPSetEnvColor` in
the game that lives in another translation unit**, so it could not reach the static and had no pair:
under `TUROK_NATIVE=all` the level-key screen drew **every icon untinted** — the locked ones (blue) as
white, at `200a` promoted to `255a`.

**What was done:** an exported state setter, `COnScreen__Set16BitEnv()` (`src/PR/tengine/onscrn.c:238`,
declared in `src/PR/tengine/onscrn.h:346` beside `COnScreen__Init16BitDraw`), called from `DrawLevelKeys` **ungated** (that is the state
the native draw reads back) while the `gDPPipeSync`/`gDPSetEnvColor` emits go inside `#if TUROK_GBI_DL`.
The Fast3D arm is byte-for-byte unchanged — the added call only writes a static that only the native arm
reads.

## Evidence

- `src/PR/tengine/options.c:2099-2133` — the converted `DrawLevelKeys` loop: the state publish under
  `#ifdef PLATFORM_PORT` (`:2111-2116`), then the emit under `#if TUROK_GBI_DL` (`:2117-2127`), and
  `COnScreen__Draw16BitGraphic` (`src/PR/tengine/options.c:2129`) outside both.
- `src/PR/tengine/onscrn.c:221-241` — `s_on16_env`, `on16_env()`, and the new `COnScreen__Set16BitEnv()`
  with the rule written above it; `src/PR/tengine/onscrn.h:343-346` the declaration.
- `src/PR/tengine/onscrn.c:3268-3273` — the comment that states the contract: the ENV is DL state, latched
  at every `gDPSetEnvColor` preceding a staged block; getting it wrong "scales the whole HUD's alpha
  uniformly — and drops a flare's tint entirely".
- `src/PR/tengine/onscrn.c:3290-3302` — `on16_hash` includes `env[0..3]`, so a tint change also re-bakes
  the cached texel: the tint cannot be stale, but it must be *set*.
- **The delete is real, and both gate values link** (the P5 contract):
  `TUROK_OUT=/tmp/turok_ralph tools/build_port.sh` → gate 1, and
  `TUROK_OUT=/tmp/turok_ralph_g0 TUROK_GBI_DL=0 tools/build_port.sh` → gate 0. PC `options.o` text
  **9789 → 9630 B (−159)**.
- Both arms boot and render a level (`rc=0`, `TUROK_WARP=0 TUROK_MAX_FRAMES=150 TUROK_FPS=30`), for
  `TUROK_GBI_DL=1 NATIVE=all` and `TUROK_GBI_DL=0 NATIVE=all` and `TUROK_GBI_DL=0 NATIVE=0`.

## Applies to

Phase 5 (`P5 cleanup`), continuing the file-by-file gate; S10. Also S12 (`onscrn.c`'s flare chain is the
same latch). Generalizes to any GBI-removal port: **the "is this emit deletable?" test is not "does the
native path read this state?" but "does something publish this state for the native path?"** A state
latch that is a `static` in the emitter's own file has a file-local blast radius by construction, and the
first emit from a *different* TU is where it fails silently — no crash, no diff in the A/B if that scene is
not in the golden set.

## Implications

- Classify a file as **emit + its state half**, not emit alone. Before gating a `gDPSet*` that writes
  display-list state, grep the state variable: if it is `static` in another TU, the delete is blocked until
  an exported setter exists, and the setter call belongs **ungated** at the emit's site.
- The cross-file exception is exactly the case an in-file audit cannot see. `onscrn.c` looked consistent
  with its own rule and was; the violation was 2000 lines away in `options.c`. When a latch has a written
  contract, grep the *whole tree* for the emit macro, not just the file that documents it.
- A native-arm defect found during a P5 delete is worth fixing in the same change: gating the emit first
  would have made the bug unhittable (both arms wrong-but-for-different-reasons is still a diff of one) and
  therefore permanent.
- The neutrality A/B for this file is **vacuous for its own pixels** unless the keys screen is in the
  golden set — the pause scene shows the menu, not the level-key icons (same vacuity class as
  `docs/gbi-free/findings/the-golden-map-scene-does-not-contain-the-map.md`). The tint fix is verified by
  construction (the state the native draw reads, `src/PR/tengine/onscrn.c:3714-3717`, is now written), not by
  capture.
