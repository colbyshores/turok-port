---
title: "P5 acceptance: the native-only build drops the rasteriser but still links the marker walker (and the owed mask announcement now fires on device)"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, native-only, acceptance, symbol-census]
---
# P5 acceptance: the native-only build drops the rasteriser but still links the marker walker

## Finding

`P5 acceptance` has two conjuncts and only the first is met.

1. **"all golden captures pass with `TUROK_NATIVE=all`" — MET (PC leg).**
   `docs/gbi-free/ab/AB-REPORT.md` (regenerated 2026-11-30T19:52Z, `mask=all`,
   gate `mae <= 2.0` / `bad_pct(>10/255) <= 0.5 %`) lists **16/16 scenes PASS**: title 0.27,
   w0 0.91, w0-nohud 0.93, w2000 0.95, w6000 0.05, w8000 1.14, pause 0.72, map 1.07, sun 0.32,
   tint 0.33, fx6000 0.04, particles 1.13, fxtotrans 0.92, fxtocolor 0.91, fxglare 0.32,
   pflame 0.05 — worst `bad_pct` 0.0010 %. No scene's verdict is carried by `max_delta`/`diff_pct`
   (diagnostics only, per the P1 box's metric note).

2. **"Fast3D not linked into the 3DS release build" — NOT MET.** The `TUROK_GBI_DL=0` artifact
   (`make -f Makefile.3ds BUILD=build_3ds_native TUROK_GBI_DL=0 all`) has no GBI **rasteriser**,
   shader JIT or texture-import code, but it still links **the interpreter's frame + walker half**:
   `gfx_run`, `gfx_init`, `gfx_start_frame`, `gfx_end_frame`, `gfx_set_framebuffer`,
   `gfx_texture_cache_clear/delete` (54 `gfx_*` symbols total, of which 31 are the
   `gfx_3ds_*` window manager and 9 the `gfx_citro3d_*` backend the native path itself replays
   through). The marker protocol is carried *in the display list*, so the walker that finds
   `G_NOOP` markers and publishes the interpreter state the native arm reads back
   (lights/lookat/scissor/frame-clear decisions) is by construction still required.

Separately, the instrument iter 323 named as owed now exists and is **verified on the booted
device build**: a native-only build announces its build-time default through `plat3dsBootLog`, so
"the arm is live" is a log line rather than an inference from pixels.

## Evidence

**Rasteriser family absent** (`arm-none-eabi-nm build_3ds_native/turok.elf`, all `absent`):
`gfx_sp_tri1`, `gfx_sp_vertex`, `gfx_sp_modify_vertex`, `gfx_sp_tri4`, `gfx_sp_line3d`,
`gfx_dp_fill_rectangle`, `gfx_dp_set_texture_image`, `gfx_dp_set_combine_mode`,
`gfx_set_combine_mode`, `gfx_import_texture`, `gfx_texture_cache_lookup`, `gfx_generate_cc`,
`gfx_lookup_or_create_shader_program`, `gfx_run_dl` (inlined away).

**Interpreter stage present** (same ELF): `gfx_run`, `gfx_init`, `gfx_start_frame`,
`gfx_end_frame`, `gfx_set_framebuffer`, `gfx_texture_cache_clear`; `gfx_yield_buf` absent.

**The backend the native path reuses is live, not dead Fast3D:** the booted `=0` device run still
prints the shared backend's per-draw census (`[gbdraw] o=17 f=73 tex=27 …`,
`port/fast3d/gfx_citro3d.cpp:2037`) because `tgfx_c3d.c` stages `DrawCmd`s and that backend
replays them — i.e. those 9 `gfx_citro3d_*` symbols are the native path's own transport, not a
leftover.

**The owed announcement, on device** (`sdmc:/3ds/turok/boot.log`, lines 3-4 of a fresh run):

```
[tgfx] native-only build (TUROK_GBI_DL=0): mask defaults to 0x7fffffff
[tgfx] native mask = 0x7fffffff draw_supported=1 path_supported=0x00003fff nativemip=0
```

`path_supported=0x3fff` = all fourteen seams, `draw_supported=1` — the artifact renders the native
path with no lever pulled, and the shipped-cfg trap is still exercised: the staged
`sdmc:/3ds/turok/turok.cfg` contains `native 0`, which `tgfx_native_init` deliberately skips
(`port/src/tgfx_common.c:162`, a `"0"` is not an override), so the build default survives.
The same run's verdict was **BOOT_OK** (`tools/ralph_emu_check.sh --no-build --dsx
build_3ds_native/turok.3dsx --secs 35`), reaching the game loop and rendering.

Implementation (`port/src/tgfx_common.c`): the announce body was split out of
`tgfx_native_set` into `tgfx_native_announce()` (`:67`, public in `port/include/turok_gfx.h:60`),
and `tgfx_native_init` gained a `goto out` epilogue (`:165`) that, under `#if !TUROK_GBI_DL` **and
only when no lever already spoke** (`s_announced`, `:42`/`:170`), logs the build-default note and
then announces. The `=1`
dev/A-B build is untouched — no extra line, so no instrument's log parsing shifts.

## Applies to

`P5 acceptance` (the remaining conjunct), and any GBI-removal port whose "delete the interpreter"
step is carried by a marker protocol inside the display list. The general rule: **a compile-time
`TUROK_GBI_DL=0` can delete the rasteriser cheaply because nothing else consumes the DL's draw
commands — but it cannot delete the *walker*, because the native arm's draw list and its published
state (lights/lookat/scissor/frame-clear) are still carried by the same DL.** Unlinking the
interpreter therefore requires an architectural step (the game calls the native HAL directly
instead of emitting markers into the DL), not another `#if`.

## Implications

- **P5 acceptance stays open**, with a named, measured remainder: (a) the marker walker +
  frame half still linked; (b) flipping the shipped `release`/`archive` pipeline to native-only.
- **(b) is a product decision, not a mechanical one:** the released CIA currently runs the Fast3D
  arm, and the native arm carries the parked 3DS-6 world-shading residual (`AB-3DS.md` `all` row
  `mae 6.9673 / bad_pct 29.48 %` vs the reference). Flipping `release` before 3DS-6's verdict would
  ship that difference — `BLOCKED: needs the 3DS-6 verdict (parked, HANDOFF-3DS6.md) or an explicit
  user call`.
- The next *headless-doable* step toward (a) is a design one, not a gate: move the marker staging
  (and the state publication the native arm reads) off the DL into direct HAL calls, so
  `gfx_run`/`gfx_start_frame`/`gfx_end_frame` have no caller in a native-only build. Until then the
  honest description of the `=0` artifact is "the interpreter minus its rasteriser", not
  "Fast3D-free".
- The announcement closes the observability gap iter 323 flagged: silence is no longer the only
  evidence that a native-only device build's mask is live.
