# 3DS-6 — the residual is a per-DRAW detail deficit, and it is not the combiner, the fog, or mips

**Iteration 146.** Instrument: the **owner lattice** (`c3d_census_owner` / `c3d_owner_dump`,
`port/src/tgfx_c3d.c`, `debug 1` only) → `sdmc:/3ds/turok/ownermap.pgm`, read by
`tools/ppm_ab.py --owner MAP.pgm [--owner-log boot.log]`.

Every number below names its switch. Arms: **A** = Fast3D reference on the device
(`/tmp/iter130_A.ppm`), **B** = native (`s1,s2,s3,s4,s5,s7`), frame-locked (`cmp`-identical across
iters 143/144/146).

---

## 1. Why the instrument changed

Six iterations of 3DS-6 each named ONE rect's owning draw by hand and then spent a boot on that draw's
suspected mechanism. The fog probe this iteration was supposed to spend came back clean (§2), and the
residual's *form* test refuted the mix-to-a-constant family (§3) — but neither could say **which draws
are wrong**. A 50x50 interior region scores `mae 0.75` while the left strip scores `21.7`, so *some
draws agree and others do not*, and one-hypothesis-per-boot is the wrong shape of experiment for that.

The lattice rasterises the depth winner into 24x40 probes (every 10 px) using the same barycentric + z
test `c3d_census_patch` already used, writes the material index per probe, and logs the material table
(`ownmat <id> cc=.. fl=.. nst=.. fog=.. tex=..`) beside it. `ppm_ab.py --owner` then scores a 5x5 window
at each probe. One boot → every staged draw on one ranked line.

## 2. The named fog probe: fog is EXONERATED

New `patchc` column (`zw` perspective-corrected z/w, `fa` the native varying's factor, `fc` the
interpreter's own expression on the same `mp`, `fg` the G_FOG bit):

```
0:mat=10/cc=12/lit=0/sh=0.000/z=-0.00324/zw=0.993502/fa=163.6/fc=163.6/fg=1
```

`fa == fc` to <0.1 luma (342 occurrences; a second pair 152.0/152.0), identical `zw`, and the plan's
fog colour is the same recorded `s_fog_rgba` by construction. A colour disagreement would move the mean
by f·Δ (f≈0.64), which the cell-mean tables already exclude. **No fog lever can explain the residual.**

## 3. The residual's FORM: the mix-to-a-constant family is refuted

A `(1−f)·A + f·C` mix must scale texture detail by `1−f`. Measured on the isolated patch
(`--region 0,280,44,320`, high-pass sd at radius 1/2/3): **5.897/6.159 (1.044), 8.753/8.761 (1.001),
11.048/11.001 (0.996)** — the detail *energy* is identical, so nothing is being mixed toward a constant,
and the residual is a **mid-scale structural** difference, not a contrast loss.

No geometric explanation survives either: `--shift 8` on the patch puts the identity at the minimum
(21.66), `mae(B, blur3(A)) = 21.64 ≈ mae(B,A)`, and an NCC search over ±40/±80 px finds identity best
(0.576). Contents are not displaced, blurred, or locally translated.

## 4. The per-draw table (the payoff)

`tools/ppm_ab.py /tmp/iter130_A.ppm /tmp/iter146_own.ppm --owner /tmp/ownermap.pgm --owner-log boot.log`
at 240x400: frame `mae 6.0475`, `bad_pct 27.3927 %`, `diff_pct 77.4625 %`, `max_delta 98`.

| mat | probes | mae | sdA | sdB | sdB/sdA | signed | cc | flags |
|----:|------:|----:|----:|----:|--------:|-------:|---:|-------|
| 10 | 119 | 12.44 | 8.7 | 5.8 | 0.66 | +5.52 | 12 | 00000005 |
| 31 |   9 |  8.75 | 6.1 | 5.9 | 0.97 | +2.64 | 13 | 00001003 |
| 22 |  67 |  7.40 | 6.1 | 4.9 | 0.79 | +0.76 | 12 | 00000005 |
| 29 |  14 |  7.17 | 6.3 | 4.9 | 0.78 | +1.08 | 13 | 00001007 |
| 17 |  16 |  5.77 | 5.8 | 3.0 | 0.52 | −2.75 | 12 | 00000005 |
| 23 |  13 |  5.73 | 4.4 | 4.6 | 1.06 | −0.43 | 12 | 00000005 |
|  6 |  88 |  4.57 | 4.2 | 3.2 | 0.76 | +1.37 | 12 | 00000005 |
|  9 |  21 |  4.29 | 3.5 | 3.7 | 1.08 | +0.04 | 12 | 00000005 |
|  8 | 123 |  4.23 | 4.1 | 3.2 | 0.78 | +1.29 | 12 | 00000005 |
| 15 |  68 |  4.06 | 4.1 | 2.8 | 0.67 | +0.17 | 12 | 00000005 |
| 16 |  28 |  1.54 | 1.5 | 1.7 | 1.13 | +0.07 | 12 | 00000005 |
|  5 |  16 |  0.15 | 0.4 | 0.4 | 1.00 | +0.14 | 12 | 00000005 |
|  2 |  21 |  0.11 | 1.3 | 1.3 | 1.00 | +0.02 | 12 | 00000005 |
|  4 |   8 |  0.00 | 1.2 | 1.2 | 1.00 | +0.00 | 13 | 00001401 |

Read it as three facts:

1. **The seam is exact where the reference is exact.** mats 4/2/5 score `mae 0.00/0.11/0.15` — pixel
   identity on the same compose + TEV plan + `C3D_BufInfo` path that serves every other draw. Nothing
   about the native plumbing (compose, depth range, viewport, stage chain, bind) is globally wrong.
2. **The deficit is per-DRAW, not per-combiner.** `cc=12` spans `sdB/sdA` 0.52 (mat 17) to 1.08 (mat 9)
   with identical `flags=00000005`; `cc=13` spans 0.78 (mat 29) to 1.00 (mat 4). A combiner/TEV-stage
   mechanism cannot produce that spread, and the same spread appears in `mae` (0.00 … 12.44).
   → the **TEV chain is exonerated** for these draws by the same table that ranked them.
3. **The deficit is fine-detail ENERGY on textured draws** (pooled high-pass sd over each material's
   pixels, radius 2): mat 17 0.42, mat 15 0.48, mat 6 0.53, mat 10 0.69, mat 29 0.74, mat 22 0.77,
   mat 8 0.81, mat 9 0.95, mat 4 1.00. The near-1.00 rows are the *flat* ones (`sdA 0.4 … 1.3`) — i.e.
   draws with no detail to lose. Every draw that carries detail loses 20-60 % of it, and the flat ones
   prove the loss is in the sampling of detail, not in any value the seam computes.

**Trap this table sets for a reader:** the banded split (`y<240` vs `y>280`) shows several mats at
exactly 1.00 in the top band. That band is where the Fast3D-drawn sky (`s6`, native in neither arm)
covers the native draw, so the lattice's "mat 6 owns this pixel" is true of the depth winner among
*native* draws and false of what is actually visible. Read energy ratios only in bands the arms both
render.

## 5. Mips: measured, worth 2 %, not the mechanism

The boot log already reports the structural difference between the arms' samplers:
`natmipc f=60 mip=24 of 60 native draws chains=0` — 24 of 60 native draws are textures the reference
gives a mip chain, and the native arm has no chain (`nativemip 0`).

A/B with the existing lever (`turok.cfg nativemip 1`, `chains=32`, no rebuild):

| | frame mae | mat 10 | mat 22 | mat 8 | mat 15 |
|---|---|---|---|---|---|
| `nativemip 0` | 6.0475 | 12.44 (0.66) | 7.40 (0.79) | 4.23 (0.78) | 4.06 (0.67) |
| `nativemip 1` | 5.9146 | 12.44 (0.66) | 7.09 (0.69) | 4.04 (0.71) | 4.05 (0.66) |

**Mips are exonerated** (2 % frame, per-material ratios unchanged). They are a small win and stay
available, but no amount of mip work reaches the 6.05 → 1.x the box needs.

## 6. Killed on the tree, no boot

- **Texture decode / tile / swizzle:** the native route is a deliberate copy of the Fast3D one
  (`swizzleTexture`, `sTileOrder[16]`, `rgba_to_abgr`, `nextPOT` — `gfx_citro3d.cpp:983-1010` vs
  `tgfx_c3d.c:474-560`), and the device self-test agrees: `texselftest: 8x8 tile roundtrip mism=0`,
  `12x20 -> 16x32 pad-replicate ok`. Same bits in, same bits in FCRAM.
- **World min/mag filter:** the reference takes `linear_filter` from OTHERMODE `textfilt`
  (`gfx_pc.cpp:2083`), but the only `G_TF_POINT` in the world path is the **QUACKMODE cheat**
  (`tengine.c:1447`); `CEngineApp__SetupDraw` emits `G_TF_BILERP` (`:1408`). So both arms are LINEAR for
  every world draw — the native arm's hard-coded `GPU_LINEAR` is not a divergence here (the HUD's
  `TGFX_MF_TEX_POINT` case is real but is a different seam).
- **UV math transcription:** `tgfx_c3d.c:2563-2600` vs `tgfx_gl.c:1362-1400` — `uvx[0]` scale/bias,
  `uvx[1]` quantiser (`ss = ts/qs`) and the padded-vs-normalised bias (`0.5/pw == 0.5/w · w/pw`) agree
  term for term, and the PC leg validated that arm against the interpreter at `--mask all`, `mae ≤ 1.14`.
  A transcription bug would have to be a *number*, not a formula — which is what the next probe measures.

## 7. What the remaining families require (next probe, one boot)

Everything left is about **which texel lands on which pixel** for the ranked draws, so the probe is a
per-material uv-placement column printed beside the patch census:

- the `uvx[0]`/`uvx[1]` lanes actually uploaded for the owning draw (scale, bias, quantiser),
- the *interpolated* (s,t) the shader samples at the probe pixel, and `floor(s·w_pad)`, i.e. the texel
  index the native arm reads,
- the same texel index derived from the interpreter's own uv path on the same `mp` (the `fc` pattern,
  applied to uvs) — the two indices in one line is the whole question,
- `us/vs`, `pw/ph` and `w/h` for the texture, so a padding mismatch is visible on sight.

If the two texel indices agree and the arms still differ, the remaining family is the **PICA texture
cache / TMU read** for that slot (read the uploaded `t->tex.data` back and until the same texel — it is
`linearAlloc`, CPU-visible).

## 8. Reproduce

```
make -f Makefile.3ds -j8
# cfg: warp 2000 / debug 1 / capture_frame 300 / native s1,s2,s3,s4,s5,s7 / nativemip 0
tools/ralph_emu_check.sh --no-build --capture-out /tmp/iter146_own.ppm
python3 tools/ppm_ab.py /tmp/iter130_A.ppm /tmp/iter146_own.ppm \
        --owner ~/.local/share/mandarine-emu/sdmc/3ds/turok/ownermap.pgm \
        --owner-log ~/.local/share/mandarine-emu/sdmc/3ds/turok/boot.log
```
