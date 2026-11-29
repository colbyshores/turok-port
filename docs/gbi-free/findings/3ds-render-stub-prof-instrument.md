---
title: "3DS render stub — the PROF instrument for the Old 3DS game-sim floor"
project: turok
branch: experimental/gbi-free
date: 2026-11-29
status: finding
confidence: high
tags: [gbi-free, 3ds, prof, perf, instrument, old-3ds, feasibility]
related:
  - "[GBI_FREE_SPEC.md §1 Old 3DS caveat](../../GBI_FREE_SPEC.md)"
---

# A switch that removes ALL rendering while the game keeps running

The spec's Old-3DS feasibility verdict is gated on a PROF capture pair: run once normally, run
once with rendering stubbed out, and the difference is the cost of the renderer — leaving the
**game-sim floor** (AI, region queries, entity updates) that the Old 3DS must fit under. That
second capture needs a switch that removes rendering without removing the game. This is it.

## The switch

`turok.cfg` key `renderstub 1` (config.c: `g_cfg_renderstub`, default 0 = off). It is a **config
file** key rather than an environment variable because on real hardware you cannot set env vars —
`turok.cfg` lives next to the save file on the SD card (`sdmc:/3ds/turok/turok.cfg`).

Three GPU sites are gated, which is all of them:

| site | file | what it stops |
|---|---|---|
| draw recording | `port/fast3d/gfx_citro3d.cpp` — `gfx_citro3d_draw_triangles` | the vertex copy into the VBO and the command append (no draw is even recorded) |
| draw replay | `gfx_citro3d.cpp` — `replayRange` | the `C3D_DrawArrays` submissions (matters for a command list captured before the switch was flipped) |
| texture upload | `gfx_citro3d.cpp` — `gfx_citro3d_upload_texture` | `C3D_TexInit` / `C3D_TexInitMipmap` — texture upload is rendering cost, not game-sim |

Note the 3DS backend **records** draws into a command list and replays them later (with the
stereo per-eye replay), so gating only the replay would still leave the vertex-copy and
texture-upload cost in the measurement. All three are gated.

## Verified

In Mandarine, same build, same scene:

| | boot | frame |
|---|---|---|
| `renderstub 0` (normal) | BOOT_OK, `MEM frame=180` | 7,972 colours, mean 0.0220 |
| `renderstub 1` (stubbed) | BOOT_OK, `MEM frame=180` | **1 colour, mean 0** (blank) |

The game logic runs to the same frame either way — the interpreter's display-list walk, the
game's AI and region queries all still execute. Only the GPU work is gone. That is precisely the
P0.2 pair.

## Why it matters beyond this project

This is a **general** instrument for any N64→3DS port that has to answer "can the Old 3DS run
this game at all?": measure the game-sim floor with rendering removed, and compare it to the
device's budget. It is cheaper than reasoning about which costs dominate, and it is the only
measurement that isolates the part of the budget the renderer cannot touch.

## Related traps this avoids

* Vault: `50-tooling/agent-honesty-gates-performance-contract-template.md` — the measurement must
  be falsifiable; a "game-sim floor" that still included rendering would be a floor in name only.
* The emulator is not a hardware oracle (`3ds-emulator-masks-real-hardware-bugs.md`): the stub
  changes what the *renderer* does, so the PROF numbers it produces still need a real device.
