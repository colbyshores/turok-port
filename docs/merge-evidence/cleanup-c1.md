# Merge evidence: cleanup/c1 (pristine C1, comment pass over the boot/driver files)

Branch `cleanup/c1` off master 25f1de1. Brief: docs/PRISTINE_PLAN.md §8 C1 (§5.2 standard, §5.4
procedure). C0 had not landed, so its minimal part comes first as its own commit. Comments only: no code,
string or log-format change. Each commit message carries its own gate output.

| commit | what | lines (+/-) |
|---|---|---|
| a29e905 C0 (minimal) | CODE_CONVENTIONS.md §5.1 comment-pass procedure; PRISTINE_VAULT_QUEUE.md created | +35 / -0 |
| d0f941b | `config.c` | +180 / -155 |
| d4454b6 | `os_shim.c` (+4 queue entries) | +136 / -147 |
| 79087d8 | `turok_gfx.c`, `turok_main.c` | +81 / -102 |
| 15c42a2 | `input.c`, `input_3ds.c` | +77 / -87 |
| dd52f99 | `romdata.c` | +34 / -38 |

Per file (`tools/pristine_census.sh`, master -> tip; lines / comment lines / markers / gfxpc / file:line):

| file | lines | comment | markers | gfxpc | file:line |
|---|---|---|---|---|---|
| config.c | 620 -> 645 | 80 -> 86 | 4 -> 0 | 3 -> 0 | 1 -> 0 |
| os_shim.c | 661 -> 650 | 174 -> 163 | 0 | 0 | 4 -> 0 |
| turok_gfx.c | 178 -> 170 | 47 -> 39 | 6 -> 0 | 2 -> 0 | 0 |
| turok_main.c | 378 -> 365 | 86 -> 73 | 1 -> 0 | 0 | 0 |
| input.c | 195 -> 187 | 60 -> 52 | 0 | 0 | 0 |
| input_3ds.c | 217 -> 215 | 54 -> 52 | 1 -> 0 | 0 | 0 |
| romdata.c | 202 -> 198 | 43 -> 39 | 0 | 0 | 0 |
| **total** | 2451 -> 2430 (-21) | 544 -> 504 (-40) | 12 -> 0 | 5 -> 0 | 5 -> 0 |

The plan's estimate was -200 lines. Two reasons the net is smaller: these files carried 12 journal markers,
not the hundreds the big renderer files carry, so there was little narrative to delete; and `config.c` had
trailing comments up to 205 columns, which the 110-column rule rewraps onto more lines (config.c grows by 25).

## Gates (tip dd52f99 vs master 25f1de1)

- GATE-OBJ: `VERIFY_DIR=/tmp/kilo/verify_c1 tools/verify_identical.sh master` after every commit:
  `IDENTICAL 3ds (273 objects + linked binary)` and `IDENTICAL host (222 objects + linked binary)`.
  Control: `g_cfg_nearclip` 4.0f -> 4.5f reports `DIFFERS 3ds objects: ./port/src/config.c.o linked:DIFF`
  and `DIFFERS host objects: ./port_config.o linked:DIFF`, so the gate can fail.
- `tools/pristine_census.sh`: WITHIN BUDGET; budget lowered with `--update` in each commit. Totals
  master -> tip: markers 445 -> 433, getenv 127 -> 126 (a comment mention), gfxpc 121 -> 116,
  file:line 236 -> 231, comment lines 31,359 -> 31,319.
- `tools/gbi_census.sh`: CLEAN. `tools/check_hwi_sites.sh`: PASS, 96 marker lines in 13 files, same as master.
- Host: `GFX=egl tools/build_port.sh release` (TUROK_OUT=/tmp/kilo/c1_build), `TUROK_MAX_FRAMES=3000`:
  "exited cleanly after 3000 frame(s)". (Object identity already implies the same binary.)
- No 3DS hardware or emulator run: object-identical builds need none.

## Knowledge moved

- Linked to existing vault notes (comment keeps the rule, the note keeps the history):
  `3ds6-frame-locked-device-capture`, `3ds-render-stub-prof-instrument`,
  `synth-lock-scope-was-the-3ds-frame-time-bottleneck` (the 49 -> 33 ms numbers),
  `3ds-stereo-and-bottom-backlight-porting-spec` (pseudoscopic eye sign), `blend-derived-fog-gate-and-trilerp-collapse`,
  `intro-cinematics-ran-fast-step-floor-needs-a-present-hold`, `pd-revision-2-end-of-frame-rewind`,
  `pd-revision-4-resource-ownership`, `3ds6-census-cadence-and-the-shade-lane`,
  `3ds5b-linear-heap-lock-belongs-to-the-allocator`, and the patterns `link-order-symbol-collision-silent-override`
  (osGetTime on 3DS) and `3ds-cstick-requires-irrstinit`.
- Queued in docs/PRISTINE_VAULT_QUEUE.md (not in the vault; the comments keep the facts): the 32-bit
  nanosecond wrap and its 4.33 s reload, the SIMGATE controller-read jam, the CALC_FRAMERATE 63 % measurement
  (now a `MEASURED 2026-12-08, Old 3DS` line), the diagperf report that produced the spike it reported.
- Deleted as narrative or stale: the music "user-confirmed 2026-07-06" note, the motivating level-3 crash
  story in the crash handler, a dated superseded 3DS button layout, milestone tags (M1/M2/M4), sibling
  project names, "EGL hangs at init", "OSMesa is the default", the F3DEX interpreter / Fast3D / gfx_pc
  descriptions of the RCP seam.

## After the merge (master 50ac6a0)

The gate returned PASS. Its notes, answered: the 15c42a2 row is corrected to +77 / -87 (git --numstat);
the four queue entries are banked in the vault and moved to "Banked" in docs/PRISTINE_VAULT_QUEUE.md; every
vault note cited by the C1 comments exists (port-docs search, 12/12: 3ds-cstick-requires-irrstinit,
link-order-symbol-collision-silent-override, 3ds5b-linear-heap-lock-belongs-to-the-allocator,
3ds6-census-cadence-and-the-shade-lane, 3ds6-frame-locked-device-capture, 3ds-render-stub-prof-instrument,
3ds-stereo-and-bottom-backlight-porting-spec, blend-derived-fog-gate-and-trilerp-collapse,
intro-cinematics-ran-fast-step-floor-needs-a-present-hold, pd-revision-2-end-of-frame-rewind,
pd-revision-4-resource-ownership, synth-lock-scope-was-the-3ds-frame-time-bottleneck).

