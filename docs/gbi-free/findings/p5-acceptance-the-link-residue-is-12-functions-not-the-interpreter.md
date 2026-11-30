---
title: "P5 acceptance: the native-only 3DS build's Fast3D residue is an exact 12-function closure (+30 KB of BSS), so the state-only walker has a nameable API"
type: finding
status: active
created: 2026-12-01
updated: 2026-12-01
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, acceptance, symbol-census]
---
# P5 acceptance: the residue is 12 functions, not "the interpreter"

## Finding

`P5 acceptance`'s second conjunct ("Fast3D not linked into the 3DS release build") was described by
iter 324 as "the walker + frame half". That is true but unsized. Measured against the artifact that
actually exists (`build_3ds_native/turok.elf`, `make -f Makefile.3ds BUILD=build_3ds_native
TUROK_GBI_DL=0 all`), the residue is **exactly 12 functions and 17 data words**, and it is what a
state-only walker must provide:

| class | symbols | who needs it |
|---|---|---|
| walker + frame | `gfx_run`, `gfx_start_frame`, `gfx_end_frame` | the marker tee (this is the architectural step) |
| frame/GL plumbing the native path reuses | `gfx_init`, `gfx_set_framebuffer`, `gfx_set_mipmap_filter`, `gfx_copy_framebuffer` | `turok_gfx.c`, 3DS capture |
| texture cache | `gfx_texture_cache_clear`, `gfx_texture_cache_delete`, `reset_texture_state` | PD-revision 4 handle invalidation |
| 2-D classification publication | `turok_gfx_scissor_rect`, `turok_gfx_viewport_rect` (+ data `g_turok_proj_is_2d`) | S10/3DS-6 stereo flattening |

The 17 data words are the shared mirrors and instruments (`gfx_current_dimensions`,
`gfx_current_*_viewport`, `gfx_msaa_level`, `gfx_framebuffers_enabled`, `gfxFramebuffer`,
`gfx_current_native_aspect`, `g_foglog_*` ×3, `g_mtx_*` ×3, `g_turok_dl_cmds/op/words`,
`g_turok_tris`, `num_dls`) — all read by `tgfx_*` or the window manager, none of them Fast3D.

So the closure is **three functions wide**, not a subsystem. Everything else in `gfx_pc.cpp` is
already unreachable: 41 of the object's 84 global definitions never enter the link.

## Evidence

Object/ELF sizes (`arm-none-eabi-size`, same toolchain, same tree):

```
build_3ds/obj/port/fast3d/gfx_pc.cpp.o   text 40840  data 63  bss 130544   (=1, reference)
build_3ds_native/obj/.../gfx_pc.cpp.o    text 15904  data 47  bss 130774   (=0, native-only)
build_3ds/turok.elf                      text 950468
build_3ds_native/turok.elf               text 909668                            (delta -40800)
```

i.e. `TUROK_GBI_DL=0` already removes **60.8 % of the interpreter object's text** and the whole
40.8 KB from the shipped image; what it does not remove is the 130.8 KB of BSS.

Closure method (reproducible in two commands):
`arm-none-eabi-nm --defined-only <obj> | awk '$2~/[TDBR]/{print $3}'` intersected with
`arm-none-eabi-nm --defined-only build_3ds_native/turok.elf` → 34 symbols; minus the 17 data words →
the 12 functions above. (`--gc-sections` is what makes the intersection small; the object still
_defines_ 84 globals.)

The BSS is named in the map file:
`.bss._ZL3rdp 0x5368` (21 352 B) + `.bss._ZL3rsp 0x2248` (8 776 B) = **30 128 B** of the 130.8 KB —
and `rsp.loaded_vertices[136]` (~4.3 KB of that) is rasteriser-only: nothing in the marker path reads
`loaded_vertices`, so the walker split sheds it. The remainder of the object BSS is the texture cache
(`TextureCacheMap` + `free_texture_ids` + LRU list) and `tex_upload_buffer` capacity, which the native
path's texture upload genuinely uses.

What the walker must still do, from the opcode census already banked in
`p5-the-gbi-dl-zero-frame-carries-no-geometry-only-state-and-markers.md`: `G_NOOP` (markers),
`G_MTX`/`G_POPMTX` (the live MP), `G_MOVEMEM` (lookat), geometry-mode set/clear (the `G_FOG` and
`G_TEXTURE_GEN` bits), `G_MOVEWORD`, `G_TEXTURE`, `G_DL`/`G_ENDDL`. 2 146 commands/frame at `w0`,
against 15 692 in the `=1` control.

## Applies to

`P5 acceptance` conjunct (a); any Fast3D→native port whose last delete step is the interpreter's
state-capture TEE (vault `30-architecture/patterns/gbi-interpreter-native-gpu-migration-seams.md`,
Seam 3).

## Implications

- **The next code step is bounded and safe to do in one turn:** move the seven state opcode cases
  plus the `G_NOOP` marker body of `gfx_run_dl` (`port/fast3d/gfx_pc.cpp:3509-…`, gate block at
  `:50-53`) into a `TUROK_GBI_RASTER == 0`-only function, then move that function (with `rsp` minus
  `loaded_vertices`) into its own translation unit and drop `gfx_pc.cpp` from the native-only link.
  The 12-symbol table above is the interface contract that refactor must satisfy.
- **`gfx_init`/frame plumbing must be split out first, not walked around:** tearing those four out
  of `gfx_pc.cpp` with the walker would take the native path's own backend init and the 3DS capture
  path with it.
- **The BSS number is the honest cost of the current shape** — a "Fast3D-free" claim that keeps 30 KB
  of interpreter state resident would be a link-level fiction; the walker split has to shrink `rsp`
  too (drop `loaded_vertices`, `P_matrix`, texture-scaling residue) or the claim is only about text.
- Conjunct (b) (flip the shipped `release`/`archive` pipeline to native-only) remains
  `BLOCKED: needs the 3DS-6 verdict (parked, HANDOFF-3DS6.md) or an explicit user call` — unchanged
  by this measurement.
