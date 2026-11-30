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
| 2026-11-30T04:37Z | `native s1,s2,s3,s4,s5,s7` | 300 | 6.0475 | 27.3875 % | d1faf4ce | 9a9100fa |

Two manual boots (iter 161, `ralph_emu_check.sh --no-build --capture-out`, guest cfg
`warp 2000 / debug 1 / capture_frame 300`): arm B `native s1,s2,s3,s4,s5,s7` and arm A `native 0`.
Both arms reproduced their md5s **after a full `make -f Makefile.3ds` rebuild**, so the row is also a
rebuild-determinism check. The new per-frame line `natfogref` (the Fast3D arm's own fog-channel
population) is `f=300 pervertex=0 perdraw=0 hw=2 fogged=2 of 8 fast3d cmds` in arm B: the world is
the 32 native draws and the Fast3D arm is left with 8 cmds, so arm B has **no in-frame reference for
the world draws at all** (see findings/3ds6-the-world-is-the-mask-and-the-fog-gate-agrees.md).
