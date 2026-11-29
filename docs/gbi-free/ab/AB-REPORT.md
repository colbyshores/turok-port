# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=all` (native path).
> Same binary, same scene, same frame. Gates: mae <= 2.0, visible coverage (bad_pct at >10/255) <= 0.5%.
> Regenerate with `tools/golden_ab.sh --mask all`.

| scene | mae | bad_pct (>10/255) | max_delta | diff_pct | verdict |
|---|---|---|---|---|---|
| w0 | 1.21 | 0.1895% | 87.00 | 54.5316% | PASS |
| w0-nohud | 1.24 | 0.1895% | 87.00 | 55.2998% | PASS |
| w2000 | 0.97 | 0.0055% | 59.00 | 62.7327% | PASS |
| w6000 | 0.66 | 0.5413% | 138.00 | 21.0166% | FAIL |
| w8000 | 1.14 | 0.0010% | 28.00 | 78.3197% | PASS |
| pause | 0.88 | 0.0127% | 56.00 | 47.0596% | PASS |
| map | 0.90 | 0.9756% | 102.00 | 47.5326% | FAIL |
| sun | 2.09 | 2.5277% | 119.00 | 49.2415% | FAIL |
| tint | 0.60 | 0.0202% | 43.00 | 46.1608% | PASS |
| fx6000 | 0.48 | 0.3773% | 137.00 | 17.5820% | PASS |
| particles | 1.49 | 0.5804% | 120.00 | 61.7041% | FAIL |

generated: 2026-11-29T10:57:09Z  mask=all  gate(mae<=2.0, visible-coverage<=0.5% at >10/255)  max_delta + diff_pct diagnostic only
