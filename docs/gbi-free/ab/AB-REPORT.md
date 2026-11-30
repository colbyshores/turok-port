# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=all` (native path).
> Same binary, same scene, same frame. Gates: mae <= 2.0, visible coverage (bad_pct at >10/255) <= 0.5%.
> Regenerate with `tools/golden_ab.sh --mask all`.

| scene | mae | bad_pct (>10/255) | max_delta | diff_pct | verdict |
|---|---|---|---|---|---|
| title | 0.27 | 0.0000% | 15.00 | 34.0765% | PASS |
| w0 | 0.91 | 0.0000% | 18.00 | 48.4326% | PASS |
| w0-nohud | 0.93 | 0.0000% | 18.00 | 49.2008% | PASS |
| w2000 | 0.95 | 0.0000% | 12.93 | 62.2048% | PASS |
| w6000 | 0.05 | 0.0000% | 20.10 | 10.9860% | PASS |
| w8000 | 1.14 | 0.0000% | 18.00 | 78.7321% | PASS |
| pause | 0.72 | 0.0000% | 18.00 | 41.5150% | PASS |
| map | 1.07 | 0.0000% | 17.68 | 57.0358% | PASS |
| sun | 0.32 | 0.0000% | 15.00 | 42.5560% | PASS |
| tint | 0.33 | 0.0000% | 11.98 | 40.2959% | PASS |
| fx6000 | 0.04 | 0.0000% | 1.00 | 9.5622% | PASS |
| particles | 1.13 | 0.0000% | 18.29 | 59.2887% | PASS |
| fxtotrans | 0.92 | 0.0000% | 18.00 | 51.7653% | PASS |
| fxtocolor | 0.91 | 0.0007% | 29.32 | 48.8180% | PASS |
| fxglare | 0.32 | 0.0000% | 23.44 | 46.0605% | PASS |
| pflame | 0.05 | 0.0010% | 41.88 | 11.4505% | PASS |

> NOT re-captured this run (rows retained from the previous report, so their mask/gate may differ): title, w0-nohud, w2000, w6000, w8000, pause, map, sun, tint, fx6000, particles, fxtotrans, fxtocolor, fxglare, pflame

generated: 2026-11-30T19:52:28Z  mask=all  gate(mae<=2.0, visible-coverage<=0.5% at >10/255)  max_delta + diff_pct diagnostic only
