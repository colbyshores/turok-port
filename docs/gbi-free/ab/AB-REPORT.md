# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=all` (native path).
> Same binary, same scene, same frame. Threshold: diff_pct <= 50%, max_delta <= 32.
> Regenerate with `tools/golden_ab.sh --mask all`.

| scene | mae | bad_pct (>10/255) | max_delta | diff_pct | verdict |
|---|---|---|---|---|---|
| map | 0.92 | 0.9775% | 102.00 | 50.6917% | FAIL |

generated: 2026-11-29T07:29:43Z  mask=all  gate(mae<=2.0, visible-coverage<=0.5% at >10/255)  max_delta + diff_pct diagnostic only
