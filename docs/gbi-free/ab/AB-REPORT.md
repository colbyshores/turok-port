# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=s1,s2,s3,s5,s6,s7` (native path).
> Same binary, same scene, same frame. Threshold: diff_pct <= 50%, max_delta <= 32.
> Regenerate with `tools/golden_ab.sh --mask s1,s2,s3,s5,s6,s7`.

| scene | diff_pct | max_delta | mae | verdict |
|---|---|---|---|---|
| w0 | 57.7946% | 87.00 | 1.23 | FAIL |
| w8000 | 83.7744% | 28.00 | 1.50 | PASS |

generated: 2026-11-29T05:09:07Z  mask=s1,s2,s3,s5,s6,s7  gate(mae<=2.0, max_delta<=32)  diff_pct diagnostic only
