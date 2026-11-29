# Fresh-build A/B, three Phase-4 scenes (iteration 106)

> Produced by `tools/golden_ab.sh --no-build --bin /tmp/turok_clean106/turok --mask all --only pause,title,map`
> on a FROM-SCRATCH build of the tree at commit 9f8e962 (rm -rf of the out dir, so no stale objects).
> This is NOT a replacement for AB-REPORT.md — it is the same instrument on a current build, kept
> because the two disagree and the disagreement is the finding
> (findings/p4-acceptance-not-met-s10-2d-residual-and-a-dead-font-lever.md).


| scene | mae | bad_pct (>10/255) | max_delta | diff_pct | verdict |
|---|---|---|---|---|---|
| title | 0.27 | 0.0000% | 15.00 | 34.2350% | PASS |
| pause | 1.06 | 0.3633% | 189.00 | 48.5277% | PASS |
| map | 1.32 | 0.5596% | 179.00 | 57.3988% | FAIL |

generated: 2026-11-29T14:39:31Z  mask=all  gate(mae<=2.0, visible-coverage<=0.5% at >10/255)  max_delta + diff_pct diagnostic only
