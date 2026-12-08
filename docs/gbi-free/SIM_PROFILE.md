# sim-bucket profile (PC gprof @ realtime cadence + HW buckets)

Date: 2026-12-05 (overnight). Branch: exp/game-split. Console DOWN
(192.168.4.167 ARP-dead) so HW numbers below are the LAST GOOD run
(boot_cycle1.log, CTMove-split build); PC numbers are new.

## Structural finding: the render runs INSIDE UpdateGAME

`sched.c scSendCommand -> osSpTaskStartGo -> turokGfxRun` is
SYNCHRONOUS on this port (PC and 3DS alike). So on hardware:

- `simB` (UpdateGAME wrap) NESTS `replay` + `end`, not beside them.
- `game = pump->MarkGfx` is the TRUE pre-render logic bucket.
- `simG` nests BuildDispList AND the whole sync render.
- Derived (no new code needed once HW is back):
  true-logic   = simB - replay - end
  head/tail    = simB - simT - simC - simG   (controller/attract/interp/region/music/audio-lock)
  traversal    = simG - replay - end - stage - drawp - draws - texr - texd - texdec

Last HW run (warp 2000): tot~140ms game~125ms replay~11ms end~5ms
stage~5ms drawp/draws~1ms texdec=0 simB~=tot simT=simC=0 (CTMove,
camera free). => ~110-120ms of PURE GAME LOGIC, render only ~16ms.
The "game bucket" is traversal/culling/matrix/dispatch, NOT staging.

## PC gprof (realtime cadence: FPS=60 TICK=30, warp 2000, 4000 frames,
egl headless, -O1 -g -pg build, clean exit; gmon kept OUT of repo)

UpdateGAME = 90.6% of all CPU. Its children:
- CreateGraphicsTask (BuildDispList->DrawGAME->CScene__Draw): 3.72s, 59%
- SendGraphicsTask (sync render: turokGfxRun+swap):          2.52s, 40%
- CTMove__UpdateTurokInstance: 0.05s (matches HW simT=0)
- CCamera__Update:             0.01s (matches HW simC=0)

CScene__Draw (3.61s) children per frame (3995 frames):
- DrawInstances -> DoDraw:      1.75s  (0.44ms/f)
- DrawEnvironment:              1.41s  (0.35ms/f; static inst 0.24, cull 0.04, qsort 0.01)
- Transparent/Self/coll/particles: ~0.06ms/f combined

DrawPart (1.22M calls, ~305/f): DrawSection 1.41s + per-call
re-unpack: CIndexedSet__ConstructFromRawData 7.54M calls (~1888/f),
GetAddress 7.54M, CCacheEntry__GetData 1.22M, CCartCache__RequestBlock
3.3M (recursion cycle w/ DrawEnvironment), CUnindexedSet 1.22M.
Flat-profile corroboration: clipv_uv 31M, GetAddress 34M,
ConstructFromRawData 21.5M+10.8M, GetNodeRot 1.5M, ToMtxFast 819k,
nmtx_mul 2.1M, mat_mul 1M, calculate_normal_dir 3.9M, acos 175k,
CPlane__Inside 5.2M (frustum), turokAudioMixer 7.3% (audio thread).

## Ratio sanity (x86 -> ARM11)

PC DrawGAME-subtree ~0.93ms/f vs HW game-logic ~120ms/f ~= 135x.
Clock alone is 11x; build is already -O2 + hard-float armv6k, no
doubles in the draw path. Remainder is memory behavior: per-frame
re-unpack + scattered cart-cache reads thrash the 32KB D-cache
(x86 hides it behind LLC+prefetch). Unproven until HW is back.

## Ordered levers (each needs one HW cycle to confirm)

1. Cache unpacked geometry (kill per-frame ConstructFromRawData /
   GetAddress / RequestBlock) - same pattern as the txidc win.
2. Kill per-frame turok_qsort (52k calls/4000f) - static/incremental.
3. Rigid-node GPU transforms (GetNodeRot/mat-mul/normal/acos) -
   the user's bone-palette proposal attacks exactly this.
4. Fog LUT (own branch, emulator A/B first).
5. Synth retirement (in flight; mixer is 7.3% even on PC).

## Methodology notes

- LD_PRELOAD ITIMER_PROF sampling (backtrace AND libunwind
  unw_backtrace variants) CRASHES the game (SIGSEGV, frames
  ~1072/~5977; no-preload controls to 1500/7000 frames clean).
  Retired. gprof -pg works and exits clean.
- Mandarine host-time ~= meaningless for ARM11 timing; PC x86
  only for STRUCTURE (which subtree), never magnitudes.
- PC runs used TICK=30 to include per-tick work (anim step, music);
  TICK=0 freezes it and understates logic - do not compare across.
