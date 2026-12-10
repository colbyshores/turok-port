# Merge evidence: fix/intro-pacing (intro cinematics at N64 speed)

Commits 7752f81 (os_shim.c / turok_realstep.h: a step raised to its call-site minimum is held on screen for
its fields, as the N64 scheduler held a frame for `m_nPredictFields`) and d70d56e (tools/test_realstep.c
models the present loop on a virtual clock and checks the hold). No engine-source edits. Owner-approved
todo item (2026-12-09): the min-3/4 intro cinematics ran 1.4-1.5x fast.

## Host (from the commit messages)

| segment | N64 | before | after |
|---|---|---|---|
| bow (min 3) | 12.70 s | 8.4 s | 12.63-12.69 s |
| zoom to logo (min 3) | 3.05 s | 2.0 s | 2.98-3.02 s |
| Acclaim logo -> title | 33.35 s | 27.95-28.26 s | 33.16-33.53 s |
| new-game intro (min 4) | 9.73 s | 4.8 s | 9.66-9.69 s |
| credits | 1.0x | 2.0x | 1.0x |

At fps 30 / tick 0 (realstep on and off), fps 60 / tick 30 (on and off) and fps 0 / tick 30. Gameplay (60 s
at warp 8491, fake input 7): game time 0.99-1.00x wall time before and after at all five shipping configs.
Goldens 16/16 byte-identical (pinned capture.cfg); `dettick_ab.sh` IDENTICAL at warps 0/2000/6000; all gates
pass. Behaviour change: fps 60 / tick 0 and tick 60 used to run gameplay at 2x; they now run at correct
speed with 30 Hz logic (neither is a default).

## Old 3DS appliance (coordinator, 2026-12-09)

Harness builds with a scratch mode-change timer (`[modet]`, svcGetSystemTick), boot with no input, 49e6848
(before) vs fix/intro-pacing (after). Intro mode start -> title mode:

| setting | before | after | N64 |
|---|---|---|---|
| fps 30 / tick 0 (3DS default) | 28.47 s | 33.60 s | 33.35 s |
| fps 60 / tick 30 (play) | 28.51 s | 33.51 s | 33.35 s |

All four runs SOAK_OK. Combined soak (master 9eac7db + section cull + this + cart-cache entries, harness,
voices on): 15-min attract 60 resets, 0 stall, 0 frames >= 500 ms; death runs at 60/30 and 30/0 (23 resets
each) 0 frames >= 4 s; warp 4002 300 s clean.

## Open

- New-game intro timing on the device (host 9.7 s) and the owner's look at cinematic smoothness.
