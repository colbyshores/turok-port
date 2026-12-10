# Merge evidence: perf/p3-sectioncull (exact per-section frustum cull)

Commit 609d9c7 restores what the N64 did with `gSPCullDisplayList`: a section whose 8-corner model-space
box lies entirely outside one clip plane (x, y, or behind the eye; no far plane because the PC backend
renders with depth clamp) is not staged. The test runs in `turok_native_stage_impl`
(`port/src/tgfx_common.c`) through the draw's own MP; culled records are kept (marked) so the retain and
section caches still work, and the light publish still runs. Render-only: the instance cull that sets the
AI visible flag is untouched. Dev cfg `sectcull 0|1|2` (never saved; 1 = default, 2 = only the N64's
>24-vertex sections).

## Host proof (from 609d9c7's message, base master 49e6848)

- `tools/golden_capture.sh` (pinned capture.cfg): 16/16 byte-identical.
- Census captures (every 16th present over 35-1058, fake input 7, warps 0/8491/3996/4002/8997, 64 frames
  each): byte-identical with sectcull 1, 2 and 0. Mandarine `capture_frame 400` at 4002: identical.
- State hash (`dettick_ab.sh`) identical at DIV 1 and 2, warps 0/2000/6000, and with fake input 7 at
  4002 / 8491; retain/section-cache check modes 0 mismatches, hit counters equal.
- Gates: gbi_census CLEAN, check_no_fast3d PASS, check_hwi_sites 98/98, check_unaligned_stores PASS,
  test_*.sh PASS, ralph_emu_check BOOT_OK, host 3000 frames x3 and ubsan 3000 frames x2 clean.

## Old 3DS appliance (coordinator, 2026-12-09)

Harness build of 609d9c7 vs the same harness on master 1d519ab (bench7 baseline), stereo on, audio
voices on, fake input 7, 60 s. Timedemo (fps 0, tick 0, realstep 0), paired by present number:

| warp | pairs | draws | cpu | game | stage | end | gpu | frames <= 18.5 ms |
|---|---|---|---|---|---|---|---|---|
| 0 | 1023 | 40 -> 34 | -0.30 | +0.13 | -0.03 | -0.25 | -0.16 | 1021 -> 1021 |
| 8491 | 845 | 137 -> 94 | -2.22 | +0.38 | -0.28 | -1.46 | -0.47 | 286 -> 407 |
| 3996 | 896 | 122 -> 93 | -1.63 | +0.32 | -0.17 | -1.03 | -0.25 | 222 -> 339 |
| 4002 | 940 | 208 -> 138 | -3.73 | +0.54 | -0.33 | -2.47 | -0.77 | 84 -> 91 |
| 8997 | 873 | 110 -> 90 | -1.46 | +0.53 | -0.15 | -0.73 | -0.38 | 241 -> 334 |

The cull test costs 0.3-0.5 ms of `game`; the saving is the submit (`end`) and staging of the culled
draws. Play-settings runs (fps 60 / tick 30) were all SOAK_OK; their means are unpaired (input reaches
different content), e.g. 8491 tot 26.8 -> 24.6 ms, frames <= 18.5 ms 495 -> 625 of 1024.

## Open

- Stereo: the eye shear moves x after the MP, so the x planes are off with stereo on (25-40 % of the
  culls lost); an exact stereo test needs the shear values (follow-up).
- The test cost (+0.3-0.5 ms game) can be reduced.
