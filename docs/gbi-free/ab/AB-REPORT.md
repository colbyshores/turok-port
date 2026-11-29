# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=s6` (native path).
> Same binary, same scene, same frame. Threshold: diff_pct <= 0.5%, max_delta <= 16.
> Regenerate with `tools/golden_ab.sh --mask s6`.

| scene | diff_pct | max_delta | mae | verdict |
|---|---|---|---|---|
| w6000 | 0.0000% | 0.00 | 0.00 | PASS |

generated: 2026-11-29T03:06:34Z  mask=s6  threshold(diff_pct<=0.5%, max_delta<=16)
