---
title: "P5: the rasteriser's DEFINITIONS leave the native-only build — the compiler's unused-function warning is the link-exclusion census"
type: finding
status: active
created: 2026-12-02
updated: 2026-12-02
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5]
---
# P5: the rasteriser's DEFINITIONS leave the native-only build

## Finding

Iter 316 gated the rasteriser's opcode **bodies** in `gfx_run_dl`; the functions those bodies call were
still compiled into the object, so "Fast3D is behind a debug build flag" was true of the *dispatch* and
false of the *code*. This step closes that: under `TUROK_GBI_RASTER == 0` the rasteriser's **definitions**
are compiled out as well, so the native-only build no longer contains the triangle path, the RDP
texture/combine/fill family, the texture-import family, or the shader/combiner JIT.

**The method is the finding.** The build suppresses diagnostics (`-w`), so the compiler's
`-Wunused-function` had to be switched back on for this one TU and used as a **census of what the
`=0` build has already made unreachable**: gate what it names, recompile, repeat. The census ran three
rounds and cascaded, which is itself informative — gating the triangle path orphaned the *shader JIT*
and the *texture import* family, because nothing else in a native-only frame touches them.

- round 1 (26 blocks): the geometry/vertex path (`gfx_sp_vertex`, `gfx_sp_modify_vertex`, `gfx_sp_tri1`,
  `gfx_sp_tri4`, `gfx_sp_line3d`, `gfx_lod_tile_offset`, `gfx_lerp_vtx`, `gfx_draw_rectangle`, the
  `NormalColor` overload of `calculate_normal_dir`, `gfx_adjust_x_for_aspect_ratio`) and the RDP
  state/fill family the RDP cases drive (`gfx_dp_set_scissor`, `set_texture_image`, `set_tile`,
  `set_tile_size`, `load_tlut`, `load_block`, `load_tile`, `set_combine_mode` + `color_comb`/`alpha_comb`,
  `set_grayscale_color`, `set_env_color`, `set_prim_color`, `set_fill_color`, `set_subpixel_offset`,
  `texture_rectangle`, `image_rectangle`, `fill_rectangle`, `set_z_image`, `set_color_image`);
- round 2 (11 more, the cascade): `gfx_generate_cc`, `gfx_lookup_or_create_color_combiner`,
  `gb_material_snapshot`, `ccmux_to_string`, `acmux_to_string`, `gfx_texture_cache_lookup`,
  `import_texture` and its nine per-format `import_texture_*` decoders;
- round 3 (2 more): `tile_line_or_fallback`, `tex_span_height`.

**The trap that cost the first compile: the gate macro must be defined before its first use.** The
`TUROK_GBI_DL`/`TUROK_GBI_RASTER` definition block was written next to `gfx_run_dl` — i.e. *after* every
definition it now gates. `#if TUROK_GBI_RASTER` on an undefined macro silently reads **0**, so the `=1`
build lost the definitions while its dispatcher still called them ("`gfx_sp_vertex` was not declared in
this scope", 10 errors). The `=0` build was green with the block in the wrong place, because there both
sides were excluded — **the reference arm is the one that catches a misplaced gate.** The block now sits
at the top of the file (`port/fast3d/gfx_pc.cpp:38-69`, before any gated definition).

**The RDP state words the game still emits are now dropped, with an alarm.** Ten distinct raster-state
opcodes (`ed`, `f2`, `f3`, `f5`, `f7`, `fa`, `fc`, `fd`, `fe`, `ff` ≈ 110 words/frame) are still emitted
by the game under `=0` — they are the "dead `rdp`-state class" the previous finding named. Their cases are
now a label-only chain ending in `gfx_dead_state_word()`, which warns **once per opcode**
(`port/fast3d/gfx_pc.cpp:61-68`), so a *live* emit is still visible instead of vanishing. That chain is
what a later file-by-file emit gate deletes.

## Evidence

- `port/fast3d/gfx_pc.cpp:38-69` — the moved build-gate block + `gfx_dead_state_word` (one-shot,
  per-opcode alarm under `!TUROK_GBI_RASTER`).
- `port/fast3d/gfx_pc.cpp:430`, `:630`, `:642`, `:671`, `:687`, `:873`, `:935`, `:1060`, `:1091`, `:1108`,
  `:1141`, `:1173`, `:1205`, `:1234`, `:1263`, `:1293`, `:1342`, `:1380`, `:1452`, `:1608`, `:1741`,
  `:1773`, `:1946`, `:1959`, `:1973`, `:2006`, `:2535`, `:2579`, `:2786`, `:2804`, `:2813`, `:2851`,
  `:2864`, `:2903`, `:2945`, `:2994`, `:3008`, `:3017` — `#if TUROK_GBI_RASTER` … `#endif` around the
  definitions (each pair closes before the next begins; none nests).
- `port/fast3d/gfx_pc.cpp:3791`, `:3823`, `:3840`, `:3854`, `:3882`, `:3970` — the six `#else` chains
  that keep their RDP case labels recognisable as no-ops in the native-only build.
- **Size, same flags, one TU:** `/tmp/gfxpc0.o` (DL=0) `text 19048 / data 48 / bss 130976`;
  `/tmp/gfxpc1.o` (DL=1) `text 48114 / data 64 / bss 130708`; the HEAD version compiled with the same
  flags is `48114 / 64 / 130708` — **identical to the new `=1` object**.
- **Reference arm provably unchanged:** the `=1` preprocessed token stream (line markers stripped) is
  identical to `git show HEAD:port/fast3d/gfx_pc.cpp` compiled the same way — `diff` empty.
- **Runtime:** both binaries (`GFX=egl`, `TUROK_NATIVE=all`, `TUROK_WARP=0`, frame 120) exit rc=0 and
  their 640x480 captures are **byte-identical to each other** (`compare -metric MAE` → `0`); against the
  stored `docs/gbi-free/golden/w0.png` both read `mae 0.90/255` (the same value the reference arm reads,
  so this gate introduced no drift). The `pause` scene on the `=0` binary reads `mae 0.72/255`, matching
  the `pause` row already in `docs/gbi-free/ab/AB-REPORT.md`, and `w2000` (a denser level) reads
  `mae 0.99/255`, rc=0 — so the removed texture-import/shader path is not reachable in any scene run.
- **The alarm fired 10 times, once per opcode**, in the `=0` w0 run (`/tmp/w0_gbi0.err`): `ed fe ff f7 fd
  f5 f3 f2 fa fc`. Nothing else in the frame is a raster opcode.

## Applies to

P5 cleanup (the "Fast3D behind a debug build flag" half) and P5 acceptance; the census method applies to
any Fast3D→native port deleting a subsystem behind a compile-time flag
(`30-architecture/patterns/gbi-interpreter-native-gpu-migration-seams.md`, Seam 3 — keep the interpreter
as the capture TEE). Promoted to `50-tooling/the-unused-function-warning-is-the-link-exclusion-census.md`.

## Implications

- **What Fast3D still owes a native-only build is now small and named:** `gfx_run_dl`'s state +
  marker half (`G_NOOP` marker, `G_MTX`/`G_POPMTX`/`G_MOVEMEM`/`G_MOVEWORD`, `G_SETGEOMETRYMODE`/
  `G_CLEARGEOMETRYMODE`, `G_SETOTHERMODE_L/H`, `G_SETFOGCOLOR`, `G_DL`/`G_ENDDL`), the state they write,
  and `gfx_start_frame`/`gfx_end_frame`. The shader JIT, the texture cache, and the rasteriser are gone.
- **Next deletion, in order:** (1) the *emitters* of those ten RDP state words — the census names them,
  and until they are gated the walker's dead-state chain is load-bearing; (2) then the dead-state chain
  and the `case G_SETBLENDCOLOR`/`G_SETGRAYSCALE_EXT` state writes, which also have no reader at `=0`;
  (3) the `default:` warn becomes the only alarm.
- **A misplaced `#if` gate is invisible in the arm you are developing in.** Any time a new compile-time
  flag is introduced or moved, build *both* arms before believing the green one — the failing arm is
  frequently the reference build, not the new one.
