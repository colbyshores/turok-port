# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=all` (native path).
> Same binary, same scene, same frame. Threshold: diff_pct <= 0.5%, max_delta <= 16.
> Regenerate with `tools/golden_ab.sh --mask all`.

| scene | diff_pct | max_delta | mae | verdict |
|---|---|---|---|---|
| w0 | 99.9844% | 167.69 | 32.96 | FAIL |
| w2000 | 99.0492% | 194.00 | 13.35 | FAIL |

generated: 2026-11-28T23:15:33Z  mask=all  threshold(diff_pct<=0.5%, max_delta<=16)
