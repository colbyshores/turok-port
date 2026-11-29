# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=all` (native path).
> Same binary, same scene, same frame. Gates: mae <= 2.0, visible coverage (bad_pct at >10/255) <= 0.5%.
> Regenerate with `tools/golden_ab.sh --mask all`.

| scene | mae | bad_pct (>10/255) | max_delta | diff_pct | verdict |
|---|---|---|---|---|---|
| title | 0.29 | 0.0000% | 15.00 | 30.7702% | PASS |
| w0 | 0.90 | 0.0000% | 18.00 | 48.4336% | PASS |
| w0-nohud | 0.93 | 0.0000% | 18.00 | 49.2018% | PASS |
| w2000 | 0.96 | 0.0000% | 12.00 | 61.9391% | PASS |
| w6000 | 0.05 | 0.0007% | 29.00 | 11.0176% | PASS |
| w8000 | 1.14 | 0.0000% | 18.00 | 78.1872% | PASS |
| pause | 0.88 | 0.0000% | 18.00 | 48.1917% | PASS |
| map | 1.08 | 0.0000% | 24.00 | 57.0286% | PASS |
| sun | 0.35 | 0.0000% | 15.00 | 42.4805% | PASS |
| tint | 0.44 | 0.0000% | 9.00 | 40.2900% | PASS |
| fx6000 | 0.04 | 0.0000% | 1.00 | 9.5817% | PASS |
| particles | 1.13 | 0.0000% | 25.00 | 59.2904% | PASS |
| fxtotrans | 0.92 | 0.0000% | 18.00 | 51.7653% | PASS |
| fxtocolor | 0.91 | 0.0000% | 23.00 | 48.8210% | PASS |
| fxglare | 0.32 | 0.0000% | 17.00 | 46.0534% | PASS |
| pflame | 0.05 | 0.0010% | 60.00 | 11.4814% | PASS |

generated: 2026-11-29T15:44:54Z  mask=all  gate(mae<=2.0, visible-coverage<=0.5% at >10/255)  max_delta + diff_pct diagnostic only
