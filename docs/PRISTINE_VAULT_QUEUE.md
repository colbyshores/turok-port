# Pristine vault queue

Durable facts that a comment pass (`docs/CODE_CONVENTIONS.md` §5.1) found in a comment and not in the
vault. The coordinator banks each entry as a note under `10-projects/turok/findings/` (or a pattern under
`30-architecture/patterns/`), then moves it to "Banked" with the note name. Until then the comment keeps
the fact.

Format: `file` / symbol / the claim, verbatim (or condensed, marked so) / suggested note name.
No ROM bytes, asset data or secrets.

## Pending

- `port/src/os_shim.c` / `port_elapsed_ns` / "A 32-bit `long` (3DS, and the -m32 host) holds only 2.147 s of
  nanoseconds: a longer gap wrapped negative, so a pacing cap read it as "early" and slept up to 2 s more (a
  level reload then took exactly 4.33 s), and the tick gate held the logic." (commit f50f340, 2026-12-09) /
  suggested: `turok/findings/32-bit-long-nanoseconds-wrap-at-2s-and-a-reload-took-4-33-s`
- `port/src/os_shim.c` / `osContStartReadData` / "SIMGATE: jam it to the FRONT of the queue. On the N64 the SI
  read completes within the frame, so the CONTROLLER_MSG arrives before the next frame's update and the pad is
  read every frame. Here the frame queue already holds the next RETRACE+DONE when UpdateGAME requests the read,
  so an appended message landed after the next update, which then saw cntrlReadInProg still set and skipped its
  request: at fps == tick the pad was read every OTHER logic step, while at fps > tick the render-only frame let
  it catch up and it was read every step. Jamming restores one read per logic step at any fps/tick ratio."
  (commit 7bee51a, 2026-12-09) / suggested: `turok/findings/simgate-controller-read-must-jam-the-si-message`
- `port/src/os_shim.c` / `osViSwapBuffer` realstep / "CALC_FRAMERATE (tengine.c) averages the last four counts
  after dropping the largest, which under uneven frame times loses time: measured 63 % game speed at ~12 fps on
  the Old 3DS." Commit f43c70f (2026-12-08) adds: a 240 s Old 3DS session at ~12 fps ran the game clock at
  63 % of real time; the warp-2000 60 fps run 99 %. (The comment keeps it as a MEASURED line.) /
  suggested: `turok/findings/calc-framerate-drop-the-largest-loses-time-under-uneven-frames`
- `port/src/os_shim.c` / `osViSwapBuffer` diagperf / "The first logger version sorted 240 samples (28K
  comparisons) and then did a synchronous SD write whose cost landed in the NEXT interval - it manufactured the
  spike it reported every 120 frames (review L4). The report now also re-reads the clock after writing, so its
  own cost is excluded from the following interval rather than attributed to the game." (commit 9666e8f,
  2026-12-07) / suggested pattern: `30-architecture/patterns/a-reporter-whose-cost-lands-in-the-measured-interval-reports-itself`

## Banked
