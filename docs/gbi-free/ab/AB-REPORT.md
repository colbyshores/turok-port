# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=s1,s2,s3,s4,s5,s6,s7` (native path).
> Same binary, same scene, same frame. Threshold: diff_pct <= 50%, max_delta <= 32.
> Regenerate with `tools/golden_ab.sh --mask s1,s2,s3,s4,s5,s6,s7`.

| scene | mae | bad_pct (>10/255) | max_delta | diff_pct | verdict |
|---|---|---|---|---|---|
| map | 0.92 | 0.9775% | 102.00 | 50.6917% | FAIL |

generated: 2026-11-29T06:36:05Z  mask=s1,s2,s3,s4,s5,s6,s7  gate(mae<=2.0, visible-coverage<=0.5% at >10/255)  max_delta + diff_pct diagnostic only
