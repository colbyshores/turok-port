# Pristine vault queue

Durable facts that a comment pass (`docs/CODE_CONVENTIONS.md` §5.1) found in a comment and not in the
vault. The coordinator banks each entry as a note under `10-projects/turok/findings/` (or a pattern under
`30-architecture/patterns/`), then moves it to "Banked" with the note name. Until then the comment keeps
the fact.

Format: `file` / symbol / the claim, verbatim (or condensed, marked so) / suggested note name.
No ROM bytes, asset data or secrets.

## Pending

(none)

## Banked

- 2026-12-10: `port/src/os_shim.c` `port_elapsed_ns` (32-bit ns wrap, 4.33 s reload; f50f340) ->
  `10-projects/turok/findings/32-bit-long-nanoseconds-wrap-at-2s-and-a-reload-took-4-33-s`
- 2026-12-10: `port/src/os_shim.c` `osContStartReadData` (SIMGATE controller-read jam; 7bee51a) ->
  `10-projects/turok/findings/simgate-controller-read-must-jam-the-si-message`
- 2026-12-10: `port/src/os_shim.c` realstep (CALC_FRAMERATE drop-the-largest, 63 % game speed at ~12 fps;
  f43c70f) -> `10-projects/turok/findings/calc-framerate-drop-the-largest-loses-time-under-uneven-frames`
- 2026-12-10: `port/src/os_shim.c` diagperf (logger manufactured the spike it reported, 28K comparisons;
  9666e8f) -> `30-architecture/patterns/a-reporter-whose-cost-lands-in-the-measured-interval-reports-itself`
