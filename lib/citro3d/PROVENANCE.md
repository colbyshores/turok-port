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

None. The tree is upstream verbatim.
