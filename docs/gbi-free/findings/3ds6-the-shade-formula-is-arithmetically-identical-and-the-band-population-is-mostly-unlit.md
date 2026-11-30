---
title: "3DS-6 iter 211 — the shade ARITHMETIC is identical on every on-panel band draw (dmax 1, ndiff 0); the band's shade population is 7 unlit world draws + 4 lit viewmodel draws, so iter 194's white-shade ablation moved the SHADE SOURCE lane, not the lighting"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 211
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, shade, lighting, census, tev]
---

# 3DS-6 — the shade lane's *formula* is closed; its *population* is not what iter 194 assumed

**Iteration 211. Branch `experimental/gbi-free`. Instrument-only change (`port/src/tgfx_c3d.c`,
`debug 1` path) + one device boot. No default changed, no box ticked.**

This executes iter 194 §Next — "print the shade's *inputs* … beside the CPU-recomputed reference shade
for the same vertices" — and it lands on the first of that note's two named branches: **same inputs,
same result**. The lighting arithmetic is therefore retired as a mechanism, and the ablation that
iter 194 read as "the shade lane owns the band's AC" is re-read: what `nativeshade 1` whites out is the
shade **source** lane (`cn`), which for 7 of the band's 11 on-panel draws is not lighting at all.

## §1 What was run

One instrument, one boot.

- **Instrument** (`port/src/tgfx_c3d.c`, `debug 1` only): `c3d_census_shade` now evaluates **both**
  formulas on the **same** per-vertex inputs and stores per-draw aggregates in a new `s_shd2`; a new
  `natshade2` line prints them for every **on-panel lit** draw of the captured frame (cap 16, re-armed at
  the frame boundary beside `s_natcen_want`, so it is the same frame the other censuses describe).
- **Boot**: `tools/ralph_emu_check.sh --no-build --secs 120 --capture-out /tmp/iter211_B.ppm`, guest cfg
  `warp 2000 / debug 1 / tick 0 / fps 0 / native s1,s2,s3,s4,s5,s7` (the standing arm-B mask), all native
  levers at their shipped defaults (`nativemip 0`, `nativeshade 0`, `nativefogpre 0`, `nativefogscale 100`).
  **`VERDICT: BOOT_OK`**, frame-locked capture written, guest cfg backed up to `/tmp/cfg_backup_iter211.cfg`
  and restored afterwards.
- **★ Deviation, stated because it bounds every number below:** `capture_frame 60`, not the standing 300.
  llvmpipe at `warp 2000` with the census on runs ≈1.2 s/frame on this box (the 70 s run reached render
  frame 50), so 300 would have cost ≈6 min for the frame index alone. Frame 60 is the same stationary spawn
  view (level streaming completes in the first few frames; the frame-60 draw population — 32 staged, 19
  on-panel, 11 on-panel-and-band — matches the frame-300 populations the earlier iterations recorded), but
  **the frame-60 PPM is not joinable to the standing frame-300 A/B pair**, so nothing below prices pixels.

## §2 The instrument: two formulas, one set of inputs

The two arms do *not* run the same arithmetic on a vertex, which is why a formula pair — not just an input
dump — is the discriminator:

| | accumulator | per-light term | clamp |
|---|---|---|---|
| reference (`gfx_sp_vertex`, [`../../port/fast3d/gfx_pc.cpp:1750-1773`](../../port/fast3d/gfx_pc.cpp)) | `int r,g,b`, seeded from the ambient light's `col[]` | `r += intensity * col[c]` — an **int** `+=` of a float, so each light truncates toward zero as it lands | `r > 255 ? 255 : r`, once, at the end |
| native shader ([`../../port/fast3d/shaders/tgfx_native.v.pica:181-203`](../../port/fast3d/shaders/tgfx_native.v.pica)) | float `r4` | `dp3` / `max 0` / `mul col` / `add` — float, four light slots unconditionally (unused slots are zero-filled) | `min c255`, once, at the end, then `* 1/255` |

`c3d_census_shade` already implemented the shader side (that is what `natshade` has printed since iter 141);
iter 211 adds the reference side on the identical `nx,ny,nz` (the shader's own int8 reinterpretation,
`.pica:128-133`) and the identical `s_lit_amb` / `s_lit_coeff` / `s_lit_col`, and reports, per draw:
`ref`/`shd` (mean shade 0..1), `dmax` (max |ref − shader| over channels and vertices, in 0..255 units),
`ndiff` (vertices with ≥1 channel off by ≥1), plus the inputs `nrm` (mean decoded normal), `i0` (mean `n.l`
of directional light 0), `amb`, `L0C` (light-0 direction coeffs) and `L0K` (light-0 colour).

## §3 The read

All four on-panel lit draws of frame 60, verbatim:

```
natshade2 #0 d=29 mat=29 band=1 vm=1 n=240 nrm=-0.20,0.08,-0.15 i0=0.253 amb=77,68,40 L0C=-0.87,0.30,-0.39 L0K=241,241,233 ref=0.6043 shd=0.6054 dmax=1 ndiff=0
natshade2 #1 d=30 mat=30 band=1 vm=1 n=108 nrm=-0.21,-0.19,-0.04 i0=0.139 amb=77,68,40 L0C=-0.87,0.30,-0.39 L0K=241,241,233 ref=0.5202 shd=0.5211 dmax=1 ndiff=0
natshade2 #2 d=31 mat=31 band=1 vm=1 n= 87 nrm=-0.33,-0.10,-0.61 i0=0.496 amb=77,68,40 L0C=-0.87,0.30,-0.39 L0K=241,241,233 ref=0.7102 shd=0.7115 dmax=1 ndiff=0
natshade2 #3 d=32 mat=32 band=1 vm=1 n=  6 nrm=-0.99,0.00,0.00 i0=0.863 amb=77,68,40 L0C=-0.87,0.30,-0.39 L0K=241,241,233 ref=0.9817 shd=0.9817 dmax=0 ndiff=0
```

and the frame line beside it ([`../../port/src/tgfx_c3d.c`](../../port/src/tgfx_c3d.c) `c3d_census_report`):

```
natshade f=60 lit=4 of 32 native draws shade=0.705 amb=0.242 dir=0.530 nl=2 ambc=4d4428
```

Five facts, each of which the residual's story needed:

1. **`dmax ≤ 1`, `ndiff = 0` on all four.** The per-light `int` truncation is worth at most one LSB and
   moves **no vertex by a whole unit**. The reference and the shader therefore agree on the shade of every
   on-panel band draw to within a rounding, with the reference always the equal-or-lower one (its
   truncation is a one-sided loss — the direction iter 194 §5 predicted, and the size the direction
   implies, i.e. not the mechanism).
2. **The shade is not stuck at the ambient.** 0.520 … 0.982 against `amb = 0.242`. The "this draw's shade
   is the ambient alone" hypothesis of iter 142's block comment is dead for all four.
3. **The inputs are well-formed.** `abs(L0C) = |(-0.87,0.30,-0.39)| = 0.9995` — the coefficient vector is
   unit length, i.e. `i0` is a genuine cosine, and it spreads 0.139 … 0.863 across the four draws. The mean
   normals are non-degenerate and *different per draw* (including `|nrm| = 0.99` for the planar 6-vertex
   draw). Nothing here looks like a decode or a freeze bug.
4. **`lit=4 of 32`.** Only four draws in the whole frame are lit — and they are exactly the four
   `vm=1 band=1 stripe=1` draws, i.e. the viewmodel.
5. **The band's population is mostly unlit.** Of the 11 on-panel-and-band draws (`natcov` `pan=1 band=1`:
   `d = 6, 10, 11, 15, 17, 22, 23, 29, 30, 31, 32` — note `d=7`/`d=12`/`d=14` and the `d=18…28` run are
   `band=1` but `pan=0`, and `d=2,3,4,5,8,9,13,16` are on-panel but not in the band), **7 are unlit world draws**
   (`cc=12`/`cc=13`, `nst=3`, `fog=1`, `fsi=2`, `fc=505040`, all sharing the terrain texture sums
   `tr=88251 tg=86278`, `bandd #0…#7`) and **4 are the lit viewmodel**. The unlit seven never appear in
   `natshade2` because the census's lit gate excludes them — correctly, since for them `cn` is a **colour**,
   not a normal, and the shade *is* that colour.

## §4 What it decides

**The arithmetic fork is closed on the "same inputs, same result" branch.** No shader-arithmetic port (the
reference's `int` truncation) can move the band; the term is ≤1/255 on a lane whose draws already carry it.

**And iter 194's attribution is re-read, not discarded.** `nativeshade 1` zeroes `r4.rgb` and adds the
literal 1 **after** the lit/unlit branch ([`.pica:207-215`](../../port/fast3d/shaders/tgfx_native.v.pica)),
so it whites out the *lit formula* on 4 draws and the *baked vertex colour* on the 7 unlit ones. Its measured
effect — band luma sd 14.6 → 19.2 and `mae` 6.09 → 7.56 — is therefore dominated by the seven, and what it
prices is the **shade source lane** (`cn` bytes × the material's lit flag), not the lighting. That is a
different lever with a different fix, and it is the one the next unit should aim at.

**The lit flag cannot itself diverge between the arms.** `TGFX_MF_LIGHTING` is derived from *exactly* the
condition `DrawSection` uses to emit `G_LIGHTING`
([`../../src/PR/tengine/geometry.c:890-900`](../../src/PR/tengine/geometry.c)), reading the same
`matFlags`/`fx_mode`/`m_Mode`/`SpiritualTime`/`CHEATFLAG_DISCO`, so "the native arm forgot to light a
section the reference lights" (or the reverse) is closed by construction, not by measurement.

## §5 Honest limits, and the next unit

- Frame 60, not 300 (§1) — the *populations* match the recorded frame-300 ones, but no pixel price is
  claimed here and none of these numbers are joined to the standing A/B pair.
- The four lit draws are the viewmodel's, and the viewmodel is also the region iter 141/144 quantified. This
  finding therefore says nothing about the *world* band's colour — only that its seven owners are unlit.
- `natshade2` prints only lit, on-panel draws. An unlit-draw line would need a different column (the `cn`
  mean as a colour, not a normal) and is deliberately not bolted onto this one: mixing "mean normal" and
  "mean colour" under one field name is how a census gets misread.
- **NEXT (named, one instrument + one boot):** the seven unlit band owners are the population now, and the
  frame's own fog census says every native draw is fogged (`natfogc f=60 pervertex=32 perdraw=0 off=0
  pre=32`) while the reference's fogged set on this boot is `2 of 11` (arm A's leftovers — the known iter-172
  limitation, so that number is *not* comparable and must not be used). Add `fa`/`fc` — the native varying's
  factor and the interpreter's own expression on the same `mp`, both already computed by the patch column —
  to the unlit band draws' census line, and read whether the native factor is **saturated at 1.0** where the
  interpreter's is not on the *same vertex*. iter 193 pinned the band's factor at the top clamp with a 4×
  `nativefogscale` sweep (0 of 16 000 band pixels moved), which is consistent with saturation; what has
  never been shown is the *pair* on one vertex, and that pair decides whether the seven draws are painted
  with the fog colour (a mix toward a constant — the residual's measured shape since iter 134) or with their
  own texture.
