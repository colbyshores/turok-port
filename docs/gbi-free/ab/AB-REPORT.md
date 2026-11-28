# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=all` (native path).
> Same binary, same scene, same frame. Threshold: diff_pct <= 0.5%, max_delta <= 16.
> Regenerate with `tools/golden_ab.sh --mask all`.

| scene | diff_pct | max_delta | mae | verdict |
|---|---|---|---|---|
| w0 | 0.0000% | 10870 | 0 | FAIL |
| w2000 | 0.0000% | 10870 | 0 | FAIL |

generated: 2026-11-28T23:09:57Z  mask=all  threshold(diff_pct<=0.5%, max_delta<=16)
