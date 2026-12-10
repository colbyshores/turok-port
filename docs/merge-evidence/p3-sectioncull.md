# Merge evidence: perf/p3-sectioncull (exact per-section frustum cull)

Commit 609d9c7 restores what the N64 did with `gSPCullDisplayList`: a section whose 8-corner model-space
box lies entirely outside one clip plane (x, y, or behind the eye; no far plane because the PC backend
renders with depth clamp) is not drawn. The test runs in `turok_native_stage_impl`
(`port/src/tgfx_common.c`) through the draw's own MP. Render-only: the instance cull that sets the AI
visible flag is untouched. Dev cfg `sectcull 0|1|2` (never saved; 1 = default, 2 = only the N64's
>24-vertex sections).

3ccf21d (merge-gate fixes): a culled record is captured in full (state, lights, MP) and its replay
applies that state like any draw, skipping only the backend draw, so stage-time readers of the backend
state (`tgfx_hud_ndc`'s aspect after the DEPTH_CLEAR record) see the same values as before; the stage
hash covers every field of culled records again; the x/y planes keep a margin of 2^-13 of the terms'
magnitude for PICA's f24 MVP.

## Host proof (tip 3ccf21d, base master 49e6848)

- `tools/golden_capture.sh` (pinned capture.cfg): 16/16 byte-identical.
- Census captures (every 16th present over 35-1058, fake input 7, drawdist 1, warps
  0/8491/3996/4002/8997, 64 frames each): byte-identical with sectcull 1, 2 and 0. Mandarine
  `capture_frame 400` at 4002 fake input 7: byte-identical to a base 3DS build.
- `TUROK_STATETRACE` at 4002 fake input 7, 300 frames: identical to base for all 51441 records, culled
  ones included. `TUROK_STAGEHASH`: sectcull 0 equals base on every frame; sectcull 1 differs only by
  the kind byte of culled records.
- State hash (`dettick_ab.sh`) identical at DIV 1 and 2, warps 0/2000/6000, and with fake input 7 at
  4002 / 8491 (DIV 1 and 2); retain/section-cache check modes 0 mismatches, hit counters equal.
- Draws culled per frame (presents 35-1058; the margin changed none of these at 0.1 precision):

| warp | staged | culled (sectcull 1) | culled (sectcull 2, >24 v) |
|---|---|---|---|
| 0 | 41.6 | 10.7 | 6.6 |
| 8491 | 141.5 | 63.7 | 10.5 |
| 3996 | 112.2 | 42.5 | 6.4 |
| 4002 | 181.9 | 83.2 | 14.1 |
| 8997 | 170.2 | 102.4 | 35.5 |

- Gates: gbi_census CLEAN, check_no_fast3d PASS, check_hwi_sites 98/98, check_unaligned_stores PASS,
  test_*.sh PASS, Makefile.3ds OK, ralph_emu_check BOOT_OK, host 3000 frames x3 and ubsan 3000 frames
  x2 clean.

## Old 3DS appliance (coordinator, 2026-12-09)

Harness build of 072221f (code 3ccf21d: culled records capture and apply their state, f24 margin) vs the
same harness on master 1d519ab (bench7 baseline), stereo on, audio voices on, fake input 7, 60 s.
Timedemo (fps 0, tick 0, realstep 0), paired by present number:

| warp | pairs | draws | cpu | game | stage | end | gpu | frames <= 18.5 ms |
|---|---|---|---|---|---|---|---|---|
| 0 | 1022 | 40 -> 34 | -0.12 | +0.26 | +0.12 | -0.28 | -0.16 | 1020 -> 1020 |
| 8491 | 913 | 137 -> 91 | -1.59 | +0.93 | +0.29 | -1.64 | -0.48 | 315 -> 408 |
| 3996 | 956 | 123 -> 94 | -0.89 | +0.80 | +0.37 | -1.07 | -0.27 | 225 -> 305 |
| 4002 | 974 | 205 -> 135 | -2.43 | +1.46 | +0.81 | -2.56 | -0.79 | 102 -> 108 |
| 8997 | 963 | 108 -> 88 | -0.34 | +1.38 | +0.61 | -0.80 | -0.39 | 288 -> 322 |

All runs SOAK_OK (timedemo and play settings). Compared with 609d9c7 (before the gate fixes: cpu -0.3 /
-2.2 / -1.6 / -3.7 / -1.5), the state capture and setter replay of culled records costs 0.3-1.5 ms of
`game`/`stage`; the submit saving (`end`) is unchanged. Net cpu is still lower at every point.
Play-settings runs are unpaired (input reaches different content) and are not used for the deltas.

## Open

- Stereo: the eye shear moves x after the MP, so the x planes are off with stereo on (25-40 % of the
  culls lost); an exact stereo test needs the shear values (follow-up).
- The cost of capturing culled records' state (+0.3-1.5 ms game/stage) can be recovered exactly by the
  gate's alternative: the stage-time consumer (`tgfx_hud_ndc`) reads the frame's aspect directly, so culled
  records need not replay their setters (follow-up; must keep the full state trace identical).

## After the merge (master 78145f5)

The gate returned UNCERTAIN with no defect found. Answers:

- **Image identity, reproduced by the coordinator** (host, GFX=egl, pinned capture.cfg): pre-cull 49e6848
  vs master 78145f5 vs fix/sectcull-followups: `tools/golden_capture.sh` 16/16 scenes AE 0 for both; and
  frames 200 / 600 / 1000 at warps 0, 8491, 3996, 4002, 8997 (fake input 7, fps 0, tick 0, empty cfg,
  400x240): 15/15 AE 0 for both.
- **Zeroed aspect pair** (latent): the identity test now reads `arat == 0` as 1, as both backends do.
- **R3**: the corner loop carries an `@vfp-exempt R3` pin citing the appliance A/B; `SCULL_ABS` is
  `__builtin_fabsf` (vabs.f32, no compare).
- **Old 3DS edge pixels (f24 margin)**: appliance standing captures (no input, timedemo pacing, frame 600,
  left eye) of fix/sectcull-followups with `sectcull 0` (scratch force) vs `sectcull 1`: warps 8997, 4002,
  8491 and 2000 all byte-identical. The appliance runs with the 3D slider up, where the x planes are off;
  the y and near planes are exercised.
