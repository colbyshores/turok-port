# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=s1,s2` (native path).
> Same binary, same scene, same frame. Threshold: diff_pct <= 0.5%, max_delta <= 16.
> Regenerate with `tools/golden_ab.sh --mask s1,s2`.

| scene | diff_pct | max_delta | mae | verdict |
|---|---|---|---|---|
| w0 | 86.8366% | 103.00 | 5.20 | FAIL |
| w2000 | 94.3470% | 55.00 | 4.83 | FAIL |

generated: 2026-11-29T01:21:20Z  mask=s1,s2  threshold(diff_pct<=0.5%, max_delta<=16)
