---
title: "P5: the Decompress display-list BUILD is deletable while its blob LAYOUT is load-bearing — and only the isolated TU proves the ±1 LSB residual was not this change"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5]
---
# P5: the Decompress display-list BUILD is deletable while its blob LAYOUT is load-bearing — and only the isolated TU proves the ±1 LSB residual was not this change

## Finding

The P5 box names two deletions: the per-file `Gfx **ppDLP` emits (thirteen files, done) and
**"the Decompress DL build"** — `CGeometry__Decompress` synthesising one `Gfx` command list per
section at load time (`gSPVertex`/`gSP1Triangle`/`gSP2Triangles`/`gSPCullDisplayList`/`gSPEndDisplayList`
from the poly stream). It is the last place in the game that *constructs* GBI, as opposed to emitting it
into the frame list, and it is now gated by `TUROK_GBI_DL`
(`src/PR/tengine/geometry.c:2491` … `:2646`).

Two facts decided its shape:

1. **The blob layout is NOT the build.** A decompressed geometry blob is a fixed byte plan: an index,
   per-node/part/section indexes, and per section `{ nVertices, vertexPtr, dispList[], vertices[] }`
   (`geometry.c:2395`-`2432`). **`CGeometry__Morph` rewrites the destination section's vertex array IN
   PLACE every frame** and finds it through block 1's `{nVertices, ptr}` header
   (`geometry.c:2832`: `*((DWORD*)pbData)`, `*(((DWORD*)pbData)+1)`) — i.e. the header at the START of
   block 1 is live data on **both** arms. So the deletion must stop at the `dispList` region: the size
   pass keeps reserving `dispListSize` (`geometry.c:2156`, `:2376`) and `pbDispList`/the vertex pointer
   writes stay ungated (`geometry.c:2407`-`2408`). Only the `Gfx` *construction* goes. Reclaiming the
   reserved bytes is a separate, later deletion (same call as the `textload.c` mip-map DLs).
2. **The submit is the other half.** With no list built, `CGeometry__DrawSection`'s fallback
   `gSPDisplayList(pbDispList+8)` (`geometry.c:1598`) would point the interpreter at reserved-but-now-
   unwritten memory. It is gated too, so a section the native path declines (a morph node —
   `nParts >= 3`, `geometry.c:2634`) draws **nothing** under `=0`. That is a NAMED hole with a visible
   consequence, the same semantics `map.c`/`fx.c` established, not a silent Fast3D fallback.

**★ The measurement trap this file exposed: the whole-tree `=1` vs `=0` pair is not attributable, and
its residual at a scene can belong to a DIFFERENT file.** On `w0` the whole-tree pair is byte-identical,
but on `w6000` it reads `mae 0.0706`, `max_delta 1`, 21.2 % of pixels moved, confined to rows 0-212
(the sky/fog gradient) — a shape that looks exactly like "the sky lost a 1-LSB term". Two controls
refuted both readings of it: forcing the native frame clear on the `=1` build
(`TUROK_NATIVE_FRAMEOWN=1`) reproduced the identical numbers (so it is not the frame-clear switch), and
then the **isolated-TU arm** — copy the `=1` object dir, recompile *only* `geometry.c` at `=0`, relink
(the recipe in §6 of the `particle.c` note) — is **byte-identical** at `w6000`. So the ±1 belongs to the
accumulated deletion of the other twelve files, not to this one. A whole-tree pair can only ever prove
"the accumulated deletion is neutral"; attributing a residual to the file under test needs the isolated
TU, and the isolated arm must be `cmp`'d against the reference binary first (it differed).

## Evidence

- `src/PR/tengine/geometry.c:2491` `#if TUROK_GBI_DL` opens at "set up display list"; `:2601` `#else`
  (the `=0` branch keeps `pDLP`/`pbDispList`/`cVertexLoad`/`cFacet`/`vertexCount` referenced so neither
  gate value warns), `:2646` `#if` around `gSPEndDisplayList` + its `pDLP == pbDispList + dispListSize`
  assertion (which cannot hold when nothing is built).
- `src/PR/tengine/geometry.c:1598` — the DrawSection submit, gated; `=0` is the named-hole comment.
- `src/PR/tengine/geometry.c:2156` / `:2376` — `dispListSize` kept in BOTH size passes (layout unchanged).
- `src/PR/tengine/geometry.c:2832` — `CGeometry__Morph` reads block 1's header (the reason the layout is
  load-bearing).

Measured (`GFX=egl`, 640x480, `TUROK_FPS=0 TUROK_TICK_FPS=0`, ROM = retail `baserom.us.v12.z64`):

| arm | comparison | mae | bad_pct | max_delta | reading |
|---|---|---|---|---|---|
| `TUROK_NATIVE=all`, `w0` | whole tree `=1` vs `=0` | **0.0000** | 0 | 0 | identical |
| `TUROK_NATIVE=all`, `w6000` | whole tree `=1` vs `=0` | 0.0706 | **0.0000 %** | 1 | another file's accumulated ±1 (see below) |
| `TUROK_NATIVE=all`, `w6000` | whole tree, `FRAMEOWN=1` on `=1` | 0.0706 | 0.0000 % | 1 | not the frame-clear switch |
| `TUROK_NATIVE=all`, `w0` | **geometry.c-only** `=1` vs `=0` | **0.0000** | 0 | 0 | this change is neutral |
| `TUROK_NATIVE=all`, `w6000` | **geometry.c-only** `=1` vs `=0` | **0.0000** | 0 | 0 | neutral at the scene that showed the ±1 |
| `TUROK_NATIVE=all`, `w6000` | geometry.c-only `=0` vs `NATIVE=0` `=0` | 53.03 | 93.72 % | 231 | the native arm really owns the frame |
| `TUROK_NATIVE=0`, `w0` | whole tree `=1` vs `=0` | 52.93 | 93.72 % | 230 | positive control: the lists were LIVE |
| `TUROK_NATIVE=0`, `w0` | **geometry.c-only** `=1` vs `=0` | 45.10 | 89.82 % | 230 | this file's emits were live (attribution) |

Codegen, not "it renders": PC objects from one tree, `-O1`
(`gcc -E` is not needed here — the block is inside a function), and ARM objects compiled by hand at
**both** gate values (the 3DS make keys objects by path, not by defines — a stale `.o` would hide a
structure error in the `=0` arm):

| target | `TUROK_GBI_DL=1` | `=0` | reading |
|---|---|---|---|
| PC `geometry.c` (`-c`, links in both `/tmp/tr_dl1`, `/tmp/tr_dl0`) | links | links | both values compile |
| ARM `geometry.c` (`arm-none-eabi-gcc -O2`) | 29 868 B | 27 508 B | 2 360 B of DL build really removed |

3DS emulator gate on the default build after the change: `tools/ralph_emu_check.sh` → `BOOT_OK`
(reached the game loop; last `boot.log` line `[gbreffog] …`).

## Applies to

- P5 cleanup, step 7 (the Decompress DL build). Companion to
  `p5-the-gbi-delete-is-a-compile-time-gate-and-one-file-proves-the-method.md` (the gate + the file
  recipe) and `p5-the-last-2d-prologue-and-the-combine-emit-are-gated.md`.
- Any port deleting a *data-structure builder* rather than a call site: separate the **plan/layout**
  from the **contents** of the reservation; keep the plan byte-identical and delete the writer, or every
  downstream offset (and every in-place rewriter like a morph blend) moves with it.
- Any port measuring such a deletion: the whole-tree `=1`/`=0` pair is an *accumulated* claim. The
  isolated-TU recompile is the attribution instrument, and it must be shown to produce a differing
  binary before its numbers are read.

## Implications

- **Next turns:** the remaining P5 work is (a) the emit sites the classification calls "interpreter
  state authority" — `geometry.c`'s `gDPSetPrimColor`/`gSPSetGeometryMode`/`gDPSetAlphaCompare`/
  `gSPTexture` in `DrawSection`, whose words the native material and the C3D plan read back
  (`s_dl_ac_thresh`, `s_dp_*`, `s_oc_*`); deleting those needs a direct state publication first, not a
  gate; (b) then P5 acceptance (`TUROK_NATIVE=all` on the whole golden set with `TUROK_GBI_DL=0`, plus
  the 3DS release build with Fast3D unlinked).
- **Do not chase the `w6000` ±1 on the sky before (a):** it is a whole-tree accumulation. If it is ever
  worked, bisect it with isolated-TU arms per file (twelve candidates) instead of reading it as a sky
  bug — the sky itself is bit-identical under this turn's change.
