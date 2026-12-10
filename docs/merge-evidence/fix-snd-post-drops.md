# Merge evidence: fix/snd-post-drops (a full sound-player queue coalesces instead of dropping)

Commit fc94d0c. Todo item after 24804ad (fix/audio-evtq-hang): a full libaudio event queue still dropped game posts. This
branch measures where that happens, fixes it in the sound player, and adds permanent counters.

## Answer

- **Paced play does not drop.** Host, fps 30 / tick 0 and fps 60 / tick 30, attract 15000 frames and warps
  4002 / 8491 with fake input 5 for 3000 frames: 0 drops on both queues, before and after. The sound-player
  queue peaks at 95 of 512 items (attract, fps 30 / tick 0), 41-49 in gameplay; the music (CSP) queue at 26.
  The most posts one synth frame found: 94 (sound player), 51 (CSP).
- **Unpaced runs dropped, and mostly stops.** fps 0 / tick 0 (hundreds of ticks per second against 60 synth
  frames): 26-5623 dropped posts per run, 534-768 of them `AL_SNDP_STOP_EVT` in each 30000-frame attract
  run at 64x48. A dropped stop leaves a sound playing; a dropped end leaves it stopping for ever (a leaked
  SFX channel). After the fix: 0 drops in 31 unpaced runs (detail below).
- **3DS:** same code and the same per-tick post rate; there the queue can only fill if the audio thread
  goes ~6-14 game ticks (0.2-0.5 s) without a BUILD, which would already be an audible dropout. The fix
  covers that case too. Nothing in this branch was run on hardware (section 6 is what to check).

## 1. Root cause

The game posts every playing sound's pitch, fx mix, pan and volume once per logic tick (`modifySFX`,
`UpdateEnvironmentSound`), and a stop for a sound every tick until the handler has changed the sound's
state (the game reads `alSndpGetState`, which only the handler updates). The sound player's handler takes
everything posted since its last call in one go, once per `frameTime` (16 ms, about one per 368-sample
synth frame). So the queue must hold one drain interval of posts: one tick's worth when paced (30 ticks/s
against 60 synth frames/s), but N ticks' worth when the game runs N ticks per synth frame. The pool is fixed
(512 items, `MAX_EVENTS`), so an unpaced run overflows and `alEvtqPostEvent` silently drops (the retail
libultra only reports `ERR_ALEVENTNOFREE` under `_DEBUG`).

Queue contents at the first unpaced drop (warp 4002, fake input 5, scratch dump): 506 leading delta-0 items,
almost all for one sound, repeating `STOP, PITCH, FX, PAN, VOL` - one block per tick. After the first stop,
only the newest post of each parameter matters to the sound's state (see section 7 for the one pan/fx
caveat).

A second, smaller hole: the event a handler call starts with was taken off the queue at the end of the
previous call. If that event is a timed stop (posted by a decay) and the game has filled the queue in
between, the end the stop posts has no item. One unpaced run showed exactly that (`AL_SNDP_END_EVT`
dropped) after the first version of this fix.

**N64.** The retail game used `MAX_EVENTS 128` (`audio.h`; the port raised it to 512 in 2e95fd3) and the
same dropping `alEvtqPostEvent`. Its audio manager ran one synth frame per video field (60 Hz) at higher
priority than the game, which never exceeded 30 ticks/s, so a queue held at most about one tick of posts
(25-95 here) and did not overflow. Under the unpaced load (hundreds of posts per synth frame) the N64 would
have dropped too. That load cannot happen on the N64 or in paced play, so the fix changes nothing where the
N64 would not drop (the lockstep WAVs below are byte-identical) and, where it would, keeps the newest
values instead of losing posts.

## 2. Fix (turoksnd/abi, port-only counters)

- `sndplayer.c` `__sndpPostEvent`: every sound-player post goes through it - `alSndpSetVol/Pan/Pitch/
  FXMix/Play/PlayAt/Stop` and the handler's own decay, stop and end posts. With a free item it is the old
  `alEvtqPostEvent` call. With none, `_sndpReclaim` walks the leading delta-0 run (the posts the handler
  has not taken; they fire at once, in order, and a delta-0 post goes at their end) and frees one item that
  a later post supersedes (the newest value of each parameter is kept):
  - a parameter event (pan, volume, pitch, fx mix) followed by a later one of the same kind for the same
    sound, with no play, stop, decay or end for that sound between them (those read the parameters);
  - a stop after a stop (a play after a play) of the same sound with only parameters between: the handler
    finds the sound already stopped (playing) and returns. If the post being made is such an event it is
    not posted.
  If nothing qualifies the post is dropped as before, and counted. Keeping only the newest pan or fx mix is
  not strictly a no-op at the synthesizer: the envelope mixer does not reset its ramp position on a pan or
  fx update (`env.c` `AL_FILTER_SET_PAN`/`SET_FXAMT`: `e->delta` is reset only by a volume update), so each
  update re-estimates the running volume ramp, and a skipped one can change where that ramp (usually a
  volume post's 1 ms ramp) goes on from. That happens only on a full queue, where the old code lost the
  post entirely. Volume updates at the same instant match (a volume update resets the ramp position). The API event (no sound) is never touched,
  so the 24804ad invariant holds. Cost: O(queue) only on a full queue.
- `event.c`: `g_alEvtqPosts`, `g_alEvtqDropped` (`PLATFORM_PORT`); `sndplayer.c`: `g_alSndpCoalesced`.
- `port/src/audio.c` (host): the posts each synth frame found (peak), a one-time stderr warning at the first
  drop, and at exit `[audio] event queues: peak N posts per synth frame, C coalesced, D dropped` when C or D
  is non-zero or `TUROK_AUDIOLOG=1`.
- `port/src/audio_3ds.c`: every 5 s, next to the `[audio] core=...` line, its own line
  `[audio] evtq peak=<most posts one BUILD found in the window> merged=<coalesced total> dropped=<dropped
  total>`. Formatted on the audio thread, written by the main thread as the other report lines are (no SD
  I/O on the audio thread). (fc94d0c put the counters at the end of the `core=` line; `plat3dsLogv` cuts a
  line at 159 characters, so on the device they never appeared - the follow-up commit moved them.)
- The CSP and sequence players are unchanged: the CSP queue peaked at 119 of 512 unpaced and never dropped.

## 3. Host counters (scratch instrumentation, not committed)

Per-queue posts, drops, peak depth and the posts each synth BUILD found (`turokEvtqStatFrame` before
`alAudioFrame`), egl build, empty cfg, threaded audio, 640x480. Before = master 25f1de1, after = this branch.
Each row is one run; "peak/frame" = queue items / posts one BUILD found, sound player (CSP in brackets).

| scene | config | before: drops, peak/frame | after: drops, coalesced, peak/frame |
|---|---|---|---|
| attract 15000 | fps 30 / tick 0 | 0, 95/94 (22/34) | 0, 0, 95/94 (22/37) |
| attract 15000 | fps 60 / tick 30 | 0, 74/74 (22/33) | 0, 0, 75/72 (21/38) |
| w4002 f5 3000 | fps 30 / tick 0 | 0, 41/36 (26/34) | 0, 0, 41/36 (26/34) |
| w4002 f5 3000 | fps 60 / tick 30 | 0, 41/35 (23/30) | 0, 0, 46/39 (23/30) |
| w8491 f5 3000 | fps 30 / tick 0 | 0, 46/41 (22/37) | 0, 0, 46/40 (22/38) |
| w8491 f5 3000 | fps 60 / tick 30 | 0, 45/37 (21/36) | 0, 0, 49/40 (21/51) |
| attract 15000 | fps 0 / tick 0 | 26 (14 stops), 512/530 | 0, 67, 512/562 |
| w4002 f5 3000 | fps 0 / tick 0 | 114 (9 stops), 512/620 | 0, 283, 512/704 |
| w8491 f5 3000 | fps 0 / tick 0 | 0, 65/50 | 0, 0, 189/172 |

Paced runs never reach a full queue, so the reclaim path never runs there (0 coalesced). Unpaced runs depend
on thread scheduling and differ run to run.

Unpaced stress, 64x48 (more ticks per synth frame), before and after run side by side, 4 pairs:

| scene | before: dropped (stops) | after: dropped, coalesced |
|---|---|---|
| attract 30000 | 1991 (768), 1829 (759), 1076 (557), 1136 (534) | 0/792, 0/874, 0/632, 0/2496 |
| w4002 f5 3000 | 5192 (620), 5279 (616), 5128 (583), 4819 (652) | 0/4517, 0/5101, 0/4973, 0/4537 |

Plus, final binaries, w4002 f5 3000 unpaced: release egl 6 runs and ubsan 6 runs, 0 dropped, 22-2608
coalesced, all exit 0. Total with the final binaries: 26 unpaced runs (with the ubsan scenes of section 5), 0 drops, 0 crashes.

## 4. Audio identity (default audio, lockstep)

`TUROK_AUDIO_LOCKSTEP=1 TUROK_FPS=0 TUROK_TICK_FPS=0`, empty cfg, master 25f1de1 vs this branch. Lockstep makes
two synth frames per presented frame, i.e. one logic tick per two synth frames - the paced ratio - and
`TUROK_TICK_DIV=2` adds a render-only frame between ticks (the fps 60 / tick 30 shape):

```
attract 15000         master 784e2660ce fix 784e2660ce  IDENTICAL
w4002 f5 3000         master 9d469d2c8c fix 9d469d2c8c  IDENTICAL
w8491 f5 3000         master 113d4d9bb8 fix 113d4d9bb8  IDENTICAL
attract 15000 div2    master 7c46cfc54c fix 7c46cfc54c  IDENTICAL
w4002 f5 3000 div2    master b186be0284 fix b186be0284  IDENTICAL
w8491 f5 3000 div2    master 8f7754e3dd fix 8f7754e3dd  IDENTICAL
w0 i0 / w2000 i0 / w4000 i0 / w6000 i0 / w8000 i0 / w0 i7 / w2000 i7 / w4000 i7 / w6000 i5 / w8000 i5
(900 frames, the perf-phase2 5.1 scenes): all 10 IDENTICAL
```

No drops occurred in any paced or lockstep run, so there is no difference to explain. The fix's exit line
never printed in these runs (0 coalesced, 0 dropped).

## 5. Gates

- `tools/test_evtq.sh`: PASS. Extended: the sound player is overflowed with alternating plays and stops of a
  sound-less slot (the old drop path, still counted; the 24804ad hang check is unchanged) and with volume
  posts (coalesced); new checks 4-10: nothing changes with a free item; parameter floods for two sounds leave
  the last values and drop nothing; a parameter before a stop is kept; the game's stop/play-every-tick
  pattern drops nothing; play/stop alternation still drops and counts; the end a handler-held stop posts on a
  full queue is not dropped. With the reclaim disabled, 38 checks fail; with the end posted directly, check
  10 fails.
- `test_realstep.sh`, `test_resid.sh`, `test_voicepack.sh`: PASS.
- `dettick_ab.sh` master vs branch: IDENTICAL at DIV=1 (599 ticks) and DIV=2, warps 0/2000/6000.
- Goldens (`golden_capture.sh`, pinned capture.cfg): 16/16 byte-identical to master.
- `gbi_census` CLEAN; `check_no_fast3d` PASS on the 3DS ELF; `check_hwi_sites` PASS (96/96);
  `check_unaligned_stores` PASS. 3DS build (`make -f Makefile.3ds`) clean, no new warnings.
- ubsan (alignment), 3000 frames: attract, w4002 f5, w8491 f5 unpaced and w4002/w8491 f5 at fps 60 / tick 30:
  0 runtime errors, all exit cleanly.

Note: a first ubsan binary in `/tmp/kilo/out_snd_ubsan` crashed in `alAdpcmPull` (fault 0x10). It was a stale
binary from an older tree (it prints `mask defaults to ALL`, retired in 48285ff, and lacks the current boot
banner), not this branch; a clean rebuild is byte-identical across two builds and passes.

## 6. For the Old 3DS appliance (coordinator)

With `debug 1`, boot.log gets every 5 s, right after the `[audio] core=...` line:

```
[audio] evtq peak=<P> merged=<C> dropped=<D>
```

- `P` = the most posts one BUILD found in the 5 s window. Expect a few dozen (host paced: 30-95); it is the
  margin against the 512-item queues.
- `C` = posts the full sound-player queue coalesced away, `D` = posts dropped, both totals since boot.
  Expect `merged=0 dropped=0` in paced play. Non-zero `merged` means the queue filled, i.e. the audio thread
  went several ticks without a BUILD; compare with `gapMax`/`holdMax` on the `core=` line. `dropped` should
  stay 0.

Suggested run: a combat-heavy level at fps 30 / tick 0 and fps 60 / tick 30 (e.g. warp 4002 with fire), plus
the attract loop, watching the `evtq` line alongside `gapMax`.

**Other `[audio]` fields past the 159-character cap (pre-existing, not changed here).** With typical values
the `core=` line is ~208 characters and is cut inside `gapMax`; `prevFmtMs` and the whole `| game wait n= sum=
max=` part (the game thread's synth-lock waits) never reach boot.log. The `mixprof` line (`audio_prof 1`) is
26 characters plus ~14 per opcode, so past ~9 opcodes it is cut too. The `voices` line is ~115-126 and fits.
Moving `game wait` to its own line would be the one worth doing if lock contention is being measured. Sound check: no looping sound keeps playing after its
source dies or the level changes.

## Old 3DS appliance (coordinator, 2026-12-10)

Harness build of 2ccca1d, warp 4002, fake input 5 (forward + fire), 300 s, audio voices on, `[audio] evtq`
line every 5 s: fps 30 / tick 0: peak max 58 posts per BUILD (of 512), merged 0, dropped 0, SOAK_OK;
fps 60 / tick 30: peak max 58, merged 0, dropped 0, SOAK_OK. (The first appliance attempt on fc94d0c showed
nothing because the `evtq=` field sat past the 160-character log line cap; 2ccca1d moved it to its own
line.)

## 7. Differential test (gate follow-up, 2026-12-10)

The merge gate (`reverse-pr-merge-master-20261210-070158`, UNCERTAIN) asked for execution evidence that
the reclaim path changes nothing a big queue would not. Branch `test/snd-evtq-diff`.

**Existing test** (`TMPDIR=... sh tools/test_evtq.sh` on master `aaf5c5c`):
`test_evtq: PASS (3 players, 200 rounds each, up to 24 posts into a 8-item queue; sound player coalescing:
5386 coalesced, 3245 dropped)`.

**New: `tools/test_evtq_diff.c`**, built and run by `test_evtq.sh` after `test_evtq`. Two `ALSndPlayer`s get
the same seeded call sequence, one with a 2048-item queue (never fills) and one with 12-128 items (fills over
and over). Calls: the game's per-tick block (a play every tick while it wants the sound started and it is
stopped, or a stop every tick while it wants it stopped, then pitch/fx/pan/volume; what it wants changes
now and then) plus, 1 call in 16, any other API call: play, play-at (delta 0 or timed), stop, a single
parameter, priority, allocate/deallocate, including a slot with no sound. Envelopes have zero, short or long
attack, decay (or looped, -1) and release, and pitches include 0 and 1e-5 (clamped), so decays, timed
stops, ends and immediate stops land among the posts, and sounds really play. The `alSyn*` functions are
recording stubs; nothing is flushed. Bursts between handler calls: 0-3, 0-15, up to 2x or up to 6x the
small queue. After every handler call both players must agree on the return value, `curTime`,
`nextDelta`, `nextEvent`, every queue item (order, delta, type, sound, value), every `ALSoundState` field
and `target`, the voice alloc/start/stop/free calls of that call in order (each with the voice's setter
values at that moment), and each voice's last pan, volume (and ramp time), pitch and fx mix. The number of
pan/vol/pitch/fx calls is not compared (a superseded post makes none). A trial ends at the first true drop
(`g_alEvtqDropped` rises), which is outside the no-op claim. Seeds are the trial numbers; deterministic.

Result, unmutated (`test_evtq.sh`, ~28 s):

```
test_evtq_diff: PASS (1000 trials, 180275 handler calls compared; 988 trials filled the small queue,
21917677 coalesced, 459 ended at a true drop, 6 of them a handler post; 29932 voices started, 26744 stopped)
```

and 3000 trials (537336 handler calls, 64880702 coalesced, 86923 voices started): PASS. **No real bug
found**: the reclaim path leaves everything the comparison sees as a big queue would.

**Mutants** (each applied to `sndplayer.c`, differential run alone, then reverted; it stops after 3 failing
trials):

| mutant | result | first failure |
|---|---|---|
| (a) `last[i] == e->common.type` -> `last[i] != -1` (a stop after a play is dropped) | FAIL | trial 1 (6 sounds, 43 items), call 2: handler returned 3632 vs 16000 |
| (b) `drop = param[slot][i]` -> `drop = item` (keeps the older value) | FAIL | trial 2 (3 sounds, 117 items), call 2: handler returned 3658 vs 2775 |
| (c) delete the `param[k][i] = 0` reset (a parameter before a play/stop is superseded by one after it) | FAIL | trial 1, call 2: handler returned 3632 vs 2724 (pitch read by the play's decay time) |
| (d) pass `next` for timed posts too (`_sndpReclaim(sndp, evt)`) | FAIL | trial 1348, call 3: handler returned 675 vs 1032 |
| (e) scan past the leading delta-0 run | FAIL | trial 275, call 0: queue item 1 delta 661 PLAY vs 19595 DECAY |
| (f) reset `param` only on a play or stop, not on a decay or end | PASS (3000 trials) | equivalent: see below |

The existing `test_evtq` also fails (a), (b) and (c) (checks 9, 5 and 6). (f) cannot be seen: a decay or
end is in the leading run only at its head (a timed event due at the same instant as the held event, with
the game's posts behind it) or at its tail (posted with delta 0 by the handler, after the game's posts), so
a run never holds a parameter of that sound both before and after it. The reset stays as the safe reading.

**Open item: handler posts on a full queue.** The 6 handler-post drops above were (scratch print in
`event.c`, not committed) 2 ENDs, 2 decay-posted STOPs, 1 DECAY and 1 delta-0 STOP (a zero decay time). With
the game's pattern only (no single random calls; scratch switch, 1000 trials, 226756 handler calls, PASS),
285 trials ended at a true drop and 1 of those was a handler post (a decay STOP); those drops come from
12-item queues smaller than one tick's posts that cannot be coalesced (up to 7 sounds x a play or stop
plus 4 parameters, plus the timed events). A dropped END leaves the sound STOPPING for ever (its voice and
SFX channel leak); a dropped decay STOP leaves a non-looped sound sustaining until the game stops it; a
dropped DECAY leaves it at its attack volume. In the game's configuration (`maxSounds` 16, 512 items) a
leading run reduces, per sound, to at most 4 parameters plus, for each change between play and stop, the
play or stop and 4 parameters; with one change per sound per synth frame that is at most 16 x 14 = 224
items plus the timed events, under 512, so a full queue with nothing to reclaim needs sounds toggled
between play and stop several times within one 16 ms synth frame. The 31 unpaced host runs and the Old
3DS soak dropped nothing. A fix would keep one item for handler posts (application posts treat a queue
with one free item as full); not done here, since nothing in the differential needs it and it changes
the queue limit the paced path sees. Watch `dropped=` on the Old 3DS `[audio] evtq` line.

**Comments.** `sndplayer.c` (the `__sndpPostEvent` and `_sndpReclaim` comments) now say the newest value per
parameter is kept, give the pan/fx ramp caveat and the open handler-post item. The objects are
byte-identical before and after (`gcc -m32 -O1 -g` with the `build_port.sh` flags, and the
`make -f Makefile.3ds` object `sndplayer.c.o`, rebuilt).
