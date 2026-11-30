---
title: "3DS-6 iter 185 — the native binding census now describes the CAPTURED frame (it only ever described the boot frame), and the two arms' draw ordinals are now measured to be unstable"
type: finding
status: active
created: 2026-12-04
updated: 2026-12-04
source: ralph
iteration: 185
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, instrument, binding-census, frame-lock]
---

# 3DS-6 — fix the native binding census so it describes the captured frame, then read both arms

**Box NOT ticked, no renderer change, no default changed.** This closes the instrument defect iter 184's
`thb` half inherited and performs the two-arm read it named, with one measured negative result that
changes what the next unit must be.

## 1. The defect (measured, not inferred)

Iter 184 gave the native `natdraw` line a bytes-only `thb=` content hash and the reference's `[gbdraw]`
line the same hash, so a per-draw content diff was finally possible. But the native sample's counters
(`s_plog`, `s_plog12`, `s_plog13`) were **function statics inside `tgfx_c3d_apply_native_draw`, never
reset** ([`port/src/tgfx_c3d.c:3031`](../port/src/tgfx_c3d.c), the pre-fix `static int s_plog, s_plog13,
s_plog12;`). They fired on the first render frame, hit their caps (3 + 6 `cc=12` + 6 `cc=13` = 15 draws),
and were silent for the rest of the run. The reference's `[gbdraw]` cap IS reset every frame
(`sGbDrawLog = 0` in `gfx_citro3d_start_frame`, [`port/fast3d/gfx_citro3d.cpp:3745`](../port/fast3d/gfx_citro3d.cpp),
gated `sGbDrawLog < 24` at [`port/fast3d/gfx_citro3d.cpp:2011`](../port/fast3d/gfx_citro3d.cpp)).

So a frame-locked capture at `capture_frame 300` carried the reference's per-frame rows but **zero
native rows for frame 300**. Measured on the shipped instrument, pre-fix, `warp 2000` / `capture_frame
300` / arm B (`native s1,s2,s3,s4,s5,s7`): **594 `[gbdraw]` rows** (all frames), **15 `natdraw` rows**,
and all 15 of those `natdraw` rows sat at boot-log lines 170–247 — the boot frame, ~1850 lines before the
`[capture] frame-locked` line.

## 2. The fix (two files, surfaced only under `debug 1`; a play build is byte-identical)

Native ([`port/src/tgfx_c3d.c`](../port/src/tgfx_c3d.c)):
- Lift the three counters to file scope (`static int s_natcen_plog, s_natcen_plog12, s_natcen_plog13,
  s_natcen_want;`, [`:2778`](../port/src/tgfx_c3d.c)) and re-arm them at the frame boundary inside
  `tgfx_c3d_native_frame_reset` (**[`:2811`](../port/src/tgfx_c3d.c)**) — the same boundary that resets
  the reference's `sGbDrawLog`. `s_natcen_want` fires for the capture frame when a capture is locked
  (`g_cfg_capture_frame >= 0`), else on the existing ~300-frame diagnostic cadence, mirroring the
  neighbouring `c3d_owner_dump` cadence.
- The draw census condition gains `s_natcen_want &&` (**[`:3063`](../port/src/tgfx_c3d.c)**) and the
  three increment sites use the file-scope counters ([`:3131`](../port/src/tgfx_c3d.c)).

No other behaviour: the printed `natdraw` fields are unchanged; only *which frame* the 15-draw sample
describes changed — from "the boot frame" to "the captured frame."

## 3. Verification (two frame-locked device boots, Mandarine)

Build green (`make -f Makefile.3ds` → `build_3ds/turok.3dsx`). Both boots: `warp 2000`, `tick 0`, `fps 0`,
`capture_frame 300`, `debug 1`.

**Post-fix arm B** (`native s1,s2,s3,s4,s5,s7`): the 15 `natdraw` rows moved to boot-log lines
**10353–10423**, immediately before `[capture] frame-locked top-fb … -> frame_capture.ppm` at line
10428. They now describe frame 300, not the boot frame. `VERDICT: BOOT_OK`.

**Both captures are real:** arm A (`native 0`) 95,888 / 96,000 non-black; arm B 96,000 / 96,000
(240×400 PPM, 288,015 bytes each). So the two runs rendered the level, not a blank frame.

## 4. The measurement — and the negative result that sets the next unit

Each arm's frame-300 bound-content set (`thb`, the bytes-only FNV-1a-64 over `w,h,w*h*4` decoded RGBA32,
the identity iter 184 made shared):

- **Arm A** (`native 0`, reference for all draws), `[gbdraw] f=300`, `o=1..24` (23 rows, cap 24): 16
  distinct hashes, `{0000, 4bd95f5e, 8722d239, e5640a42, 10b9d23f, ad1756b0, 2f71caea, 6e80fb6a,
  89ba4885, 91280d9a, 629b7197, 8cb2955d, 612157f0, 7d17cc3e, 25401062, 6a9e592c}` (each 16 hex).
- **Arm B native** (`natdraw`, 15 sampled draws): 10 distinct, `{28c215a8, 8722d239, e5640a42, fb38e716,
  446630dd, 75d76b98, d0199df5, 6e80fb6a, 89ba4885, 91280d9a}`.
- **Arm B reference** (`[gbdraw] f=300`, 8 rows): `{0000, 2f71caea, 8cb2955d, 612157f0, 7d17cc3e,
  25401062, 6a9e592c}` — a **strict subset of arm A's set**, which is the sanity check that the reference
  draws the same content whether or not the native seams are armed.

Multiset diff of arm A vs arm B's *union* (native ∪ reference): **12 shared**, **4 reference-only**
(`4bd95f5e, 10b9d23f, ad1756b0, 629b7197`), **5 native-only** (`28c215a8, fb38e716, 446630dd, 75d76b98,
d0199df5`).

**★ But the ordinals do NOT align across arms — now measured, not assumed.** `2f71caea` (the sky
texture, `sh=0000000008012821`) is `o=13` in arm A but `o=30` in arm B. Both arms increment `sCmdCount`;
the counter is *not* the same draw sequence because the native path composes a different number/order of
`DrawCmd`s than Fast3D does for the same scene (`census f=300 … staged=32 mats=32 draws=32` on arm B —
32 native draws — versus arm A's first 24 reference draws). This **confirms iter 184 §4's caveat** and
rules the ordinal diff (§5's `natdraw thb` vs `[gbdraw] thb` at the same `o`) out as a valid comparison.
The multiset diff above is therefore a *population* observation, not a per-draw verdict: the native
sample is 15 of 32 draws, so a reference-only hash could simply live on an unsampled native draw.

## 5. NEXT (named, one change + one boot)

Make the native binding census **exhaustive on the captured frame** — lift the 15-draw cap (the
`3 + 6 cc=12 + 6 cc=13` sample) to a full per-frame enumeration gated on `s_natcen_want`, matching the
reference's `o=1..N` (with `N` large enough for 32). Then:
- `native-set ⊇ reference-set` on the captured frame ⇒ the native arm binds no content the reference
  never binds (on the same frame) → the "different content" mechanism iter 182 measured is not a
  binding substitution and the search returns to the per-vertex/sampling surface;
- `native binds a hash the reference never binds on the same frame` ⇒ a named extra binding, and its
  `mat` / capture region (`patchp f=… mat=N at=x,y`) names where.

That is the same one-line-class fix as this iteration (the cap is the only thing between the current
15-sample and a complete census). Only then is a default changed; this iteration changed none.
