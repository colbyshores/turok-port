# Merge evidence: cleanup/q2b (pristine Q2 part 2: A3, D3 x3, D4)

Branch `cleanup/q2b`, rebased on master 7de729f (after fix/intro-pacing and fix/cartcache-entries). The size
figures inside the commit messages were taken on the pre-rebase base 78145f5 (same deltas; the table below
is the rebased build).
Briefs: docs/PRISTINE_PLAN.md §8 A3, D3, D4 (§3.1 table R, §4.3, §4.8). A4b, D5, D6 merged in Q2 part 1;
A3b and A6 are not in this batch. Each commit message carries its own gate output.

| commit | what | lines (+/-) | 3DS text / data / bss |
|---|---|---|---|
| 24edf5d A3 | retire 13 settled 3DS native cfg levers + linlock; keep the default arm | +87 / -645 | 887364 -> 882132 / 231488 -> 231472 / 14823980 -> 14823900 |
| 22672b4 D3 1/3 | trap: log once if a non-native, non-clear cmd is replayed | +15 / -0 | 882132 -> 882356 / = / = |
| c1f5f94 D3 2/3 | delete the Fast3D replay half (applyCmdState, FogLut, shadows) and the framebuffer route | +115 / -716 | 882356 -> 875620 / 231472 -> 231440 / 14823900 -> 14817980 |
| b838150 D3 3/3 | DrawCmd 100 -> 32 bytes (sCmds 1,638,400 -> 524,288 B) | +14 / -106 | 875620 -> 875596 / = / 14817980 -> 13703868 |
| e073388 D4 | GfxRenderingAPI 41 -> 9 slots, 24 dead HAL entries, gfx_api/tgfx_frame stubs, 4 files, check_no_fast3d 5-function contract | +68 / -760 | 875596 -> 875516 / 231440 -> 231304 / 13703868 -> 13703500 |

Net: -1,348 lines; 3DS .text -11,848 B, .data -184 B, .bss -1,120,480 B.

## Gates (rebased tip e073388 vs master 7de729f unless noted)

- GATE-HOST: `gbi_census` CLEAN; 3DS build OK at every commit; `check_no_fast3d` PASS at every commit
  (each against its own version of the script; from D4 on, the 5-function contract). D4 control: the tip
  ELF plus one `gfx_foo` symbol (`objcopy --add-symbol`) fails with exit 1; the master ELF also fails the
  tightened gate (it still links `gfx_framebuffers_enabled`).
- GATE-ID (host EGL): 16/16 golden scenes byte-identical and `dettick_ab` IDENTICAL for A3 (vs master) and
  D4 (vs D3 3/3). The three D3 commits leave the host binary byte-identical (3DS-only file).
- GATE-SYM (3DS ELF, compiler-numbered locals normalised): removals only, listed per commit; the only `>`
  lines are the D3 trap's own static (removed again in 2/3) and D4's out-of-line `tgfx_2d_fill` (its
  helper `c3d_2d_quad` now inlines into it). The symbol diffs are the same before and after the rebase.
- CMDLIST-GATE (Mandarine, private instance, `CMDDUMP=1`, `gpuprobe 1`, `capture_frame 120`, fps/tick/
  realstep 0, audio off; warps 2000/6000/7999/4008/8491, mono and stereo):
  - pre-rebase, each commit vs master 78145f5: A3, D3 1/3, 2/3, 3/3 and D4 all 10/10 byte-identical
    command lists, `data` IDENTICAL, frame captures identical; D4 also title (frame 300) and attract
    (frame 900), mono + stereo, identical.
  - post-rebase: tip e073388 and D3 1/3 (22672b4) vs master 7de729f: 10/10 byte-identical, `data`
    IDENTICAL, captures identical. Master 7de729f vs 78145f5 is itself 10/10 identical (the intervening
    merges do not touch the renderer).
  - controls: two master dumps of one scene identical (w2000 mono, w7999 stereo); a `CMDDUMP_PERTURB=3`
    master build reads DIFFERENT (draw 0, `TEXENV2_COLOR` 0xFF405050 vs 0xFF415050), so the gate can fail.
- D3 trap: 0 `[c3d] TRAP` lines in 14 boot logs (debug 1) of the trap build: the 10 gate scenes plus
  title and attract, mono and stereo. Rebased 22672b4: 0 in its 10 boot logs.
- GATE-3DS: every Mandarine launch above ended BOOT_OK.
- `check_hwi_sites` PASS (ceiling lowered 98 -> 96 in D3 2/3: the deleted Fast3D tail's `dcall` zone pair;
  the native `dcall`/`apply`/`eyeL`/`eyeR` zones are unchanged), `check_unaligned_stores` PASS,
  `tools/test_*.sh` PASS, `pristine_census` WITHIN BUDGET (ratchet lowered in each commit).

## Not proven here / decisions left

- `natfog` stays (A3): its cited note (`blend-derived-fog-gate-and-trilerp-collapse`) states the
  interpreter's geom && blend rule, not a 3DS verdict for mode 0; the on-device reasons are only in the
  `c3d_mat_wants_fog` comment. Owner/coordinator to confirm before it goes.
- `natcull 1` was measured pixel-identical (11 of 60 world draws back-face culled) and is deleted with the
  other arms; the note left it default-off pending a hardware A/B. It is a rasterisation-cost lever, not a
  fidelity one, and is recoverable from 24edf5d^ if the perf track wants it.
- Bottom-screen rebind buttons (PRISTINE_PLAN §10.1 item 1, owner: restore): `replayBottom`,
  `DrawCmd.bottom`, `sBottomRecording` and `gfx_citro3d_set_bottom_recording` are kept as the hook; the
  Fast3D loop inside `replayBottom` is gone and nothing sets `bottom`, exactly as before.
- Mandarine is not a hardware oracle: the PICA alpha quirk, stereo on the panel and HOME suspend are
  device-only. The command lists are byte-identical, so no change is expected.

## Appliance (coordinator)

1. A3 (24edf5d) vs master: standing `capture_frame 600` AE 0 at warps 0/2000/6000, plus the §0.5 timedemo.
2. D3 1/3 (22672b4) with `debug 1`: no `[c3d] TRAP` line over the timedemo warps, the options/rebind menu
   and one level transition.
3. D3 3/3 (b838150): timedemo + standing AE 0, stereo on and off (sCmds is the per-eye replay record).
4. D4 (e073388): boot + standing AE 0 (with the batch).

## Old 3DS appliance (coordinator, 2026-12-10)

Harness builds of 7de729f (base) and 6a2c366 (tip), stereo on, voices on.

- Standing captures (no input, timedemo pacing, frame 600, left eye): warps 2000, 6000, 7999, 8997 all
  byte-identical base vs tip.
- Timedemo (fps 0, tick 0, realstep 0, fake input 7, 60 s), paired frames with identical draws: cpu +0.07
  (8491, 1014 pairs), +0.07 (4002, 1018), +0.08 ms (8997, 1004); `end` -0.12..-0.31, `game` +0.14..+0.26
  (layout). Within the plan's +-0.10 ms acceptance.
- D3 1/3 trap build (22672b4), harness debug on: 0 `[c3d] TRAP` lines at warps 8491, 4002, 0 (fake input 7,
  60 s each) and over a 120 s boot-to-attract run.
