# Merge evidence: perf/p4-50-mpcache (plan item 50, audit finding #3)

Base `audit/vfp-hotpath` e3b5025. Verdict: **no source change.** A pure MV x P cache cannot remove more than
1.3 % (8491) / 3.2 % (4002) of the multiplies, because almost every miss is a draw with a new modelview. The
item is closed as measured, with no win.

## Method

Host `GFX=egl tools/build_port.sh` (release), with a temporary counter patch in `port/src/tgfx_common.c` that
was not committed. Run as in the audit's section 1:
`TUROK_WARP=<w> TUROK_CFG=<drawdist 2> TUROK_FAKEINPUT=7 TUROK_FPS=0 TUROK_TICK_FPS=0`, 640x480, fresh pak.
Per-frame figures are (cumulative at present 700 minus present 300) / 400.

The counters:

- In `turok_native_mtx_get_mp`: calls; multiplies (misses); and the last stack op that cleared
  `s_nat_mp_valid` before each miss.
- In `turok_native_walk_matrix` / `turok_native_walk_pop`: every op. A PROJECTION or MODELVIEW|LOAD whose new
  matrix equals the old one byte for byte is counted separately.
- Three "would hit" probes on every miss, all exact `memcmp` on the MV and P bytes:
  - **last**: the inputs equal those of the last product computed.
  - **per-level**: the inputs equal the last product computed at this stack depth.
  - **frame-wide**: the MV equals any MV multiplied since P last changed. This set is unbounded. Because a
    hit needs byte-equal inputs, it is the **upper bound for any pure cache**, however the cache is keyed.

## Results (per frame)

| | 8491 | 4002 |
|---|---|---|
| `turok_native_mtx_get_mp` calls | 286.8 | 441.6 |
| MV x P multiplies (the base) | 220.5 | 260.6 |
| misses after MODELVIEW\|LOAD | 122.2 | 125.2 |
| misses after MODELVIEW\|MUL | 98.3 | 135.4 |
| misses after PUSH / POP / PROJECTION | 0 / 0 / 0 | 0 / 0 / 0 |
| ops: LOAD (same bytes) | 126.9 (0.1) | 141.0 (5.4) |
| ops: MUL / PUSH = POP / PROJECTION (same bytes) | 101.4 / 38.6 / 1.0 (0) | 135.5 / 30.5 / 1.0 (0) |
| would hit: last | 0.10 | 5.41 |
| would hit: per-level | 0.10 | 5.41 |
| would hit: frame-wide (upper bound) | 2.88 | 8.40 |
| multiplies with a frame-wide cache | 217.6 (-1.3 %) | 252.2 (-3.2 %) |

## Why it misses

- **P is loaded once per frame** (one PROJECTION|LOAD) and never with the same bytes as the frame before,
  because the camera moves under fake input 7. P holds view x projection together: the dumped matrices at
  presents 250, 350 and 450 are dense, with camera translation in row 3. So P does not cause the per-draw
  misses.
- **The invalidation is not too eager.** No miss follows a PUSH or a POP, since a LOAD or a MUL always comes
  before the next draw. The 66 (8491) / 181 (4002) calls per frame that already hit are runs of draws under
  one modelview, and the existing `s_nat_mp_valid` flag already serves them.
- **Every miss has a new modelview.** Per frame, 122 / 125 misses follow a MODELVIEW|LOAD with a different
  world matrix, and 98 / 135 follow a MODELVIEW|MUL that composes a child onto its parent. A LOAD with the
  same bytes occurs 0.1 / 5.4 times per frame.

## Why nothing was committed

- A last-inputs check, the only cache that costs nearly nothing, saves 0.1 multiplies per frame at 8491. It
  would add a 128-byte compare to all 220 misses, or a 64-byte compare to all 127 LOADs. That is a net loss
  at 8491 and break-even at best at 4002.
- The frame-wide bound, 2.9 / 8.4 multiplies per frame, needs a hash of 64 bytes plus a compare on every miss.
  That costs more than the unrolled `turok_nmtx_mul` (`719a137`) it would save.
- With no source change, the build, golden, stage-hash, census, `check_no_fast3d` and 3DS-build gates do not
  apply. This branch only adds this file and the plan status line.

## Follow-ups (not this item)

- **Audit #3's re-association suggestion does not apply.** It proposed multiplying P into the camera once per
  frame. The game already does this: the camera is in P. The modelview is the per-instance world matrix, so
  no camera factor is left to fold. For a MUL draw, `(m * top) * P` could become `m * (top * P)` with
  `top * P` cached per level. But the stack still needs `m * top` for children and for the light transform
  (`turok_native_calculate_normal_dir`), so the multiply count does not drop. It would also change rounding.
- **One multiply per distinct world matrix is the floor on the CPU.** The stage-time cull
  (`turok_native_mesh_culled`) needs the MP of every staged record, so the multiply cannot be made lazy.
  Below that floor, the only option is to move the composition to the PICA: upload the world matrix per draw
  and VP once, at the cost of four more `dp4` per vertex. That changes rounding (two float24 transforms
  instead of a float32 product rounded once), needs a golden check, and the CPU cull would still need its own
  MP. It is not proposed without a hardware profile showing these 220 multiplies matter after `719a137`.
- **A cache across frames** would hit only while the camera is still, since P changes every frame the camera
  moves. Gameplay does not rely on that case.

## For the hardware A/B

Nothing. The owner's queued `719a137` (item 49) A/B already measures the remaining cost of these multiplies.
