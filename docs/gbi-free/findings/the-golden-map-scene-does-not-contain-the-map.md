---
title: "The `map` golden/A/B scene contains no automap — every S11 parity number so far measured the world"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
related: "[[s8-particle-oracle-was-vacuous]]", "[[30-architecture/patterns/a-probe-that-cannot-fail-is-not-evidence.md]]", "[[30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently]]"
---
# The `map` golden/A/B scene contains no automap — every S11 parity number so far measured the world

## Finding

`tools/golden_capture.sh` defines the automap scene as

```
map|200|240|TUROK_WARP=0 TUROK_FAKEINPUT=10
```

`TUROK_FAKEINPUT=10` walks 180 input polls on `C-up`, then holds `L` (`port/src/input.c:112-117`), and the PC
control path turns that into a rising-edge `MapToggle` (`tmove.c:7354-7381`), with `m_MapAlpha` ramping
`0.1`/tick to 1 (`tmove.c:7495-7501`) so the overlay should be fully up by frame ~191. **It is not drawn.**
A per-frame dynamic-draw census at the capture frame stages zero line batches:

```
$ TUROK_FAKEINPUT=10 TUROK_NATIVE=all TUROK_NATIVE_DYNLOG=1 TUROK_NATIVE_DYNFRAME=200 <bin>
[dyn] f=200 nv=18 … / nv=6 tex=204 … ×19 / nv=4 tex=43..47 …     ← 31 draws, none is TGFX_PRIM_LINES
```

while the same binary with `turok.cfg forcemap 1` stages the two map scopes on every frame:

```
[dyn] f=200 nv=34 tex=0 … cc=28 rm=27 depth=0,0,0,0,0 blend=0  ndc=(-0.38..0.38, -0.12..0.65) wmin=32.000
[dyn] f=200 nv=12 tex=0 … cc=28 rm=27 depth=0,0,0,0,0 blend=0  ndc=(-0.02..0.03, -0.96..-0.70) wmin=32.000
```

(`wmin=32` is the automap's ortho `w=32`, not `w=1` — the fingerprint that distinguishes a map batch from a
texrect; see CLAUDE.md's `G_LINE3D` note.) The independent pixel test agrees: with the map held open the frame
differs from the same frame with it closed by **AE=2058 px** (0.67 %), whereas the golden scene's two arms
(Fast3D vs native) differ only by the world's own residual (`mae 0.722`, visible-coverage 0.0000 %).

So the recorded S11 rows — the P4 "map parity" claim and the `map` row quoted in the 3DS-7d box (PC leg
`mae 0.82`) — were measuring the *world* in a frame that happened to be labelled "map". They are not wrong
numbers, they are numbers about a different seam, which is the more dangerous failure: a vacuous row passes
its gate and reads as coverage.

Same class, already recorded for another seam: `10-projects/turok/findings/s8-particle-oracle-was-vacuous.md`
(the S8 oracle scene staged no particles) — this note is the S11 instance, found the same way (a census).

## Evidence

- `tools/golden_capture.sh` `SCENES` — `map|200|240|TUROK_WARP=0 TUROK_FAKEINPUT=10`.
- `port/src/input.c:112-117` — what `TUROK_FAKEINPUT=10` injects (walk, then hold `L` = `0x0020`).
- `tmove.c:7354-7381` (host edge toggle) + `tmove.c:7488-7494` (`g_cfg_forcemap`) + `tmove.c:7495-7501` (alpha ramp).
- `src/PR/tengine/tengine.c:3393-3408` — `pFData->m_DrawMap` gate and the line-list task that carries the map.
- Census above (`TUROK_NATIVE_DYNLOG=1 TUROK_NATIVE_DYNFRAME=200`), and the pixel pair
  `/tmp/m_g1_n0_off` vs `/tmp/m_g1_n0_on` (`forcemap 0/1`, same binary, `TUROK_NATIVE=0`): AE=2058, mae=0.706.
- Isolated-TU control for the P5 `map.c` conversion (gate1 vs gate0): `TUROK_NATIVE=0` AE=2058 (the emits were
  live) vs `TUROK_NATIVE=all` AE=0 (the deletion is neutral where the native path draws).

## Applies to

S11 (and P4/P5 acceptance here); and any Fast3D→native port whose golden/AB scene list is inherited from
"a frame that looked right" rather than from a census of what that frame stages. The general rule is the vault's
`30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`, one
step earlier in the pipeline: *before* trusting a pair, prove the scene contains the thing under test.

## Implications

1. **Re-point the `map` scene.** It must be captured with the overlay actually open. Two headless ways:
   add a `TUROK_QA_FORCEMAP=1` env next to the existing `g_cfg_forcemap` (`tmove.c:7488`) and use it in the
   scene row, or keep `forcemap 1` in the cfg the harness writes. Either way the `map` goldens must be
   re-baselined once (they were vacuous, so nothing real is lost) — do the re-baseline as its own turn, and
   re-record the row in `docs/gbi-free/ab/AB-REPORT.md`.
2. **Why `fakeinput 10` fails is still unexplained and worth one probe.** The alpha ramp, the edge toggle and
   the `m_DrawMap` gate all read as satisfied, yet no batch is staged — so either `m_MapMode` never becomes
   true in this run, or `DoDrawMap` returns early (`cache_is_valid` / `m_pceCollision`, `map.c:579-585`).
   A `TUROK_QA_MAPLOG` on those three conditions settles it in one run; until then prefer `forcemap`, which
   bypasses the question by asserting the state directly.
3. **Audit the other scenes the same way.** `particles`/`pflame`/`fx6000` were already checked with
   `TUROK_NATIVE_DYNLOG` (the S8 finding); `title`, `pause`, `sun`, `tint`, `fxto*` have not been censused.
   A cheap loop turn: run each scene at its capture frame with the relevant census on and write down the count.
   A scene with count 0 for its own seam is a row that must be re-pointed, not a row that passed.
