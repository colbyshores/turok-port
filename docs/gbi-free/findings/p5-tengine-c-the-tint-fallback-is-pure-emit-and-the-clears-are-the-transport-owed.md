---
title: "P5 tengine.c: the tint fallback is pure emit; the frame CLEARS are the transport P5 still owes"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, s4, s13]
---
# P5 `tengine.c`: one gateable class, two classes that are state authority, and the one class that needs a transport first

## Finding

`tengine.c` was carried as "74 sites" in the P5 remaining set. Recounted, it is **9 `gSP*` + 65 `gDP*`
= 74 hits, but only 8 of them are gateable today** — and the arithmetic is a red herring, exactly as it
was for `onscrn.c`. The file's emits fall into four classes and only ONE is safe to compile out:

1. **Pure emit with a native replacement that already returns first (GATE).** `CEngineApp__RenderTint`'s
   whole GBI body (`tengine.c:2039-2062` region): `gDPPipeSync`, `gDPSetCycleType`,
   `CGeometry__SetRenderMode(G_RM_CLD_SURF…)`, `CGeometry__SetCombineMode(G_CC_PRIMITIVE…)`,
   `gDPSetPrimColor`, `gDPScisFillRectangle`. The S13 native arm above it
   (`tgfx_native_seam(TGFX_SEAM_S13)` → `tgfx_native_stage_tint` → marker → `return`) means the GBI body
   is unreachable whenever the seam is on, and `tgfx_native_stage_tint` builds its **own** material
   (`tgfx_common.c`: combine `TGFX_CC_PRIMITIVE`, render `TGFX_RM_PASS_CLD_SURF_2D`), so neither the
   `CGeometry__Set*Mode` memo nor the interpreter's other-mode state is an input to the native quad.
   Nothing downstream reads a `current_*_mode` this block sets. → gated under `TUROK_GBI_DL`.

2. **State authority the interpreter reads back at the marker (NEVER GATE).** `CEngineApp__SetupDraw`'s
   fog block — `gSPSetGeometryMode(G_FOG)`, `gSPFogPosition` (`tengine.c:1428`, `tengine.c:1431`),
   `gDPSetFogColor` — is the input channel for `tgfx_set_fog` / `tgfx_set_geom_fog`, which the marker
   handler publishes out of `rdp.fog_color` and `rsp.geometry_mode` (`port/fast3d/gfx_pc.cpp:3468`).
   Same for `gDPSetTextureFilter`/`gDPSetColorDither` (other-mode words) and the two
   `gSPDisplayList(rspinit_dl / rdpinit_dl)` pushes in `CEngineApp__InitDisplayLists`
   (`tengine.c:3131`, `tengine.c:3136`): they initialise the interpreter's RSP/RDP state that every
   later native marker inherits. This is the `camera.c`/`mantis.c` class — see
   `p5-camera-c-frame-level-state-has-an-interpreter-side-reader.md`.

3. **DL framing (NEVER GATE).** `gDPFullSync` + `gSPEndDisplayList` at the end of both display lists
   (`tengine.c:3371`, `tengine.c:3372`, and the map-list pair `tengine.c:3405`, `tengine.c:3406`) and
   `gSPSegment(pThis->m_pDLP++, 0, 0x0)` (`tengine.c:917`). Under `TUROK_GBI_DL=0` the list still
   **exists** — it is what carries the `G_NOOP` native markers — so its terminators and the segment-0
   base are the frame's skeleton, not a redundant copy.

4. **The class P5 cannot gate yet: the frame CLEARS.** `CEngineApp__ClearBuffers`
   (`tengine.c:940`-`tengine.c:1013`: depth fill + fog-colour fill + the two letterbox bars) and
   `CEngineApp__ClearZBuffer` (`tengine.c:1047`-`tengine.c:1056`: the mid-frame weapon z reset) are
   **fills that actually execute today**. The S4 seam already *records* their intent
   (`tgfx_set_frame_clear(&fc)`, `tgfx_set_frame_clear`; `tgfx_clear_depth_rect(sx,sy,ex,ey)`,
   `tengine.c:1037`) but `tgfx_frame_clear_apply()` — the executor, present in both backends
   (`port/src/tgfx_gl.c:636`, `port/src/tgfx_c3d.c:341`) — is **called from nowhere**. Gating the fills
   without wiring the executor turns every `TUROK_GBI_DL=0` frame into uninitialised colour+depth. That
   is the one real S4 transport change left in this file, and it needs its own measured step.

Cheat-only blocks (`CHEATFLAG_PENANDINKMODE`, `tengine.c:1609` and `tengine.c:1687`) are a fifth,
zero-value class: unreachable in normal play, so gating them changes no reference frame.

## Evidence

- **Pixel-neutral by construction, proven at the object level, not by a diff of two renders.** Compiled
  `tengine.c` at `TUROK_GBI_DL=1` from `HEAD` and from the working tree with identical flags and compared
  the `.text` section (`objcopy -O binary --only-section=.text`, then `cmp`): **byte-identical**. A
  compile-time gate whose preprocessed token stream is unchanged produces the same code; the A/B arms of
  the shipped build cannot move.
- **The gate really removes the code.** `nm -S` size of `CEngineApp__RenderTint`: **0x119 bytes** at
  `TUROK_GBI_DL=1` vs **0x6a bytes** at `TUROK_GBI_DL=0` (`/tmp/turok_ralph/obj/tengine.o` vs
  `/tmp/turok_gbi0/obj/tengine.o`).
- **Both arms build and link**: `tools/build_port.sh` green (77 game + 105 libaudio TUs → `turok`), and
  `TUROK_GBI_DL=0 tools/build_port.sh` green too.
- **A trap worth recording: `--no-build` on `tools/golden_ab.sh` with a default (`GFX=sdl2`) binary
  returns a VACUOUS `mae 0.00` on the tint scene.** The tool builds `GFX=egl` by default
  (`tools/golden_ab.sh:99`); passing `--bin /tmp/turok_ralph/turok` (sdl2) makes both arms capture the
  same near-empty frame, so the diff is zero for a reason that has nothing to do with the seam. The
  prior recorded `tint` row is `mae 0.45`; a `0.00` from a non-EGL binary is the instrument, not an
  improvement. That vacuous run's report was reverted rather than filed.

## Applies to

- **P5** (`P5 cleanup`): converts `tengine.c` from "74 sites, unscheduled" into one gated class, three
  named not-gates, and one **named owed transport** (`tgfx_frame_clear_apply` for S4). The remaining P5
  work in this file is therefore a real design step, not a mechanical sweep.
- **S4** (`tgfx_frame_clear_apply`): the executor exists in both backends and has no caller. Any port
  that means to delete the GBI frame clear must (a) call it at frame start for the whole-viewport clear
  and (b) keep a stream-ordered path for the mid-frame weapon z reset — the two are not the same call.
- Generalizes: **a "count the macro sites" plan over-estimates the deletable set for the same reason
  `onscrn.c` did** — the big count is dominated by frame clears, DL framing and interpreter-state
  initialisation, none of which is a redundant copy. Classify by *what reads the state back* first
  (`gate-a-gbi-emit-by-what-the-native-marker-reads.md`), then count.

## Update (iter 300, 2026-12-07) — one classification above is superseded, and the file is now complete

The body's "Never gate, DL framing" bucket lists `gSPSegment` (`tengine.c:917`) alongside
`gDPFullSync`/`gSPEndDisplayList`. **That is right for the terminators and wrong for `gSPSegment`.** The
terminators are structural (the S2 marker rides the list, so the list must end); `gSPSegment(dlp, 0, 0x0)`
only writes `segmentPointers[0] = 0` (`port/fast3d/gfx_pc.cpp:2677`), which is already that array's
zero-initialised default (`port/fast3d/gfx_pc.cpp:309`), and no code in the game ever sets segment 0. So it is
a **no-op and deletable** — it is now gated (`TUROK_GBI_DL`), together with the two dead dither emits. The
observation above stands (it was filed as framing because it sits next to the terminators); the *inference*
"it must stay because the list still exists" is what a reader enumeration refutes.

Everything else above is confirmed and extended: the clears still have no `tgfx_frame_clear_apply` caller, and
the whole file's ~64 live emits are now classified (3 deletable, 25 clear/owed-executor, 21 interpreter state
authority, 19 with no transport — the two `CHEATFLAG_PENANDINKMODE` VISCVG blocks and the 1px letterbox rows).
Cumulative neutrality measured cross-build on the native arm: `TUROK_NATIVE=all` with `TUROK_GBI_DL=1` vs `=0`
is pixel-identical (`mae 0`) on `w0`, `pause`, `map`, `tint`.
See [p5-tengine-c-the-frame-clear-has-no-executor-and-three-emits-are-dead.md](p5-tengine-c-the-frame-clear-has-no-executor-and-three-emits-are-dead.md).
