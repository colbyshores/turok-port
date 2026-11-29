---
title: "3DS-3e — capability is per PATH, and the first device world arm attributes cleanly"
type: finding
status: accepted
created: 2026-11-29
updated: 2026-11-29
source: session
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, capability-query, mask-bisect, measurement-harness]
---

# 3DS-3e — capability is per PATH, and the first device world arm attributes cleanly

**Iteration 124. Probe/preparation step for 3DS-6** (there is no 3DS-3e box in `PROGRESS.md`; this is the
step the 3DS-3d finding named as "the flip belongs to a per-path capability query, which is the next step").

## The defect being removed: one bit cannot describe two different backends

`tgfx_native_draw_supported()` was a single global answer. On GL it is honestly `1`: one GL transport
serves the world, the sky fan, the particles, the HUD quads and the automap lines, and the PC leg's
acceptance (`tools/golden_ab.sh --mask all`, 11/11 scenes) measured all of them. On Citro3D the
transports are **separate code**, and only one of them exists:

| seam | transport on Citro3D | state |
|---|---|---|
| S1 mesh build, S3 node transforms, S5 orchestration | none needed (CPU-side staging) | done |
| S2 world section | `tgfx_draw_mesh_mvp` → replay queue (`port/src/tgfx_c3d.c`) | done (3DS-1..3d) |
| S7 shadow decal | the same `tgfx_draw_mesh_mvp` (static quad) | done |
| S6 sky, S8 particles, S9 fx/swoosh, S13 tint | `tgfx_draw_dyn_mvp` — still a stub (`port/src/tgfx_c3d.c:2440`) | **missing** |
| S10 HUD/text | `tgfx_2d_quad` / `tgfx_2d_fill` — stubs (`port/src/tgfx_c3d.c:2446`, `:2450`) | **missing** |
| S11 automap | `tgfx_draw_lines` — stub (`port/src/tgfx_c3d.c:2436`) | **missing** |

So the single bit was stuck at 0 for an ordering reason (`gfx_citro3d` is record/replay, 3DS-3b) **and** a
capability reason. Flipping it to 1 would not "migrate" the sky, particles and HUD — it would **erase**
them, because each of those call sites asks the same bit before it stages anything
(`scene.c:3988`, `particle.c:2931`, `fx.c:1051`, `onscrn.c:3272`, `map.c:573`, `tengine.c:2019`).

## The change

* `tgfx_native_seam_supported(uint32_t seam)` — one query **per seam**
  (`port/include/turok_gfx.h:464`, `port/src/tgfx_gl.c:1582`, `port/src/tgfx_c3d.c:1686`).
  GL: constant `1`. Citro3D: `S1|S2|S3|S5|S7` → `path_supported = 0x00000057`, everything else `0`
  (fail-safe: the caller keeps its Fast3D `gSPDisplayList`).
* `tgfx_native_draw_supported()` is now `tgfx_native_seam_supported(TGFX_SEAM_S2)` on Citro3D
  (`port/src/tgfx_c3d.c:1669`) — it answers the question its doc comment actually asks ("can this
  backend render a staged world draw"), and nothing in the game logic depends on it any more.
* Every consumer asks about **its own** seam: `geometry.c:1528` (S2), `geometry.c:1724` (S7),
  `scene.c:3988` (S6), `particle.c:2931` (S8), `fx.c:1051` (S9), `onscrn.c:3272` (S10),
  `map.c:573` (S11), `tengine.c:2019` (S13).
* The device announcement prints the whole capability word, not just the world bit
  (`port/src/tgfx_common.c:64-79`): a `native all` arm on the device now says *which* seams it could
  legally carry instead of looking like four silent regressions.

S12 (sun / z-read) is deliberately **not** in the supported set: it needs no GPU transport
(`Sun__NativeOpacity` is a CPU region-graph ray) but it describes the sky arm, and enabling it while the
sky itself is a stub would create half an arm.

## The measurement — three arms, one scene, and the attribution is a bisect

`turok.cfg` (`sdmc:/3ds/turok/turok.cfg`) with `warp 2000`, `nativedrawprobe 0`, one key changed per arm.
Top-screen band rows 231..486 × cols 428..852 (= 424×256) of the 1280×960 Mandarine window, counted with PIL:

| arm | `native` | mae | bad_pct (>10/255) | reading |
|---|---|---|---|---|
| A | `0` (Fast3D) | — | — | baseline |
| C | `s1,s3,s5,s7` (mask **without** S2) | **2.72** | **3.97 %** | noise floor, see below |
| D | `s2` alone | **1.00** | **1.69 %** | inert — no mesh exists to draw |
| B | `s1,s2,s3,s5,s7` | **15.73** | **48.59 %** | the world arm engages |

Three readings, each load-bearing:

1. **The mask is live and the world arm engages.** Adding S1+S2 to C moves the frame from 2.7 to 15.7 mae,
   so something is drawn where Fast3D used to be. `BOOT_OK`, no crash, `texOOM=0`, and `linFreeKB` only
   drops 1 KB of retained mesh (`/tmp/boot_native_s2.log:26`), i.e. the native arm is on-device and cheap.
2. **S2 alone is inert, and that is the correct answer, not a bug:** the section meshes are built under
   S1 (`tgfx_native_mesh_selected`/`tgfx_mesh_create` in `CGeometry__Decompress`), so with only the S2 bit
   set there is no `TGfxMesh` for `tgfx_native_stage` to stage. Arm D's 1.00 mae is therefore the null
   arm — it *proves* the 15.73 comes from the draw path and not from the mask plumbing.
3. **The 3DS screenshot harness is NOT frame-locked, and that has a consequence for 3DS-6.** Arms A and C
   are both Fast3D frames of the same scene, and they still differ by **mae 2.72 / bad 3.97 %** — above the
   PC gate's `bad_pct ≤ 0.5 %`. The shot is taken at wall-clock time after N seconds of unpinned run, so
   enemy AI / camera state differ frame to frame. **`mae`+`bad_pct` cannot be evaluated on the emulator this
   way**; the 3DS leg needs a frame-indexed capture (the PC leg's `TUROK_CAPTURE_FRAME` equivalent) before
   any residual below ~4 % is meaningful.

Evidence files: `/tmp/arm_fast3d.png`, `/tmp/arm_nos2.png`, `/tmp/arm_s2only.png`,
`/tmp/arm_native_world.png`, and the device traces `/tmp/boot_native_s2.log` /
`/tmp/boot_s2only.log`. Device log line, arm B:

```
[tgfx] native mask = 0x00000057 draw_supported=1 path_supported=0x00000057
```

## What is still open (named, not waved at)

* **The 15.73 residual.** The native world draws something structurally different from Fast3D in the same
  frame (correlation of luma between the arms is 0.16, and the native arm is *brighter*, median ratio 1.11
  with a p90 of 1.72). That is 3DS-6's job, and it now has a bisect that costs one boot per arm.
* **The scissored viewport** (`tgfx_draw_mesh_mvp` still passes the full-panel default,
  `port/src/tgfx_c3d.c:1902`) — a letterboxed cinematic or an inset pass would draw full-panel.
* **A frame-locked device capture** — a prerequisite for measuring any of the above against a gate.

## Build / verification

* PC: green (`TUROK_OUT=/tmp/turok_ralph tools/build_port.sh` → linked). No PC behaviour change: GL
  returns 1 for every seam, which is what it already did.
* 3DS: green (`make -f Makefile.3ds`), four emulator arms `BOOT_OK` (`tools/ralph_emu_check.sh --shot`).
