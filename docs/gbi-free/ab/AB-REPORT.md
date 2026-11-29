# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=s1,s2` (native path).
> Same binary, same scene, same frame. Threshold: diff_pct <= 50%, max_delta <= 32.
> Regenerate with `tools/golden_ab.sh --mask s1,s2`.

| scene | diff_pct | max_delta | mae | verdict |
|---|---|---|---|---|
| map | 94.1738% | 117.00 | 22.08 | FAIL |

generated: 2026-11-29T04:05:07Z  mask=s1,s2  gate(mae<=2.0, max_delta<=32)  diff_pct diagnostic only
