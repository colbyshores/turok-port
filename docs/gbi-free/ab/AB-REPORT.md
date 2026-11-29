# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=all` (native path).
> Same binary, same scene, same frame. Threshold: diff_pct <= 50%, max_delta <= 32.
> Regenerate with `tools/golden_ab.sh --mask all`.

| scene | diff_pct | max_delta | mae | verdict |
|---|---|---|---|---|
| w0 | 57.7946% | 87.00 | 1.23 | FAIL |
| w0-nohud | 59.1341% | 87.00 | 1.27 | FAIL |
| w2000 | 77.0924% | 59.00 | 1.65 | FAIL |
| w6000 | 30.3861% | 138.00 | 0.67 | FAIL |
| w8000 | 83.7744% | 28.00 | 1.50 | PASS |
| pause | 47.2230% | 83.00 | 0.84 | FAIL |
| map | 52.6813% | 184.00 | 1.74 | FAIL |
| sun | 67.5879% | 93.00 | 2.86 | FAIL |
| tint | 47.4775% | 32.21 | 0.45 | FAIL |
| fx6000 | 27.6006% | 137.00 | 0.51 | FAIL |

generated: 2026-11-29T05:16:16Z  mask=all  gate(mae<=2.0, max_delta<=32)  diff_pct diagnostic only

## Per-seam attribution (iter 51, same binary, `--only <scene>`)

Isolating one seam at a time tells you which seam owns a residual. A seam that is not
armed logs `mae 0.00` — the control that proves the measurement is not vacuous
(vault: `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`).

| scene | mask | mae | max_delta | who owns it |
|---|---|---|---|---|
| w0 | s1,s2 | 1.23 | 87 | **S1/S2 world** (the whole w0 residual; every other seam is 0) |
| w0 | s3 / s5 / s7 / s8,s9 | 0.00 | 0 | inert on this scene |
| sun | s1,s2 | 0.46 | 93 | world |
| sun | **s6** | **2.41** | 48.95 | **S6 sky — the largest single-seam residual in the set** |
| sun | s11 | 0.00 | 0 | inert (no map) |
| map | s1,s2 | 0.92 | 102 | world |
| map | **s11** | 0.82 | **184** | **S11 automap — one wild pixel class** |
| map | s6 / s8 / s9 | 0.00 | 0 | inert (camera looks down; no sky) |

Localization of the `>40`-delta pixel clusters (`scipy.ndimage.label` on the max-channel diff):

| scene | residual shape | reading |
|---|---|---|
| w0 / tint | **132 px**, x[143,167] y[212,246], ref grey `[83,88,92]` vs native green `[44,62,40]` | one small world object drawn with a different colour, not a transform bug (position identical) |
| sun | 3228 px in blobs inside the sky band only (y<300, 0 below the horizon) | S6 sky shading/overdraw, not geometry |
| map | 5769 px in region/line blobs + one `[200,200,0]` yellow pixel present in ref, absent in native | S11 line coverage (a line pixel is dropped) |
| w6000 / fx6000 | ~400 px, ref `[1,108,153]` cyan vs native dark | translucent cyan FX/swoosh pixel-class differences |

## iter 52 — S6 sky leg (single-scene runs, not part of the sweep above)

`--only sun`, mask `s1,s2,s3,s5,s6,s7`, same binary: `mae 2.86 / max_delta 93`.
`TUROK_QA_PITCH=1.0` without the sun, same mask: `mae 4.00`; mask `s1,s2,s3,s5` (no S6): `mae 0.47`.
Probes on the same scene: `TUROK_NATIVE_MAGFILTER=1` (point sampling) `mae 5.72`; `+MINFILTER_OFF` `6.05`.
Texture parity: `TUROK_GBI_TEXCEN` vs `TUROK_TEX_CENSUS` identical checksums at identical dims.
Detail: `findings/s6-sky-residual-is-not-texture-filter-uv-or-shade.md`.
