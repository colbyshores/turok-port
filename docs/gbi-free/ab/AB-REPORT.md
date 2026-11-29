# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=all` (native path).
> Same binary, same scene, same frame. Threshold: diff_pct <= 50%, max_delta <= 32.
> Regenerate with `tools/golden_ab.sh --mask all`.

| scene | mae | bad_pct (>10/255) | max_delta | diff_pct | verdict |
|---|---|---|---|---|---|
| w0 | 1.23 | 0.1898% | 87.00 | 57.7946% | PASS |
| w0-nohud | 1.27 | 0.1898% | 87.00 | 59.1341% | PASS |
| w2000 | 0.97 | 0.0052% | 59.00 | 64.6432% | PASS |
| w6000 | 0.67 | 0.4232% | 138.00 | 30.3861% | PASS |
| w8000 | 1.15 | 0.0010% | 28.00 | 79.0492% | PASS |
| pause | 0.84 | 0.0081% | 83.00 | 47.2230% | PASS |
| map | 1.74 | 2.4043% | 184.00 | 52.6813% | FAIL |
| sun | 0.52 | 0.0430% | 93.00 | 50.5596% | PASS |
| tint | 0.45 | 0.0036% | 32.21 | 47.4775% | PASS |
| fx6000 | 0.51 | 0.2826% | 137.00 | 27.6006% | PASS |

generated: 2026-11-29T06:12:30Z  mask=all  gate(mae<=2.0, visible-coverage<=0.5% at >10/255)  max_delta + diff_pct diagnostic only
