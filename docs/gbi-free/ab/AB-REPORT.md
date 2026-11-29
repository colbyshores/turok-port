# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=s8` (native path).
> Same binary, same scene, same frame. Threshold: diff_pct <= 50%, max_delta <= 32.
> Regenerate with `tools/golden_ab.sh --mask s8`.

| scene | diff_pct | max_delta | mae | verdict |
|---|---|---|---|---|
| w0 | 0.0000% | 0.00 | 0.00 | PASS |
| w2000 | 0.0000% | 0.00 | 0.00 | PASS |

generated: 2026-11-29T03:56:07Z  mask=s8  gate(mae<=2.0, max_delta<=32)  diff_pct diagnostic only
