# Merge evidence: perf/o3ds-60fps (82cfbdd) into master (d22efb3)

Closes the "Evidence missing" gaps of the merge-review gate
(`reverse-pr-merge-master-20261208-221517.log`). All output below was produced on 2026-12-08 on the
host (GCC host build, devkitARM 15.2.0 for the 3DS side). The 3DS device was not contacted. Output is
trimmed to the verdict lines. Two fix commits (tgfx_tex_create NULL texels, turok_align comment +
check script) sit on top of 82cfbdd; the head used for the golden/audio runs is noted per section.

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

## Still open (not closable here)

- No Old-3DS hardware captures (texture residency, VBO retention, right-eye command-list replay, both
  eyes and the 3D slider); the device was off limits. The `.pica` vs `tgfx_native_shbin.h` match was not checked.
- No base-vs-head audio capture.
- No combined-branch frame check beyond the host goldens (which are 3DS-neutral by construction).

## Owner decisions

### Realstep (`port/src/os_shim.c`, `osViSwapBuffer`, commits 1594a35 f43c70f 3bbb27e)

Current: on the 3DS realstep is on by default; each logic step writes the measured field count f (1-8,
above 8 treated as a hitch -> 2) into all four of `n_fields n_l_fields n_ll_fields n_lll_fields`. Then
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
$ tools/test_realstep.sh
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
1-field steps (logic > 30 Hz)      @60Hz  steps=6   wall=   6.00 game=   12 (game/wall 2.000)  max frame_increment 0.50 (cap 2.00)
1-field steps (logic > 30 Hz)      @50Hz  steps=6   wall=   6.00 game=   12 (game/wall 2.000)  max frame_increment 0.60 (cap 2.40)
jitter 2.0-7.5 fields x600         @60Hz  steps=600 wall=2864.91 game= 2864 (game/wall 1.000)  max frame_increment 2.00 (cap 2.00)
jitter 2.0-7.5 fields x600         @50Hz  steps=600 wall=2864.91 game= 2864 (game/wall 1.000)  max frame_increment 2.40 (cap 2.40)
test_realstep: PASS
```

The test catches the two ways the rule can break: clamping a 9+ field gap to 8 instead of treating it
as a hitch (13 failures) and dropping the carry (fractional jitter loses ~10 % game time, 2 failures).

Reading the numbers: hitches lose their time by design (the 12-field and 1 s rows), and `CALC_FRAMERATE`'s
floor of 2 means a logic step shorter than 2 fields still advances 2 (the 1-field row runs game time at
2x wall). Realstep cannot slow logic that ticks faster than 30 Hz; that only arises with `tick` above 30,
or with `tick 0` and a present cap above 30 (`fps 60` / `fps 0` in turok.cfg) on a scene that renders
faster than 30 fps. The 3DS defaults (`fps 30`, `tick 0`) and the soak setting (`fps 60`, `tick 30`)
never step under 2 fields. The jitter row is the case the reviewer worried about: uneven 2-7.5 field steps, game time within
one field of wall time over 600 steps, and frame_increment at most 2.0 (four times normal) at 60 Hz.

verify_identical for the refactor (base eb61f35): `IDENTICAL 3ds (223 objects + linked binary)`;
`DIFFERS host objects: ./port_os_shim.o`, register allocation only (99 changed lines, all in the inlined
block, 4 bytes shorter; same operations, same stores to `s_carry` and the four field counts). It is a pure
refactor: the function body is the removed statements verbatim with `s_carry` passed by pointer, and the
host path runs only with `realstep 1` (off by default on the PC). The shipped 3DS binary is identical.
Still owed: the Old-3DS soak below 20 fps covering respawn, warp and enemy regeneration (device off limits).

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
