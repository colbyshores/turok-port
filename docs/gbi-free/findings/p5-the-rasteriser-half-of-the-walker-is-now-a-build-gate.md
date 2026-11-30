---
title: "P5: the rasteriser half of the display-list walker is now a compile-time gate (TUROK_GBI_RASTER)"
type: finding
status: active
created: 2026-12-01
updated: 2026-12-01
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5]
---
# P5: the rasteriser half of the display-list walker is now a compile-time gate

## Finding

The P5 finding `p5-the-gbi-dl-zero-frame-carries-no-geometry-only-state-and-markers.md` proved that a
`TUROK_GBI_DL=0` frame carries **zero** geometry/raster opcodes, so the remaining job is to make that a
*compile-time* fact — delete the rasteriser half of `gfx_run_dl` from the `=0` build instead of relying on
the game never emitting those commands. This step does exactly that for the pure-geometry opcodes.

The walker now has a sub-flag, `TUROK_GBI_RASTER`, defined from `TUROK_GBI_DL` in `port/fast3d/gfx_pc.cpp`:

- `TUROK_GBI_DL=1` (default) → `TUROK_GBI_RASTER 1` → the geometry bodies compile exactly as before (the
  A/B reference arm is byte-unchanged).
- `TUROK_GBI_DL=0` → `TUROK_GBI_RASTER 0` → the `G_VTX`, `G_TRI1`, `G_TRI2`, `G_LINE3D` and `G_TRI4`
  bodies are **compiled out of the switch**. The `case` labels that were only reachable through those bodies
  (TRI2/LINE3D) vanish with them, so a stray command falls to the existing warn-and-skip `default:`.

**The boundary is deliberate and safe.** Only the *pure geometry emit* opcodes are gated. The state words the
marker path reads back — `G_MTX`/`G_POPMTX`/`G_MOVEMEM`, geometry mode (`G_SET`/`G_CLEARGEOMETRYMODE`),
`G_SETOTHERMODE_L/H` (the marker reads `rdp.other_mode_l`), `G_SETFOGCOLOR` (the marker reads
`rdp.fog_color`), and the native `G_NOOP` marker itself — are **not** touched. Gating a state setter would
silently change the shading the native path derives from the interpreter's live `rsp`/`rdp`, which is the
exact failure the S2 marker contract exists to prevent.

This is a *build* change, not a runtime one: under `=0` those opcodes were already zero-frequency, so
behaviour is identical; the win is that the rasteriser bodies are no longer in the object for a build that
cannot use them. The next sub-step (gating the *function definitions* so the object code is not merely
unreachable but unlinked) is still open — see "still open" below.

## Evidence

- `port/fast3d/gfx_pc.cpp:3379-3394` — the `TUROK_GBI_RASTER` build-gate block and its rationale comment.
- `port/fast3d/gfx_pc.cpp:3589-3605` — `G_VTX` body gated (`case G_VTX:` at `:3589`, `#if TUROK_GBI_RASTER`
  at `:3590`, `#endif` at `:3604`).
- `port/fast3d/gfx_pc.cpp:3630-3660` — `G_TRI1` (`:3630`), the `G_TRI2`+`G_LINE3D` block (`:3641-3654`), and
  `G_TRI4` (`:3655`) gated.
- `tools/build_port.sh:89` — the fast3d C++ compile line now carries `-DTUROK_GBI_DL=$GBI_DL` (it did not
  before; the port C TUs did, at `:73`).
- `Makefile.3ds:104` — `F3D_CFLAGS` now carries `-DTUROK_GBI_DL=$(or $(TUROK_GBI_DL),1)` (verified:
  `make -f Makefile.3ds -n objects` shows `TUROK_GBI_DL=1` on the `gfx_pc.cpp` command).
- Builds: `TUROK_OUT=/tmp/turok_ralph tools/build_port.sh` (=1, green, links) and
  `TUROK_OUT=/tmp/turok_gbi0_chk TUROK_GBI_DL=0 tools/build_port.sh` (=0, green, links). Both binaries boot a
  warp-0 frame and exit cleanly (`TUROK_NATIVE=all`, rc=0), so the gate is behaviour-neutral at the default.

## Applies to

P5 cleanup (the "Fast3D behind a debug build flag" half) and P5 acceptance. Any Fast3D→native port that
keeps the interpreter as a capture TEE and wants to compile the rasteriser half out of a native-only build
(`30-architecture/patterns/gbi-interpreter-native-gpu-migration-seams.md`, Seam 3).

## Implications

- **`TUROK_GBI_RASTER` is the seam the link-level exclusion will use.** To take the object code out of the
  link, wrap the definitions of the leaf rasteriser functions (`gfx_sp_vertex`, `gfx_sp_tri1`,
  `gfx_sp_tri4`, `gfx_sp_line3d`, the `gfx_dp_*` texture-rect/fill/load family) in `#if TUROK_GBI_RASTER`,
  with their callers (this switch) already gated. The remaining callers to resolve are `gfx_sp_tri1` (also
  called by `gfx_sp_line3d` and `gfx_dp_fill_rectangle`) and the `gfx_run_dl_decode_only` /
  `gfx_run_dl_facade_register` entry points.
- **Never gate a state setter.** The marker contract is "the interpreter publishes live `rsp`/`rdp`; the
  native draw reads it". A rasteriser-only gate is safe precisely because those opcodes never mutate state
  the marker reads.
- **The build flag must reach gfx_pc.cpp.** Before this step the fast3d C++ TUs were compiled *without*
  `TUROK_GBI_DL`, so any `#if TUROK_GBI_DL` in `gfx_pc.cpp` would have silently read as 0 (undefined macro).
  Both build systems now pass it explicitly; keep them in sync.
