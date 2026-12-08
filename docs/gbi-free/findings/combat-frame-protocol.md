# Combat-frame protocol — first hardware capture (Old 3DS, stereo)

Method (from the independent review's §3, adapted to what the appliance can script):

- Old 3DS appliance, slider up (stereo), `TUROK_HW_WARP=0 TUROK_HW_CAPTURE_FRAME=300`,
  `TUROK_HW_NOCENSUS=1` so the instrument is not in the measurement (gbitex census
  gated separately; see the census commit).
- Two arms, one variable: `TUROK_HW_FAKEINPUT=5` (forward + fire) vs `=1` (forward
  only). Fire here is the starting knife, so "hits" are melee swings + particle
  spawns near enemies on the walk path, not confirmed pistol impacts — the cold/
  warm split below is therefore about first-fire/first-effect costs, and a
  confirmed-hit variant still needs a named enemy + weapon on the user's console.
- Frame data: the harness `[hwtime]` per-present buckets already in the tree
  (game / replay / end / stage / draws / texture request+decode / sim / pump /
  update). Presents after #60 (post load-in) with `end < 500 ms` are the steady
  sample — the capture-frame SD write (`end` ≈ 4–29 s) is excluded, not averaged in.
- Presents are capped at 30 fps by config, so p50 cannot read below 33 ms; read
  the spikes, not the floor.

## Results (presents after #60, capture-boundary excluded)

| arm | n | tot p50 | tot p95 | max | >100 ms | >200 ms |
|---|---|---|---|---|---|---|
| walk (fakeinput 1) | 72 | 33 ms (cap) | 250 ms | 284 ms | 15 | 7 |
| fire (fakeinput 5) | 31 | 84 ms | 352 ms | 734 ms | 10 | 3 |

Bucket medians (steady): replay 14–25 ms, stage 5–18 ms, draws ≤ 8 ms —
**the renderer is not the combat hitch on this hardware**. The spikes live in
game-side buckets:

- Walk p95 is `game`/`upd`/`pump` (236/139/116 ms): periodic update spikes while
  walking, at area boundaries (worst presents cluster at #570–#670, all with
  stage ≈ 5 ms and simG ≈ 25 ms — the cost is update/audio, not drawing).
- Fire raises simG median 28 → 60 ms (combat simulation: AI, hit response,
  particle advance/collision), and the single worst fire frame (#100,
  tot 352 ms) is a **cold texture event**: texd = texdec = 296 ms, drawp 303 ms —
  first fire/effect textures decoding and uploading on first use, exactly the
  review's cold-first-shot prediction. Warm fire frames show no texd component.

## What this rules in and out

- Ruled out for hitches at this scene scale: GPU time (FrameEnd ≈ 30 ms, mostly
  present pacing), replay submission, and material staging — all small and flat.
- Ruled in: (a) one-time cold texture decode/upload on first effect use (~300 ms
  once, on a 268 MHz core; ~3× less on New 3DS clocks), (b) game update spikes
  while moving (streaming/AI/audio pump), (c) combat sim roughly doubling the
  per-tick sim bucket vs walking.
- Not measured here: mono (the appliance slider is physical and up; its stereo
  numbers are the conservative arm), confirmed pistol-hit frames, p95 over
  10 matched hits (the review's full protocol wants a named encounter on the
  user's New 3DS with a RAM frame ring; the harness SD-log line rate makes a
  true 4-second ring the next instrument step if this needs to go further).

Raw series: appliance `[hwtime]` lines for both arms, kept with this finding's
run (warp 0, frames 60+). Analysis script: percentile split by bucket over the
steady sample, as tabulated above.

## Addendum — boss arena (warp 6000, patrol, stereo)

Steady sample (presents after #60, capture boundary excluded), 25 presents:
tot p50 149 ms / p95 183 ms. Buckets: game 110, replay 25, stage 13, draws 6,
texd 2; sim sub-buckets (nested inside game): simG 45, update head ~10. The
capture frame shows the empty Campaigner arena, so this is a floor for
enemy-present cost, not the encounter itself — and even the floor is ~75%
game-side. The world/instance advance lives in `AdvanceFrameData`, reached
from `CEngineApp__SendGraphicsTask` (the graphics-task send inside
UpdateGAME), i.e. original game simulation code (instance AI, particles,
collision), not renderer submission. Conclusion for enemy-heavy slowdown:
after the staging/submit series (registry hash, bind dedup, lazy program,
uniform dedup), the remaining frame is dominated by tengine simulation,
which no renderer change in this series touches. Any further work belongs
in the simulation path (instance update/collision) with its own profiling,
or in accepting the sim cost as the port's floor on ARM11.

## Addendum 2 — where the sim time is not (warp 2000, patrol)

A harness-only timer inside `CGameObjectInstance__Advance` (the per-instance
animation/collision advance, called from the instance draw path) measured
avg < 1 ms and max 1 ms per call across 960 calls in the level-2 patrol run
(~8 advances/frame, so < 8 ms/frame total). There is no single hot instance
function to optimise: the enemy-scene sim cost is distributed across AI
decision (`DoAI`), particles, collision, and sequence/texture load spikes.
The timer was removed after producing this answer (it was
`TUROK_HW_HARNESS`-gated and never in a release build). Frame distribution
for the same run: tot p50 33 ms (cap) / p95 150 ms, with the p95 driven by
music-sequence loads (`simM` p95 111 ms) as the player crosses region
boundaries — a one-time-per-tune decompress that lands mid-gameplay; moving
that cost to level load (pre-warming region tunes in the cart cache) is the
concrete follow-up, and it needs its own validation because the sequence
state machine and the cache's eviction budget are both involved.

## Addendum 3 — corrected input arms (supersedes the mode 1 vs 5 comparison)

The original arms were not a controlled comparison: mode 1 drives
stick (0, 64) with no buttons, while mode 5 drives buttons 0x2008 with
no stick — under the default control scheme those are different
movement inputs, so the trajectories diverged and any frame-time
difference could be route, not fire. (Host-verified pad values:
1 = buttons 0x0000/stick (0,64); 3 = 0x0008/(0,0); 5 = 0x2008/(0,0);
6 = 0x2000/(0,0).)

Corrected arms, same appliance and scene (warp 0, capture 300, stereo):
mode 3 (C-up forward) vs mode 5 (C-up forward + fire). Steady sample
(presents ≥ 60, capture-boundary `end ≥ 500 ms` excluded):

| arm | n | tot p50 | tot p95 | max | replay p50 | stage p50 |
|---|---|---|---|---|---|---|
| mode 3 (forward) | 30 | 68 ms | 352 ms | 732 ms | 23 ms | 16 ms |
| mode 5 (forward+fire) | 26 | 82 ms | 353 ms | 4327 ms* | 26 ms | 16 ms |

\* the mode-5 max is a capture-adjacent outlier present, not a fire cost.

Reading: firing adds ~14 ms to the median in this arm and nothing to
p95. *Both* arms show the same one-time cold texture event at present
#100 (texd ≈ 294–298 ms, texdec ≈ 293–297 ms) — it is a first-use
area/texture load on the walk route, not a fire effect, and the earlier
attribution of that spike to combat was wrong. Renderer buckets
(replay/stage) are identical between arms within noise.

Limits that remain: the `[hwtime]` logger itself selects samples
(every 10th present, plus every present ≥ 500 ms), so these percentiles
describe the logged subset, not every frame; the weapon is the starting
knife and no damage event is confirmed; trajectories can still diverge
once firing affects actors. A confirmed-hit claim still needs a named
enemy, an equipped gun, and a per-frame RAM ring with matched warm hits
(the review's falsification protocol). What this addendum establishes
is narrower: with movement input actually matched, fire does not
produce the large hitch the first comparison suggested, and the
renderer is not the differentiator in either arm.
