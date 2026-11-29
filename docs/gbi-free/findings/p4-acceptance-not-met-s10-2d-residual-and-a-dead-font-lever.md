---
title: "P4 acceptance is NOT met on the current tree — the whole residual is the S10 2-D seam, and the font lever is inert in the scene that was said to prove it"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
iteration: 106
confidence: high
project: turok
tags: [finding, gbi-free, p4, s10, acceptance, instrument-defect, parity]
---
# P4 acceptance is NOT met on the current tree

P4 is the last open box of Phase 4: *"menu/HUD/map golden parity; text pixel-exact on PC."* This
turn set out to close it. It is **not closeable**: a from-scratch build of the current tree
(`9f8e962`) A/Bs at **`map` 0.5596 %** visible-difference coverage against a 0.5 % gate, and
**`pause` 0.3633 %** — where the committed [AB-REPORT.md](../ab/AB-REPORT.md) records **0.0000 %**
for both.

Two separate defects fall out of that, and both are instrument defects rather than renderer
defects in the sense the earlier phases used the word: the numbers the loop has been quoting are
**stale w.r.t. the last three commits**, and one of the two proofs of "text pixel-exact" is
**vacuous** because the lever it uses does nothing in that scene.

## 1. The fresh build disagrees with the committed report

Same instrument (`tools/golden_ab.sh`), same scene table, same frame, **`rm -rf` of the out dir so
there are no stale objects** (`TUROK_OUT=/tmp/turok_clean106`), HEAD `9f8e962`:

| scene | committed `AB-REPORT.md` | fresh build (`iter106-fresh-build-3scenes.md`) |
|---|---|---|
| `title` | 0.27 / 0.0000 % / 15.00 | 0.27 / 0.0000 % / 15.00 — reproduces exactly |
| `pause` | 0.88 / **0.0000 %** / 18.00 | 1.06 / **0.3633 %** / 189.00 |
| `map` | 1.07 / **0.0000 %** / 17.68 | 1.32 / **0.5596 %** / 179.00 → **FAIL** |

The failure is not load noise and not nondeterminism: repeated captures of the *same arm* are
byte-identical (`map` native-vs-native `AE=0`, GBI-vs-GBI `AE=0`), and two independent fresh builds
give the same numbers to the digit. So a *code* change between the report's build
(`/tmp/turok_golden_build/turok`, 06:46) and HEAD moved `pause`/`map` from 0.0000 % to
0.36 %/0.56 %. That binary still exists and still measures the old numbers on the same scenes
(`map` 0.32 / 0.0000 %), which is what makes this a stale-report finding rather than a mystery.

The commits in that window that touch rendering are iters 102-105:
`port/src/tgfx_gl.c` (+44: the `u_tex1`/`u_useTex1` second-texture-unit path),
`port/include/turok_gfx.h` (+22: `TGFX_MF_TEX1`), `src/PR/tengine/onscrn.c` (+190: the two-unit
glyph stager and its new default), plus `sched.c`'s retrace posting and the front-end camera fixes.

## 2. The residual is entirely the S10 seam, not the world

Bisected with the existing mask lever on the fresh binary:

| mask | `pause` | `map` |
|---|---|---|
| `s1,s2` (world: geometry / materials / textures) | 0.87 / **0.0000 %** | 1.07 / **0.0000 %** |
| `s10` (2-D: `COnScreen__*` blocks, font, box fills) | 0.19 mae / **0.3633 %** | 0.25 mae / **0.5654 %** |
| `all` | 1.06 / **0.3633 %** | 1.32 / **0.5596 %** |

`--mask s10` alone reproduces the full `bad_pct` of `--mask all`, and `--mask s1,s2` eliminates it.
So whatever is wrong, it is a staged 2-D draw — the world is at parity. Note the shape of the
number: `mae` is *tiny* (0.19/0.25) while the coverage is over the gate, i.e. a small number of
high-contrast pixels (max 189/179 per channel), scattered frame-wide — not a whole-surface
tint. In the `pause` frame the >10/255 pixels span `y 0..479, x 0..627`.

## 3. The font lever is inert in `pause`, so the iter-104 "pixel-exact" proof was vacuous

The natural reading of the residual was "the two-unit glyph default landed in iter 104 and is
0.36 % worse than the precombine it replaced". It is not, and the way that was disproved is the
useful part.

`TUROK_NATIVE_FONT` picks the glyph consumer (`0` = the GBI draw, `1` = the CPU precombine,
`2` = the exact two-unit glyph, the default; `src/PR/tengine/onscrn.c:271-289`, consumers at
`onscrn.c:2827` and `onscrn.c:2904`). On the fresh binary, at `pause` frame 90:

| pair | `AE` | `mae` |
|---|---|---|
| `FONT=0` vs `FONT=2` | **0** | 0 |
| `FONT=1` vs `FONT=2` | 0 | 0 |
| `TUROK_NATIVE=0` vs `TUROK_NATIVE=all` | 149077 | 1.06 |

**The lever has no effect at all in `pause`**, which means the earlier "the staged glyph is
byte-identical to the GBI draw (AE 0)" measurement compared an arm with itself. The reason is
visible in the reference-arm census (`TUROK_GBI_TEXRECT=90`, `TUROK_NATIVE=0`):

```
[texrect] f=90 rect=16,16..48,48 tile=0 lin=0 envA=255 cyc=1 fmt=0 siz=2 wh=32x32
[texrect] f=90 rect=16,48..48,59 … / 46,48..62,59 …   (fmt=0 siz=2 = RGBA16 blocks, lin=0 = POINT)
[texrect] f=90 total=9 bilerp=0
```

**`pause` frame 90 draws no glyphs at all** — 9 rects, every one an RGBA16 16-bit-graphic block,
no `fmt=4 siz=4b` font tile. The iter-104 census claim ("`pause` frame 90: `total=0`, was 348, the
glyph pass and nothing else") was measured on the older binary; on the current one the pause
retrace timing moved and the menu text is not drawn at that frame. The glyph parity claim still has
*one* live witness — `title`, where `FONT=0` vs `FONT=2` moves 13932 px — but `title`'s menu text
is the large font, so the *small*-font staging currently has **no live A/B at all**.

## 4. What was tried, measured and refuted (do not retry blind)

The staged 2-D material set no `TGFX_MF_NO_MIP` (`onscrn.c`, the `mat.key.flags = …` line), so a POT
staged texture gets `GL_LINEAR_MIPMAP_LINEAR` (`port/src/tgfx_gl.c:1500-1505`) and
`tgfx_tex_create` really does build a mip chain (`tgfx_gl.c:965-980`). The large font draws a 16x16
tile into a **16x12** rect (YScale 0.75, `rect=196,193..212,205 wh=16x16`), i.e. it *minifies*, where
the small font **magnifies** (16x8 -> 16x11) — a clean story for "title residual, pause exact".

Adding the flag was measured and made parity **worse**: `title` `FONT=0` vs `=2` went from
`AE 13932 / max 6` to `AE 17999 / max 10`, with the two staged arms still agreeing to ±1. So the
staged sampler's mip-capable default is the arm that matches the interpreter and the min filter is
not this residual. Reverted; the refutation is recorded in the source at that line so it is not
re-proposed.

Forcing the 2-D sampler the other way (`TUROK_NATIVE_HUDPOINT=1|0`) also leaves the coverage
where it is: point **1116 px** (the same as the default latch), bilinear **1353 px**. Not the
filter.

## 5. Instrument facts worth keeping

1. **`title` at frame 1500 is not frame-stable across processes.** Three consecutive runs of the
   *same binary, same arm* gave pairwise `AE` of **0, 993, 30201, 30383**, with the difference
   confined to the menu rect (`y 266..445, x 176..466`) — two visual states (menu fade/selection),
   not two renders. The A/B harness is safe because it captures ref and test back-to-back, but any
   **lever** comparison on `title` must first assert that the two arms are in the same state, or it
   measures the state. (Host load average was ~110 during these runs; that is the likely driver and
   is itself worth knowing for every scene that arms on `TUROK_FAKEINPUT`.)
2. **A stale report is a silent pass.** `docs/gbi-free/ab/AB-REPORT.md` is generated but never
   re-generated by the iteration itself, so the loop has been quoting a 06:46 build's numbers as if
   they described HEAD. `tools/golden_ab.sh`'s stale-source warning only fires against the *binary*
   it is handed, not against the *report*.
3. **`AE 0` is only evidence if the lever is live.** The check that would have caught this is one
   line: if `FONT=0` and `FONT=2` produce identical frames, the pair proves nothing —
   `vault: 30-architecture/patterns/a-diagnostic-flag-that-quietly-does-nothing.md`, and its sibling
   already in this repo, `s10-solid-2d-fills-staged-and-the-text-parity-was-vacuous.md`.

## Not claimed

- Nothing about the 3DS leg (the staged 2-D transport is a stub there: `tgfx_c3d.c`'s dyn path).
- The residual's *cause* is not identified. What is established is its owner (S10), its shape
  (few high-contrast px, frame-wide, deterministic), and five things it is **not**: world seams,
  nondeterminism, stale objects, the mip filter, and the glyph consumer.

## Next probes, in order

1. **Live lever first.** Make the small-font staging A/B-able again at a frame that actually draws
   text: either capture `pause` later than frame 90 (the menu text appears after the box fade), or
   use a scene that draws HUD text (Turok's life-force digits, `w0` on the current tree). Re-run
   `FONT=0` vs `FONT=2` there and require `AE > 0` before trusting any equality.
2. **Attribute the 1116 px** by consumer: the `pause` frame's staged set can be dumped with
   `TUROK_NATIVE_HUDLOG` (rect + texture id per quad, `onscrn.c`'s `on16_stage_uv`), then each quad
   painted in isolation (`TUROK_NATIVE_2DOFF`-style single-consumer arms) to find the one whose
   removal drops the coverage to 0.
3. **Diff the 06:46 build against HEAD by seam**, not by scene: `--mask s10 --bin <06:46 binary>`
   gives 0.0000 %, so a *bisect over the four rendering commits* (revert `TGFX_MF_TEX1`, then the
   glyph default, then the sched retrace) localizes the change in at most three builds.
