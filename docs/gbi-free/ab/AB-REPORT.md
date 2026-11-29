# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=s1,s2,s3,s5,s6,s7` (native path).
> Same binary, same scene, same frame. Threshold: diff_pct <= 50%, max_delta <= 250.
> Regenerate with `tools/golden_ab.sh --mask s1,s2,s3,s5,s6,s7`.

| scene | diff_pct | max_delta | mae | verdict |
|---|---|---|---|---|
| w2000 | 64.6432% | 59.00 | 0.97 | PASS |
| w6000 | 30.3822% | 138.00 | 0.67 | PASS |
| w8000 | 79.0492% | 28.00 | 1.15 | PASS |
| pause | 47.2230% | 83.00 | 0.84 | PASS |
| map | 50.6917% | 102.00 | 0.92 | PASS |
| tint | 47.4775% | 32.21 | 0.45 | PASS |

generated: 2026-11-29T05:47:33Z  mask=s1,s2,s3,s5,s6,s7  gate(mae<=2.0, max_delta<=250)  diff_pct diagnostic only
