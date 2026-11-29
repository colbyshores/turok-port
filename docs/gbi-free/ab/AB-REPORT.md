# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=s1,s2` (native path).
> Same binary, same scene, same frame. Threshold: diff_pct <= 50%, max_delta <= 32.
> Regenerate with `tools/golden_ab.sh --mask s1,s2`.

| scene | mae | bad_pct (>10/255) | max_delta | diff_pct | verdict |
|---|---|---|---|---|---|
| particles | 1.48 | 0.5788% | 120.00 | 60.7910% | FAIL |

generated: 2026-11-29T09:30:13Z  mask=s1,s2  gate(mae<=2.0, visible-coverage<=0.5% at >10/255)  max_delta + diff_pct diagnostic only
