---
title: "P5: a TUROK_GBI_DL=0 frame carries ZERO geometry commands — the interpreter survives only as the state-capture walker, and that is the finite remainder of the build-flag half"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5]
---
# P5: a `TUROK_GBI_DL=0` frame carries ZERO geometry commands — the interpreter survives only as the state-capture walker

## Finding

The P5 cleanup box's remaining half is "Fast3D only behind a debug build flag". Before deleting
anything at the link level, the question that decides the shape of the work is: **once the DL build
and the per-file emits are gone, what is the interpreter still DOING?** The answer, measured, is:

> Under `TUROK_GBI_DL=0` + `TUROK_NATIVE=all`, the frame display list contains **no geometry and no
> rasterisation commands at all** — not one `G_VTX`, `G_TRI1`, `G_TRI2`, `G_CULLDL`, `G_LINE3D`,
> `G_TEXRECT` or `G_FILLRECT` — and every remaining command is either a native-draw **marker**
> (`G_NOOP` with the `0x7452` tag) or an interpreter **state word** the marker path reads back
> (geometry-mode bits, the modelview matrix stack, the lookat axes).

So Fast3D's *rasteriser* half is already dead in that build (and its GL realisation dead with it);
what still pins `gfx_pc.cpp` into the link is the §2/§4 **capture TEE** — `gfx_run` walking the frame
DL to (a) dispatch markers in stream order and (b) publish `rsp`/`rdp` state those markers consume.
That is a bounded, nameable list, not "the interpreter".

Measured per frame at `w0`, `GFX=egl` 640x480, `TUROK_FPS=0 TUROK_TICK_FPS=0`, via the existing
`TUROK_NATIVE_DLCOUNT` instrument (`port/fast3d/gfx_pc.cpp:4212`, printer `:4223`, per-opcode
histogram at `:3413`):

| opcode | name | `=0` / `NATIVE=all` | `=1` / `NATIVE=0` (control) |
|---|---|---|---|
| `04` | `G_VTX` | **0** | 737 |
| `b1` | `G_TRI2` | **0** | 5038 |
| `bf` | `G_TRI1` | **0** | 250 |
| `be` | `G_CULLDL` | **0** | 145 |
| `e4`/`f6` | `G_TEXRECT`/`G_FILLRECT` | **0** | 9 / 3 |
| `c0` | `G_NOOP` — native markers | 344 | 0 |
| `b6`+`b7` | `G_CLEAR/P_SETGEOMETRYMODE` | 361+362 | 384+384 |
| `01` | `G_MTX` | 287 | 325 |
| `bd` | `G_POPMTX` | 21 | 30 |
| `03` | `G_MOVEMEM` (lookat axes) | 6 | 6 |
| — | **total commands** | **2146** | **15692** |

The pause and map scenes agree (pause: `c0:503`, total 2421; map: `c0:429`, total 2380), i.e. the
class split is a property of the build, not of the scene.

The four state classes that remain are exactly the ones the marker handler reads, and each was
already resolved to a consumer in iter 311:

1. **geometry mode** (`b6`/`b7`, ~1 pair per section) → `rsp.geometry_mode`, read by the marker path
   for `G_FOG` (`tgfx_set_geom_fog`, `port/fast3d/gfx_pc.cpp:3492`) and `G_TEXTURE_GEN`
   (`tgfx_native_set_lookat(rsp.lookat_enabled, …)`, `port/fast3d/gfx_pc.cpp:3470`);
2. **the modelview matrix stack** (`01`/`bd`) → the marker's MVP (`rsp.modelview_matrix_stack`);
3. **the lookat axes** (`03`) → texgen (`tgfx_native_set_lookat`);
4. **RDP state words** (`fc` combine, `fa`/`fb` prim/env, `f5`/`f3`/`f2`/`fd`/`ff`/`fe` tile+image,
   `ed` scissor, `f7` fill colour, ~110/frame) which now have **no consumer at all** in the `=0`
   build: nothing rasterises through `rdp`, so they are pure dead emits — the next deletion, and the
   only one that is not blocked on a publication.

## Evidence

- `port/fast3d/gfx_pc.cpp:3379` `gfx_run_dl` — the DL walker; `:3413` `++g_turok_dl_op[opcode]`;
  `:3423` `case G_NOOP` (the `0x74520000` marker dispatch); `:4212`/`:4223` the `TUROK_NATIVE_DLCOUNT`
  census printer (`gfx_end_frame`, every 60 frames). No new instrument was added for this finding.
- `port/include/turok_port.h:34-55` — `TUROK_GBI_DL` (unconditional, default 1) and the note that the
  markers ride the same DL and take the interpreter's LIVE MP.
- `src/PR/tengine/geometry.c:1646-1656` — the section submit gated at `=0` (a native-declined
  section draws nothing; no Fast3D fallback), which is why `G_VTX` is 0 rather than "the sections
  Fast3D still draws".
- `port/src/tgfx_common.c:586` — `tgfx_frame_owned()` defaults to `TUROK_GBI_DL ? 0 : 1`.
- Numbers: the table above; three scenes, one binary per arm
  (`/tmp/turok_gbi0` = `TUROK_GBI_DL=0`, `/tmp/turok_gbi1` = `=1`, both `GFX=egl`).

## Applies to

P5 cleanup (the build-flag half) and P5 acceptance ("Fast3D not linked into the 3DS release
build"); the census method applies to any Fast3D→native port that keeps the interpreter as a capture
TEE (`30-architecture/patterns/gbi-interpreter-native-gpu-migration-seams.md`, Seam 3).

## Implications

- **"Delete the interpreter" is really "delete the walker's rasteriser half".** The 15 692 → 2 146
  command drop shows the rasteriser is already unreachable under `=0`; excluding the Fast3D sources
  from the link therefore does not start with `gfx_pc.cpp` as a whole — it starts with a
  **state-only marker walker** (walk `G_MTX`/`G_POPMTX`/`G_MOVEMEM`/geometry-mode/`G_NOOP`/`G_DL`/
  `G_ENDDL`) that replaces `gfx_run_dl` for that build. Everything else in the file can go with it.
- **The dead `rdp`-state class is deletable first and cheaply** (~110 cmds/frame, no consumer), but
  it is *not* what blocks the link; do not confuse the two, or P5 looks done while `gfx_run` is still
  required.
- **Absence must not read as zero.** The `=1`/`NATIVE=0` control is what makes the zero counts a
  measurement: the same instrument reports 737 `G_VTX` and 5 038 `G_TRI2` when the DL is live.
