# Merge evidence: fix/3ds-capture-frame (3DS `capture_frame N` captures frame N)

Commit 6b1c4ca. `plat3dsCaptureTopFB` (port/src/sys_3ds.c) waited one VBlank and read
`gfxGetFramebuffer(GFX_TOP, GFX_LEFT)`, which (libctru disassembly) returns the back buffer; after the GPU
finishes, citro3d swaps, so the read returned frame N-1 when the GPU finished before the VBlank, and on the
Old 3DS (stereo, heavy scenes) frame N-2, N or a torn mix otherwise. Which one depends on GPU finish time vs
the VBlank, which code layout shifts: deterministic per build, different between builds. The fix records
the transfer target `C3D_FrameEnd` uses (port/fast3d/gfx_citro3d.cpp), waits for the GPU with
`C3Di_RenderQueueWaitDone` (the wait `C3D_FrameBegin` does every frame), invalidates the CPU cache over the
image and reads it. 8 bytes of static memory; no GPU commands added. Diagnostic path only (capture_frame).

## Proof

- Mandarine, warp 8997, fps 0 / tick 0: master `capture_frame 301` is byte-identical to the fix at
  `capture_frame 300`; master at 300 differs from the fix at 300 by mae 6.29 (one frame of T-Rex motion).
  Repeated runs deterministic. Left-eye command list and per-draw data at 8997 frame 300 byte-identical to
  master. Gates: gbi_census CLEAN, check_no_fast3d PASS, check_hwi_sites 98/98, check_unaligned_stores PASS,
  test_*.sh PASS; host binary unaffected (both files are 3DS-only).
- Old 3DS appliance (coordinator, 2026-12-10): with 6b1c4ca applied to two layout-different builds
  (cleanup/q2b 6a2c366 and cleanup/q2b-a6 48285ff; harness, no input, timedemo pacing, frame 600): warps
  8997, 4008, 0 byte-identical between the builds, and a repeat at 8997 identical. Without the fix the same
  two builds differed at 8997 (mae 2.28) on one run and matched on another.

## Consequence

Every earlier "first-person hand varies between builds" observation (perf-phase2.md section 10) was this
capture artifact, not a rendering difference. 3DS reference captures taken before this fix are one frame
early (N-1) in the common case and need re-baselining if compared across this change.
