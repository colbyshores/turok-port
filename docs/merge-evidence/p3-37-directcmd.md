# Merge evidence: perf/p3-37-directcmd (item 37 steps 1-3, native draws write their own command words)

Commits 0967c07 (step 1: native draw packets from a 22-word table), 80c3619 (step 2: native uniforms
written by the draw), e21552d (step 3: the native draw flushes viewport / scissor / effect / texture units /
TEV from citro3d's own context record, in `C3Di_UpdateContext`'s order; anything else pending falls back to
`C3D_DrawArrays`, about 2 draws per frame). `lib/citro3d` is untouched; `port/src/c3d_ctx_3ds.c` reads
`C3D_Context` with the library's flags (a second dependency on the vendored version, recorded in
`lib/citro3d/PROVENANCE.md`). Each step's commit message carries its own gate
results.

## Command-list identity (CMDLIST-GATE, Mandarine)

Left-eye command list between the frame splits, base vs each step, frame 120, warps 2000 / 6000 / 7999 /
4008 / 8491, mono and stereo: IDENTICAL (diff and data) for all three steps. Step 3 also at fake input 7
frame 600 (7999 / 4008 / 6000 stereo), title frame 300 and attract frame 900 (mono + stereo). Controls: two
base dumps of one scene identical; `CMDDUMP_PERTURB=3` reads DIFFERENT. Host: base and step 3 binaries have
byte-identical code and data segments (3DS-only change), so PC goldens cannot move.

## Old 3DS appliance (coordinator, 2026-12-09)

Harness build of e21552d vs the same harness on master 1d519ab (bench7 baseline), stereo on, audio voices
on, timedemo (fps 0, tick 0, realstep 0), fake input 7, 60 s, paired frames with identical draws and
vertices:

| warp | pairs | cpu | game | stage | end | eyeL | gpu |
|---|---|---|---|---|---|---|---|
| 0 | 1022 | -0.54 | +0.07 | +0.04 | -0.62 | -0.62 | -0.03 |
| 8491 | 927 | -1.16 | +0.41 | +0.38 | -1.70 | -1.68 | +0.03 |
| 3996 | 960 | -1.04 | +0.29 | +0.31 | -1.45 | -1.44 | -0.01 |
| 4002 | 980 | -1.71 | +0.67 | +0.66 | -2.54 | -2.53 | +0.01 |
| 8997 | 967 | -0.73 | +0.51 | +0.42 | -1.34 | -1.33 | +0.01 |

eyeL falls ~12 us per draw (4002: 2.53 ms / 208 draws; 8491: 1.68 / 137). `game` and `stage` rise
0.1-0.7 ms; the same rise appears in an unrelated build (the section cull) against the same baseline, so it
is at least partly build-layout variation (see the first-person-hand note in perf-phase2.md section 10);
the net cpu saving is 0.5-1.7 ms.

Standing captures (no input, frame 600): warp 7999 byte-identical to master; warp 4008 byte-identical to
the e8f41f1 first-person-hand variant (the known build-layout hand variation; the rest of the frame is
identical to master).

## Open / owner checks

- HOME-menu suspend and resume (mono and stereo): relies on citro3d's record being current; not exercised
  in the emulator or the harness. Owner check on hardware.
- Torch / billboard / particle scenes (PICA alpha quirk): command lists are byte-identical, so no change is
  expected; owner look.
- Right-eye pixel check: the right eye resubmits the left list (unchanged mechanism).
