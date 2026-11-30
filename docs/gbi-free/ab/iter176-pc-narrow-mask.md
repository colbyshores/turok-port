# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=s1,s2,s3,s4,s5,s7` (native path).
> Same binary, same scene, same frame. Gates: mae <= 2.0, visible coverage (bad_pct at >10/255) <= 0.5%.
> Regenerate with `tools/golden_ab.sh --mask s1,s2,s3,s4,s5,s7`.

| scene | mae | bad_pct (>10/255) | max_delta | diff_pct | verdict |
|---|---|---|---|---|---|
| w0 | 0.90 | 0.0000% | 18.00 | 47.8630% | PASS |
| w2000 | 0.95 | 0.0000% | 12.93 | 61.1650% | PASS |

generated: 2026-11-30T07:29:05Z  mask=s1,s2,s3,s4,s5,s7  gate(mae<=2.0, visible-coverage<=0.5% at >10/255)  max_delta + diff_pct diagnostic only
