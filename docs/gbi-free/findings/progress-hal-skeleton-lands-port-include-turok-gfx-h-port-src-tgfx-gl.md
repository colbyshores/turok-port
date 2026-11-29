---
title: "Progress detail — - [x] HAL skeleton lands: `port/include/turok_gfx.h`, `port/src/tgfx_gl.c`, `port/src/tgfx"
project: turok
branch: experimental/gbi-free
date: 2026-11-29
status: reference
confidence: high
tags: [gbi-free, checklist, progress-detail]
---

# Progress detail — - [x] HAL skeleton lands: `port/include/turok_gfx.h`, `port/src/tgfx_gl.c`, `port/src/tgfx_c3d.c` (both coexist with Fast3D).

This note preserves, verbatim, the checklist note that was compacted out of
`docs/gbi-free/PROGRESS.md` (archive: `docs/gbi-free/progress-archive/PROGRESS-20261129T051153Z.md`).

- DONE: landed `port/include/turok_gfx.h` (full spec §3 API + `TGFX_SEAM_S1..S14` mask), `port/src/tgfx_common.c` (the single `g_turok_native` def + `TUROK_NATIVE` parser), `port/src/tgfx_gl.c` (functional PC OpenGL backend: one generic world shader `pos/uv/color * tex|prim + fog`, mesh/texture content-hash tables, matrix stack, per-material render-state dedup) and `port/src/tgfx_c3d.c` (3DS skeleton: handle tables + linearAlloc copies + transform stack; native C3D draw/TEV intentionally deferred to S1/S2). Both backend files are platform-guarded (`tgfx_gl.c` = `PLATFORM_PORT && !PLATFORM_3DS`, `tgfx_c3d.c` = `PLATFORM_3DS`) so they compile to empty objects on the other target even though both live in the `port/src/*.c` wildcard. Wired `tgfx_native_init()` into `turokGfxInit` (turok_gfx.c). VERIFIED: PC `build_port.sh` (sdl2 + egl) green; 3DS `ralph_emu_check.sh` BOOT_OK (foggy-temple frame renders — HUD/weapon/geometry intact); EGL run boots/exits cleanly. `g_turok_native` defaults 0 (Fast3D-only). Still open: no seam consumes the HAL yet — S1 is next; the C3D native draw path + `TGfxCombine`/`TGfxRender` full enum fill land with S1/S2.
