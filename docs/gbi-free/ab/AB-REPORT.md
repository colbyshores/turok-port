# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=s1,s2` (native path).
> Same binary, same scene, same frame. Threshold: diff_pct <= 0.5%, max_delta <= 16.
> Regenerate with `tools/golden_ab.sh --mask s1,s2`.

| scene | diff_pct | max_delta | mae | verdict |
|---|---|---|---|---|
| w0 | 57.7933% | 87.00 | 1.23 | FAIL |
| w0-nohud | 59.1328% | 87.00 | 1.27 | FAIL |
| w2000 | 80.9411% | 59.00 | 1.29 | FAIL |
| w6000 | 30.3822% | 138.00 | 0.67 | FAIL |
| w8000 | 77.9349% | 28.00 | 1.14 | FAIL |
| pause | 47.2191% | 83.00 | 0.84 | FAIL |
| map | 94.1738% | 117.00 | 22.08 | FAIL |
| sun | 95.5475% | 136.00 | 35.39 | FAIL |
| tint | 47.4749% | 36.70 | 0.45 | FAIL |

generated: 2026-11-29T03:28:00Z  mask=s1,s2  threshold(diff_pct<=0.5%, max_delta<=16)
