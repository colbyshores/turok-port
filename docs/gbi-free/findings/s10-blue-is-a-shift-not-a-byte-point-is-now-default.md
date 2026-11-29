---
title: "S10 — the blue residual was OUR 5/5/5/1 shift (`lo>>2` vs `lo>>1`), solved by arithmetic on three published pixels; point sampling is now the default"
project: turok
branch: experimental/gbi-free
seam: S10
date: 2026-12-02
status: finding
tags: [gbi-free, s10, hud, ab-parity, decode-bug, retraction, default-flip]
---

# S10 — blue was a shift error, and it was falsifiable from the numbers already on the page

Iteration 84. One-character source fix (`onscrn.c` precombine), one default flip, and the sampler
question iter 83 left open resolved **on the merits** — because the measurement that made it look
ambiguous was measuring a broken channel.

★ This turn also closes the adversarial defects from iter 83 (a citation to a file that does not
exist, `port/fast3d/gfx_gl.cpp`; the sampler line was `gfx_gl.cpp` → `gfx_opengl.cpp:774-789`, and the
per-draw filter read it cited at `gfx_pc.cpp:2906` is the *probe* helper, not the interpreter's
application site, `gfx_pc.cpp:2033-2039`). Citation hygiene note kept at the bottom.

## 0. No new instrument was needed — the residual was solvable from iter 83's own six pixels

iter 83 printed the reference row and the nearest-arm row side by side:

```
ref          (41,41,49) (41,41,49) | (49,49,57) (49,49,57) | (57,57,65) (57,57,65)
native near  (41,41,156)(41,41,156)| (49,49,24) (49,49,24) | (57,57,165)(57,57,165)
```

R and G agree to the LSB; blue is off by +107 / −33 / +100. A reference pixel *is* the expansion of a
5-bit triple, so the source 16-bit word is recoverable exactly: `word = (r5<<11)|(g5<<6)|(b5<<1)|a`.
Re-running the precombine's own arithmetic on those reconstructed words:

| source word | ref (R,G,B) | our decode `(lo>>2)&0x1f` | **observed** native | `(lo>>1)&0x1f` |
|---|---|---|---|---|
| `0x294C` | 41,41,49 | 41,41,**156** | **156** | 41,41,49 |
| `0x318E` | 49,49,57 | 49,49,**24**  | **24**  | 49,49,57 |
| `0x39D0` | 57,57,65 | 57,57,**165** | **165** | 57,57,66 |

Three for three, to the bit. The native arm was not sampling a wrong texel, its alpha was not leaking,
and no byte was mixed up — **our precombine decoded blue with the wrong shift**, and iter 83's
"dump `s_on16_pix`" probe would have shown the stored bytes agreeing with the stored arithmetic and
left the *real* question ("is the arithmetic right?") unasked.

The layout is `bit15..11 R, bit10..6 G, bit5..1 B, bit0 A`, so the low byte's **bits 7..6 are G's low
two bits** and blue starts at bit **5** — `lo >> 1`, not `lo >> 2`. The `>>2` form is wrong twice over:
it halves every blue step *and* it lets G's bit 0 become blue's bit 4, which is why the error was
non-monotonic (+107 then −33) rather than a clean offset. Fast3D's own importer has it right
(`b = (col16 >> 1) & 0x1f`, `port/fast3d/gfx_pc.cpp:988`), so the two arms were never doing "the same
arithmetic" — the iter-83 §3 claim that the unpack was cleared by construction was the one assumption
that needed checking and did not hold.

## 1. The fix

`src/PR/tengine/onscrn.c:3111` (`on16_tex`):

```c
- uint32_t b5 = (lo >> 2) & 0x1fu;
+ uint32_t b5 = (lo >> 1) & 0x1fu;      /* low byte bits 5..1 — bits 7..6 are G's low bits */
```

Gated to the native precombine only; the GBI arm never used this code, so the reference arm is
untouched by construction.

## 2. A/B, same binary, same scene, byte-deterministic harness

`tools/golden_ab.sh --bin /tmp/turok_ralph/turok` (mask `all`, bilinear-vs-bilinear first so the filter
is not a variable):

| scene | before (`>>2`) | after (`>>1`) |
|---|---|---|
| `pause` | mae 2.50 / bad_pct **7.8190 %** FAIL | mae **0.88** / bad_pct **0.0127 %** PASS |
| `w0`    | mae 1.29 / bad_pct 0.2676 % PASS      | mae **1.21** / bad_pct **0.1895 %** PASS |
| `map`   | mae 1.03 / bad_pct 1.1383 % FAIL      | mae **0.90** / bad_pct **0.9756 %** FAIL |

`pause` — the scene whose whole population is staged HUD blocks — collapses from 7.82 % visible
coverage to **0.0127 %**, i.e. the HUD stops being a parity problem at all. `map` returns to its
long-standing 0.98 % (the thin-edge / lit-cutout mixture from iters 71-74, which is a *world* residual
and is not touched by this fix) — worth stating explicitly, because "map got worse, then better"
across iterations 83-84 was the HUD decode moving underneath a gate whose failing population is
world geometry.

## 3. Which answers iter 83's open sampler question — point sampling is now the default

The filter A/B had been a wash (2.47 vs 2.50 mae) and worse on the block band, so iter 83 correctly
refused to flip. But a point filter shows a per-texel channel error *faithfully* (that is what the
2× pairs are for) while bilinear partly blurs it away — so that comparison was really asking which
filter hides a broken channel. With blue correct:

| `pause`, mask `all` | mae | bad_pct |
|---|---|---|
| bilinear (`TUROK_NATIVE_HUDPOINT=0`) | 1.48 | 0.5615 % FAIL |
| **nearest (default)** | **0.88** | **0.0127 % PASS** |

~44× better on the visible-coverage gate. The reference *is* point-filtered here
(`COnScreen__Init16BitDraw` emits `gDPSetTextureFilter(G_TF_POINT)`, `onscrn.c:3229`), so this is not
a tuning preference — it is the reference's own filter, now measurable.

`src/PR/tengine/onscrn.c`: `s_on16_tex_point` default `0 -> 1`, and the latch is now *modelled* rather
than incidental:

* `COnScreen__Init16BitDraw` sets it to 1 (mirroring the `G_TF_POINT` it emits — `:3229`), exactly as
  `COnScreen__InitFontDraw` already set it to 0 (mirroring its `G_TF_BILERP`, `:1271`-class lines).
  Before this, only the font path ever *wrote* the latch, so the block path silently inherited
  whatever the last text draw left behind and the static default was the only thing making it 0.
* `on16_force_point()` became **tri-state** (`1` point / `0` bilinear / `-1` no override) and the stage
  site is `pt = override < 0 ? latch : override`. The previous `s_on16_tex_point || on16_force_point()`
  OR meant `TUROK_NATIVE_HUDPOINT` could only ever *force* point — with the default flipped, bilinear
  would have become unmeasurable, i.e. the A/B lever would have collapsed quietly in exactly the way
  iter 82's did. **A boolean lever that ORs a default with an override is not a lever.**

## 4. Retractions / what this changes in earlier notes

* iter 83 §3 listed three candidates ("alpha path / low source byte / byte-level mixup") — the low-byte
  hypothesis was directionally right (blue's only input is that byte) but the fault was **our shift
  arithmetic**, not the byte, and it needed no instrument to see.
* iter 81's blocked `G_TF_POINT` measurement ("block mean Δ 43.5 → 57.5, gate 4.92 → 5.54 %") and
  iter 83's band measurement (407.88 nearest vs 403.87 bilinear) are both **artifacts of the broken
  blue channel** and should not be cited again as evidence about the filter.
* The playbook's "at 1:1 or exact 2:1 magnification nearest and bilinear are the SAME filter" entry
  already carries its own correction; this turn is the *third* nail: the 2:1 sample is `i/2 + 0.25`
  (weights 0.75/0.25), and the arms now differ by 0.60 mae frame-wide with point clearly better.

## 5. Still open (unchanged by this turn)

* `map` `bad_pct 0.9756 %` vs ≤0.5 % — the `cc=13 rm=6` lit-cutout classes + one-pixel-wide thin edges
  (iters 71-74). Not S10.
* S10 consumers beyond `COnScreen__Draw16BitGraphic` (text/glyph blocks, `CPause__*`, options rows) are
  still on the GBI path except where the staged transport already covers them; the 9 staged blocks at
  `warp 0 / fakeinput 9 / frame 90` are the health/lives/weapon row.
* `P0.2` remains blocked on real 3DS hardware.

## 6. Citation hygiene (the iter-83 defect)

The adversarial review caught a citation to a **`gfx_gl.cpp` under `port/fast3d/` — no such file
exists**; the sampler state is `gfx_opengl_set_sampler_parameters` in
`port/fast3d/gfx_opengl.cpp:774-789` (the MIN/MAG writes the sentence describes are `:781-789`). Fixed in the finding, and two further
inaccuracies found while checking: the per-draw filter read is applied at
`port/fast3d/gfx_pc.cpp:2033-2039` (`:2906` is the `gb_texrect_probe` diagnostic), and
`gDPSetTextureFilter(G_TF_POINT)` in `COnScreen__Init16BitDraw` is `onscrn.c:3229`, not `:3218` (both
the finding and the source comment said 3218). **Re-resolve every `file:line` in a note in the same
pass that fixes one of them — a wrong citation is a wrong *claim* about where the code lives, and the
neighbouring ones are usually wrong too** (vault: `50-tooling/anchor-greps-that-feed-conclusions.md`).
