# 3DS A/B — the device leg of the GBI-free parity gate

One row per `tools/ralph_3ds_ab.sh` run. **Arm A is `native 0` (the GBI/Fast3D reference);
arm B is the native path.** `mae` is the verdict number (tools/ppm_ab.py), `bad_pct` is its
companion; `diff_pct`/max_delta are diagnostics. Every row carries both PPM md5s because a
capture's FILENAME has never reliably identified its arm (iter 158 §1).

| when | arm B | frame | mae | bad_pct | md5 A | md5 B |
|---|---|---|---|---|---|---|
| 2026-11-30T02:43Z | `native s1,s2,s3,s4,s5,s7` | 300 | 6.0475 | 27.3927 % | d1faf4ce | fea50491 |
| 2026-11-30T02:55Z | `native s1,s2,s3,s4,s5,s7` | 300 | 6.0475 | 27.3927 % | d1faf4ce | fea50491 |
| 2026-11-30T03:23Z | `native s1,s2,s3,s4,s5,s7` | 300 | 6.0475 | 27.3875 % | d1faf4ce | 9a9100fa |
