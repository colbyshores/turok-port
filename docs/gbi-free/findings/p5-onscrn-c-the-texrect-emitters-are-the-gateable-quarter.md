---
title: "P5 onscrn.c: the texrect emitters are the gateable quarter; the ENV latch and the setup passes are the interpreter's live state"
type: finding
status: active
created: 2026-12-04
updated: 2026-12-04
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# P5 `onscrn.c`: the texrect emitters are the gateable quarter

## Finding

Classifying `src/PR/tengine/onscrn.c` for the P5 delete confirms the `scene.c`/`pause.c` rule from the
other direction, now on the largest remaining file (93 `gSP*`/`gDP*` sites). The site count is a red
herring: **only the pure texrect emitters are dead when the S10 seam is on**, and even they are a minority
of the sites. Three classes:

1. **Pure GBI draw emit — GATEABLE.** `COnScreen__Draw16BitTexture` (`onscrn.c:3853`) and
   `COnScreen__Draw16BitScaledTexture` (`onscrn.c:3904`) build a `_gDPLoadTextureBlock_4b` +
   `gDPLoadTextureBlock` + tile + `gSPTextureRectangle` list and nothing else. **Verified single caller:**
   each is called exactly once, from the `else` of the native `if (on16_native_on())` staging branch in
   `COnScreen__Draw16BitGraphic` (`onscrn.c:4083`) / `COnScreen__Draw16BitScaledGraphic` (`onscrn.c:4128`).
   `on16_native_on()` (`onscrn.c:3270`) returns `s_on16_state > 0`, which is 1 deterministically when
   `TGFX_SEAM_S10` is on and supported — i.e. under `TUROK_NATIVE=all` these functions are never called.
   Gating their bodies removes the GBI instructions from the TU.
2. **Live state the native draw reads back at its marker — NOT gateable.** The `gDPSetEnvColor`
   (`:1521/1542/1593/1602/3177/3185/3205/3213`) are latched into `s_on16_env`, and the alpha is folded
   into `on16_tex` (`onscrn.c:3296`'s `on16_hash` includes the live ENV). Deleting one changes the native
   frame's precombined texels. The `gDPNoOpTag` (`:3718/3817`, `TGFX_NATIVE_TAG_MASK`) and the `0xB077`
   bottom-screen markers (`options.c`) are the marker protocol itself — they leave with the interpreter,
   not before it.
3. **Setup pass — ambiguous, deferred.** `COnScreen__Init16BitDraw` (`:3822`) sets texture filter /
   perspective / cycle, which the native 2-D sampler partly mirrors (`:3826-3849` comment). These feed
   both arms in ways not yet separated; they are the last of this file's sites to touch, not this turn's.

**What was gated this turn:** class 1 only — the two texrect-emitter bodies, `#if TUROK_GBI_DL` with an
`#else` that `(void)`s every parameter so the gate=0 build stays warning-clean. Everything else in the file
stays ungated on purpose.

## Evidence

- `src/PR/tengine/onscrn.c:3853-3902` (Draw16BitTexture) and `:3904-3965` (Draw16BitScaledTexture) — the
  gated bodies; `:4083/4128` the two `else` call sites; `:3270` `on16_native_on()`.
- Single-caller proof: `grep -rn 'COnScreen__Draw16BitTexture\|COnScreen__Draw16BitScaledTexture' src/PR` →
  the only live call sites are `onscrn.c:4083/4128` (the `dis.txt`/`temp.txt`/`dosvers/` hits are the
  decompiled reference and are not compiled).
- **Both gate values link** (the P5 contract): `TUROK_OUT=/tmp/turok_ralph tools/build_port.sh` (gate 1)
  and `TUROK_OUT=/tmp/turok_ralph_g0 TUROK_GBI_DL=0 tools/build_port.sh` (gate 0) both produce
  `/tmp/.../turok`. Gate 1 is semantically identical to before (the changed text is a `#if 1` wrapper plus
  comments), so the default/GBI arm cannot move.
- The **neutrality pair + positive control** (gate 1 vs gate 0 at `TUROK_NATIVE=all` = MAE 0; at
  `TUROK_NATIVE=0` ≠ 0) is the A/B that remains open — see PROGRESS. It needs the `GFX=egl` build
  (`tools/golden_ab.sh`), which did not fit this turn's wall clock.

## Applies to

Phase 5 (`P5 cleanup`), continuing the file-by-file gate. Same rule as `scene.c`, `pause.c`, `sun.c`: the
gate delete is **per live-caller**, and a file's macro-site count is not its work. `onscrn.c`'s 93 sites
are mostly state + setup; the deletable draw half is two functions behind a native `else`.

## Implications

- When gating an emitter behind a native `if/else`, `#if TUROK_GBI_DL` the **body** (not the call site):
  an empty body still compiles the function out of the TU, whereas gating only the call site leaves the GBI
  instructions linked. Add an `#else` that references each parameter to keep the gate=0 arm warning-clean.
- The debug levers that force the GBI arm (`TUROK_NATIVE_BLOCK=0`, `TUROK_NATIVE_FONT=0`) are only coherent
  in a `TUROK_GBI_DL=1` build; in a `TUROK_GBI_DL=0` release they select a deleted path. That is the same
  deliberate trade every converted file made: the gate says "the native path is complete", so a lever that
  says "use the GBI instead" is a diagnostic for the other build.
