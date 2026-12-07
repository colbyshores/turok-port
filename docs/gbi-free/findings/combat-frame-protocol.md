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
