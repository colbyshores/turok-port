# p4-54 NO-DOUBLES, slice 1

Base: master 2306a47. Branch: perf/p4-54-nodoubles.

## 3DS ELF
| | before | after |
|-|-|-|
| `.f64` instructions | 3618 | 895 |
| f32<->f64 `vcvt` | 1714 | 321 |
| `bl <sin/cos/atan2/sqrt/floor/fmod/pow>` | 0 | 0 |
| `bl <acos>` | 17 | 17 |

The 17 "double libm" calls in the baseline are calls to the game's own `float acos(float)` (4K table,
graphu64.c), not newlib; nothing to convert.

## Converted
defs.h macros; macro literals in ai, aiweap, aistruc, camera, particle, scaling, tmove, graphu64,
romstruc, pickup headers; literals in graphu64 (plus NormalizeRotation range check), scene, camera,
particle, ai, aistand, aiweap, tmove, romstruc, cinecam, frontend, introcam, mantis, trex, campaign,
humvee, longhunt, boss, fx, collinfo (.c). Literal suffixes only; no explicit double variables or
struct layouts changed.

## Gates
PC build and `Makefile.3ds BUILD=build_3ds_nodbl` build; gbi_census CLEAN; check_no_fast3d PASS.

## Golden A/B (master vs branch, PNG converted to PPM, tools/ppm_ab.py)
```
fx6000     mae 0.0027  bad 0.0013%  max 131
fxglare    mae 0.0049  bad 0.0026%  max 129
fxtocolor  mae 0.0038  bad 0.0020%  max 160
fxtotrans  mae 0.0096  bad 0.0104%  max 61
map        mae 0.0134  bad 0.0485%  max 58
particles  mae 0.0060  bad 0.0016%  max 50
pause      mae 0.0050  bad 0.0023%  max 110
pflame     mae 0.0017  bad 0.0013%  max 109
sun        mae 0.0045  bad 0.0029%  max 116
tint       mae 0.0036  bad 0.0020%  max 82
title      mae 0.0001  bad 0.0000%  max 1
w0-nohud   mae 0.0066  bad 0.0023%  max 66
w0         mae 0.0066  bad 0.0023%  max 66
w2000      mae 0.2915  bad 0.3226%  max 110
w6000      mae 0.0017  bad 0.0013%  max 114
w8000      mae 0.0048  bad 0.0029%  max 68
```
All inside the gate (mae <= 2.0, bad <= 0.5 %). w2000 is the largest (0.29 / 0.32 %); w2000 diff image (x8): the held knife/hand is offset by about a pixel or less
(bob/pose rounding), otherwise isolated edge pixels. No missing draw or moved object. Other scenes judged by numbers.

## Gameplay sanity (3000 presents, TUROK_TICK_DIV=1, temporary [pos] print in both arms, not committed)
```
07 ref ticks 2967 y[357,358] end [-1621, 357, -3867] hp 100 -> 100 minhp 100 inst 8 nan False
07 inst ticks 2967 y[357,358] end [-1620, 357, -3867] hp 100 -> 100 minhp 100 inst 8 nan False
07 first >5u divergence at tick None
20007 ref ticks 2969 y[0,0] end [443, 0, -13911] hp 100 -> 100 minhp 100 inst 5 nan False
20007 inst ticks 2970 y[0,0] end [443, 0, -13911] hp 100 -> 100 minhp 100 inst 5 nan False
20007 first >5u divergence at tick None
40027 ref ticks 2968 y[-461,-313] end [-4936, -359, 5767] hp 100 -> 26 minhp 26 inst 52 nan False
40027 inst ticks 2968 y[-461,-313] end [-4936, -359, 5767] hp 100 -> 38 minhp 38 inst 52 nan False
40027 first >5u divergence at tick 728
84917 ref ticks 2969 y[4147,4305] end [948, 4240, 5094] hp 100 -> 87 minhp 87 inst 11 nan False
84917 inst ticks 2966 y[4147,4308] end [2271, 4165, 4937] hp 100 -> 51 minhp 51 inst 11 nan False
84917 first >5u divergence at tick 582
89977 ref ticks 2969 y[922,922] end [283, 922, -1087] hp 100 -> 39 minhp 39 inst 19 nan False
89977 inst ticks 2967 y[922,922] end [283, 922, -1087] hp 100 -> 39 minhp 39 inst 19 nan False
89977 first >5u divergence at tick None
79997 ref ticks 2956 y[-4994,1010] end [-1429, 973, 3474] hp 100 -> 100 minhp 100 inst 45 nan False
79997 inst ticks 2956 y[-4994,1010] end [-1429, 973, 3474] hp 100 -> 100 minhp 100 inst 45 nan False
79997 first >5u divergence at tick None
demo11 ref ticks 2959 y[-47,195] end [-6656, 102, 3262] hp 100 -> 80 minhp 80 inst 22 nan False
demo11 inst ticks 2959 y[-47,195] end [-6656, 102, 3262] hp 100 -> 80 minhp 80 inst 22 nan False
demo11 first >5u divergence at tick None
```
All 14 runs exit 0, no NaN. Y ranges match between arms (the 7999 low of -4994 is in master too).
Damage is taken at 4002, 8491, 8997 and in the demo run, so enemies engage. 4002 and 8491 diverge
from master (ticks 728 and 582; different damage taken, 8491 ends elsewhere): expected rounding drift
in AI interaction. fake input 11 (attract then new game): positions and health track master: no desync
seen. FPS>TICK (render-only frames) was not exercised.

## Remaining for slice 2
audiocfx, loadsave, tengine, pause, onscrn, options, unicol, map, scene/camera leftovers (explicit
promotions), simppool, cheats, aidoor, crdcam, pickup, train, hedtrack, control, regicol (.c); port
TUs tgfx_c3d, tgfx_common, config, audio; local `#define`s in other .c files. Remaining `.f64` is
largely newlib (_dtoa_r, _strtod_l, sinf/cosf internals), libaudio _getRate and tgfx_native_init.

## Old 3DS appliance (2026-12-10, draw distance 2, timedemo, base = master 2306a47)

Soak: 10 min attract and a death run, both SOAK_OK. Standing player (fake input 0), two repeats at 8491:
game 37.7 / 37.6 ms (base) vs 38.1 / 38.0 ms (new); total 72.3 / 70.6 vs 68.9 / 69.0; draws 348 vs 350.
4002 standing: game 35.3 vs 35.6, total 54.3 vs 54.4. One first 8491 run read 41.3 ms game (not
reproduced). No speed gain: this is a policy cleanup, not an optimisation. (Moving-player A/Bs are not
comparable because the simulation drifts.)

## Look-check, warp 8491 standing

Enemy timing drifts, so same-numbered frames differ. Host frames 590-620 on this branch show a pale
vertical beam with a robot inside it (read as an enemy teleport-in); master did not show a column in the
sampled frames, but frame 1360 shows the same cream effect filling the screen. Judged to be the same
game effect at a different time. This is a still-frame judgement, not a proof; bisect these per-file
commits if enemy beams look wrong in play.
