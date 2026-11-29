# GBI-free A/B parity report

> Arm A (reference) = `TUROK_NATIVE=0` (Fast3D / the GBI interpreter).
> Arm B (test) = `TUROK_NATIVE=s1,s2` (native path).
> Same binary, same scene, same frame. Threshold: diff_pct <= 0.5%, max_delta <= 16.
> Regenerate with `tools/golden_ab.sh --mask s1,s2`.

| scene | diff_pct | max_delta | mae | verdict |
|---|---|---|---|---|
| w0 | 83.8903% | 87.00 | 4.53 | FAIL |
| w2000 | 94.3236% | 55.00 | 3.69 | FAIL |
| w6000 | 66.7842% | 143.00 | 3.70 | FAIL |

generated: 2026-11-29T02:51:39Z  mask=s1,s2  threshold(diff_pct<=0.5%, max_delta<=16)

> ★ The table above is the **faithful-quantization variant** (`TUROK_NATIVE_QUANT=7`). The SHIPPED
> default is `TUROK_NATIVE_QUANT=0` (quantizer off), which measures w0 `mae 4.46` / w2000 `3.63` /
> w6000 `3.65` — see findings/per-vertex-quantization-parity-refuted.md.
