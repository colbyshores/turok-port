---
title: "P5 acceptance: the rasteriser scratch array is the one state member the marker walker provably never reads — 4352 B of the native-only BSS is gone"
type: finding
status: active
created: 2026-12-01
updated: 2026-12-01
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, acceptance, bss, census]
---
# P5 acceptance: `rsp.loaded_vertices` leaves the native-only state

## Finding

Iter 326 sized the native-only 3DS residue at 12 functions + ~30 KB of interpreter BSS and named
the next structural requirement: *"the walker split has to shrink `rsp` too (drop
`loaded_vertices`, `P_matrix`, texture-scaling residue) or the claim is only about text."* This turn
took the first of those three, and the census shows it is the only one that is actually droppable
*without* the walker split — the other two are read by the state half.

`rsp.loaded_vertices[MAX_VERTICES + 8]` (`port/fast3d/gfx_pc.cpp:195`, guarded at `:186`) is now
compiled out when `TUROK_GBI_RASTER == 0`. Every reader is a rasteriser body that is already gated by
the same macro: `gfx_sp_vertex` (projection + fog + clip-reject), `gfx_sp_tri1` / `gfx_sp_tri4`
(including the 3DS near-clip scratch slots `MAX_VERTICES+0..3`), `gfx_sp_line3d` (its dedicated
`MAX_VERTICES+4..7` quad corners) and the two texrect emitters. Nothing in the state + marker half
(`G_NOOP` markers, `G_MTX`/`G_POPMTX`, `G_MOVEMEM` lookat, geometry-mode set/clear, `G_MOVEWORD`,
`G_TEXTURE`, `G_DL`/`G_ENDDL`) references it, and neither does `tgfx_*` or the window manager.

**What must NOT be dropped with it, and why (this was measured, not assumed):**

- `rsp.P_matrix` (`:158`) is *state*: `gfx_sp_matrix` publishes the rotation-invariant 2-D
  classification from it (`port/fast3d/gfx_pc.cpp:1686`, the L1 norm of the perspective column that
  `gfx_citro3d.cpp` ORs into `cmd->is2d` for stereo flattening). `gfx_sp_matrix` is never gated. The
  P5 finding's phrasing "drop `P_matrix`" is therefore wrong as stated — drop the *rasteriser's use*
  of it, keep the member.
- `rsp.texture_scaling_factor` (`:181`) is read by the frame-flush census
  (`port/fast3d/gfx_pc.cpp:464-465`) — a 4-byte diagnostic word, not a saving; leave it.

## Evidence

Same toolchain, same tree, `make -f Makefile.3ds BUILD=build_3ds_native TUROK_GBI_DL=0 all`:

```
build_3ds_native/obj/port/fast3d/gfx_pc.cpp.o   before: text 15904  data 47  bss 130774
                                                after : text 15944  data 47  bss 126422   (-4352)
build_3ds_native/turok.elf                      before: text 909668 data 231968 bss 23616564
                                                after : text 909708 data 231968 bss 23612212   (-4352)
```

-4352 = 136 × 32 = `sizeof(LoadedVertex)` (4 floats + 2 floats + RGBA + 2 bytes, padded to 32)
exactly — the arithmetic matches the prediction, so this is the array and nothing else.
Text grew 40 B: removing the member shifts the offsets of the following `vertex_colors` pointer and
the `rsp` layout, which changes a handful of addressing immediates. The net heap/stack picture is
still a 4312-byte win and the claim is about resident state, not code bytes.

`arm-none-eabi-nm` confirms the array had no non-raster reader: with `TUROK_GBI_RASTER == 0` the
whole object had no reference to a `loaded_vertices` symbol (the member was never a symbol — it lived
inside `rsp`'s BSS), and disabling the member compiled and linked the complete `=0` artifact with no
undefined reference, which is the strongest available check: had any state-half function used it, the
link would have failed on the missing member.

Builds/runs checked this turn:
- 3DS native-only: object + full `turok.elf` + `turok.3dsx` (`[3ds] built build_3ds_native/turok.3dsx`).
- PC release (`TUROK_OUT=/tmp/turok_ralph tools/build_port.sh`): 77 game + 105 libaudio TUs, linked;
  `TUROK_WARP=0 TUROK_MAX_FRAMES=60` renders and exits rc=0.
- `TUROK_GBI_RASTER == 1` (the A/B dev build, PC and 3DS `build_3ds/`) keeps the member: the guarded
  block is the only difference, so the reference arm's state layout is unchanged.

## Applies to

`P5 acceptance` conjunct (a) — the "shrink `rsp`" obligation from
`findings/p5-acceptance-the-link-residue-is-12-functions-not-the-interpreter.md`. Also any
Fast3D→native port that keeps the interpreter's state struct compiled in for a marker tee: the
generic rule is **census the resident state against the macro that deletes the consumer, not against
"looks raster-y"** — here it bought 4.3 KB for a two-line `#if` because the consumer was already
gated, and it also corrected a plan item ("drop `P_matrix`") that would have broken the 2-D
classification the stereo path depends on.

## Implications

- The remaining `rsp` BSS is the matrix stack (64 × 64 B = 4 KB, read by `gfx_sp_matrix` = state),
  the light/lookat arrays (read by the marker's light publication), and the texture cache — i.e. all
  of it is genuinely state-half. **The "shrink `rsp`" lever is now exhausted short of the walker
  split.**
- Conjunct (a)'s remainder is unchanged in kind: unlinking `gfx_run`/`gfx_start_frame`/`gfx_end_frame`
  still requires moving marker *staging* and state *publication* off the display list, because the
  state the native arm reads back (lights/lookat/fog/geometry-mode/depth) is produced by walking it.
- Conjunct (b) (flip the shipped `release` pipeline to native-only) is still
  `BLOCKED: needs the 3DS-6 verdict (parked, HANDOFF-3DS6.md) or an explicit user call` — flipping it
  would ship the parked world-shading residual (`AB-3DS.md` `all` row `mae 6.9673 / bad_pct 29.48 %`).
