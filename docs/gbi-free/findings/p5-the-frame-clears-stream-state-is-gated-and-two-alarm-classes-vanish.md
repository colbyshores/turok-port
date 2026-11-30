---
title: "P5: the frame clear's RDP stream state is gated — the iter-318 emitter census predicted the two alarm classes that disappear, and the =0 frame stays byte-identical"
type: finding
status: active
created: 2026-12-04
updated: 2026-12-04
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, gate]
---
# P5: the frame clear's stream state is gated

## Finding

`CEngineApp__ClearBuffers` and `CEngineApp__ClearZBuffer` no longer emit `G_SETCIMG`
(`gDPSetColorImage`) or `G_SETFILLCOLOR` (`gDPSetFillColor`) when the display-list build is off.
Eight live sites, two opcode classes, one macro pair each:

- `src/PR/tengine/tengine.c:966-967` — the `TUROK_GBI_DL=1` arms (`gDPSetColorImage` /
  `gDPSetFillColor`), `:970-971` — the `=0` arms (`((void) 0)`).
- Call sites: `{ gDPSetColorImage ... }` at `:986` (ClearBuffers, redirect to z), `:1004` (redirect
  back to the framebuffer), `:1114` and `:1131` (the same pair in ClearZBuffer); fill colours at
  `:992`, `:1036`, `:1046`, `:1056` (ClearBuffers) and `:1120` (ClearZBuffer).

The justification is the **iter-318 census**, not a theory: the only consumers of both words are
`gfx_dp_set_color_image` / `gfx_dp_set_fill_color`, whose bodies are compiled out under
`TUROK_GBI_RASTER == 0` (`port/fast3d/gfx_pc.cpp` — the rasteriser gate block that `TUROK_GBI_DL=0`
selects). Iter 318 listed the surviving emit sites of the ten dead words; these eight are the
`0xff`/`0xf7` rows of that table and nothing else in the game emits those two opcodes.

**What deliberately stays:**

- `gDPPipeSync` and `gDPSetCycleType` around them. Neither is an RDP *raster state* word (the
  census did not flag them) and both are walker no-ops; gating them would be churn, not deletion.
- The letterbox 2-px correction fill's `gDPSetPrimColor` (`src/PR/tengine/tengine.c:1185`) and its
  two `gDPFillRectangle`s. That pass is a **live 2D fill with no native transport** (its own
  classification comment says so at `:1181-1184`); gating it would silently delete pixels, which is
  exactly the mistake the P5 series must not make. Its `0xfa` alarm is therefore *correct* and stays.

## Evidence

**The census predicted the observable.** The `=0` build's `gfx_dead_state_word()` alarm
(`port/fast3d/gfx_pc.cpp:61`) prints one line per opcode class the frame still emits. Before the
gate a 640x480 warp-0 frame-120 run printed **10** classes:
`ed fe ff f7 fd f5 f3 f2 fa fc`. After it, **8**: `ed fe fd f5 f3 f2 fa fc` — `ff` and `f7`, the two
words gated, are gone, and no other class moved. That is the alarm doing the job it was written for
(the "absence is not zero" rule): the deletion is visible, and the residue is attributable.

**The frame is unchanged — measured, not argued.** Two runs of the SAME config
(`TUROK_NATIVE=all`, `TUROK_WARP=0`, frame 120, `TUROK_GBI_DL=0`, GFX=egl), old binary
(`/tmp/tu_g0/turok`, the iter-318 build) vs new (`/tmp/tr_g0/turok`), both 640x480 and 320x240:

- ImageMagick `compare -metric AE` = **0** differing pixels at both sizes; md5 equal after the
  8-bit force.
- `rc=0` both runs.

**The `=1` reference arm cannot have moved** (the macros expand to the identical GBI calls), and the
standing A/B numbers re-measured with the new binary confirm it: `title mae 0.27 / w0 0.91 /
w2000 0.95`, all `bad_pct 0.0000` → PASS (`docs/gbi-free/ab/AB-REPORT.md`, arm A = `TUROK_NATIVE=0`).

**Preprocessor spot-check** (the iter-318 method, on one TU): `gcc -E` of `tengine.c` at the `=0`
flags now contains zero `0xff`/`0xf7` opcode expansions and exactly one `0xfa` (the letterbox
`gDPSetPrimColor`), which is the intended residue.

## Applies to

`P5 cleanup` — this closes the iter-318 ordering's step (1) (the frame-clear stream state) and leaves
the list as: (2) the `onscrn.c`/`geometry.c` texture-block sites (`0xfd/0xf5/0xf2/0xf3`, and the one
`0xfa` at `geometry.c:1825` (its texture block loads at `:1818`), whose native twin is the S7 shadow
material), (3) `camera.c`'s scissor
(`0xed`) at `=0` only, (4) the STATIC-DL class (`rdpinit_dl`'s scissor + depth image, `mip_map*_dl`'s
tile ramp) which needs a *data* decision, and never `rspinit_dl`.

Generalizes to any GBI-interpreter deletion: **a "this is stream state the interpreter reads"
defence has an expiry condition — the consumer being compiled out — and the expiry is checkable
rather than arguable.** The census names the sites, the walker's dead-word alarm names the opcode
classes still reaching it, and the two together let a deletion be verified by *watching a class
disappear while the frame's md5 holds*, instead of by reasoning about what the interpreter "might"
still use.

## Implications

- When a state word's only reader is gated out, the emitter is dead **even though it is not a
  fill**: the clear's colour-image redirect looks like state the frame "ends in", but nothing reads
  `rdp.color_image_address` once `gfx_dp_set_color_image` is absent. Prefer the alarm over the
  narrative.
- Keep a *live* emitter's alarm: the letterbox correction's `0xfa` firing forever is information, not
  debt — gating it is a pixel bug, not a cleanup.
- The neutrality proof costs two runs and zero builds when the previous iteration's binary is kept;
  `AE = 0` across two resolutions is the strongest form this gate can have short of the full-scene
  set, and the class count is the orthogonal check that the change did something at all.
