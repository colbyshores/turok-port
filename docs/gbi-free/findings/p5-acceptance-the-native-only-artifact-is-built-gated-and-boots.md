---
title: "P5 acceptance: the native-only 3DS artifact is built, self-gated, and BOOTS — conjunct 2 is met for the artifact class the box names, and the release-renderer choice is named as the only residual"
type: finding
status: active
created: 2026-12-06
updated: 2026-12-06
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p5, acceptance, native-only, build-gate]
---
# P5 acceptance: the native-only artifact boots, and its gate is now mechanical

## Finding

P5 acceptance has two conjuncts. Both are now measured on artifacts, not asserted in prose:

1. **All golden captures pass with `TUROK_NATIVE=all`** — `docs/gbi-free/ab/AB-REPORT.md`
   (2026-11-30T19:52Z, `mask=all`) is **16/16 PASS**, worst `mae 1.14` (`w8000`), worst
   `bad_pct 0.0010 %` (`pflame`), against the gate `mae <= 2.0` / visible-coverage `<= 0.5 %`
   at `>10/255`. Unchanged this turn; no source on that path moved.
2. **Fast3D not linked into the native-only 3DS build** — rebuilt from HEAD this turn
   (`make -f Makefile.3ds native-only`, i.e. force-clean `TUROK_GBI_DL=0`):
   `check_no_fast3d.sh` reports **0 rasteriser symbols** and a residue of exactly the
   **12-function contract**; every `gfx_*` symbol outside it is absent. And — the half no
   previous turn had verified for this artifact — **it boots and renders**: Mandarine reaches
   the game loop (`BOOT_OK`) with **1052 `[tgfx3ds]` native draw records** in `boot.log`
   (`vshader ready`, `attr layout accepted`, `vmd #3 d=33 mat=33 cc=13 … verts=6`), and the
   frame-locked screenshot has real content (4242 distinct colours in the 400x240 top band).
   There is no Fast3D rasteriser in the binary, so the draw records can only be the native arm.

**★ The change this turn is that conjunct 2 can no longer drift.** It was a hand-run
`arm-none-eabi-nm | grep` census living in prose; the target that *produces* the acceptance
artifact now *asserts* the predicate (`Makefile.3ds:255-265`, after the link):

```
	@NM=$(PREFIX)nm tools/check_no_fast3d.sh $(OUTPUT).elf
```

`check_no_fast3d.sh` fails on any rasteriser symbol **and** on any new undeclared `gfx_*`
dependency, so adding one Fast3D call to satisfy a quick fix would break the native-only build
instead of quietly reintroducing the dependency. `NM` is passed explicitly because devkitARM is
not on `PATH` here (the toolchain is `$(PREFIX)`-qualified) — without it the gate exits 2 and a
future reader would be tempted to drop the line.

## Evidence

- `make -f Makefile.3ds native-only` → 30 s, `[3ds] built build_3ds/turok.3dsx`, then
  `check_no_fast3d: PASS — no rasteriser linked; residue matches the 12-function contract`.
- `arm-none-eabi-size build_3ds/turok.elf` = `text 915236  data 231976  bss 23612252`.
- `tools/ralph_emu_check.sh --no-build` → `VERDICT: BOOT_OK` (both runs this turn; the second
  was the artifact the self-checking target had just produced).
- `boot.log`: 1052 `[tgfx3ds]` lines, 177 `[gbitex]` lines. The `[gbitex]` census is the marker
  tee's *state* read (`turok_gfx.h`'s contract class), not a rasteriser call — which is why
  `gfx_run_dl`/`gfx_sp_matrix`/`gfx_flush` are deliberately outside the gate's raster pattern
  (`tools/check_no_fast3d.sh:46-52`).

## Applies to

**★ Scope of this note: it does NOT close the P5 acceptance box, and it must not be read as doing
so.** iter 329 already booted a `=0` artifact and found the same split — census PASS, control FAIL,
artifact boots — and left the box open for a reason that still holds: `make`/`release` build `=1`, so
the *release* build does link Fast3D. What this turn adds to that state is (a) the gate is now
attached to the artifact-producing target instead of being a hand-run census, and (b) the whole
chain (clean → build → gate → boot → native-draw census) was re-run from HEAD as one command. The
box's remaining half is the human's renderer decision, recorded under the box.

Phase P5 acceptance, and any port whose acceptance test is "the old renderer is gone".

- **A link-census gate is only a gate if a BUILD runs it.** The previous turns measured the same
  residue by hand each time; a hand-run census is a measurement, not a gate, and it silently
  lapses the moment someone adds a dependency. Attach it to the target that produces the
  artifact, and make the tool fail on *undeclared new dependencies* as well as on known-bad
  symbols — the second half is what stops gradual re-entry.
- **A "not linked" claim needs a boot to be an acceptance.** "No rasteriser symbols" plus "the
  arm renders" is the pair; a link census alone cannot distinguish a native renderer from a
  build that links nothing and draws nothing. `BOOT_OK` + the native draw census is the cheap
  discriminator here.

## Implications

- **The only residual is a product decision, and it is named rather than taken.** `make`/`release`
  still default to `TUROK_GBI_DL=1` on purpose (`Makefile.3ds:247-254`): the shipped build keeps
  the Fast3D reference arm so `tools/ralph_3ds_ab.sh` — the on-device A/B that 3DS-6's parked
  residual depends on — stays re-enterable, and because at `=1` the runtime mask starts at `0`,
  i.e. **the release CIA currently renders through Fast3D**. Moving the shipped artifact onto the
  native renderer is one flag, but it is a user-facing renderer switch with a parked, non-zero
  device residual (3DS-6, `HANDOFF-3DS6.md`), so it belongs to the human, not to a loop turn.
  Recorded in `PROGRESS.md` under the box.
