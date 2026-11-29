# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=all` (native path).
> Same binary, same scene, same frame. Threshold: diff_pct <= 50%, max_delta <= 32.
> Regenerate with `tools/golden_ab.sh --mask all`.

| scene | mae | bad_pct (>10/255) | max_delta | diff_pct | verdict |
|---|---|---|---|---|---|
| w0 | 1.21 | 0.1895% | 87.00 | 53.9622% | PASS |
| w0-nohud | 1.24 | 0.1895% | 87.00 | 55.3001% | PASS |
| w2000 | 0.96 | 0.0055% | 59.00 | 62.4294% | PASS |
| w6000 | 0.62 | 0.4255% | 138.00 | 18.9570% | PASS |
| w8000 | 1.14 | 0.0010% | 28.00 | 78.2926% | PASS |
| pause | 0.82 | 0.0078% | 56.00 | 43.7806% | PASS |
| map | 0.90 | 0.9753% | 102.00 | 46.5736% | FAIL |
| sun | 0.49 | 0.0361% | 78.00 | 46.5397% | PASS |
| tint | 0.45 | 0.0033% | 32.21 | 45.1839% | PASS |
| fx6000 | 0.46 | 0.2845% | 137.00 | 15.5589% | PASS |

generated: 2026-11-29T08:50:10Z  mask=all  gate(mae<=2.0, visible-coverage<=0.5% at >10/255)  max_delta + diff_pct diagnostic only
