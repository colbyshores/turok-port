# Merge evidence: perf/phase2 into master (e8f41f1)

Code tip: **9c7d2de**. The commit that adds this file changes nothing else. Every command below ran on
9c7d2de (worktree `/tmp/kilo/wt_p2`) or on the base named next to it, on 2026-12-09, on the host (x86-64
Linux, gcc 13.3.0, devkitARM gcc 15.2.0, Mesa 26.1.6 radeonsi on `/dev/dri/renderD128`). Hardware figures
are appliance runs (Old 3DS) made by the coordinator on earlier phase2 commits; they are copied from the
run log and the merge commit messages and are marked as such. Nothing here was run on the appliance by the
author of this document.

Scope: `git log --first-parent master..perf/phase2` = 27 commits (24 merges, 3 direct commits); `git diff
--stat e8f41f1 9c7d2de`: 227 files, +14101 / -18126 (docs: 76 files, +1108 / -8311; `src/PR/tengine` +
`turoksnd`: 21 files, +1574 / -281).

## 1. Status at 9c7d2de

| area | result | how |
|---|---|---|
| host unit gates | `test_realstep`, `test_evtq`, `test_resid`, `test_voicepack` (with a real pack), `test_matreg`: PASS | host, reproduced (section 2) |
| tree gates | `gbi_census` CLEAN; `check_no_fast3d` PASS; `check_hwi_sites` PASS (98/98); `check_unaligned_stores` PASS (21 sites, 0 untriaged); `pristine_census` WITHIN BUDGET; alignment release stamp PASS (the citro3d package pin was removed in a68bcfe, see 9) | host + fresh 3DS build, reproduced (section 2) |
| builds | 3DS (`make -f Makefile.3ds`), host sdl2, host egl, host ubsan: all build | reproduced (section 2) |
| PC pixels vs master | 13/16 scenes byte-identical; `map`, `pause`, `sun` differ, each traced to one intended commit by revert/bisect | host A/B, reproduced (section 3) |
| PC pixels vs committed goldens | 15/15 within the CLAUDE.md gate on master, 13/15 on the tip; tip fails `map` (mae 28.87) and `pause` (bad 1.667 %): both caused by 7bee51a (the pad is now read once per logic step), not a renderer change | host, reproduced (section 3) |
| default audio vs master | lockstep WAVs: 7/10 byte-identical; the 3 that differ are the poll-counted fake-input scenes and become byte-identical when 7bee51a is reverted | host A/B, reproduced (section 5) |
| simulation vs master | DETTICK state hash (DIV 1, no input) identical to master at warps 0/2000/6000 (599 ticks each) | host A/B, reproduced (section 4) |
| item 15 SIMGATE claim | DIV 1 = 2 = 3 = 4 per-tick hash at warps 0/2000/5000/7000/8000 (300 ticks); warp 6000 differs at tick 1 only; master differs from tick 1 at every warp | host, reproduced (section 4) |
| bounded runs | 3000 frames clean: default cfg, `audio_voices 1`, ubsan (0 runtime errors), fps 60 / tick 30 and unpaced | host, reproduced (section 6) |
| object-level change | `verify_identical e8f41f1`: DIFFERS (expected for a feature range); every differing object maps to a phase2 merge | host + 3DS builds, reproduced (section 7) |
| Old 3DS performance, crash and soak claims | see section 8 | appliance, coordinator runs on earlier commits; not reproduced here |
| owner look-tests | not done (section 9) | owner |

## 2. Gates and builds at 9c7d2de

Builds (all from scratch, local output dirs):

```
make -f Makefile.3ds BUILD=/tmp/kilo/b3ds_ev2 -j8        -> [3ds] built /tmp/kilo/b3ds_ev2/turok.3dsx   (exit 0)
GFX=egl TUROK_OUT=/tmp/kilo/out_ev2 tools/build_port.sh   -> [build] linked -> /tmp/kilo/out_ev2/turok     (exit 0)
TUROK_OUT=/tmp/kilo/out_ev2_sdl2 tools/build_port.sh      -> [build] linked -> /tmp/kilo/out_ev2_sdl2/turok (exit 0)
GFX=egl TUROK_OUT=/tmp/kilo/out_ev2_ubsan tools/build_port.sh ubsan -> [build] linked -> /tmp/kilo/out_ev2_ubsan/turok (exit 0)
arm-none-eabi-size turok.elf: text 883004  data 231480  bss 14744084
arm-none-eabi-nm turok.elf | grep -cw lrintf: 0
```

Gate summary (full outputs in the appendix):

```
tools/test_realstep.sh                         test_realstep: PASS (exit 0)
tools/test_evtq.sh                             test_evtq: PASS (3 players, 200 rounds each, up to 24 posts into a 8-item queue) (exit 0)
tools/test_resid.sh                            test_resid: PASS (exit 0)
tools/test_voicepack.sh /tmp/kilo/vp_q15/voices.pak   test_voicepack: PASS (exit 0)
cc -O1 -I port/src tools/test_matreg.c         draws=800000 mismatches=0 max_registry=1391
tools/gbi_census.sh | tail -1                  CLEAN: no game TU emits a GBI command in the native build
NM=.../arm-none-eabi-nm tools/check_no_fast3d.sh /tmp/kilo/b3ds_ev2/turok.elf
                                               check_no_fast3d: PASS — no rasteriser linked; residue matches the 12-function contract
tools/check_hwi_sites.sh                       check_hwi_sites: PASS - 98 marker lines in 13 files (ceiling 98); TUROK_HW_HARNESS only in port/include/turok_hwinstr.h
DEVKITARM=/opt/devkitpro/devkitARM tools/check_unaligned_stores.sh /tmp/kilo/b3ds_ev2
                                               check_unaligned_stores: PASS (33 ok lines: 21 sites + 12 function bodies)
tools/pristine_census.sh                       TOTAL 615 210503 31928 578 129 6 147 269 / WITHIN BUDGET
make -f Makefile.3ds BUILD=/tmp/kilo/b3ds_ev2 /tmp/kilo/b3ds_ev2/unaligned_stores.ok   (the stamp the CIA / release 3dsx depend on)
                                               [release] citro3d 1.7.1-2 (pinned 1.7.1-2)
                                               [release] ARM11 alignment gate: tools/check_unaligned_stores.sh /tmp/kilo/b3ds_ev2
                                               check_unaligned_stores: PASS
```

`check_unaligned_stores` fingerprints at 9c7d2de equal the ones recorded at 34820b6 in
`perf-o3ds-60fps.md` section 2 (e.g. `CWallRadiusCollision2__Recurse` 6ea065b87a,
`CGameObjectInstance__CalculateOrientationMatrix` 5cf59f6aae).

`test_realstep` output equals the 34820b6 output in `perf-o3ds-60fps.md` except the front-end row, which
77f168a split into "fps 60 tick 0" (unchanged values) and a new "fps 60 tick 30" row (max frame_increment
0.50 / 0.60), because SIMGATE steps front-end screens on logic ticks only.

## 3. PC pixels

### 3.1 Capture environment (important for reading the numbers)

The committed goldens (`docs/gbi-free/golden/`) only reproduce when the run reads the owner's PC
`turok.cfg` (untracked, in the main checkout; it sets e.g. `widescreen 1`, `nearclip 4.0`, `fog 1`,
`drawdist 3.0`). `tools/golden_capture.sh` does not set `TUROK_CFG`, so the config is whatever
`./turok.cfg` is in the directory it runs from. Proof with one fixed binary (`/tmp/t67_gbuild/turok`, the
Dec 6 build the handoff measured):

```
no turok.cfg (fresh worktree):           w0 vs committed golden  mae 11.6034  bad 51.43 %
TUROK_CFG=<copy of the owner's turok.cfg>: w0 vs /tmp/kilo/handoff_golden/w0.png (Dec 6 capture)  mae 0.0000, identical
```

All comparisons against the committed goldens below therefore use `TUROK_CFG=<scratch copy of the owner's
turok.cfg>` (copied read-only; the file is unchanged after the runs). The master-vs-tip A/B was run both
without a cfg and with it; the set of differing scenes is the same.

### 3.2 master e8f41f1 vs tip 9c7d2de

`tools/golden_capture.sh --no-build --bin <egl build>` from each tree (`TUROK_FPS=0 TUROK_TICK_FPS=0`, so
render-only frames and realstep are not exercised), 16 scenes, ImageMagick `compare -metric AE` and
`tools/ppm_ab.py` on PPM conversions. With the owner cfg:

| scene | master vs tip (mae / bad_pct / max) | AE | committed golden vs master | committed golden vs tip | gate on tip |
|---|---|---|---|---|---|
| fx6000 | 0 / 0 / 0 | 0 | 0.0983 / 0.0000 % / 1 | 0.0983 / 0.0000 % / 1 | PASS |
| fxglare | 0 / 0 / 0 | 0 | 0.3200 / 0.0013 % / 17 | same | PASS |
| fxtocolor | 0 / 0 / 0 | 0 | 0.9071 / 0.2581 % / 23 | same | PASS |
| fxtotrans | 0 / 0 / 0 | 0 | 0.9216 / 0.2559 % / 18 | same | PASS |
| **map** | 29.1515 / 88.2435 % / 186 | 301871 | 1.0753 / 0.0283 % / 24 | **28.8738 / 87.8096 % / 186** | **FAIL (explained, 3.3)** |
| particles | 0 / 0 / 0 | 0 | 1.1282 / 0.0322 % / 29 | same | PASS |
| **pause** | 0.4469 / 1.4290 % / 158 | 18541 | 0.7411 / 0.2350 % / 18 | **1.1846 / 1.6670 % / 157** | **FAIL (explained, 3.3)** |
| pflame | 0 / 0 / 0 | 0 | no committed golden | no committed golden | n/a |
| sun | 0.0019 / 0.0000 % / 1 | 1565 | 0.3518 / 0.0260 % / 15 | 0.3509 / 0.0260 % / 15 | PASS |
| tint | 0 / 0 / 0 | 0 | 0.4429 / 0.0000 % / 9 | same | PASS |
| title | 0 / 0 / 0 | 0 | 0.3568 / 0.0107 % / 15 | same | PASS |
| w0-nohud | 0 / 0 / 0 | 0 | 0.9335 / 0.2562 % / 18 | same | PASS |
| w0 | 0 / 0 / 0 | 0 | 0.9049 / 0.2562 % / 18 | same | PASS |
| w2000 | 0 / 0 / 0 | 0 | 0.9993 / 0.0130 % / 12 | same | PASS |
| w6000 | 0 / 0 / 0 | 0 | 0.1193 / 0.0029 % / 29 | same | PASS |
| w8000 | 0 / 0 / 0 | 0 | 1.1406 / 0.2956 % / 18 | same | PASS |

Without a cfg the master-vs-tip result is the same: 13 byte-identical, `map` AE 301870 (mae 38.03),
`pause` AE 18334 (mae 0.4433), `sun` AE 1500 (mae 0.0017, max 1); sha1 lists in the appendix.

Master already passes the committed goldens on all 15 scenes that have one, so the handoff's
`title`/`fx6000` regression (`HANDOFF-NEXT-AGENT.md` section 1) is not present at master or at the tip
when captured with the owner cfg.

### 3.3 The three differing scenes, traced

- **map, pause: 7bee51a** ("simgate: read the controller once per logic step at any fps/tick ratio",
  in item 15 f160170; the run log cites it as 9125b00, an earlier copy that is not in the branch history
  and whose `os_shim.c` diff is byte-identical). Its message predicts this exact effect: the `map` (TUROK_FAKEINPUT=10) and
  `pause` (=9) scenes use poll-counted fake input, which now reaches its scripted phase in half the
  frames. Check: a scratch worktree of 9c7d2de with only that commit's `port/src/os_shim.c` hunk reversed
  (`git show 9125b00 -- port/src/os_shim.c | git apply -R`, the same hunk as 7bee51a), built and captured the same way:

  ```
  map   rev-vs-master AE=0  rev-vs-tip AE=301871
  pause rev-vs-master AE=0  rev-vs-tip AE=18541
  sun   rev-vs-master AE=1565  rev-vs-tip AE=0
  ```

  So map and pause differ from master only through 7bee51a. What the frames show: at master the `map`
  frame has no automap (the scene is vacuous, as CLAUDE.md and the vault note
  `the-golden-map-scene-does-not-contain-the-map` say); at the tip the automap is drawn and Turok stands
  further back, i.e. the scene now stages the feature it was named for. In `pause` only the highlight bar
  behind "RESUME GAME" sits at a different phase of its animation. Neither is a renderer change; the
  committed `map`/`pause` goldens would have to be re-captured to serve as the oracle for those scenes
  (not done here: it changes the oracle and is the owner's call).
- **sun: e687c6b** (perf/burst-fix). Bisected with egl builds of `e687c6b^1` and `e687c6b`:

  ```
  sun e687c6b^1 vs e687c6b AE=1565
  e687c6b^1 vs master AE=0
  e687c6b vs tip AE=0
  ```

  The merge brings 75ecf43 (HUD 16-bit blocks tinted at draw time instead of baked into the texture);
  its merge message records the same effect ("goldens within gate (sun mae 0.0017)"). Max delta is 1.

## 4. Determinism and the state hash

Tool: `tools/dettick_ab.sh` (DETTICK: `TUROK_TICK_DIV=N` fires the logic tick on every Nth present, the
render alpha is k/N, no wall clock is read; `TUROK_STATEHASH=1` prints per tick the player position/yaw,
RNG seed, `game_frame_number` and every instance's position/yaw/health as one CRC).

**What it proves:** with the same input script, the logic state per tick and one render-only frame per
warp. **What it does not prove:** anything about real pacing. Under real pacing the tick gate and
realstep read the wall clock, and the owner's 2026-12-09 decision keeps game time wall-clock under load
(realstep), so real-paced runs are not expected to be bit-identical to master. It also exercises no input
(no `TUROK_FAKEINPUT`), so it is blind to 7bee51a (section 3.3).

### 4.1 master vs tip

The hash format changed inside the range (2d38dcc hashes instance yaw by its float bit pattern instead
of `(short)m_RotY`), so the raw streams of e8f41f1 and 9c7d2de cannot be compared: `dettick_ab` reports
DIFF from tick 0 with equal `rng` and `gf` and different `crc`. The comparable base is e8f41f1 plus that
one 4-line hunk (`git show 2d38dcc | git apply`, nothing else), built as `/tmp/kilo/out_ev2_masterh`:

```
$ DIV=1 tools/dettick_ab.sh /tmp/kilo/out_ev2_masterh/turok /tmp/kilo/out_ev2/turok
dettick: warp 0: hash=SAME(599 lines) frame=SAME
dettick: warp 2000: hash=SAME(599 lines) frame=SAME
dettick: warp 6000: hash=SAME(599 lines) frame=SAME
dettick: IDENTICAL (out=/tmp/kilo/ev2_dettick_h_div1)
$ DIV=2 tools/dettick_ab.sh /tmp/kilo/out_ev2_masterh/turok /tmp/kilo/out_ev2/turok
dettick: warp 0 first divergence: < [statehash] p=3 gf=2 rng=490337ec n=6 crc=879e3b64
dettick: warp 0: hash=DIFF frame=SAME
dettick: warp 2000 first divergence: < [statehash] p=3 gf=2 rng=c0d9e3a4 n=4 crc=6de440b3
dettick: warp 2000: hash=DIFF frame=SAME
dettick: warp 6000 first divergence: < [statehash] p=3 gf=2 rng=8708a2ec n=11 crc=866b3bae
dettick: warp 6000: hash=DIFF frame=DIFF
dettick: DIFFERENT (out=/tmp/kilo/ev2_dettick_h_div2)
$ DIV=2 tools/dettick_ab.sh /tmp/kilo/out_ev2/turok /tmp/kilo/out_ev2/turok      # instrument self-check
dettick: warp 0: hash=SAME(300 lines) frame=SAME
dettick: warp 2000: hash=SAME(300 lines) frame=SAME
dettick: warp 6000: hash=SAME(300 lines) frame=SAME
dettick: IDENTICAL (out=/tmp/kilo/ev2_dettick_tt)
```

DIV 1 (no render-only frames): the simulation of the tip equals master tick for tick. DIV 2 differs from
the first render-only frame on, by design: master advances `game_frame_number` and simulation on
render-only frames (its gf goes 0, 2, 4, ...), item 15 does not.

### 4.2 Item 15's parity claim

Item 15 (f160170) claims that 30 and 60 fps play identically in tick mode at alpha 0. The tool has no
built-in DIV-vs-DIV mode, so a short script (`divpar.sh`, scratch, not committed, text in the appendix) runs one binary at
`TUROK_TICK_DIV=1,2,3,4` for 300 logic ticks each (`TUROK_FPS=0 TUROK_TICK_FPS=0 TUROK_STATEHASH=1`,
fresh pak, no input), strips the present index `p=` and compares each stream with DIV 1:

```
== tip 9c7d2de
warp 0: DIV2=SAME(300) DIV3=SAME(300) DIV4=SAME(300)
warp 2000: DIV2=SAME(300) DIV3=SAME(300) DIV4=SAME(300)
warp 5000: DIV2=SAME(300) DIV3=SAME(300) DIV4=SAME(300)
warp 6000: DIV2=DIFF(first gf=1; 300/300) DIV3=DIFF(first gf=1; 300/300) DIV4=DIFF(first gf=1; 300/300)
warp 7000: DIV2=SAME(300) DIV3=SAME(300) DIV4=SAME(300)
warp 8000: DIV2=SAME(300) DIV3=SAME(300) DIV4=SAME(300)
== master e8f41f1 + 2d38dcc hash format
warp 0 / 2000 / 5000 / 6000 / 7000 / 8000: DIV2, DIV3, DIV4 all DIFF from gf=1
== tip, repeated: identical output; all 24 streams byte-identical run to run
```

Warp 6000 at the tip differs in one line only (tick 1: `n=8` instances hashed at DIV 1, `n=11` at DIV
2/3/4, same rng); ticks 2-300 are identical. That is the "warp 6000 differs at tick 1 only (asset-load
timing)" the item 15 merge records. The claim reproduces. It covers alpha 0 and no input; the merge
message scopes what it does not cover (on alpha > 0 ticks the simulation still reads display-camera state
for the anim rect, view volume, enemy bounds and first-person events).

Instrument caveat, observed once: a first round of this comparison ran tip and master side by side (two
6-warp sweeps concurrently with other host work). In that round both binaries' streams differed from the
quiet runs from tick 2 on (tip DIV 1 vs DIV 2 DIFF at every warp). Every later run on a quiet host
(the two full sweeps above, four single-warp runs at d9c2d95, c145b2b, 77f168a, 36b53b7, 6b5202d and two
more at 9c7d2de from different working directories) gave the result shown. The host build runs a
free-running audio thread in this mode (`TUROK_AUDIO_LOCKSTEP` unset); I have not proven that it is the
cause. Treat DETTICK identity as a quiet-host result.

## 5. Audio

### 5.1 Default audio (`audio_voices 0`) vs master

Lockstep WAV capture (`TUROK_AUDIO_LOCKSTEP=1 TUROK_AUDIO_WAV=...`, `TUROK_FPS=0 TUROK_TICK_FPS=0`, 900
frames, empty cfg) of master e8f41f1, tip 9c7d2de and tip with 7bee51a reversed; scene = warp:fakeinput (0 =
none):

```
w0_i0.wav      master ab92cec488 tip ab92cec488 rev ab92cec488 | master-vs-tip IDENTICAL | master-vs-rev IDENTICAL
w2000_i0.wav   master ba34783054 tip ba34783054 rev ba34783054 | master-vs-tip IDENTICAL | master-vs-rev IDENTICAL
w4000_i0.wav   master cef7ab80fe tip cef7ab80fe rev cef7ab80fe | master-vs-tip IDENTICAL | master-vs-rev IDENTICAL
w6000_i0.wav   master f1d24909b5 tip f1d24909b5 rev f1d24909b5 | master-vs-tip IDENTICAL | master-vs-rev IDENTICAL
w8000_i0.wav   master 4f016f0ed0 tip 4f016f0ed0 rev 4f016f0ed0 | master-vs-tip IDENTICAL | master-vs-rev IDENTICAL
w0_i7.wav      master 7db9203ea4 tip 37f85c5a5d rev 7db9203ea4 | master-vs-tip DIFF | master-vs-rev IDENTICAL
w2000_i7.wav   master b41452137c tip ec76fb0a03 rev b41452137c | master-vs-tip DIFF | master-vs-rev IDENTICAL
w4000_i7.wav   master 4236f1adff tip c566444632 rev 4236f1adff | master-vs-tip DIFF | master-vs-rev IDENTICAL
w6000_i5.wav   master 1e1c744179 tip 1e1c744179 rev 1e1c744179 | master-vs-tip IDENTICAL | master-vs-rev IDENTICAL
w8000_i5.wav   master f57fce6712 tip f57fce6712 rev f57fce6712 | master-vs-tip IDENTICAL | master-vs-rev IDENTICAL
```

The WAVs are not silent (662400 frames; peak 11413 at w0_i0, 9836 at w2000_i7). Fakeinput 7 (patrol)
depends on the pad-read rate, fakeinput 5 (held forward + fire) does not. So with default audio every
phase2 change except 7bee51a is audio-neutral in these scenes, including c145b2b (the libaudio player
queue fix), 9036644 (item 12 sequence preload) and 9c7d2de (Q15, voice mode only).

### 5.2 Voice mode (`audio_voices 1`) vs the software mixer at the tip

`tools/audio_ab.sh --bin /tmp/kilo/out_ev2/turok --pack /tmp/kilo/vp_q15/voices.pak` (10 scenes, 900
frames, max 0.5 dB overall): exit 0; overall level differences +0.22, +0.30, ..., -0.08 dB, all within
0.5 dB; all 10 voice logs contain "synthesizer drives voices". Full output in the appendix.

## 6. Bounded host runs at 9c7d2de

3000 frames each, egl build, `TUROK_CFG` = an empty file (defaults) or `audio_voices 1`
(`TUROK_VOICEPACK=/tmp/kilo/vp_q15/voices.pak`), fresh pak:

```
run                                        rc  wall      result
default, unpaced                            0  4.27 s    [turok] exited cleanly after 3000 frame(s)
audio_voices 1, unpaced                     0  4.27 s    exited cleanly; "[voice] 243 samples (1388 KB) ... software backend"
ubsan (-fsanitize=alignment), unpaced       0  4.43 s    exited cleanly; 0 "runtime error" lines
default, warp 2000 fakeinput 5, unpaced     0  1.28 s    exited cleanly
fps 60 / tick 30, default (boot -> title)   0  50.10 s   exited cleanly
fps 60 / tick 30, audio_voices 1            0  50.13 s   exited cleanly; voice backend engaged
fps 60 / tick 30, warp 2000 fakeinput 5     0  50.14 s   exited cleanly
fps 60 / tick 30, warp 2000 f5, voices 1    0  50.14 s   exited cleanly; voice backend engaged
fps 60 / tick 30, warp 2000 f5, ubsan       0  50.14 s   exited cleanly; 0 "runtime error" lines
```

No log line other than the boot banner, bank loads, `matcensus`/`SUN` diagnostics and the frame counter.
The unpaced runs are mostly front-end at this frame count; the paced fps 60 / tick 30 runs exercise
render-only frames for 50 s.

## 7. Object-level change: `verify_identical e8f41f1`

`CONFIGS="3ds host" VERIFY_DIR=/tmp/kilo/verify_ev2 JOBS=12 tools/verify_identical.sh e8f41f1` (work tree =
9c7d2de): exit 1, objects differ, as expected for a feature range. Full output in the appendix.

| object(s) (3ds / host) | phase2 merges whose commits touch the source |
|---|---|
| gfx_citro3d.cpp, tgfx_c3d.c, shaders/tgfx_native_shbin (3ds) | 37a e2e96dd, 39 e1e9bfd, 38 fa5c27f, 47 d118929, pristine Q1 cc9acfc / Q2 24a047c, retire-bake 348153f, T1 d9c2d95 |
| lib/citro3d/source/*.o (3ds, only in work) | 37a e2e96dd (vendored citro3d 1.7.1) |
| tgfx_meshbake, tgfx_texbake (only in base) | retire-bake 348153f |
| tgfx_resid (only in work, host; 3ds compiles it into existing objects' callers) | T1 d9c2d95 |
| tgfx_common, turok_env, turok_gfx, tgfx_gl (host) | 40 2da5a8f, 38, 41 94fed44, burst-fix e687c6b, Q2, T1 |
| config, input | Q1/Q2/retire-bake (config table, retired keys); realplay-bench 5c00589 and item 15 (input) |
| os_shim | item 15 f160170, 77f168a integration, reload-stall 36b53b7, 6b5202d |
| ai, aistand | ai-retail-overreads 911ac64 |
| audio | item 12 9036644, 77f168a |
| camera, cinecam, scene | item 15, cart-crash 4d8f959, item 12 (scene) |
| cart | cart-crash 4d8f959, T1 d9c2d95 |
| fx, particle | item 15 |
| geometry, romstruc | 38, 41, retire-bake, item 15 (romstruc) |
| onscrn | burst-fix e687c6b |
| tengine | item 15, ai-retail (signature overrun), 77f168a |
| textload | Q2, retire-bake |
| turoksnd csplayer, seqplayer, sndplayer | audio-evtq-hang c145b2b |
| turoksnd env, voice_soft, voice_3ds | Q15 9c7d2de |

574c7d3 and 77f168a also appear in `git log` for many of these files, but they merge perf/o3ds-60fps code
that master already contains (master = e8f41f1 is that branch's merge); what they add relative to master
is the conflict resolution described in their messages. Symbols that leave the 3DS link include the
retired bake/probe entry points, `lrintf` (Q15), and the libstdc++ exception/`new`/hash-table runtime
(`__cxa_*`, `_Unwind_*`, `_Znwj`, `_ZNSt8__detail20_Prime_rehash_policy...`), i.e. no C++ container or
exception code is linked any more.

## 8. Hardware evidence (Old 3DS appliance, coordinator runs, not reproduced here)

Timedemo = `fps 0 tick 0 realstep 0 fakeinput 7`, warps 7999 / 2252 / 4008 unless noted; "standing
identical" = frame-locked appliance captures equal to the base.

| merge | appliance result (copied) | on commit |
|---|---|---|
| 40 CAP-ONCE 2da5a8f | cpu -0.36 / -0.98 / -0.44 ms; gpu flat; standing identical at 7999, 4008 | item branch |
| 38 WORLD-RETAIN fa5c27f | env -5.45 / -1.42 / -2.49, cpu -2.5 / -1.77 / -1.90 ms; standing identical x3 | item branch |
| 41 SECTION-FAST 94fed44 | cpu -3.84 (2252) / -0.70 (7999) / -2.55 (4008); standing identical at 2252 | item branch |
| 37a citro3d diet e2e96dd | same binary diet off/on: cpu -0.41 / -0.65 / -0.25; stock vs vendored+diet cpu -0.45 / -0.66; on-device verifier 0 bad words / 0 bad state over >230,000 draws; standing identical | item branch |
| 39 STAGE-FUSE e1e9bfd | stage -8.55 / -8.35 / -6.22 ms; 2252 tot 50.3 -> 33.6 ms (3 -> 2 vblanks); standing 7999 identical, 4008 = base frame 599 (capture N-1) | item branch |
| pristine Q1 cc9acfc | linear heap at boot 29.7 -> 33.5 MB; timing neutral; standing identical at 0/2000/6000 | item branch |
| pristine Q2 part 1 24a047c | cpu -0.15..-0.21 at 7999, neutral at 2000; standing identical x3 | item branch |
| retire-bake 348153f | 2000 cpu -0.16; 7999 stage -0.45 / end -0.38 (net +0.08, se 0.51); standing identical | item branch |
| 47 VTX-LEAN d118929 | gpu -1.17 / -0.57 / -0.87, stage -0.55, cpu -0.92 at 2252; linear +1.7 MB; standing identical x3 | item branch |
| 12 SEQ-PRELOAD 9036644 | worst frame 115.9 -> 100.0 ms (warp 3000), 97.2 -> 83.5 (4000); p99/mean unchanged; 15-min soak clean | item branch |
| burst-fix e687c6b | warp 2000 walk + weapon cycle 150 s: hud p50 11.1 -> 0.2 ms, p90 35.4 -> 0.3, max 51 -> 0.6; frames > 50 ms 393 -> 137 of 1024 | 89d2ca0 |
| cart-crash 4d8f959 | old build: data abort in `CCollide__CanEnter` (Luma dump 44) after 9 resets; fix: 300 s warp 2000 forward+fire (22 resets) and 15-min attract soak (63 resets) OK, stall 0, cartstale 0 | fix branch |
| item 15 f160170 | fps 60 / tick 30, voices 1: warp 2000 fire 300 s (20 resets) and 15-min attract soak (61 resets) SOAK_OK; stalls only at the 4.3 s reloads (fixed by 36b53b7) | 9f38ca4 (tree = f160170) |
| T1 residency d9c2d95 | 30-min attract soak, 93 level boundaries: linFree steady ~24.8 MB (was 24 -> 10.7 MB in 15 min), ledger bounded, mainBigKB plateau 4.0 MB; frame and load time unchanged | 26226f7 |
| reload-stall 36b53b7 | fps 30 / tick 0, warp 2252 fake 5, 300 s: frames >= 4 s: f160170 0, c145b2b 4, fix 0 | f50f340 |
| integration 6b5202d | attract 900 s: 62 resets, 0 stall, 0 frames >= 500 ms, linFree returns to ~25.3 MB; death runs at 60/30 and 30/0: 0 stall, 0 frames >= 4 s, 8 frames >= 500 ms | 6b5202d |
| phase2 total (40+38+41+37a) | 2252 cpu 45.0 -> 37.3, 4008 30.5 -> 25.6; with 39: 2252 cpu 45.0 -> 29.0 ms (-36 %), tot 50.3 -> 33.6 (20 -> 30 fps); 15-min soaks clean | e2e96dd, e1e9bfd |

The last appliance soak is on 6b5202d. 6b5202d..9c7d2de changes only voice mode (`voice_soft.c`,
`voice_3ds.c`, `turok_voice.h`, `turoksnd/abi/env.c` `_voiceGains`) plus `docs/merge-evidence/perf-o3ds-60fps.md` (849b189); the
default-audio WAVs are byte-identical across it (section 5.1). Q15 host evidence (merge 9c7d2de, coordinator): aux +-1 LSB, dry +-2, WAV +-3/4 vs the float mixer, no bias.
Q15 appliance A/B (coordinator, after this document's first version): 849b189 (float mixer) vs 9c7d2de,
`audio_voices 1`, voice pack from romfs, fps 60 / tick 30, warp 2252 fake 5, 300 s each, 22 / 23 resets,
SOAK_OK both, starve 0 both, audio real-time >= 99.7 % both:

| | float (849b189) | Q15 (9c7d2de) |
|---|---|---|
| auxrender median / max | 206 / 2100 us | 200 / 1396 us |
| mix median / max | 2428 / 4409 us | 2377 / 3711 us |
| build median / max | 904 / 1271 us | 949 / 1323 us |

## 9. Still open

- **map / pause goldens.** The committed `map` and `pause` goldens fail the gate at the tip because
  7bee51a changed when poll-counted fake input reaches its phase (section 3.3). Re-capturing them is an
  oracle change for the owner to approve. The tip's `map` scene is no longer vacuous.
- **Golden capture depended on the caller's `turok.cfg`** (section 3.1): fixed in 696d0d3. The only
  setting that matters is `drawdist 3`; `tools/golden_capture.sh` now uses
  `docs/gbi-free/golden/capture.cfg` (just that line) unless `TUROK_CFG` is set. Master e8f41f1 with it:
  w0 mae 0.90 / bad 0.26 %, w2000 1.00 / 0.01 %, fx6000 0.10 / 0 %, the same as with the full developer
  file; the pinned capture of w0 is pixel-identical (AE 0) to the `TUROK_CFG=drawdist 3` one.
- **Right-eye replay pixel equivalence** at the tip: still only the pre-cleanup measurement (mae 0.012,
  max 16); no Old 3DS right-eye capture vs a per-draw right eye at a phase2 commit.
- **citro3d pin checked the wrong thing:** fixed in a68bcfe. The release stamp compared the installed
  devkitPro package with `CITRO3D_PIN`, but since 37a (e2e96dd) the linked library is the vendored
  `lib/citro3d` (1.7.1). The package check is gone; `lib/citro3d/PROVENANCE.md` now records that the
  right-eye replay depends on that tree's `C3Di_UpdateContext`, so any change to `lib/citro3d` needs the
  left/right capture A/B again. Release alignment stamp after the change: `check_unaligned_stores: PASS`.
- **Owner look-tests:** PC mouse/stick look feel after the per-tick look rate (bf30e09, d7ada5e); title
  and options menu fade speed; options save/reload on device (Q1 rewrote the config writer); a session
  with `audio_voices 1` on hardware.
- **Intro cinematic pacing** runs 1.4-1.5x fast at fps 30 (pre-existing; the N64 scheduler held frames).
  Owner added it to the todo list 2026-12-09; not scheduled.
- **Dropped sound posts:** a full libaudio queue still drops game posts (seen only unpaced, > 500 events
  per synth frame). c145b2b fixed the hang, not the drop.
- **Cart cache 512-entry limit:** with the port's larger pool the cart cache runs out of entries
  (`CARTCACHE_CACHEENTRY_COUNT` 512, `cart.h`) before it runs out of memory, so every miss discards
  (comment at `cart.c` 1750-1757). 0c29c52 (in 4d8f959) makes a hit refresh the entry's age so the
  discard cannot alias a block just handed out; the entry-count pressure itself is unchanged.
- **liveTex slow creep in attract:** idle texture baseline +~6 per attract cycle (171 -> 211 over the
  6b5202d 15-min soak; 102 -> 221 over 30 min on T1); bounded HUD/glyph caches account for part of it.
- **Under real pacing** the simulation still reads display-camera state on alpha > 0 ticks (item 15
  scope). Game time stays wall-clock under load (realstep, owner decision); real-paced runs are
  therefore not bit-comparable with master.
- **DETTICK on a loaded host:** see the caveat in 4.2.
- **Not run here:** `tools/ralph_emu_check.sh` (Mandarine), any appliance run.

## 10. After the merge (master 1d519ab, 2026-12-09)

The gate returned UNCERTAIN with no defect found (asm-checker PASS on the retail AI stack tails; the
adjudicator accepted the particle RNG change). Its open items, answered:

- **Gates on the exact merged tree** (1d519ab, tree c610aea; the evidence above ran on 9c7d2de, before
  a68bcfe and 696d0d3): `test_realstep`, `test_evtq`, `test_resid`, `test_voicepack` (real pack) PASS;
  `gbi_census` CLEAN; `check_hwi_sites` PASS (98/98); `pristine_census` WITHIN BUDGET; 3DS build OK;
  `check_no_fast3d` PASS; release alignment stamp `check_unaligned_stores` PASS; host egl build OK and
  3000 frames with an empty cfg exit cleanly.
- **Particle RNG (321cfea), accepted deviation.** `CParticle__DrawRandom` picks random bitmaps from a
  per-particle, per-frame hash instead of `RANDOM()`, so drawing never advances the game RNG. Reason: which
  particles are drawn depends on the view (and, on logic ticks, on the interpolation alpha), so the old code
  made the simulation's random stream depend on the view and on the fps. Cost: the RNG stream differs from
  the original whenever random-bitmap particles are on screen; bitmap choices may differ (pixels only).
  The attract demos do not depend on it (`graphu64.c:1116-1118` seeds independently of call count).
  Check run: item 15 parity (`TUROK_TICK_DIV` 1/2/3/4, 300 ticks, state hash per tick) with
  `TUROK_FAKEINPUT=5` (forward + fire) at warps 0 and 2000: master SAME at every DIV; a control build with
  321cfea reverted is also SAME at both warps, so these scenes draw no random-bitmap particles and the A/B
  does not exercise the change. It shows the fire path keeps parity, not that 321cfea is needed; a scene
  with random-bitmap particles in view is still owed for that.
- **map / pause goldens:** unchanged, an owner decision (section 9).
- **Old 3DS tip-level equivalence** (appliance, harness builds, no input, timedemo pacing, frame 600,
  left eye; master e8f41f1 vs 1d519ab):
  - warps 2000, 6000, 7999: byte-identical.
  - warp 2252: differs (mae 18.1): a different death-camera framing. Reproduced on the host (AE 57200) and
    bisected there to 4d8f959 (fix/cart-crash: cinema-warp position/facing byte order), an intended fix.
  - warps 0 and 4008: differ only inside the first-person hand (mae 0.02 / 0.03, bad 0.03 %; the rest of
    the frame identical). 3DS only (host frames identical), deterministic per build (1d519ab captured
    three times: identical), but it flips between builds that do not touch rendering: along phase2's
    first-parent history the hand matches e8f41f1 at 82cfbdd, 2da5a8f, fa5c27f, 94fed44 and 348153f and
    matches 1d519ab at cc9acfc, 24a047c, d118929, 9036644 and e687c6b, with the same harness overlay on
    both sides of a flip. Neither image is wrong: in the 69x51 box that differs, both are equally close to
    the host render (MAE 0.0185 vs 0.0175) and indistinguishable when zoomed. Recorded as a build-layout-
    dependent rounding/sampling variation in the 3DS viewmodel path, not a regression; worth a look if a
    3DS-only uninitialised read ever turns up there.
  - right-eye pixel equivalence: still owed (needs a right-eye capture; the harness captures the left eye).

## Appendix: raw outputs (9c7d2de unless noted)

Scratch locations: logs `/tmp/kilo/ev2_logs/`, captures `/tmp/kilo/ev2_gold{,c}_{master,tip}/`, PPMs
`/tmp/kilo/ev2_ppm/`, hash streams `/tmp/kilo/ev2_dettick_*`, `/tmp/kilo/ev2_divpar_*`, WAVs
`/tmp/kilo/ev2_wav_*`, runs `/tmp/kilo/ev2_runs/`. Scratch worktrees used for base and bisect builds were
removed afterwards.

### tools/test_realstep.sh

```
min2 uneven 2,2,6,2,8,2                      @60Hz  presents=6   wall=  22.00 game=   22 (game/wall 1.000)  max frame_increment 2.00
min2 uneven 2,2,6,2,8,2                      @50Hz  presents=6   wall=  22.00 game=   22 (game/wall 1.000)  max frame_increment 2.40
min2 sustained 6,6,6,6                       @60Hz  presents=8   wall=  48.00 game=   48 (game/wall 1.000)  max frame_increment 1.50
min2 sustained 6,6,6,6                       @50Hz  presents=8   wall=  48.00 game=   48 (game/wall 1.000)  max frame_increment 1.80
min2 12-field hitch 2,2,12,2,2               @60Hz  presents=5   wall=  20.00 game=   10 (game/wall 0.500)  max frame_increment 0.50
min2 12-field hitch 2,2,12,2,2               @50Hz  presents=5   wall=  20.00 game=   10 (game/wall 0.500)  max frame_increment 0.60
min2 1 s hitch (60 fields)                   @60Hz  presents=5   wall=  68.00 game=   10 (game/wall 0.147)  max frame_increment 0.50
min2 1 s hitch (60 fields)                   @50Hz  presents=5   wall=  68.00 game=   10 (game/wall 0.147)  max frame_increment 0.60
min2 cap edge 8,9,8                          @60Hz  presents=3   wall=  25.00 game=   18 (game/wall 0.720)  max frame_increment 2.00
min2 cap edge 8,9,8                          @50Hz  presents=3   wall=  25.00 game=   18 (game/wall 0.720)  max frame_increment 2.40
min2 jitter 2.0-7.5 x600                     @60Hz  presents=600 wall=2864.91 game= 2864 (game/wall 1.000)  max frame_increment 2.00
min2 jitter 2.0-7.5 x600                     @50Hz  presents=600 wall=2864.91 game= 2864 (game/wall 1.000)  max frame_increment 2.40
min2 alternating 1.98/2.02 x600              @60Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.50
min2 alternating 1.98/2.02 x600              @50Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.60
min2 alternating 1.5/3.0 x600                @60Hz  presents=600 wall=1350.00 game= 1350 (game/wall 1.000)  max frame_increment 0.75
min2 alternating 1.5/3.0 x600                @50Hz  presents=600 wall=1350.00 game= 1350 (game/wall 1.000)  max frame_increment 0.90
min2 vsync 30, timestamp jitter +-0.1 x600   @60Hz  presents=600 wall=1200.08 game= 1200 (game/wall 1.000)  max frame_increment 0.50
min2 vsync 30, timestamp jitter +-0.1 x600   @50Hz  presents=600 wall=1200.08 game= 1200 (game/wall 1.000)  max frame_increment 0.60
min2 bursts 0.5,0.5,5 x600                   @60Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.50
min2 bursts 0.5,0.5,5 x600                   @50Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.60
min2 1-field presents, logic each FLOOR      @60Hz  presents=6   wall=   6.00 game=   12 (game/wall 2.000)  max frame_increment 0.50
min2 1-field presents, logic each FLOOR      @50Hz  presents=6   wall=   6.00 game=   12 (game/wall 2.000)  max frame_increment 0.60
min2 fps60 tick30 1-field presents x600      @60Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.50
min2 fps60 tick30 1-field presents x600      @50Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.60
min2 fps60 tick30 timestamp jitter +-0.05    @60Hz  presents=600 wall= 599.96 game=  600 (game/wall 1.000)  max frame_increment 0.50
min2 fps60 tick30 timestamp jitter +-0.05    @50Hz  presents=600 wall= 599.96 game=  600 (game/wall 1.000)  max frame_increment 0.60
min1 front-end fps 60 tick 0 x600            @60Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.25
min1 front-end fps 60 tick 0 x600            @50Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.30
min1 front-end fps 60 tick 30 x600           @60Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.50
min1 front-end fps 60 tick 30 x600           @50Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.60
min1 front-end fps 30 x600                   @60Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.50
min1 front-end fps 30 x600                   @50Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.60
min1 alternating 0.98/1.02 x600              @60Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.25
min1 alternating 0.98/1.02 x600              @50Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.30
min1 jitter 1.0-5.0 x600                     @60Hz  presents=600 wall=1799.89 game= 1799 (game/wall 1.000)  max frame_increment 1.25
min1 jitter 1.0-5.0 x600                     @50Hz  presents=600 wall=1799.89 game= 1799 (game/wall 1.000)  max frame_increment 1.50
min1 12-field hitch 1,1,12,1,1               @60Hz  presents=5   wall=  16.00 game=    6 (game/wall 0.375)  max frame_increment 0.50
min1 12-field hitch 1,1,12,1,1               @50Hz  presents=5   wall=  16.00 game=    6 (game/wall 0.375)  max frame_increment 0.60
min1 half-field presents (fps 120) FLOOR     @60Hz  presents=6   wall=   3.00 game=    6 (game/wall 2.000)  max frame_increment 0.25
min1 half-field presents (fps 120) FLOOR     @50Hz  presents=6   wall=   3.00 game=    6 (game/wall 2.000)  max frame_increment 0.30
min3 jitter 3.0-7.5 x600                     @60Hz  presents=600 wall=3158.75 game= 3158 (game/wall 1.000)  max frame_increment 2.00
min3 jitter 3.0-7.5 x600                     @50Hz  presents=600 wall=3158.75 game= 3158 (game/wall 1.000)  max frame_increment 2.40
min3 sustained 3                             @60Hz  presents=6   wall=  18.00 game=   18 (game/wall 1.000)  max frame_increment 0.75
min3 sustained 3                             @50Hz  presents=6   wall=  18.00 game=   18 (game/wall 1.000)  max frame_increment 0.90
min3 2-field presents (fps 30) FLOOR         @60Hz  presents=6   wall=  12.00 game=   18 (game/wall 1.500)  max frame_increment 0.75
min3 2-field presents (fps 30) FLOOR         @50Hz  presents=6   wall=  12.00 game=   18 (game/wall 1.500)  max frame_increment 0.90
min4 jitter 4.0-7.5 x600                     @60Hz  presents=600 wall=3463.73 game= 3463 (game/wall 1.000)  max frame_increment 2.00
min4 jitter 4.0-7.5 x600                     @50Hz  presents=600 wall=3463.73 game= 3463 (game/wall 1.000)  max frame_increment 2.40
min4 uneven 4,5,6,4                          @60Hz  presents=4   wall=  19.00 game=   19 (game/wall 1.000)  max frame_increment 1.50
min4 uneven 4,5,6,4                          @50Hz  presents=4   wall=  19.00 game=   19 (game/wall 1.000)  max frame_increment 1.80
min4 2-field presents (fps 30) FLOOR         @60Hz  presents=6   wall=  12.00 game=   24 (game/wall 2.000)  max frame_increment 1.00
min4 2-field presents (fps 30) FLOOR         @50Hz  presents=6   wall=  12.00 game=   24 (game/wall 2.000)  max frame_increment 1.20
test_realstep: PASS
(exit 0)
```

### tools/test_evtq.sh; tools/test_resid.sh

```
test_evtq: PASS (3 players, 200 rounds each, up to 24 posts into a 8-item queue)
(exit 0)
test_resid: session 12 levels, texture budget 3072 KB, highest level peak 4060 KB, evictions 393, tables 26 KB
test_resid: PASS
(exit 0)
```

### tools/test_voicepack.sh /tmp/kilo/vp_q15/voices.pak

```
ok   well-formed synthetic pack                     rc=0 (want 0)
ok   wrap: count 0xFFFFFFF3, dataBytes 0            rc=-4 (want -4)
ok   wrap: part count 0xFFFFFFFF > nsamples         rc=-4 (want -4)
ok   part count disagrees with nsamples             rc=-4 (want -4)
ok   loop part count disagrees with loop            rc=-4 (want -4)
ok   nparts disagrees with loop                     rc=-4 (want -4)
ok   zero bytes: empty sample                       rc=-4 (want -4)
ok   zero bytes: 100 samples, dataBytes 0           rc=-4 (want -4)
ok   offset past end: at the end of the file        rc=-4 (want -4)
ok   offset past end: last sample overruns by 8     rc=-4 (want -4)
ok   offset past end: offset + bytes wraps uint32   rc=-4 (want -4)
ok   offset inside the index                        rc=-4 (want -4)
ok   overlapping: two samples share data            rc=-4 (want -4)
ok   overlapping: by one frame                      rc=-4 (want -4)
ok   truncated header (31 bytes)                    rc=-1 (want -1)
ok   truncated index                                rc=-2 (want -2)
ok   truncated data (one byte short)                rc=-4 (want -4)
ok   wrong version                                  rc=-1 (want -1)
ok   header dataOffset not after the index          rc=-2 (want -2)
ok   header totalSamples mismatch                   rc=-4 (want -4)
ok   index out of order                             rc=-3 (want -3)
ok   loopStart + 16 wraps: still a whole sample     rc=0 (want 0)
ok   frame predictor 8 (past coefs[16])             rc=-4 (want -4)
ok   last frame predictor 15                        rc=-4 (want -4)
ok   frame predictor 7 (valid)                      rc=0 (want 0)
ok   decode with int16-extreme coefficients and history: no overflow, clamped
ok   loop passes: n=100 loop [0,0) count 0 -> passes 1, 3DS buffers 1 (1 parts)
ok   loop passes: n=300 loop [0,200) count 4294967295 -> passes 0, 3DS buffers 1 (1 parts)
ok   loop passes: n=300 loop [0,200) count 1 -> passes 2, 3DS buffers 2 (2 parts)
ok   loop passes: n=300 loop [50,200) count 3 -> passes 4, 3DS buffers 4 (3 parts)
ok   loop passes: n=300 loop [0,200) count 100 -> passes 101, 3DS buffers 7 (2 parts)
ok   loop passes: n=300 loop [50,200) count 100 -> passes 101, 3DS buffers 6 (3 parts)
ok   loop passes: n=200 loop [0,200) count 4294967294 -> passes 4294967295, 3DS buffers 8 (1 parts)
ok   real pack /tmp/kilo/vp_q15/voices.pak: 243 samples, 1421448 bytes, rc=0
ok   real pack decode: 2445194 samples, 0 differ from the 32-bit formula
ok   real pack minus its last byte                    rc=-4 (want -4)
test_voicepack: PASS
(exit 0)
```

### tools/check_unaligned_stores.sh /tmp/kilo/b3ds_ev2

```
ok    src/PR/tengine/geometry.c:3403 (CGeometry__MorphInc, dest buffer): 2 insns, mem ops: 1 str 
ok    src/PR/tengine/geometry.c:3475 (CGeometry__Morph, dest buffer): 3 insns, mem ops: 1 str 
ok    body CGeometry__Morph: 0 non-sp accesses, all triaged (fingerprint da39a3ee5e)
ok    body CGeometry__MorphInc: 0 non-sp accesses, all triaged (fingerprint da39a3ee5e)
ok    src/PR/tengine/map.c:133 (DoRevealMap, dest named): 6 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:134 (DoRevealMap, dest named): 5 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:135 (DoRevealMap, dest named): 5 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:708 (DoDrawMap, dest named): 6 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:730 (DoDrawMap, dest named): 8 insns, mem ops: 4 ldr 1 stmia 2 vldr 
ok    src/PR/tengine/map.c:805 (DoDrawMap, dest named): 9 insns, mem ops: 4 ldr 1 stmia 3 vldr 
ok    src/PR/tengine/map.c:806 (DoDrawMap, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    body DoDrawMap.part.0.isra.0: 11 non-sp accesses, all triaged (fingerprint 18b4876dbe)
ok    body DoRevealMap: 1 non-sp accesses, all triaged (fingerprint 9e329ac751)
ok    src/PR/tengine/romstruc.c:663 (CGameRegion__GetGroundNormal, dest named): 6 insns, mem ops: 3 ldr 1 stmia 1 str 
ok    src/PR/tengine/romstruc.c:664 (CGameRegion__GetGroundNormal, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:665 (CGameRegion__GetGroundNormal, dest named): 6 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:749 (CGameRegion__GetGroundHeight, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:894 (CGameRegion__GetGroundIntersection, dest named): 6 insns, mem ops: 4 ldrne 1 stmiane 
ok    src/PR/tengine/romstruc.c:3229 (CGameObjectInstance__CalculateOrientationMatrix, dest named): 9 insns, mem ops: 6 ldr 2 stmia 
ok    body CGameObjectInstance__CalculateOrientationMatrix: 33 non-sp accesses, all triaged (fingerprint 5cf59f6aae)
ok    body CGameRegion__GetGroundHeight: 0 non-sp accesses, all triaged (fingerprint da39a3ee5e)
ok    body CGameRegion__GetGroundIntersection: 2 non-sp accesses, all triaged (fingerprint aba2afa5c7)
ok    body CGameRegion__GetGroundNormal: 2 non-sp accesses, all triaged (fingerprint 31eca78eec)
ok    src/PR/tengine/scene.c:516 (CScene__WarpPointsReceived, dest buffer): 15 insns, mem ops: 5 ldr 5 str 
ok    body CScene__WarpPointsReceived: 4 non-sp accesses, all triaged (fingerprint adc8f8f4cd)
ok    src/PR/tengine/unicol.c:720 (CCollide__IntersectCylinder, dest named): 7 insns, mem ops: 3 ldr 1 stmia 2 vldr 
ok    body CCollide__IntersectCylinder: 11 non-sp accesses, all triaged (fingerprint d8cc1fa917)
ok    src/PR/tengine/wallcoll.c:30 (CLine__Construct, dest buffer): 3 insns, mem ops: 3 str 
ok    src/PR/tengine/wallcoll.c:31 (CLine__Construct, dest buffer): 6 insns, mem ops: 3 ldr 3 str 
ok    body CLine__Construct: 6 non-sp accesses, all triaged (fingerprint 0b8a1c6329)
ok    src/PR/tengine/wradcol.c:77 (CWallRadiusCollision2__Recurse, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/wradcol.c:78 (CWallRadiusCollision2__Recurse, dest named): 4 insns, mem ops: 3 ldr 1 stmia 
ok    body CWallRadiusCollision2__Recurse: 42 non-sp accesses, all triaged (fingerprint 6ea065b87a)
check_unaligned_stores: PASS
(exit 0)
```

### tools/gbi_census.sh; tools/check_no_fast3d.sh /tmp/kilo/b3ds_ev2/turok.elf; tools/check_hwi_sites.sh

```
---
TUROK_GBI_DL=0: 0 file(s) still emit GBI commands; 0 command(s) total
CLEAN: no game TU emits a GBI command in the native build
(exit 0)

== /tmp/kilo/b3ds_ev2/turok.elf
-- rasteriser symbols (must be none): 0
-- residue inside the declared contract: 5
     ok   gfx_end_frame
     ok   gfx_init
     ok   gfx_start_frame
     ok   turok_gfx_scissor_rect
     ok   turok_gfx_viewport_rect
check_no_fast3d: PASS — no rasteriser linked; residue matches the 12-function contract
(exit 0)

check_hwi_sites: PASS - 98 marker lines in 13 files (ceiling 98); TUROK_HW_HARNESS only in port/include/turok_hwinstr.h
(exit 0)
```

### tools/pristine_census.sh (head and tail)

```
file                                          lines    cmt  mark  genv keys gfxpc f.c:N
port/fast3d/gbi_ext.h                            85      9     0     0    0     2     0
port/fast3d/gfx_3ds.c                           305     76     3     0    0     0     0
...
TOTAL                        615  210503  31928   578   129    6   147   269

WITHIN BUDGET
(exit 0)
```

### Golden captures e8f41f1 vs 9c7d2de without a cfg

```
scene          master       tip          (sha1 first 12, no cfg)
fx6000.png     3e550a952d3b 3e550a952d3b IDENTICAL
fxglare.png    a6c30f7801e7 a6c30f7801e7 IDENTICAL
fxtocolor.png  34d970649240 34d970649240 IDENTICAL
fxtotrans.png  f310ba6e2624 f310ba6e2624 IDENTICAL
map.png        240f7efb14d8 9f9ca407a555 DIFF
particles.png  c180797ca65c c180797ca65c IDENTICAL
pause.png      03d13c249d8c b91dc6968763 DIFF
pflame.png     78dcad7f41bf 78dcad7f41bf IDENTICAL
sun.png        443301a67cf4 509bb275acb0 DIFF
tint.png       0a4266ee841c 0a4266ee841c IDENTICAL
title.png      62040f66ff7a 62040f66ff7a IDENTICAL
w0-nohud.png   ef07a2030de5 ef07a2030de5 IDENTICAL
w0.png         2bd21240b4b4 2bd21240b4b4 IDENTICAL
w2000.png      aaa4baf63136 aaa4baf63136 IDENTICAL
w6000.png      bcf8fcfa7bfb bcf8fcfa7bfb IDENTICAL
w8000.png      8716f863e295 8716f863e295 IDENTICAL
```

### CONFIGS="3ds host" VERIFY_DIR=/tmp/kilo/verify_ev2 tools/verify_identical.sh e8f41f1

```
fold -w 200 of the literal output
NOTE      3ds: no longer a strong global symbol: ceilf __cxa_allocate_exception __cxa_begin_catch __cxa_begin_cleanup __cxa_call_terminate __cxa_call_unexpected __cxa_end_catch __cxa_end_cleanup __cxa
_free_exception __cxa_get_globals __cxa_get_globals_fast __cxa_init_primary_exception __cxa_rethrow __cxa_throw __cxa_type_match floor floorf fscanf g_cfg_bake g_cfg_bake_mesh g_cfg_bake_swz g_cfg_bak
e_textures g_cfg_fogclamp g_cfg_mpflip g_cfg_nativedrawprobe g_cfg_nativepoint gfx_citro3d_fog_population gfx_citro3d_fog_population_reset gfx_citro3d_lin_pad gfx_citro3d_native_requeue_world gfx_citr
o3d_native_requeue_world_plan gfx_set_mipmap_filter gfx_texture_cache_delete __gnu_end_cleanup __gnu_unwind_frame g_tgfx_pending_bake_key __gxx_personality_v0 lrintf pdFacadeRegister __popcountdi2 pth
read_getspecific pthread_key_create pthread_key_delete pthread_mutex_lock pthread_mutex_unlock pthread_setspecific __svfscanf_r tgfx_bake_meshes_active tgfx_bake_meshes_dump tgfx_bake_meshes_key tgfx_
bake_meshes_open tgfx_bake_meshes_read tgfx_bake_textures_active tgfx_bake_textures_open tgfx_bake_textures_open_swz tgfx_bake_textures_read tgfx_bake_textures_read_swz tgfx_bake_textures_swz_active t
gfx_bake_textures_swz_info tgfx_c3d_apply_native_uv tgfx_c3d_depth_always tgfx_c3d_depth_gequal tgfx_c3d_flat_tev tgfx_c3d_probe_queue tgfx_c3d_relax_cull tgfx_c3d_relax_depth tgfx_c3d_tex0_tev _unget
c_r _Unwind_Complete _Unwind_DeleteException _Unwind_GetDataRelBase _Unwind_GetLanguageSpecificData _Unwind_GetRegionStart _Unwind_GetTextRelBase _vfscanf_r _Z19gfx_cc_get_featuresymP10CCFeatures _Zdl
Pv _ZdlPvj _ZGTtNKSt13bad_exception4whatEv _ZN10__cxxabiv111__terminateEPFvvE _ZN10__cxxabiv112__unexpectedEPFvvE _ZN10__cxxabiv117__class_type_infoD0Ev _ZN10__cxxabiv117__class_type_infoD1Ev _ZN10__c
xxabiv117__class_type_infoD2Ev _ZN10__cxxabiv119__terminate_handlerE _ZN10__cxxabiv120__si_class_type_infoD0Ev _ZN10__cxxabiv120__si_class_type_infoD1Ev _ZN10__cxxabiv120__si_class_type_infoD2Ev _ZN10
__cxxabiv120__unexpected_handlerE _ZN17__eh_globals_init7_S_initE _ZNK10__cxxabiv117__class_type_info10__do_catchEPKSt9type_infoPPvj _ZNK10__cxxabiv117__class_type_info11__do_upcastEPKS0_PKvRNS0_15__u
pcast_resultE _ZNK10__cxxabiv117__class_type_info11__do_upcastEPKS0_PPv _ZNK10__cxxabiv117__class_type_info12__do_dyncastEiNS0_10__sub_kindEPKS0_PKvS3_S5_RNS0_16__dyncast_resultE _ZNK10__cxxabiv117__c
lass_type_info20__do_find_public_srcEiPKvPKS0_S2_ _ZNK10__cxxabiv120__si_class_type_info11__do_upcastEPKNS_17__class_type_infoEPKvRNS1_15__upcast_resultE _ZNK10__cxxabiv120__si_class_type_info12__do_d
yncastEiNS_17__class_type_info10__sub_kindEPKS1_PKvS4_S6_RNS1_16__dyncast_resultE _ZNK10__cxxabiv120__si_class_type_info20__do_find_public_srcEiPKvPKNS_17__class_type_infoES2_ _ZNKSt13bad_exception4wh
atEv _ZNKSt20bad_array_new_length4whatEv _ZNKSt8__detail20_Prime_rehash_policy11_M_next_bktEj _ZNKSt8__detail20_Prime_rehash_policy14_M_need_rehashEjjj _ZNKSt9bad_alloc4whatEv _ZNKSt9type_info14__is_p
ointer_pEv _ZNKSt9type_info15__is_function_pEv _ZNKSt9type_info7__equalERKS_ _ZNKSt9type_infoeqERKS_ _ZNSt13bad_exceptionD0Ev _ZNSt13bad_exceptionD1Ev _ZNSt13bad_exceptionD2Ev _ZNSt20bad_array_new_len
gthD0Ev _ZNSt20bad_array_new_lengthD1Ev _ZNSt20bad_array_new_lengthD2Ev _ZNSt8__detail12__prime_listE _ZNSt9bad_allocD0Ev _ZNSt9bad_allocD1Ev _ZNSt9bad_allocD2Ev _ZNSt9exceptionD1Ev _ZNSt9exceptionD2E
v _ZNSt9type_infoD1Ev _ZNSt9type_infoD2Ev _Znwj _ZSt10unexpectedv _ZSt13get_terminatev _ZSt14get_unexpectedv _ZSt15get_new_handlerv _ZSt17__throw_bad_allocv _ZSt28__throw_bad_array_new_lengthv _ZSt9te
rminatev _ZTIN10__cxxabiv115__forced_unwindE _ZTIN10__cxxabiv117__class_type_infoE _ZTIN10__cxxabiv119__foreign_exceptionE _ZTIN10__cxxabiv120__si_class_type_infoE _ZTISt13bad_exception _ZTISt20bad_ar
ray_new_length _ZTISt9bad_alloc _ZTISt9exception _ZTISt9type_info _ZTSN10__cxxabiv115__forced_unwindE _ZTSN10__cxxabiv117__class_type_infoE _ZTSN10__cxxabiv119__foreign_exceptionE _ZTSN10__cxxabiv120_
_si_class_type_infoE _ZTSSt13bad_exception _ZTSSt20bad_array_new_length _ZTSSt9bad_alloc _ZTSSt9exception _ZTSSt9type_info _ZTVN10__cxxabiv117__class_type_infoE _ZTVN10__cxxabiv120__si_class_type_info
E _ZTVSt13bad_exception _ZTVSt20bad_array_new_length _ZTVSt9bad_alloc 
DIFFERS    3ds  objects: ./port/fast3d/gfx_citro3d.cpp.o ./port/src/config.c.o ./port/src/input.c.o ./port/src/os_shim.c.o ./port/src/tgfx_c3d.c.o ./port/src/tgfx_common.c.o ./port/src/turok_env.c.o .
/port/src/turok_gfx.c.o ./port/src/voice_3ds.c.o ./port/src/voice_soft.c.o ./shaders/tgfx_native_shbin.o ./src/PR/tengine/ai.c.o ./src/PR/tengine/aistand.c.o ./src/PR/tengine/audio.c.o ./src/PR/tengin
e/camera.c.o ./src/PR/tengine/cart.c.o ./src/PR/tengine/cinecam.c.o ./src/PR/tengine/fx.c.o ./src/PR/tengine/geometry.c.o ./src/PR/tengine/onscrn.c.o ./src/PR/tengine/particle.c.o ./src/PR/tengine/rom
struc.c.o ./src/PR/tengine/scene.c.o ./src/PR/tengine/tengine.c.o ./src/PR/tengine/textload.c.o ./turoksnd/abi/csplayer.c.o ./turoksnd/abi/env.c.o ./turoksnd/abi/seqplayer.c.o ./turoksnd/abi/sndplayer
.c.o  linked:DIFF
           only in base: ./port/src/tgfx_meshbake.c.o ./port/src/tgfx_texbake.c.o 
           only in work: ./lib/citro3d/source/attribs.c.o ./lib/citro3d/source/base.c.o ./lib/citro3d/source/buffers.c.o ./lib/citro3d/source/drawArrays.c.o ./lib/citro3d/source/drawElements.c.o ./lib
/citro3d/source/effect.c.o ./lib/citro3d/source/fog.c.o ./lib/citro3d/source/framebuffer.c.o ./lib/citro3d/source/gas.c.o ./lib/citro3d/source/gdx_submit.c.o ./lib/citro3d/source/immediate.c.o ./lib/c
itro3d/source/light.c.o ./lib/citro3d/source/lightenv.c.o ./lib/citro3d/source/lightlut.c.o ./lib/citro3d/source/maths/mtx_fromquat.c.o ./lib/citro3d/source/maths/mtx_inverse.c.o ./lib/citro3d/source/
maths/mtx_lookat.c.o ./lib/citro3d/source/maths/mtx_multiply.c.o ./lib/citro3d/source/maths/mtx_multiplyfvec3.c.o ./lib/citro3d/source/maths/mtx_multiplyfvec4.c.o ./lib/citro3d/source/maths/mtx_ortho.
c.o ./lib/citro3d/source/maths/mtx_orthotilt.c.o ./lib/citro3d/source/maths/mtx_persp.c.o ./lib/citro3d/source/maths/mtx_perspstereo.c.o ./lib/citro3d/source/maths/mtx_perspstereotilt.c.o ./lib/citro3
d/source/maths/mtx_persptilt.c.o ./lib/citro3d/source/maths/mtx_rotate.c.o ./lib/citro3d/source/maths/mtx_rotatex.c.o ./lib/citro3d/source/maths/mtx_rotatey.c.o ./lib/citro3d/source/maths/mtx_rotatez.
c.o ./lib/citro3d/source/maths/mtx_scale.c.o ./lib/citro3d/source/maths/mtx_translate.c.o ./lib/citro3d/source/maths/mtx_transpose.c.o ./lib/citro3d/source/maths/quat_crossfvec3.c.o ./lib/citro3d/sour
ce/maths/quat_fromaxisangle.c.o ./lib/citro3d/source/maths/quat_frommtx.c.o ./lib/citro3d/source/maths/quat_frompitchyawroll.c.o ./lib/citro3d/source/maths/quat_lookat.c.o ./lib/citro3d/source/maths/q
uat_multiply.c.o ./lib/citro3d/source/maths/quat_pow.c.o ./lib/citro3d/source/maths/quat_rotate.c.o ./lib/citro3d/source/maths/quat_rotatex.c.o ./lib/citro3d/source/maths/quat_rotatey.c.o ./lib/citro3
d/source/maths/quat_rotatez.c.o ./lib/citro3d/source/mtxstack.c.o ./lib/citro3d/source/proctex.c.o ./lib/citro3d/source/renderqueue.c.o ./lib/citro3d/source/tex3ds.c.o ./lib/citro3d/source/texenv.c.o 
./lib/citro3d/source/texture.c.o ./lib/citro3d/source/uniforms.c.o ./port/src/tgfx_resid.c.o 
NOTE      host: no longer a strong global symbol: g_cfg_bake g_cfg_bake_mesh g_cfg_bake_swz g_cfg_bake_textures g_cfg_fogclamp g_cfg_mpflip g_cfg_nativedrawprobe g_cfg_nativepoint g_tgfx_pending_bake_
key tgfx_bake_meshes_active tgfx_bake_meshes_close tgfx_bake_meshes_dump tgfx_bake_meshes_key tgfx_bake_meshes_open tgfx_bake_meshes_read tgfx_bake_textures_active tgfx_bake_textures_close tgfx_bake_t
extures_close_swz tgfx_bake_textures_open tgfx_bake_textures_open_swz tgfx_bake_textures_read tgfx_bake_textures_read_swz tgfx_bake_textures_swz_active tgfx_bake_textures_swz_info 
DIFFERS    host  objects: ./ai.o ./aistand.o ./audio.o ./camera.o ./cart.o ./cinecam.o ./fx.o ./geometry.o ./onscrn.o ./particle.o ./port_config.o ./port_input.o ./port_os_shim.o ./port_tgfx_common.o 
./port_tgfx_gl.o ./port_turok_env.o ./port_turok_gfx.o ./port_voice_soft.o ./romstruc.o ./scene.o ./tengine.o ./textload.o ./tsnd_csplayer.o ./tsnd_env.o ./tsnd_seqplayer.o ./tsnd_sndplayer.o  linked:
DIFF
           only in base: ./port_tgfx_meshbake.o ./port_tgfx_texbake.o 
           only in work: ./port_tgfx_resid.o 
(exit 1)
```

### tools/audio_ab.sh --bin /tmp/kilo/out_ev2/turok --pack /tmp/kilo/vp_q15/voices.pak --out /tmp/kilo/ev2_audio_ab

```
== warp 0 fakeinput 7
test vs ref: aligned lag +10 ms (corr 0.914), span 30.0 s
  overall   ref -33.32 dB  test -33.09 dB  diff +0.22 dB
  windows   mean +0.16 dB  std 1.16  worst 8.19
  bands     50-250Hz +0.39  250-500Hz +0.04  500-1000Hz -0.03  1000-2000Hz -0.10  2000-4000Hz -0.02  4000-11000Hz -0.01
== warp 2000 fakeinput 7
test vs ref: aligned lag +10 ms (corr 0.861), span 30.0 s
  overall   ref -31.20 dB  test -30.90 dB  diff +0.30 dB
  windows   mean +0.29 dB  std 0.48  worst 2.23
  bands     50-250Hz +0.41  250-500Hz +0.10  500-1000Hz -0.01  1000-2000Hz -0.04  2000-4000Hz -0.24  4000-11000Hz -0.58
== warp 4000 fakeinput 7
test vs ref: aligned lag +10 ms (corr 0.981), span 30.0 s
  overall   ref -26.17 dB  test -26.17 dB  diff -0.01 dB
  windows   mean +0.12 dB  std 0.54  worst 2.79
  bands     50-250Hz -0.04  250-500Hz +0.09  500-1000Hz -0.01  1000-2000Hz +0.01  2000-4000Hz -0.02  4000-11000Hz -0.03
== warp 6000 fakeinput 7
test vs ref: aligned lag +10 ms (corr 0.971), span 30.0 s
  overall   ref -24.78 dB  test -24.72 dB  diff +0.06 dB
  windows   mean +0.21 dB  std 0.60  worst 3.60
  bands     50-250Hz +0.27  250-500Hz -0.02  500-1000Hz +0.05  1000-2000Hz -0.11  2000-4000Hz +0.10  4000-11000Hz -0.08
== warp 8000 fakeinput 7
test vs ref: aligned lag +10 ms (corr 0.832), span 30.0 s
  overall   ref -26.20 dB  test -26.26 dB  diff -0.07 dB
  windows   mean -0.07 dB  std 0.49  worst 3.06
  bands     50-250Hz -0.07  250-500Hz +0.14  500-1000Hz +0.21  1000-2000Hz -0.06  2000-4000Hz -0.01  4000-11000Hz +0.06
== warp 0 fakeinput 5
test vs ref: aligned lag +0 ms (corr 0.776), span 30.0 s
  overall   ref -20.96 dB  test -20.80 dB  diff +0.16 dB
  windows   mean +0.26 dB  std 1.29  worst 11.25
  bands     50-250Hz -0.04  250-500Hz -0.09  500-1000Hz -0.01  1000-2000Hz +0.07  2000-4000Hz +0.09  4000-11000Hz -0.09
== warp 2000 fakeinput 5
test vs ref: aligned lag +0 ms (corr 0.817), span 30.0 s
  overall   ref -21.30 dB  test -21.38 dB  diff -0.08 dB
  windows   mean +0.08 dB  std 1.27  worst 11.04
  bands     50-250Hz -0.14  250-500Hz +0.06  500-1000Hz -0.12  1000-2000Hz -0.01  2000-4000Hz -0.07  4000-11000Hz -0.19
== warp 4000 fakeinput 5
test vs ref: aligned lag +10 ms (corr 0.944), span 30.0 s
  overall   ref -25.32 dB  test -25.40 dB  diff -0.08 dB
  windows   mean +0.14 dB  std 0.80  worst 3.27
  bands     50-250Hz -0.06  250-500Hz -0.36  500-1000Hz -0.54  1000-2000Hz -0.05  2000-4000Hz -0.14  4000-11000Hz -0.18
== warp 6000 fakeinput 5
test vs ref: aligned lag +10 ms (corr 0.965), span 30.0 s
  overall   ref -19.02 dB  test -19.00 dB  diff +0.02 dB
  windows   mean +0.08 dB  std 0.53  worst 3.60
  bands     50-250Hz +0.12  250-500Hz +0.03  500-1000Hz +0.02  1000-2000Hz -0.03  2000-4000Hz -0.09  4000-11000Hz +0.02
== warp 8000 fakeinput 5
test vs ref: aligned lag +0 ms (corr 0.899), span 30.0 s
  overall   ref -23.01 dB  test -23.00 dB  diff +0.01 dB
  windows   mean +0.10 dB  std 0.91  worst 4.75
  bands     50-250Hz -0.06  250-500Hz -0.00  500-1000Hz -0.04  1000-2000Hz -0.08  2000-4000Hz -0.11  4000-11000Hz -0.07
(exit 0)
```

### divpar.sh (scratch script used in 4.2)

```
#!/usr/bin/env bash
# divpar.sh BIN OUT "WARPS" TICKS — run BIN at TUROK_TICK_DIV=1,2,3,4 for TICKS logic ticks each and
# compare the per-tick [statehash] stream (present index p= stripped) of DIV N against DIV 1.
BIN=$1; OUT=$2; WARPS=$3; TICKS=${4:-300}; ROOT=/tmp/kilo/wt_p2
mkdir -p "$OUT"
for w in $WARPS; do
  for d in 1 2 3 4; do
    P=$((TICKS*d))
    env -u DISPLAY TUROK_CARTDATA=$ROOT/src/PR/cartdata.dat TUROK_ROM=$ROOT/baserom.us.v12.z64 TUROK_WIN_W=640 TUROK_WIN_H=480 \
      TUROK_FPS=0 TUROK_TICK_FPS=0 TUROK_TICK_DIV=$d TUROK_STATEHASH=1 TUROK_WARP=$w TUROK_PAK=$OUT/w$w.d$d.pak \
      TUROK_MAX_FRAMES=$((P+20)) timeout 600 "$BIN" 2>&1 >/dev/null | grep -a '^\[statehash\]' | sed 's/ p=[0-9]*//' | head -n $TICKS > $OUT/w$w.d$d.hash
  done
  line="warp $w:"
  for d in 2 3 4; do
    n1=$(wc -l < $OUT/w$w.d1.hash); nd=$(wc -l < $OUT/w$w.d$d.hash)
    if cmp -s $OUT/w$w.d1.hash $OUT/w$w.d$d.hash; then line="$line DIV$d=SAME($nd)"
    else first=$(diff $OUT/w$w.d1.hash $OUT/w$w.d$d.hash | grep -m1 '^[<>]' | sed 's/.*gf=\([0-9]*\).*/gf=\1/'); line="$line DIV$d=DIFF(first $first; $n1/$nd)"; fi
  done
  echo "$line"
done
```
