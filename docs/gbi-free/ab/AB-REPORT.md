# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=s1` (native path).
> Same binary, same scene, same frame. Threshold: diff_pct <= 50%, max_delta <= 32.
> Regenerate with `tools/golden_ab.sh --mask s1`.

| scene | diff_pct | max_delta | mae | verdict |
|---|---|---|---|---|
| w0 | 0.0000% | 0.00 | 0.00 | PASS |

generated: 2026-11-29T05:53:16Z  mask=s1  gate(mae<=2.0, max_delta<=32)  diff_pct diagnostic only
