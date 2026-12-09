# Merge evidence: perf/o3ds-60fps (82cfbdd) into master (d22efb3)

Closes the "Evidence missing" gaps of the merge-review gate
(`reverse-pr-merge-master-20261208-221517.log`). All output below was produced on 2026-12-08 on the
host (GCC host build, devkitARM 15.2.0 for the 3DS side). The 3DS device was not contacted. Output is
trimmed to the verdict lines. Two fix commits (tgfx_tex_create NULL texels, turok_align comment +
check script) sit on top of 82cfbdd; the head used for the golden/audio runs is noted per section.

Scope of "unchanged" / "identical" claims for the default build: identical on the PC default build; the
3DS has a documented realstep deviation (owner decision 2026-12-09, see "Owner decisions" below).

## 1a. Host golden captures, d22efb3 vs 82cfbdd

Both built with `GFX=egl tools/build_port.sh` (unique `TUROK_OUT`, ROM and cartdata symlinked), captured with
`tools/golden_capture.sh --no-build --bin <turok> --out <dir>` (16 scenes), compared with `cmp`.

```
fx6000 fxglare fxtocolor fxtotrans map particles pause pflame sun tint title
w0-nohud w0 w2000 w6000 w8000   -> 16/16 IDENTICAL (cmp, byte for byte)
```

No scene differs, so no `ppm_ab` numbers are needed. The same 16/16 holds for the final head
(bc571eb, after the `tgfx_tex_create` fix), so that fix does not change host output.
Caveat: these goldens use `TUROK_TICK_FPS=0`, i.e. no render-only frames and no realstep; see 1f.

## 1b. `CONFIGS="3ds host" tools/verify_identical.sh` on the cleanup commits

Each commit X was checked out in a scratch worktree and compared with X^ (the script compares BASE_REF
with the working tree), using this branch's copy of the script so the flags are the same.

```
=== b0e5b05 (base b0e5b05^)  gl/NN_*.inc split
IDENTICAL  3ds (218 objects + linked binary)
IDENTICAL  host (218 objects + linked binary)
=== 1393dcf (base 1393dcf^)  comment pass part 1
IDENTICAL  3ds (218 objects + linked binary)
IDENTICAL  host (218 objects + linked binary)
=== 6c80bad (base 6c80bad^)  comment pass part 2
IDENTICAL  3ds (218 objects + linked binary)
IDENTICAL  host (218 objects + linked binary)
```

## 1c. Census gates (3DS ELF built with `make -f Makefile.3ds BUILD=/tmp/b3ds_ev all`)

```
tools/pristine_census.sh   -> TOTAL 617 files ... ; WITHIN BUDGET
tools/gbi_census.sh        -> CLEAN: no game TU emits a GBI command in the native build
NM=/opt/devkitpro/devkitARM/bin/arm-none-eabi-nm tools/check_no_fast3d.sh /tmp/b3ds_ev/turok.elf
                           -> check_no_fast3d: PASS - no rasteriser linked; residue matches the 12-function contract
```

## 1d. `tools/test_matreg.c`

Built per its header comment: `cc -O1 -I port/src tools/test_matreg.c -o /tmp/test_matreg`.

```
draws=800000 mismatches=0 max_registry=1391      (exit 0)
```

## 1e. Audio heap headroom (temporary instrumentation, not committed)

A one-line `dprintf` of `hp.cur - hp.base` against `AUDIO_HEAP_SIZE` after `turokVoiceSetup`, at the end of
`initAudio`, host `GFX=egl` build, 60 frames. `audio_voices 1` used a real voice pack built with
`tools/build_voicepack.sh` from the retail ROM (the pack loaded: "243 samples (1388 KB)").

| tree | audio_voices | used | AUDIO_HEAP_SIZE | headroom |
|---|---|---|---|---|
| d22efb3 | 0 | 281776 | 299008 | 17232 |
| d22efb3 | 1 (no such mode on base; same value) | 281776 | 299008 | 17232 |
| 82cfbdd | 0 | 282928 | 299008 | 16080 |
| 82cfbdd | 1 (pack loaded) | 282928 | 299008 | 16080 |

The range costs 1152 bytes of heap (the `ALEnvMixer` growth, matching the reviewer's ~1.1 KB estimate).
Headroom on 82cfbdd is 16080 bytes, above the ~8 KB threshold, so `AUDIO_HEAP_SIZE` is NOT changed.
The voice-mode setup allocates nothing from the libaudio heap. This is the host figure; the heap layout is
the same code on the 3DS, but the number was not measured there.
Not done: a base-versus-head audio WAV comparison (`tools/audio_ab.sh`), since `TUROK_AUDIO_LOCKSTEP` is
not on base.

## 1f. dettick / statehash determinism

`tools/dettick_ab.sh` exists only inside the range, so base vs head is impossible. Head-vs-head (the same
binary twice, as the tool documents) proves the mode is deterministic:

```
tools/dettick_ab.sh /tmp/ev_out_head2/turok /tmp/ev_out_head2/turok     (head = bc571eb)
dettick: warp 0: hash=SAME(300 lines) frame=SAME
dettick: warp 2000: hash=SAME(300 lines) frame=SAME
dettick: warp 6000: hash=SAME(300 lines) frame=SAME
dettick: IDENTICAL
```

Note the tool forces realstep off on the host (`DETTICK_ON()`), so it says nothing about realstep.

## 2. Small fixes (separate commits)

- `2840147` GL `tgfx_tex_create`: `if (!texels) return TGFX_NULL;` after the dedup block; contract documented
  at the prototype in `port/include/turok_gfx.h`. Host goldens re-captured: 16/16 identical to d22efb3.
- `bc571eb` `port/include/turok_align.h` comment corrected (scene.c:516, geometry.c:2863/2935,
  wallcoll.c:30-31 touch byte-parsed buffers) and `tools/check_unaligned_stores.sh` added. It recompiles
  those TUs with the exact Makefile.3ds command plus `-g`, disassembles with `--inlines`, and fails on
  ldm/stm/ldrd/strd/vldr/vstr/vldm/vstm/vld1/vst1 at those lines (or if a site yields no instructions).
  The matcher was checked to flag an `ldmia` sample line.

```
$ tools/check_unaligned_stores.sh /tmp/b3ds_ev
ok    src/PR/tengine/geometry.c:2863: 2 insns, mem ops: 1 str
ok    src/PR/tengine/geometry.c:2935: 3 insns, mem ops: 1 str
ok    src/PR/tengine/scene.c:516: 15 insns, mem ops: 5 ldr 5 str
ok    src/PR/tengine/wallcoll.c:30: 3 insns, mem ops: 3 str
ok    src/PR/tengine/wallcoll.c:31: 6 insns, mem ops: 3 ldr 3 str
check_unaligned_stores: PASS
```

This is objdump output (not hand-decoding) for one compiler configuration (GCC 15.2.0, `-O2`). The
script is not wired into another gate; run it after any toolchain bump.

## Gate fixes after reverse-pr-merge-master-20261209-112317 (FAIL), 2026-12-09

Four commits on dba4306, one per finding. Host GCC, devkitARM GCC 15.2.0; no device contact.

1. `2f76e0e` voicepack validator (the blocker). `turokVoiceFrames` computes in 64 bits; `turokVoicePackOpen`
   requires each part's count to be the one its loop gives (non-zero, <= nsamples), the parts' frames to
   add up to exactly `dataBytes` (64-bit sum), every sample's data to lie inside the file after the index,
   in index order, without overlap, ending below 4 GiB, and `totalSamples` to match. The loop test no
   longer wraps on `loopStart + 16`. Malformed packs are still rejected with the documented code (-4 for
   parts/data) and not used. `tools/test_voicepack.sh [voices.pak]` (ASan/UBSan when available) also
   checks that every part of an accepted pack lies inside the file. Against the dba4306 header, 8 rows
   fail, the reviewer's wrap case among them (`rc=0`).

```
$ tools/test_voicepack.sh /tmp/kilo/ahw_vp/voices.pak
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
ok   real pack /tmp/kilo/ahw_vp/voices.pak: 243 samples, 1421448 bytes, rc=0
ok   real pack minus its last byte                    rc=-4 (want -4)
test_voicepack: PASS
```

2. `27881d7` realstep floor: see the realstep owner-decision section (new rows and mutations there).

3. `53d0729` `tools/check_unaligned_stores.sh` now covers all 21 constant-size `turok_memcpy_unaligned`
   sites. Sites are found in the source by name and matched to their function through objdump's
   `inlined by <file>:<line> (<fn>)` markers, so line drift needs no edit; `SITES` lists `<file> <function>`
   per call and the gate fails if the source and the list disagree. A multi-word/dual/VFP/NEON load fails
   unless sp- or pc-based; such a store fails unless sp-based or into a named object (`&local`). Every
   site loads the byte-parsed side with single `ldr` and stores a buffer destination with single `str`;
   the `stmia` at the 16 named-destination sites writes the aligned stack local (e.g. map.c:133
   `add ip, sp, #12` ... `stmia ip!, {r0, r1, r2}`), and the `vldr`s are `[sp, #..]` reads of that local.
   No site is unsafe. Checked to fail on a scalarised struct copy at map.c:133 (`vldr s14, [r1, #8]`
   from the corner pointer), a dropped `SITES` row and synthetic `ldmia`/`ldrd`/`stmia`-to-buffer lines,
   and to pass with map.c shifted by two lines. Limit: a load the compiler merges into another line's
   code (CSE) is attributed to that line; the one such case (wallcoll.c:30, loads shared with line 26)
   reuses `turok_rd_f32`'s single `ldr`s.

```
$ tools/check_unaligned_stores.sh /tmp/kilo/b3ds_gatefix2        (fresh 3DS build of 515ffeb)
ok    src/PR/tengine/geometry.c:2837 (CGeometry__MorphInc, dest buffer): 2 insns, mem ops: 1 str 
ok    src/PR/tengine/geometry.c:2909 (CGeometry__Morph, dest buffer): 3 insns, mem ops: 1 str 
ok    src/PR/tengine/map.c:133 (DoRevealMap, dest named): 6 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:134 (DoRevealMap, dest named): 5 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:135 (DoRevealMap, dest named): 5 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:708 (DoDrawMap, dest named): 6 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:730 (DoDrawMap, dest named): 8 insns, mem ops: 4 ldr 1 stmia 2 vldr 
ok    src/PR/tengine/map.c:805 (DoDrawMap, dest named): 9 insns, mem ops: 4 ldr 1 stmia 3 vldr 
ok    src/PR/tengine/map.c:806 (DoDrawMap, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:663 (CGameRegion__GetGroundNormal, dest named): 6 insns, mem ops: 3 ldr 1 stmia 1 str 
ok    src/PR/tengine/romstruc.c:664 (CGameRegion__GetGroundNormal, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:665 (CGameRegion__GetGroundNormal, dest named): 6 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:749 (CGameRegion__GetGroundHeight, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:894 (CGameRegion__GetGroundIntersection, dest named): 6 insns, mem ops: 4 ldrne 1 stmiane 
ok    src/PR/tengine/romstruc.c:3212 (CGameObjectInstance__CalculateOrientationMatrix, dest named): 9 insns, mem ops: 6 ldr 2 stmia 
ok    src/PR/tengine/scene.c:516 (CScene__WarpPointsReceived, dest buffer): 15 insns, mem ops: 5 ldr 5 str 
ok    src/PR/tengine/unicol.c:720 (CCollide__IntersectCylinder, dest named): 7 insns, mem ops: 3 ldr 1 stmia 2 vldr 
ok    src/PR/tengine/wallcoll.c:30 (CLine__Construct, dest buffer): 3 insns, mem ops: 3 str 
ok    src/PR/tengine/wallcoll.c:31 (CLine__Construct, dest buffer): 6 insns, mem ops: 3 ldr 3 str 
ok    src/PR/tengine/wradcol.c:77 (CWallRadiusCollision2__Recurse, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/wradcol.c:78 (CWallRadiusCollision2__Recurse, dest named): 4 insns, mem ops: 3 ldr 1 stmia 
check_unaligned_stores: PASS
```

4. `515ffeb` material lookup table: a static assert ties `MAX_NAT_MATS_HARD` (4096) to the table's 0xFFFE
   index limit, and `c3d_matreg_rebuild` drops the table (linear-scan fallback) for any larger capacity.
   With the 4096 ceiling the check folds away (see verify_identical below).

`VERIFY_DIR=/tmp/kilo/verify_gatefix tools/verify_identical.sh dba4306` (work tree = 515ffeb):

```
DIFFERS    3ds  objects: ./port/src/os_shim.c.o ./port/src/tgfx_c3d.c.o ./port/src/turok_voice.c.o ./port/src/voice_3ds.c.o ./port/src/voice_soft.c.o  linked:DIFF
DIFFERS    host  objects: ./port_os_shim.o ./port_turok_voice.o ./port_voice_soft.o  linked:DIFF
```

Each difference is intended: `os_shim` (`osViSwapBuffer`, the inlined realstep step); `turok_voice`
(`turokVoiceSetup`, the inlined validator); `voice_soft` (`enterPart`, `softVoiceFrame`) and `voice_3ds`
(`turokVoiceFrame`): the 64-bit `turokVoiceFrames` and the non-wrapping loop test inlined through
`turokVoicePackPart`; `tgfx_c3d` (3DS only): one compare in `c3d_native_stage_mat` with its operands
swapped (`cmp r2, r1; bcc` -> `cmp r1, r2; bhi`, same condition), the new capacity check folded away.
Every other object is identical. The voice objects run only with `audio_voices 1` (default 0); the
PC default build runs realstep only with `realstep 1`.

Host goldens, `GFX=egl` builds of dba4306 and 515ffeb, `tools/golden_capture.sh --no-build`: 16/16 scenes
byte-identical (`cmp`). Gates on 515ffeb: `check_hwi_sites` PASS (96 marker lines, ceiling 96),
`gbi_census` CLEAN, `check_no_fast3d` PASS on the fresh 3DS ELF, `pristine_census` WITHIN BUDGET,
`test_realstep` PASS, `test_voicepack` PASS, `make -f Makefile.3ds` builds `turok.3dsx`.

## Still open (not closable here)

- No Old-3DS hardware captures (texture residency, VBO retention, right-eye command-list replay, both
  eyes and the 3D slider); the device was off limits. The `.pica` vs `tgfx_native_shbin.h` match was not checked.
- No base-vs-head audio capture.
- No combined-branch frame check beyond the host goldens (which are 3DS-neutral by construction).

## Owner decisions

### Realstep (`port/src/os_shim.c`, `osViSwapBuffer`, commits 1594a35 f43c70f 3bbb27e)

Current: on the 3DS realstep is on by default; each logic step writes the measured field count f (2-8;
a gap under 2 fields steps 2 and carries the overshoot as debt, see "Gate fixes" item 2; above 8 treated
as a hitch -> 2) into all four of `n_fields n_l_fields n_ll_fields n_lll_fields`. Then
`CALC_FRAMERATE` (`tengine.c:3862`) = `max(min, (sum + 2 - max4) / 3)` returns exactly f. Effect: game
time tracks wall time down to the cap (the commit measured 63 % game speed at ~12 fps with the original
smoothing), but an isolated 3-8 field frame gives a step of f (frame_increment up to 2.0, four times
normal) instead of being discarded, and every step is exact and uneven. That is where exact-equality and
one-shot timers (regeneration, respawn, warp) have broken before.

Reviewer's alternative: write only `n_fields = f` and shift the history first, as `sched.c:617-620` did on
the N64 (`n_lll=n_ll; n_ll=n_l; n_l=n_fields; n_fields=f`). Steady state at 2 fields: an isolated slow frame f
gives `(f+2+2+2+2-f)/3 = 2` (integer), so the outlier is dropped, the step stays normal, and the lost time
is not made up (game runs slow during isolated hitches). Sustained slowness converges after ~2 frames
(f,f,2,2 -> `(f+6)/3`; f=6 gives 4, not 6) and only fully tracks when slow for four frames in a row, so
it under-steps at a steady ~12 fps, which is the 63 % speed the current code was written to fix.
Options: keep (document as a deliberate deviation, ask for an Old-3DS soak < 20 fps covering respawn,
warp, enemy regeneration, plus a host test feeding a scripted field sequence such as 2,2,6,2,8,2), or
switch to history-shift (N64-faithful, slower under sustained load), or clamp per-step f (e.g. <= 4) as a
middle road.

Decision (owner, 2026-12-09): **keep**. Game time stays wall-clock under load and frames drop; no
N64-style slowdown; a gap over 8 fields is a discontinuity (step 2, time dropped). Deviation from the N64
documented here and in `port/include/turok_realstep.h`.

Host test: the per-step computation moved out of `osViSwapBuffer` into
`port/include/turok_realstep.h` (`turok_realstep_fields`, static inline; os_shim.c calls it), and
`tools/test_realstep.sh` builds `tools/test_realstep.c` against that header plus the engine's own
`CALC_FRAMERATE`, `REFRESHES_TO_FRAME_INC`, `FRAME_FPS`, `max` and `MAX`, extracted from tengine.c /
defs.h / gu.h on every run. It asserts per step that `nNextFields` equals the measured whole fields
floored at 2 (or 2 for a gap over 8), that total game fields equal total wall fields minus what hitches
drop (exact for integer gaps, within one field for 600 fractional gaps via the carry), and that
`frame_increment` never exceeds `REFRESHES_TO_FRAME_INC(8, hz)`. Both 60 and 50 Hz.

```
$ tools/test_realstep.sh            (head, after the gate fix 27881d7)
uneven 2,2,6,2,8,2                 @60Hz  steps=6   wall=  22.00 game=   22 (game/wall 1.000)  max frame_increment 2.00 (cap 2.00)
uneven 2,2,6,2,8,2                 @50Hz  steps=6   wall=  22.00 game=   22 (game/wall 1.000)  max frame_increment 2.40 (cap 2.40)
sustained 6,6,6,6                  @60Hz  steps=8   wall=  48.00 game=   48 (game/wall 1.000)  max frame_increment 1.50 (cap 2.00)
sustained 6,6,6,6                  @50Hz  steps=8   wall=  48.00 game=   48 (game/wall 1.000)  max frame_increment 1.80 (cap 2.40)
12-field hitch 2,2,12,2,2          @60Hz  steps=5   wall=  20.00 game=   10 (game/wall 0.500)  max frame_increment 0.50 (cap 2.00)
12-field hitch 2,2,12,2,2          @50Hz  steps=5   wall=  20.00 game=   10 (game/wall 0.500)  max frame_increment 0.60 (cap 2.40)
1 s hitch (60 fields)              @60Hz  steps=5   wall=  68.00 game=   10 (game/wall 0.147)  max frame_increment 0.50 (cap 2.00)
1 s hitch (60 fields)              @50Hz  steps=5   wall=  68.00 game=   10 (game/wall 0.147)  max frame_increment 0.60 (cap 2.40)
cap edge 8,9,8                     @60Hz  steps=3   wall=  25.00 game=   18 (game/wall 0.720)  max frame_increment 2.00 (cap 2.00)
cap edge 8,9,8                     @50Hz  steps=3   wall=  25.00 game=   18 (game/wall 0.720)  max frame_increment 2.40 (cap 2.40)
1-field steps (logic > 30 Hz) FLOOR @60Hz  steps=6   wall=   6.00 game=   12 (game/wall 2.000)  max frame_increment 0.50 (cap 2.00)
1-field steps (logic > 30 Hz) FLOOR @50Hz  steps=6   wall=   6.00 game=   12 (game/wall 2.000)  max frame_increment 0.60 (cap 2.40)
jitter 2.0-7.5 fields x600         @60Hz  steps=600 wall=2864.91 game= 2864 (game/wall 1.000)  max frame_increment 2.00 (cap 2.00)
jitter 2.0-7.5 fields x600         @50Hz  steps=600 wall=2864.91 game= 2864 (game/wall 1.000)  max frame_increment 2.40 (cap 2.40)
alternating 1.98/2.02 x600         @60Hz  steps=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.50 (cap 2.00)
alternating 1.98/2.02 x600         @50Hz  steps=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.60 (cap 2.40)
alternating 1.5/3.0 x600           @60Hz  steps=600 wall=1350.00 game= 1350 (game/wall 1.000)  max frame_increment 0.75 (cap 2.00)
alternating 1.5/3.0 x600           @50Hz  steps=600 wall=1350.00 game= 1350 (game/wall 1.000)  max frame_increment 0.90 (cap 2.40)
test_realstep: PASS
```

Mutations of `turok_realstep_fields` that the test must catch (each fails): the pre-fix floor `f >= 1`
(the alternating rows run 25 % / 11 % fast, 4 failures), clamping a 9+ field gap to 8 instead of
treating it as a hitch (18), dropping the carry (fractional jitter loses ~10 % game time, 4), floor
without negative carry (2), unclamped debt (2).

Reading the numbers: hitches lose their time by design (the 12-field and 1 s rows), and `CALC_FRAMERATE`'s
floor of 2 means a logic step shorter than 2 fields still advances 2. An isolated short gap is repaid
by the next ones (the alternating rows track wall time); sustained sub-2 gaps keep at most 2 fields of
debt, so the 1-field row runs game time at 2x wall. Realstep cannot slow logic that ticks faster than 30 Hz; that only arises with `tick` above 30,
or with `tick 0` and a present cap above 30 (`fps 60` / `fps 0` in turok.cfg) on a scene that renders
faster than 30 fps. The 3DS defaults (`fps 30`, `tick 0`) and the soak setting (`fps 60`, `tick 30`)
pace logic at 2 fields, so a measured gap can still land a hair under 2 by timer jitter; before the
floor fix that step measured 1 and the next 3 (2, 3 after `CALC_FRAMERATE`), now both step 2. The jitter row is the case the reviewer worried about: uneven 2-7.5 field steps, game time within
one field of wall time over 600 steps, and frame_increment at most 2.0 (four times normal) at 60 Hz.

verify_identical for the refactor (base eb61f35): `IDENTICAL 3ds (223 objects + linked binary)`;
`DIFFERS host objects: ./port_os_shim.o`, register allocation only (99 changed lines, all in the inlined
block, 4 bytes shorter; same operations, same stores to `s_carry` and the four field counts). It is a pure
refactor: the function body is the removed statements verbatim with `s_carry` passed by pointer, and the
host path runs only with `realstep 1` (off by default on the PC). The shipped 3DS binary is identical.
Old-3DS soak below 20 fps: see "Appliance soak, harness v4" under the hardware evidence (respawn and
warp covered; enemy regeneration not specifically exercised; the run predates the realstep floor fix).

### Harness call sites in master engine source

Decision (owner, 2026-12-09): **Option A**, kept on master as compiled-out profiling markers, cleaned up.
This is a documented exception to the CLAUDE.md rule that harness code stays on `hw-soak`: the tree
carries only the marker lines and the header; every hook definition stays in the harness overlay.

- `port/include/turok_hwinstr.h` is the only harness surface. Vocabulary: `HWI_ZONE_BEGIN(z)` /
  `HWI_ZONE_END(z)` (inclusive wall time, zones nest LIFO), `HWI_COUNT(c, n)`, `HWI_MARK(m, p)`. Outside a
  harness build (`PLATFORM_3DS && TUROK_HW_HARNESS`) each marker is `((void)<enum constant>)`: the zone
  name is still checked and no code is generated. Per-draw zones (`mat vbo apply dcall`) also need
  `TUROK_HW_FINE`, decided in the header so a coarse harness build makes no call for them.
- Removed from engine/port source: every `#if ... TUROK_HW_HARNESS` block (tengine.c sim/simB/simR/simT/
  simC/simG/simM and the `[campos]` snprintf, geometry.c drawp/draws/texr/texd, textload.c texdec,
  tgfx_common.c stage, os_shim.c, turok_gfx.c, audio_3ds.c `[hwphase]`, input.c) and the four
  wrapper-and-rename blocks (`CCartCache__BlockReceived`, `CTextureLoader__LoadTexture`,
  `COnScreen__Draw`, `CScene__DrawEnvironment`): the first two now open/close a zone in their own body
  (neither has an early return), the last two are bracketed at their single call site.
- Moved to the overlay as plain hunks (behaviour knobs, not markers): the harness `.ppm.log` capture
  path (turok_gfx.c), the per-poll fake-input re-read (input.c), and the `[gbitex]` texture-change
  census (textload.c; it needs a dozen locals, so it is not a marker).
- Line shifts: `tools/check_unaligned_stores.sh` sites moved (geometry.c 2863/2935 -> 2837/2909;
  PASS on the new build), and `turok_align.h` now names the files and points at that script for the
  line numbers, which also clears the pre-existing `pristine_census` fileline over-budget on that header.
- Gate: `tools/check_hwi_sites.sh` fails if `TUROK_HW_HARNESS` or a hook name (`plat3dsHw*`,
  `plat3dsTick`) appears in any tracked source file other than the header, if a line holds two markers,
  if a zone is opened but not closed in its file, or if the marker-line count exceeds its ceiling (96,
  the count at this change; lower it when sites go).

```
$ VERIFY_DIR=/tmp/kilo/verify_hwi tools/verify_identical.sh        (base 082727e, work = this change)
IDENTICAL  3ds (223 objects + linked binary)
IDENTICAL  host (223 objects + linked binary)
$ tools/check_hwi_sites.sh
check_hwi_sites: PASS - 96 marker lines in 12 files (ceiling 96); TUROK_HW_HARNESS only in port/include/turok_hwinstr.h
$ tools/gbi_census.sh | tail -1
CLEAN: no game TU emits a GBI command in the native build
$ NM=.../arm-none-eabi-nm tools/check_no_fast3d.sh /tmp/kilo/b3ds_hwi/turok.elf | tail -1
check_no_fast3d: PASS — no rasteriser linked; residue matches the 12-function contract
$ tools/pristine_census.sh | tail -1
WITHIN BUDGET
$ tools/check_unaligned_stores.sh /tmp/kilo/b3ds_hwi | tail -1
check_unaligned_stores: PASS
```

Harness overlay: `harness_overlay_v4.diff` (scratch, not in the tree) replaces v3. The hook definitions
are one new file, `port/src/hw_harness.c`, compiled as a game TU by one added Makefile.3ds rule (the
`[campos]` mark reads `CEngineApp`; the file therefore avoids `<3ds.h>` and takes ticks from
`plat3dsTick()` in sys_3ds.c). Zones keep the old semantics: each END adds its own inclusive interval,
so same-zone nesting counts as before; an unbalanced END logs `[hwzone]` once. `git apply` on this
commit plus `TUROK_HW_HARNESS=1 make -f Makefile.3ds ... hw-3dsx` builds with and without
`TUROK_HW_FINE`. Every format string the v3 harness and the removed in-tree blocks printed
(`[hwtime]` x2, `[campos]`, `[gbitex]`, `[hwphase]`, `[hwlog]`, `[hw]`, the `# hw_ring:` / `# hw_blk:`
dump headers and CSV column line, `done tick=`) is byte-identical in v4; `[hwphase]` stays muted as in v3
(`-DTUROK_HW_PHASELOG` prints it). Not run on hardware (device off limits in this pass).

## Old 3DS hardware evidence (appliance, stereo on, harness builds; 2026-12-08/09)

- **Texture residency under stress** (`TEXPOOL_STRESS=1`: every evictable texture not used this frame is evicted every frame), perf/o3ds-60fps 9e7d840, standing camera, capture frame 600:
  - warp 2000: capture IDENTICAL to the normal build; `[memw] evicted=30581 untex=0 texOOM=0 regFail=0`.
  - warp 4008: capture IDENTICAL to the normal build; `[memw] evicted=23897 untex=0 texOOM=0 regFail=0`.
- **Right-eye command-list replay (item 33)**, standing captures (pre-cleanup build with the A/B arms, 2026-12-08): left eye base vs replay IDENTICAL; right eye replay vs per-draw path with the same math IDENTICAL; right eye old path vs replay mae 0.012, 0.004 % of pixels over threshold, max delta 16 (rounding).
- **15-min intro→attract soak** on 82cfbdd (audio_voices 1): every `[memw]` line texOOM=0, untex=0, regFail=0, mainBigKB ≥ 4255; paired timedemo vs a91f5fc: cpu +0.12 ms, standing capture IDENTICAL.
- **Shader binary**: `picasso tgfx_native.v.pica` + `bin2s -H` reproduces the committed `tgfx_native_shbin.h`; the Makefile assembles the shipped shader from the `.pica` source on every build.
- **Not covered**: mono (3D slider down) captures — slider position is physical; owed to the owner's look-test.

### Appliance soak, harness v4 (2026-12-09)

perf/o3ds-60fps dba4306 plus the harness overlay `harness_overlay_v4.diff` (scratch:
`/tmp/claude-1000/s/811053539113/scratchpad/harness_overlay_v4.diff`, not in the tree), Old 3DS appliance,
`fps 60` / `tick 30`, realstep on (3DS default), stereo on. Logs: `/tmp/turok_hw_o3v4_<warp>/logs/`
(`boot_cycle1.log`, `hw_ring.csv.log`, `hw_blk.csv.log`). Harness verdict SOAK_OK for all three runs;
no `WATCHDOG` (stall) line in any log; every `[memw]` line has texOOM=0 evOOM=0 untex=0 regFail=0.

| warp | fakeinput | time | resets in the boot log | `[memw]` lines | min mainBigKB | min linFreeKB | presents over 50 ms (< 20 fps), of sampled |
|---|---|---|---|---|---|---|---|
| 2000 | 7 | 90 s | 1 (level entry) | 5 | 5747 | 19415 | 19 of 464 (4 %) |
| 2252 | 5 (forward + fire) | 300 s | 21 reset blocks, 13 of them RESETLEVEL reloads (player deaths) | 13 | 4217 | 17887 | 229 of 1208 (19 %) |
| 7999 | 5 | 300 s | 1 (level entry) | 17 | 5935 | 20813 | 15 of 1469 (1 %) |

The resets column counts `A: reset block done` lines (21) and `A: RESETLEVEL -> Construct` lines (13);
the "47 resets" in the operator's run log counted log lines (`RESETLEVEL|reset block done` matches both
RESETLEVEL lines of each reload plus the reset-block line: 26 + 21), not resets.

Last `[memw]` line of each run:

```
2000  [memw] f=2998 linFreeKB=19415 liveTex=208 gpuTex=208 texKB=1805 retKB=771 texOOM=0 evicted=0 evOOM=0 untex=0 liveMesh=396 regFail=0 mainUsedKB=2363 mainBigKB=5747
2252  [memw] f=7798 linFreeKB=17892 liveTex=340 gpuTex=340 texKB=2709 retKB=1323 texOOM=0 evicted=0 evOOM=0 untex=0 liveMesh=591 regFail=0 mainUsedKB=3402 mainBigKB=4217
7999  [memw] f=10198 linFreeKB=20813 liveTex=104 gpuTex=104 texKB=644 retKB=681 texOOM=0 evicted=0 evOOM=0 untex=0 liveMesh=170 regFail=0 mainUsedKB=2250 mainBigKB=5935
```

Covered: repeated death/respawn (RESETLEVEL reload) and warp/level entry under sustained sub-20 fps
load at 2252, with realstep on. Not covered: enemy regeneration was not specifically exercised (no run
targets a regenerating enemy). The runs predate the gate fixes (section "Gate fixes" above; realstep floor 27881d7 changes
3DS steps only for gaps under 2 fields; voicepack, matreg and the alignment gate do not change the
soaked paths with `audio_voices 0`).
