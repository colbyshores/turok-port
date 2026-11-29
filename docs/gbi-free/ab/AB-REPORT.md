# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=all` (native path).
> Same binary, same scene, same frame. Gates: mae <= 2.0, visible coverage (bad_pct at >10/255) <= 0.5%.
> Regenerate with `tools/golden_ab.sh --mask all`.

| scene | mae | bad_pct (>10/255) | max_delta | diff_pct | verdict |
|---|---|---|---|---|---|
| w0 | 1.21 | 0.1895% | 87.00 | 54.5303% | PASS |
| w0-nohud | 1.24 | 0.1895% | 87.00 | 55.2985% | PASS |
| w2000 | 0.96 | 0.0055% | 59.00 | 62.9967% | PASS |
| w6000 | 0.54 | 0.2887% | 138.00 | 20.4232% | PASS |
| w8000 | 1.14 | 0.0010% | 28.00 | 78.8662% | PASS |
| pause | 0.84 | 0.0075% | 56.00 | 47.0547% | PASS |
| map | 0.77 | 0.6781% | 102.00 | 47.4196% | FAIL |
| sun | 0.50 | 0.0358% | 78.00 | 48.1670% | PASS |
| tint | 0.45 | 0.0033% | 32.21 | 46.1631% | PASS |
| fx6000 | 0.40 | 0.1891% | 137.00 | 17.1504% | PASS |
| particles | 1.37 | 0.2923% | 120.00 | 61.6152% | PASS |

generated: 2026-11-29T12:15:38Z  mask=all  gate(mae<=2.0, visible-coverage<=0.5% at >10/255)  max_delta + diff_pct diagnostic only
