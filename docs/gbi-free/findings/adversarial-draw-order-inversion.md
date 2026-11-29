---
title: "ADVERSARIAL: the native world draw inverted the draw order — Fast3D's pending triangle batch was flushed AFTER the native draw"
project: turok
branch: experimental/gbi-free
date: 2026-11-29
updated: 2026-11-29
status: validated
confidence: high
tags: [gbi-free, adversarial-review, draw-order, native-draw, fast3d, marker-replay]
related:
  - native-draw-seam.md
  - pd-revision-1-shared-state-invalidation.md
  - native-texture-seam.md
---

# The native draw was landing in the wrong place in the frame

An adversarial pass over the S2 marker/replay path (not the ralph's own self-review) found that the
native world draw **violated the draw order the display list specifies**, and that the violation
was large enough to dominate the A/B parity numbers. It is one missing call.

## The mechanism

Fast3D (the Banjo-derived interpreter) **batches** triangles instead of drawing each one:

* `port/fast3d/gfx_pc.cpp:2159` — `gfx_sp_tri1()` appends to `buf_vbo` and only calls
  `gfx_flush()` when `buf_vbo_num_tris == MAX_BUFFERED` (**256** triangles,
  `gfx_pc.cpp:59`). `gfx_flush()` is what actually issues the draw
  (`gfx_rapi->draw_triangles(...)`, `gfx_pc.cpp:474`).
* So up to 255 triangles can be **queued and undrawn** at any point in the command stream.

The GBI-free native path is reached through the S2 marker: `CGeometry__DrawSection` emits
`gDPNoOpTag(0x74520000|idx)` in place of the section's `gSPDisplayList`, and the interpreter's
`case G_NOOP` (`gfx_pc.cpp:3068+`) calls `tgfx_native_replay(idx, rsp.MP_matrix)`.

**The marker handler never called `gfx_flush()` before the replay.** So when the marker was
reached with pending triangles queued, the native draw was submitted to GL **first** and those
Fast3D triangles were flushed **after** it. The native world landed *in front of* geometry the
display list put behind it — and the HUD/weapon/sky inherited a frame that had been drawn out of
order.

The handler's own comment says the replay happens "so the native draw lands in exact DL order"
(`gfx_pc.cpp:3072-3074`). The intent was right; the implementation missed the batch boundary.

## Why this is the documented hazard, not a novel one

* `../perfect_dark/port/include/pdgfx.h:615-621` — verbatim: *"the engine BUILDS its entire display
  list, THEN submits it for interpretation … a pdgfxDraw that recorded at call time would place ALL
  native draws ahead of ALL interpreted ones. THE COMMAND STREAM IS THE ORDERING AUTHORITY"* and
  *"A direct-record entry point is correct ONLY for a frame in which the interpreter contributes no
  ordered draws. Drive a subsystem to 100% native FIRST, then flip it. Never partially."* PD moved away
  from a game-emitted marker for exactly this reason (see `pd-reuse-table.md`, ★ DIVERGE-1) — and the
  missing flush below shows the hazard survives **inside** the marker bridge too, one level down: the
  marker fixes the *command-stream* position, but not the interpreter's own undrawn triangle batch.
* Vault: `30-architecture/patterns/the-command-stream-is-the-ordering-authority.md` (the same rule as a
  generic pattern) and
  `30-architecture/patterns/a-native-object-must-leave-the-state-its-display-list-left.md`
  (the state half; this finding is its ordering half).

## The proof (measured, controlled)

Measured in an isolated `git worktree` at HEAD, so the running ralph iteration was untouched.
Same tree, same scene (`w0`, frame 120), same binary build config (`GFX=egl`), mask `s1,s2`,
compared with `tools/golden_ab.sh` against the `TUROK_NATIVE=0` (GBI/Fast3D) arm:

| build | diff_pct | max_delta | mae |
|---|---|---|---|
| baseline (no flush) | 90.2178% | 123.00 | 20.84 |
| **+ `gfx_flush()` before `tgfx_native_replay`** | **74.1178%** | **101.00** | **4.13** |

Mean absolute error fell **5×** (20.84 → 4.13) and the differing-pixel count fell 16 points.
Visually, the large translucent blue overlay that covered roughly the upper-left 60% of the
native frame at `w0` is **gone** with the flush; the frame reads as a correct Turok scene (foggy
sky with god-rays, trees, grass, log, HUD, hand).

The ralph's own notes had attributed that overlay to **combiner fidelity**
(`native-draw-seam.md`: *"the single generic shader does not yet realise every combine"*) and to
the sky being pale. That attribution was wrong: the dominant error was ordering.

## The fix

In the `case G_NOOP` marker handler (`port/fast3d/gfx_pc.cpp`), immediately **before**
`tgfx_native_replay(...)`:

```c
gfx_flush();   /* Fast3D batches up to 256 triangles; pending ones must be drawn BEFORE the
                   native draw or the display list's draw order is inverted. */
```

`gfx_flush()` is `static` in the same translation unit, so no new declaration is needed.

## What is still open after this

The fix removes the dominant artifact but the frame is not yet correct: a handful of flat
blue-grey quads remain on the ground near the foreground log, and `diff_pct` is still ~74%. Those
are the next artifacts to chase (candidates: the sky pass, the water/fog quads, and the remaining
combiner/shading fidelity). Treat the next A/B measurement as the next hypothesis, not as proof.

## Method note

This finding was produced by an adversarial pass that **recounted** the ralph's claims instead of
trusting them, and by a controlled measurement in an isolated worktree rather than by reasoning
alone. Per the vault's `right-answer-wrong-reasoning-independent-model-review.md`, the verdict
here is the *measurement*; the reasoning is what a reviewer should attack next.

---

# APPLIED (iter 20) — re-measured on the current tree, and what the residual actually is

The call now sits at `port/fast3d/gfx_pc.cpp:3121` (immediately before the replay at `:3122`).
Re-measured with `tools/golden_ab.sh --mask s1,s2 --only w0,w2000 --keep` at **640x480, GFX=egl**
(the tree has moved on since the proving run — iter 18's TEX_EDGE fix and iter 19's frame-clear
intent both landed — so only the deltas from `TUROK_NATIVE=0` are comparable, not the absolutes):

| scene | mae before flush | mae **after** | max_delta before → after | diff_pct before → after |
|---|---|---|---|---|
| w0 | 11.82 (iter 18 note) | **5.67** | 123 → **103** | 92.77 % → **88.07 %** |
| w2000 | 13.35 (iter 18 A/B baseline) | **4.98** | 194 → **58** | 99.05 % → **96.77 %** |

## The residual is two different things — do not treat `diff_pct` as the score

Mean luminance now matches the GBI arm to about **1 LSB** (`w0`: ref 52.94 / native 53.93;
`w2000`: 60.59 / 61.88), so the frame is not dimmed, colour-shifted or missing a layer.

A fuzz-thresholded difference mask (`convert ref nat -compose difference -composite -colorspace
gray -threshold 12%`, then `-connected-components`) separates the error into:

* **w0 — 1.84 % of pixels over 12 %**, essentially one **86x33 blob at (201,325)**: the
  foreground log / ground quads. Everything else is the 1-2 LSB `AA`/`RA` coverage dither the port
  cannot reproduce bit-exactly. So at w0 the S2 world path is *close*, and the 88 % `diff_pct` is
  a counting artifact, exactly as `near-clip-consumer-and-ae-vs-mae.md` predicted.
* **w2000 — 0.80 % over 12 %, but concentrated in the TOP BAND**: 8 219 px in
  `366x63+0+0`, 2 519 px in `182x41+458+10`, 753 px in `67x24+272+0`, … while the scene body below
  is clean. That band is the **sky** (fog gradient / sky geometry). The next seam for w2000 is
  therefore **S6 (sky) + the exact per-vertex fog factor**, not more S2 work.

## Confirmed corollary (the review's other claim)

The per-mask check still holds after the fix: `mask=0`, `mask=s1` and `mask=s2` alone are
byte-identical to each other (the draw is correctly gated on S2), and only `mask=s1,s2` differs.
So the flush did not leak the native path into the GBI-only configurations.

## Verification run this turn

* PC `GFX=egl` build green (`TUROK_OUT=/tmp/turok_ralph_ab tools/golden_ab.sh` builds it).
* 3DS `tools/ralph_emu_check.sh --shot` → **BOOT_OK**, `boot.log` reaching the frame loop
  (`MEM frame=180 … texOOM=0`). Expected: the 3DS backend reports `tgfx_native_draw_supported()=0`,
  so no S2 marker is ever emitted and the new `gfx_flush()` is unreachable there.
