---
title: "ADVERSARIAL: the native world draw inverted the draw order — Fast3D's pending triangle batch was flushed AFTER the native draw"
project: turok
branch: experimental/gbi-free
date: 2026-11-29
status: finding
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

* `../perfect_dark/port/include/pdgfx.h:607-623` — *"a direct-record entry point cannot preserve
  draw order; the command stream is the ordering authority"*. PD deliberately moved away from a
  game-emitted marker for exactly this reason (see `pd-reuse-table.md`, ★ DIVERGE-1).
* Vault: `30-architecture/patterns/a-native-object-must-leave-the-state-its-display-list-left.md`
  — *"A native object that replaces a display-list span must leave behind the state that span
  left."* The same note's sibling,
  `30-architecture/patterns/citro3d-display-list-stereo-replay-non-fast3d.md`, covers the 3DS
  replay case.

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
