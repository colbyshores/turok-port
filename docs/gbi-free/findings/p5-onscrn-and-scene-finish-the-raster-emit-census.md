---
title: "P5: onscrn.c and scene.c reach zero raster-state emits — the 'publish-first latch' pass, plus a correction to the iter-321 'GBI-free' claim"
type: finding
status: active
created: 2026-12-04
updated: 2026-12-04
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, s10, s6, census]
---
# P5: `onscrn.c` and `scene.c` reach zero raster-state emits

## Finding

Two files closed their P5 raster-emit sets this turn, and the method was the same
**publish-first latch** rule iter 321 proved for the text colours — plus one
**correction**: iter 321's "`onscrn.c` is GBI-free" claim was over-broad, because its
census table listed only `fd/f5/f3/f2/e6/e4/fa` and never checked `0xfb` (`G_SETENVCOLOR`)
or `0xf6` (`G_FILLRECT`).

`src/PR/tengine/onscrn.c` — the surviving raster words were:

| site | word | native twin |
|---|---|---|
| `:1538` (sun flare env) | `gDPSetEnvColor` | `on16_env(255,255,255,a)` at `:1543` → `on16_tex` folds `s_on16_env` into the precombined texels; `Draw16BitScaledGraphic` stages through that |
| `:1562` (lens flare env) | `gDPSetEnvColor` | same, `:1569` |
| `:1619` / `:1630` (weapon-select icon env) | `gDPSetEnvColor` ×2 | same, `:1624` / `:1635` |
| `:2274` (`onbox_fill` GBI fallback) | `gDPScisFillRectangle` | `onbox_stage` stages the same solid quad (its args carry the RGBA) |

`src/PR/tengine/scene.c` — one surviving raster word:

| site | word | native twin |
|---|---|---|
| `:4040` (sky CI4_IA env) | `gDPSetEnvColor` | the S6 sky material rebuilds `mat.env[0..2]` from the SAME `m_LevelInfo.m_WhiteColor[]` constants (`scene.c:4407-4409`); the other formats emit nothing here and the native material uses 255 |

**The rule that admits all five, stated as a test:** an emit is deletable when (a) no consumer
body survives the build flag (the `gfx_dp_set_env_color` / `gfx_dp_*` bodies are inside the
`TUROK_GBI_RASTER == 0` gate), (b) the native path rebuilds the emit's information **from the
same source constants** — not "the native draw looks the same" — and (c) for the box case, the
fallback is unreachable whenever the stager succeeds. The four env emits are the strongest form
of (b): each already has its `on16_env()` twin on the very next line, which is a file-local latch
the native precombine consumes. The sky env emit is (b) by construction: the staging block reads
`m_WhiteColor[i]` directly and the emit reads it too.

`onbox_fill`'s fallback is the one different case: it is not a latch but the GBI arm of an
`if (on16_native_on())`. At `TUROK_GBI_DL=0` the native arm is the only arm the build can
execute, so the `else` is unreachable; it is gated like every other remaining `else`.

## Evidence

**The census is exhaustive where the previous one was partial.** Preprocess every game TU with
the `=0` flags and count the shifted opcode constants the `gDP*` macros expand to. Full correct
opcode table (the previous censuses had no `0xfb`/`0xf6` row):

| opcode | word | sites at `=0` before this turn |
|---|---|---|
| `0xfb` | `G_SETENVCOLOR` | `onscrn.c:1538,1562,1619,1630`, `scene.c:4040` |
| `0xf6` | `G_FILLRECT` | `onscrn.c:2274` (`onbox_fill` else) |
| `0xed` | `G_SETSCISSOR` | `camera.c:1165` |
| `0xfe` | `G_SETZIMG` | static `rdpinit_dl` (`dlists.c:55`) |
| `0xfc` | `G_SETCOMBINE` | static `dlists.c` lists (`:179` `shadow_state_dl`, `:221` `decal_shadow_state_dl`) |
| `0xfa` | `G_SETPRIMCOLOR` | `tengine.c:1197` (letterbox 2px fill) |
| `0xf9` | `G_SETBLENDCOLOR` | `tengine.c:1714,1794` (pen-and-ink cheat) |
| `0xee` | `G_SETPRIMDEPTH` | `tengine.c:1715,1795` (pen-and-ink cheat) |
| `0xf8` | `G_SETFOGCOLOR` | `tengine.c:1529` (fog state authority — the marker reads it) |

★ **Census-precision caveat (read this before citing a line from it):** the preprocessor emits a
`# N "file"` marker only when the line number becomes discontinuous, so the *last marker* before an
emit is a **lower bound** on its source line, not the line itself — `tengine.c`'s letterbox fill is
reported at marker `1131` but is at `:1197`. The per-file class/count table is exact (it counts
expansions, not lines); re-grep the source for the site when a precise `file:line` is needed.

After this turn the emitted raster classes are exactly the three named residue classes: `ed`
(camera scissor, measured-blocked — the S4 marker reads the interpreter's scissor as the native
view's state), `fe`/`fc` (static `Gfx` data a preprocessor flag cannot reach), plus `tengine.c`'s
letterbox/pen-and-ink/fog family which has no native transport. `onscrn.c` and `scene.c` emit
**only** `G_NOOP` markers and `G_RDPPIPESYNC` (walker no-ops).

**Both gate values compile.** PC `tools/build_port.sh` links at `=1` (5,893,540 B binary) and `=0`
(5,879,736 B binary). `onscrn.o` 194928→170916 B; `scene.o` 232404→231588 B. ARM `geometry.c`-style
check: the 3DS target builds and boots (`tools/ralph_emu_check.sh` → **BOOT_OK**).

**The `=1` reference arm cannot have moved — preprocessed-text identity.** `gcc -E -P` on both
`onscrn.c` and `scene.c` at `=1` on HEAD vs the tree, whitespace-normalised and blank-stripped:
**0 diff lines** each. So the A/B reference arm is unchanged and the standing `AB-REPORT.md`
rows remain valid.

**The gate is neutral on the native arm, measured.** `TUROK_NATIVE=all`, 320×240 EGL, frame 120:

| scene | `=0` vs `=1` mae | bad(>10/255) px | max |
|---|---|---|---|
| w0 | 0.0013 | 1 | 41 |
| w6000 | 0.0721 | 2 | 38 |
| w0 + `TUROK_QA_SUN=1` (lens flare) | 0.0009 | 1 | 41 |

These are the known ±1 dither (and a single silhouette pixel), not a gate effect.

**The `=0` build renders.** w0 frame 120: `rc=0`, centre pixel `(65,78,104)`, 17067 distinct
colours. The walker's dead-word alarm prints exactly `ed`, `fe`, `fc` — the three named residue
classes, unchanged by this turn since the words gated had no runtime consumer (the `=1` arm's
emits are the ones that carry the render, and it is unchanged).

## Applies to

`P5 cleanup` — this closes the `onscrn.c` and `scene.c` rows of the emit inventory. The remaining
`TUROK_GBI_DL=0` raster set is now **only** the three classes that a compile-time emit gate cannot
reach:

1. `camera.c:1165` `G_SETSCISSOR` — **measured-blocked**: the S4 native marker reads the
   interpreter's `rdp.scissor` as the native view's state; deleting the emit strands that publish.
2. The static `Gfx` arrays in `dlists.c` (`rdpinit_dl`'s scissor + depth image, the `mip_map*_dl`
   tile ramps, the `gsDPSetCombineMode` inside `shadow_state_dl` (`dlists.c:179`) and
   `decal_shadow_state_dl` (`dlists.c:221`)) — **data**, not emits; they
   leave when the interpreter leaves, not before.
3. `tengine.c`'s letterbox 2px correction fill, the `CHEATFLAG_PENANDINKMODE` fill (×2 modes) and
   the fog colour — the fill and the cheat have **no native transport** (S13's tint is a
   `CLD_SURF` alpha stage, not a `VISCVG` fill with its own prim depth), and the fog colour is
   **state authority** the S2 marker publishes from the live state.

**The method note for the next file (if one appears):** carry the FULL opcode table, not the last
finding's subset. iter 321's table was the cause of the one over-broad claim here; a census is only
as good as the opcode set it enumerates. And an env/prim emit whose value a `on16_*`/`turokRecord*`
latch publishes on the next line is the cheap class — it needs no A/B to justify, only the
reader enumeration.

## Implications

- The `TUROK_GBI_DL=0` frame's raster-state residue is now fully classified: 3 classes, each with
  a written reason. A future "delete the last emits" step is blocked on the **interpreter's
  removal** (classes 1-3 leave with it), not on more file conversions.
- P5 cleanup's file work is therefore complete; the box stays open only on the P5-acceptance half
  ("Fast3D not linked into the 3DS release build"), which is a build-flag decision plus the
  state-only marker walker, not an emit migration.
- The "publish-first latch" is worth naming as a reusable design: **a file that mirrors every
  state emit into a file-local native latch on the adjacent line is trivially gateable** — the
  emit is the reference arm's copy and the latch is the native arm's input, so one build flag
  splits them without a measurement.
