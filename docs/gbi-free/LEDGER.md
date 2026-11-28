# GBI-Free Ralph — Iteration Ledger

One row per loop iteration, appended automatically by `tools/ralph_gbi_free.sh`. This is the
running audit trail of the autonomous run. Spec state lives in `PROGRESS.md`; full per-turn
transcripts in `loop/iter_NNN.log`; cumulative findings in `GBI_REMOVAL_PLAYBOOK.md`.

| when (UTC) | iter | model | outcome | build | commit | files | step / note |
|---|---|---|---|---|---|---|---|
| 2026-11-28T19:43:09Z | 1 | deepseek-v4.1-flash-th | done | green | d8b9360 | 4 | P0.1 opcode census tool — `tools/section_census.py` (byte-exact RNC/polystream/DL census); sections emit only G_VTX/G_CULLDL/G_TRI1/G_TRI2/G_ENDDL, zero G_MTX; finding published to vault |
| 2026-11-28T20:04:40Z | — | deepseek-v4.1-flash-th | timeout | n/a | — | 0 | (validation run) P0.3 golden captures attempted, exceeded 600s smoke-test timeout, not committed; default timeout is 1200s |
