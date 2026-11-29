---
title: "3DS-6 prerequisite — the device capture is frame-locked, and the A/A arms are now exactly zero"
type: finding
status: accepted
created: 2026-11-29
updated: 2026-11-29
source: session
iteration: 125
project: turok
tags: [gbi-free, 3ds, citro3d, measurement-harness, frame-lock, parity]
---

# 3DS-6 prerequisite — the device capture is frame-locked, and the A/A arms are now exactly zero

This iteration did **not** tick 3DS-6: the native-vs-Fast3D residual is still open. It removed the
measurement defect that made the residual meaningless. Iter 124 measured two Fast3D arms of the same
scene at **mae 2.72 / bad_pct 3.97 %** — above the PC gate's `bad_pct <= 0.5 %` — because the emulator
screenshot is taken at wall-clock time, not at a render-frame index. Every number in that table was
therefore partly a frame-phase difference, not a renderer difference.

## What changed

1. **A guest-side render-frame trigger.** `turok.cfg` now accepts `capture_frame <n>`
   (`port/src/config.c:35`, parsed at `port/src/config.c:403`, persisted at `port/src/config.c:476`).
   `turokGfxEndFrame` snapshots that index once and, on the requested **real render frame**, calls the
   device capture (`port/src/turok_gfx.c:130-151`). It is keyed to `s_frame_no` exactly like the PC
   `TUROK_CAPTURE_FRAME` path, not to the `osRecvMesg` frame-pump ticks.
2. **A real image, not a count.** `plat3dsCaptureTopFB` (`port/src/sys_3ds.c:197`) now waits one VBlank,
   reads the 240×400 top-left framebuffer, converts BGR8 to RGB, and writes a P6 PPM. The old function
   only counted non-black pixels and never wrote a file.
3. **Publish atomically.** The guest writes `frame_capture.ppm.tmp` and `rename()`s it into place only
   after `fclose` (`port/src/sys_3ds.c:227-236`). The first attempt published the final path while it was
   still being written; the harness copied **278,528 of 288,015 bytes**, which PIL rejected as truncated.
   A partial file that looks like a real frame is worse than no file, so the published path is now
   completion-gated.
4. **The harness waits for it.** `tools/ralph_emu_check.sh --capture-out PATH` deletes any previous
   capture and its `.tmp`, waits for the published file, and returns a distinct `CAPTURE_FAIL` (7) if the
   guest never produces one (`tools/ralph_emu_check.sh:51`, `:116-118`, `:211-221`, `:249-253`).

## Measurement

Scene: `warp 2000`, `nativedrawprobe 0`, `tick 0`, `fps 0`, `capture_frame 300`; top-left 240×400
framebuffer, non-black 95,888/96,000 pixels. Two runs per arm, same binary, same cfg except `native`:

| comparison | `native` arms | mae | bad_pct (>10/255) | max_delta | diff_pct |
|---|---|---|---|---|---|
| A1 vs A2 | `0` vs `0` | **0.0000** | **0.0000 %** | **0** | **0.0000 %** |
| B1 vs B2 | `s1,s2,s3,s5,s7` vs same | **0.0000** | **0.0000 %** | **0** | **0.0000 %** |
| A1 vs B1 | `0` vs `s1,s2,s3,s5,s7` | **13.7138** | **51.0906 %** | 114 | 79.0104 % |

Artifacts: raw PPMs `/tmp/iter125_{A1,A2,B1,B2}.ppm`; PNG copies
`docs/gbi-free/ab/png/iter125-A1.png`, `iter125-A2.png`, `iter125-B1.png`, `iter125-B2.png`, and the 4×
amplified `docs/gbi-free/ab/png/iter125-A1-vs-B1-diff4x.png`.

The A/A and B/B pairs are **bit-identical**, so the prior 2.72 noise floor is gone. The native-world arm
is therefore a real, repeatable residual: `mae 13.71`, `bad_pct 51.09 %`, luma correlation 0.1205,
mean luma 67.52 → 78.44 (median ratio 1.117). That is the 3DS-6 problem, now measured rather than
entangled with frame timing.

## What is still open

- **The 13.71 residual itself.** It is not "the native path is on"; iter 124 already proved that. It is a
  structural difference in the same frame, and the frame-locked capture is the prerequisite for bisecting
  it by seam/draw without paying the old 2.7-4 % noise floor.
- **Real hardware.** Mandarine remains the iteration oracle; 3DS-6's acceptance still requires the real
  device (the PICA has no depth clamp, the emulator does not model the §16 register-write quirk, etc.).

## Build / verification

- PC: green (`TUROK_OUT=/tmp/turok_iter125_pc tools/build_port.sh release`). The new config key is
  parsed/saved on all targets; the capture branch is `PLATFORM_3DS`-only.
- 3DS: green (`make -f Makefile.3ds` → `build_3ds/turok.3dsx`).
- Emulator: four frame-locked arms `BOOT_OK`; the two A/A and two B/B pairs are pixel-identical.
