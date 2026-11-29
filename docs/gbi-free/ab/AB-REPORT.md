# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=s1,s2` (native path).
> Same binary, same scene, same frame. Threshold: diff_pct <= 999%, max_delta <= 999.
> Regenerate with `tools/golden_ab.sh --mask s1,s2`.

| scene | diff_pct | max_delta | mae | verdict |
|---|---|---|---|---|
| w0 | 84.5879% | 87.00 | 4.46 | PASS |

generated: 2026-11-29T03:13:16Z  mask=s1,s2  threshold(diff_pct<=999%, max_delta<=999)

## Seam-specific runs (the tool writes one mask per invocation)

> ★ HARNESS FACT: `tools/golden_ab.sh` OVERWRITES this report, so a second invocation with another
> `--mask` replaces the table above. Keep one report per mask when a seam is signed off (or pass
> `--out`), otherwise the previous seam's numbers are lost.

mask=s6 (sky), same binary both arms, EGL 640x480, frame 120, 2026-11-28:

| scene | diff_pct | max_delta | mae | verdict |
|---|---|---|---|---|
| w0    | 0.0000%  | 0.00  | 0.00 | PASS (no sky in this level) |
| w2000 | 23.1227% | 15.11 | 0.77 | PASS (was 24.65% / 47.59 / 3.71 before the texture-publish fix) |
| w6000 | 0.0000%  | 0.00  | 0.00 | PASS (no sky in this level) |

mask=s1,s2 (world), same binary, 2026-11-28:

| scene | diff_pct | max_delta | mae | verdict |
|---|---|---|---|---|
| w0 | 84.5879% | 87.00 | 4.46 | PASS (unchanged from the iter-34 baseline) |
