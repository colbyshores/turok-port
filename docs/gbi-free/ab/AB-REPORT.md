# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=all` (native path).
> Same binary, same scene, same frame. Threshold: diff_pct <= 0.5%, max_delta <= 16.
> Regenerate with `tools/golden_ab.sh --mask all`.

| scene | diff_pct | max_delta | mae | verdict |
|---|---|---|---|---|
| w0 | 87.0612% | 103.00 | 5.47 | FAIL |
| w0-nohud | 92.9355% | 103.00 | 7.50 | FAIL |
| w2000 | 94.3529% | 55.00 | 4.80 | FAIL |
| w6000 | 94.2708% | 203.00 | 32.30 | FAIL |
| w8000 | 94.0231% | 45.00 | 3.35 | FAIL |
| pause | 81.1012% | 133.00 | 8.59 | FAIL |
| map | 95.9730% | 117.00 | 22.96 | FAIL |
| sun | 97.5856% | 138.00 | 36.52 | FAIL |
| tint | 81.5107% | 38.20 | 2.03 | FAIL |

generated: 2026-11-29T01:44:19Z  mask=all  threshold(diff_pct<=0.5%, max_delta<=16)
