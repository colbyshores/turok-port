# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=all` (native path).
> Same binary, same scene, same frame. Gates: mae <= 2.0, visible coverage (bad_pct at >10/255) <= 0.5%.
> Regenerate with `tools/golden_ab.sh --mask all`.

| scene | mae | bad_pct (>10/255) | max_delta | diff_pct | verdict |
|---|---|---|---|---|---|
| w0 | 0.91 | 0.0000% | 18.00 | 48.4326% | PASS |
| pause | 0.73 | 0.0000% | 18.00 | 41.5465% | PASS |

generated: 2026-11-29T13:07:13Z  mask=all  gate(mae<=2.0, visible-coverage<=0.5% at >10/255)  max_delta + diff_pct diagnostic only
