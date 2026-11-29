---
title: 3DS-0 — the gate was the mask TRANSPORT, not the seam; corrected premise, and the seam now executes on ARM
type: finding
status: verified
created: 2026-11-29
updated: 2026-11-29
source: docs/gbi-free/PROGRESS.md (3DS-0), port/src/tgfx_common.c, port/fast3d/gfx_pc.cpp, port/src/config.c, port/src/tgfx_c3d.c
confidence: high
project: turok
tags: [gbi-free, native-renderer, 3ds, transport-getenv-vs-cfg, capability-query, seam-reachability]
---

# 3DS-0 — the gate was the mask transport, not the marker seam

## Correction first: the checklist's premise was wrong, and it matters

The 3DS-0 box said *"the marker/replay seam is compiled only for PC (`#ifdef PLATFORM_PORT` around the
`case G_NOOP` handler in `port/fast3d/gfx_pc.cpp`)"*. That is not what `PLATFORM_PORT` means in this tree:
`Makefile.3ds:62` defines **`-DPLATFORM_PORT=1 -DPLATFORM_3DS=1`** — `PLATFORM_PORT` is "any host", and the
`&& !defined(PLATFORM_3DS)` form is the actual PC-only gate. So the S2 marker/replay transport, the
`tgfx_native_replay` externs (`gfx_pc.cpp:1310-1326`) and the whole staging path are **compiled into the 3DS
binary already**; the 3DS `case G_NOOP` block simply sits *after* the `PLATFORM_PORT` one in the same switch
(`:3328`), so both markers are decoded on both targets.

What actually kept the 3DS native path dead was two different things:

1. **The mask had no device transport.** `tgfx_native_init` read `getenv("TUROK_NATIVE")` and nothing else
   (`tgfx_common.c`, the parser iter-101 recorded as *"getenv-only — no 3DS source, no cfg key"* = the P3 3DS
   leg's BLOCKED reason). The 3DS has **no environment variables** (CLAUDE.md §10: the audio banks failed the
   same way through `getenv("TUROK_ROM")`), so `g_turok_native` could never leave 0 on hardware. Default 0 =
   correct behaviour = indistinguishable from "the seam doesn't exist".
2. **The backend capability query is the real per-seam gate.** Every seam checks
   `(g_turok_native & TGFX_SEAM_x) && tgfx_native_draw_supported()` (`geometry.c:1528/1724`, `scene.c:3988`,
   `particle.c:2931`, `fx.c:1051`, `map.c:573`, `onscrn.c:3272`). `tgfx_c3d.c` returns 0, which is *right* —
   suppression must be gated on the capability, not on the seam bit (spec §7), or the world is erased with
   nothing drawn in its place. So the "gate" for the 3DS is 3DS-1..3 (shader, TEXENV, `C3D_BufInfo` draw),
   not 3DS-0. 3DS-0's honest content is **reachability + measurability**.

## What was changed

- **One parser, two transports** (`tgfx_common.c`): the existing grammar (refactored into `mask_parse`) is
  driven by `TUROK_NATIVE` when set, **else** by the new `turok.cfg` key `native <mask>`
  (`config.c`: parsed as a STRING key before the numeric path, saved with every other key — the
  loader↔saver parity rule; accessor `turokCfgNativeMask()` so the grammar stays in one file). **Precedence is
  deliberate: env wins.** `tools/golden_ab.sh` swaps arms by setting the env var on one launch, so a cfg key
  must never override an explicit env arm — and the PC leg is byte-unchanged because it always sets the env.
- **The mask announcement rides the device trace channel** (`tgfx_native_set`): `stderr` is not a usable
  device channel, so on 3DS it also emits through `plat3dsBootLog` (same `debug 1` gate as every other device
  trace) together with `draw_supported=`, i.e. the line names the exact state of the gate.
- **A device instrument for the seam that *does* run on ARM today** (`tgfx_c3d.c tgfx_mesh_create`): S1's
  mesh build is gated on the mask only (it happens at cart-decompress time, `geometry.c:2551`), so with
  `native s1` on hardware the retained mesh table is built — in `linearAlloc`. The first create now logs
  `nv`/`ni` and the cumulative linear bytes. That is the only observable of the gate before 3DS-3, and it is
  exactly the table the C3D draw will consume.

## Measurement (Mandarine, warp 2000, `debug 1`, `native s1` in `sdmc:/3ds/turok/turok.cfg`)

```
[tgfx] native mask = 0x00000001 draw_supported=0 (3DS-0 gate)
[tgfx3ds] seam live: mesh #1 nv=9 ni=24 linear=1KB total=1KB
```

`VERDICT: BOOT_OK` (reached the game loop, `MEM frame=60`), and the world still rendered through Fast3D
because `draw_supported=0` — i.e. arming the mask on device changes nothing visually yet, which is the
required fail-safe. Both lines are falsifiable: the first disappears if the cfg transport regresses, the
second if the S1 seam stops executing on ARM.

## The hazard this creates, stated plainly

`native s1` on device now builds (and `linearAlloc`s) the mesh table **with no consumer**, and the linear heap
is the tightest FCRAM slice (where PICA textures live; the OG-3DS tier already repacks to 16-bit to fit). The
cfg key defaults to `"0"` and is not in the options menu, so the only path to it is a hand-edited
`turok.cfg` — acceptable for a migration lever, but: **do not arm `native all` on a device until 3DS-3 draws.**
The instrument's `total` is *cumulative* allocated, not live (release decrements nothing); the live/cumulative
pair — and the peak at warp 2000 — is the first measurement 3DS-3 should take, because it is the budget the
C3D retained draw and the 3DS-5 linear-memory rule are judged against.

## What this does NOT close

- **3DS-6** (parity on device) is untouched: with `draw_supported=0` both arms render via Fast3D, so there is
  nothing to A/B yet. The mask is now *armable* on hardware, which was the prerequisite.
- 3DS-1 (shader), 3DS-2 (TEXENV + blend/depth from the key), 3DS-3 (draw), 3DS-4 (texture swizzle) unchanged.

## Reusable rules

- **"Compiled only for X" must be checked against the build's actual `-D` set, not against the macro's name.**
  Here `PLATFORM_PORT` reads as "PC" and is in fact "any host"; the real PC-only form in this tree is
  `#if defined(PLATFORM_PORT) && !defined(PLATFORM_3DS)`. A checklist premise built on the name cost a whole
  sub-task's framing.
- **A lever with a single transport that the target lacks (env var on a console) reads exactly like "the
  feature doesn't work there".** Before porting an entire backend, check the *control plane*: the 3DS needed a
  cfg key, not a shader.
- **Separate "reachable" from "capable".** Capability stays a backend query (`tgfx_native_draw_supported`), so
  arming the migration mask on a target whose backend cannot draw degrades to the old path by construction —
  which is what let this land without touching rendering.
