---
title: "P5: onscrn.c is GBI-free at TUROK_GBI_DL=0 — the font family, the two box prim-colours and a dead-code pair"
type: finding
status: active
created: 2026-12-04
updated: 2026-12-04
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, s10]
---
# P5: `onscrn.c` is GBI-free at `TUROK_GBI_DL=0`

## Finding

The HUD/text file, the largest emitter in the tree after `tengine.c`, now emits **no RDP raster
opcode at all** under the P5 build flag. Four families went, each classified by the per-emit test
(no consumer survives the flag **and** the native path rebuilds the information from the same source
constants):

1. **The font prologue** — `COnScreen__InitFontDraw` (`src/PR/tengine/onscrn.c:2781`): the
   `gDPPipeSync`/`gDPSetCycleType`, `gSPTexture` (0x8000 scale), `gDPSetTextureLUT`, 
   `gDPSetTexturePersp` and the `FontRamp` TMEM tile-1 load (`_gDPLoadTextureBlock_4b` + two
   `gDPSetTile`/`gDPSetTileSize`). What stays is the **decision half**: the two `Set*Mode` calls
   (`:2796-2797`, they write `current_combine_mode`/`current_render_mode`, which every staged 2-D
   quad copies into its `TGfxMaterial`), the `s_on16_tex_point = 0` latch (`:2804`, the native twin
   of `G_TF_BILERP`), `FontType` and the default colour/scale.
2. **The three `COnScreen__Prepare*Font` ramp reloads** (`:2868`, `:2887`, `:2903`): the reload is
   emit; `FontType` is read by every text path, native included (`:3126`), so only the
   `_gDPLoadTextureBlock_4b` is gated and each function keeps its assignment.
3. **The two glyph fall-back bodies** (`COnScreen__DrawFontTexture` `:2985`, 
   `COnScreen__DrawSmallFontTexture` `:3069`) and the static `font_texture_load_16x16_dl[]` they
   submit (`:2930`). Each body is a texture-image write + that static DL + ONE
   `gSPTextureRectangle`; the native arm above it stages the same glyph through `onfont_tex` /
   `onfont_tex2`, which take the SAME `pTexture` + `FontRamp` + the latched `s_on16_prim`/`s_on16_env`.
4. **The text-colour pairs** in `COnScreen__DrawText` (`:3305`, `:3315` shadow at /4, `:3337`,
   `:3347` main) and the two box `gDPSetPrimColor`s (`COnScreen__DrawBox` `:2268`,
   `COnScreen__DrawBoxOutLine` `:2286`). Every one of these already published its state to the
   native latch (`on16_env`/`on16_prim`/the staged fill's arguments) on the next line, so with the
   flag off the emit was a copy nothing read.

A **fifth class was found in passing and is different**: `COnScreen__Draw16BitScrollTexture`
(`:4124`) and `COnScreen__Draw16BitClipTexture` (`:4170`) are not "dead emit", they are **dead
code** — their only two callers sit inside `#if 0` (`COnScreen__DrawCompassGraphic`, `:2423`), so the
pair is unreachable in every build. Gating their bodies deletes no reachable pixel; the comment says
so, because "this function is never called" is a claim that must be re-checkable, not a licence to
delete silently.

## Evidence

**The census is the instrument (the iter-318..320 method), applied to the file end-to-end.**
`gcc -E` of `onscrn.c` at the `=0` flags, counting shifted opcode constants:

| class | before this turn | after |
|---|---|---|
| `0xfd` (G_SETTIMG) | 10 | 0 |
| `0xf5` (G_SETTILE) | 23 | 0 |
| `0xf3` (G_LOADBLOCK) | 10 | 0 |
| `0xf2` (G_SETTILESIZE) | 13 | 0 |
| `0xe6` (G_RDPLOADSYNC) | 10 | 0 |
| `0xe4` (G_TEXRECT) | 4 | 0 |
| `0xfa` (G_SETPRIMCOLOR) | 4 | 0 |

`onscrn.c`'s `=0` object shrinks **47060 → 43040 B** (the `=1` object is 50004 B in both trees).

**The `=1` reference arm is unchanged, proved by preprocessed text, not by argument.** `gcc -E -P`
of `HEAD`'s `onscrn.c` vs the tree at `TUROK_GBI_DL=1`, whitespace-normalised and blank-stripped:
**diff = 0 lines**. So the A/B reference arm (`TUROK_NATIVE=0`) cannot have moved, and the standing
`AB-REPORT.md` rows remain valid without a re-run.

**The `=0` build links and renders.** `TUROK_OUT=/tmp/tr_g0 TUROK_GBI_DL=0 GFX=egl
tools/build_port.sh` → 77 game + 105 libaudio TUs, linked. Then
`TUROK_WARP=0 TUROK_NATIVE=all TUROK_TICK_FPS=30 TUROK_FPS=30 TUROK_MAX_FRAMES=200
TUROK_CAPTURE_FRAME=120` → **rc=0**, PNG 307528 B, centre pixel `(37,45,30)`, **17130** distinct
colours (a live frame, not a clear).

**The walker's dead-word alarm agrees, and shrinks by exactly the classes gated.** A `=0` warp-0
frame used to print 8 classes (`ed fe fd f5 f3 f2 fa fc` after the frame-clear gate). Now it prints
**3**: `ed` (the camera scissor), `fe` (the static `rdpinit_dl`'s depth image), `fc` (the
`gDPSetCombineLERP` tables at `geometry.c:488`). Every texture/prim-colour class is gone — i.e. the
alarm's residue is now exactly the three named, non-`onscrn` classes on the to-do list.

**3DS target unaffected and still boots**: `make -f Makefile.3ds` (which defaults `TUROK_GBI_DL=1`)
compiles the file; `tools/ralph_emu_check.sh --shot /tmp/onscrn_gate.png` → **BOOT_OK** (boot.log
last line is a live `[gbdraw]` marker).

## Applies to

`P5 cleanup` and seam S10. It closes the iter-318 ordering's item (2) for the HUD text/border family
and leaves the file at zero. The ordering's residue is now:

- (3) `camera.c`'s scissor (`0xed`) — its gate is **measured-blocked** (the earlier finding recorded
  a needed in-frame emitter check; the S4 marker reads the interpreter's scissor for the native view).
- (4) the **STATIC-DL class** (`rdpinit_dl`'s scissor + depth image = `0xed`/`0xfe`,
  `mip_map*_dl`'s tile ramp = `0xf5`/`0xf2`/`0xf3`), which a preprocessor flag cannot reach because
  the displays lists are DATA in `dlists.c`; `rspinit_dl` must never be touched.
- `geometry.c`'s `gDPSetCombineLERP` table (`0xfc`) — emitted as a mode table, so it needs a
  decision, not a gate.

Generalizes to any GBI-interpreter deletion: **a file is "done" when its `=0` preprocessed text
contains none of the shifted opcode constants, and that count is the progress metric** — not when
the files "look" converted. And a function whose only callers are inside `#if 0` is a *dead-code*
gate (safe, zero pixels) that must be labelled as one, because the same gate applied to a reachable
function IS a pixel bug.

## Implications

- The per-file finish line is mechanical: zero opcode constants in the `=0` `gcc -E` output, plus
  the `=1` `gcc -E` text identity, plus one `=0` render. All three are cheap and none of them is
  "reasoning about what the interpreter might still read".
- **Publish-first latches are what make these gates possible.** Every one of the eight colour emits
  already had its `on16_*` twin on the *next line*; that is the shape to preserve when converting a
  file, because the latch is the native arm's input and the emit is only the reference arm's.
- Keep the `gDPPipeSync`s. They are walker no-ops, not raster-state words, and they never appear in
  the dead-word alarm — gating them is churn with no measured effect.
