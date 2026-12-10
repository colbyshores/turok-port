# lib/citro3d — provenance

Vendored copy of citro3d. `Makefile.3ds` compiles it into `$(BUILD)/libcitro3d.a` and links that
archive instead of devkitPro's prebuilt `libcitro3d.a`, so that the per-draw submission path can be
changed inside the library (plan item 37, `docs/PERF_O3DS_60FPS_PLAN.md`). The sibling project
gdx-3ds vendors the same version the same way (`port/3ds/vendor/citro3d` there).

## Upstream

| | |
|---|---|
| Repository | `https://github.com/devkitPro/citro3d.git` |
| Tag / commit | `v1.7.1` / `9f21cf7` ("libctru 1.7.1") |
| Installed package it replaces | devkitPro `citro3d 1.7.1-2` (`$DEVKITPRO/libctru/lib/libcitro3d.a`) |
| License | zlib — verbatim copy in `LICENSE` |

`include/` is byte-identical to the headers the package installs under `$DEVKITPRO/libctru/include`
(`citro3d.h`, `tex3ds.h`, `c3d/*.h`; `diff -r` clean at vendoring time). `Makefile.3ds` puts it in
front of the toolchain copy, so the game and the library are compiled against the same declarations
whatever package is installed later. `source/` is upstream's `source/`; its 50 `.c` files are the
prebuilt archive's member list (`ar t`). Not copied: upstream's `Makefile`, `Doxyfile`, `README.md`,
`test/`, the logo and `source/maths/.gitignore`.

## Build flags

Those of the prebuilt archive, read from its `DW_AT_producer`:
`-mword-relocations -mtune=mpcore -mfloat-abi=hard -mtp=soft -marm -march=armv6k -g -O2
-ffunction-sections -fdata-sections -fomit-frame-pointer -fno-math-errno`, C17 (`-std=gnu17`), with
upstream Makefile's `-DNDEBUG=1 -D__3DS__ -DCITRO3D_BUILD -Wall -Wno-sizeof-array-div`. `-Werror` is
dropped. The library keeps the toolchain's default enum size, as the package does: do not give it the
game's `-fno-short-enums` (its internal structs hold enum fields).

The one difference is the compiler: the package was built with gcc 13.2.0, this copy is built by the
devkitARM in use (r67.1, gcc 15.2.0 at vendoring time). Measured at vendoring time: `.text` of
`turok.elf` +248 bytes, every other object of the build byte-identical, and the left-eye GPU command
list identical at the CMDLIST-GATE scenes.

It is linked as an archive, not as loose objects: `base.c` defines weak light-environment,
procedural-texture and gas hooks, and an archive member that defines the strong versions is pulled
only when something references it, exactly as with the package.

## Local changes

One: the submission diet of gdx-3ds (its `c5submit` work, `port/3ds/vendor/citro3d` there, as of its
commit `07cbe2d`). Every changed line in an upstream file is marked `GDX (c5submit)`; `include/` is
untouched.

| File | Change |
|---|---|
| `gdx/c3d_gdx.h` | new: the control surface (`C3Dgdx_mode`, the mode bits, `C3Dgdx_Stats`) |
| `gdx/c3d_gdx_scan.h` | new: the word-at-a-time dirty-flag scan, from gdx-3ds unchanged |
| `source/gdx_submit.h`, `source/gdx_submit.c` | new: the diet's context update and draw packets, the per-draw verifier, the profiler |
| `source/drawArrays.c`, `source/drawElements.c` | the stock body is renamed `C3Di_Draw*Stock`; `C3D_Draw*` calls it when `C3Dgdx_mode` is 0 and `C3Dgdx_Draw*` otherwise |
| `source/uniforms.c` | the two dirty-flag arrays are 4-byte aligned; `C3Di_GdxUpdateUniforms` and the verifier's save/load are appended |

With `C3Dgdx_mode == 0` every draw runs the stock function. The three diet bits (`UNIFSCAN`, `EMIT`,
`FLAGSKIP`) emit the same command words and leave the same citro3d state as stock; `C3DGDX_VERIFY`
checks that for every draw at run time. The game sets the mode from `turok.cfg` `c3ddiet`
(`port/fast3d/gfx_citro3d.cpp`).

Taken from gdx-3ds's tree but **left out** here, on purpose:

- `C3DGDX_DIET_ELIDE` (drop uniform registers the GPU already holds) with its shadow, its hooks in
  `C3Di_DirtyUniforms` and `C3D_ImmDrawBegin`, and the verifier's semantic compare. It is not
  byte-identical, and it is wrong for a command list that is submitted twice: the stereo right eye
  resubmits the left eye's list. Bit 3 of the mode word is not accepted.
- The NRR direct emitter's hand-off (`C3Dgdx_StatePending`, `C3Dgdx_FlushState`, state save/load,
  the `C3Dgdx_unifTouch` hint in `include/c3d/uniforms.h`), the stencil override in the effect bind,
  the GX queue watch and swap stamp in `renderqueue.c`, the command-buffer high-water log in
  `base.c`, and the weak `gdx3ds_filelog_*` / `gdx3ds_hws_*` hooks. None of them is part of the diet.
- `gdx3ds_hotcold.h`: its two macros are defined in `source/gdx_submit.h`.

One thing differs from the sibling's verifier: its context snapshot does not store the live GX queue
counters (the sibling keeps them for a diagnostic counter). The queue region of a snapshot is zero
here, so two snapshots compare on citro3d state alone and a queue entry completing between them
cannot be reported as a state mismatch. The rule that the queue itself is never restored is kept.

`source/gdx_submit.c` was derived mechanically from the sibling's 1,387-line file (line ranges kept
or dropped, one rewritten function, `VerifyOne`); the scan header passes the sibling's host test
(`port/3ds/test/gdx3ds_c3d_scan_host_tests.c`, 205,682 checks).

## What depends on this exact version

The right-eye command-list replay (`port/fast3d/gfx_citro3d.cpp`, eyeListOpen/eyeListClose) calls the
internal `C3Di_UpdateContext` and relies on what it flushes, which is not public API. It was verified on
this tree (an Old 3DS left/right capture A/B). Any change to `lib/citro3d` (an upstream bump or a local
edit) needs that A/B again before it ships. The installed devkitPro package is not linked, so its
version does not matter.


The native draw path (item 37, `port/src/c3d_ctx_3ds.c` and `tgfx_c3d_native_draw_arrays`) reads
`C3D_Context` and its dirty flags directly and writes the pending state blocks in `C3Di_UpdateContext`'s
order. That file is compiled with this library's flags (short enums) so the struct layout matches. A change
to `lib/citro3d` must recheck that layout and the CMDLIST gate (command-list identity, mono and stereo).
