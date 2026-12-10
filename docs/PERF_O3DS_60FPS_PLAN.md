# PERF_TOP30 — Old 3DS 60 fps plan (fps 60 + tick 30)

Branch `perf/o3ds-60fps` @ `1594a35`, worktree `/tmp/kilo/wt_perf`. Written 2026-12-08 by the render
analyst, merging the render-path analysis with the sim analyst's findings. Every line number below
was read at `1594a35`; **each brief names the symbol first and the line second — re-grep the symbol
before editing**, the tree moves.

## 0.0 Priority queue (owner, 2026-12-10): the hot-path audit items come first

The owner's target is a stable 30 fps on the Old 3DS with everything on (drawdist 2, HD textures, GPU
effects). At drawdist 2 the game phase is 31.5 ms (8491) / 52 ms (4002) and is cache-miss bound, not
double-bound (`docs/perf/HOTPATH_AUDIT_2026-12.md`; the `-fsingle-precision-constant` experiment cut
`.f64` ops 3618 -> 492 for < 1 ms). These items are worked **before** the rest of this plan and before
pristine P4-P7. Each one is measured on the Old 3DS (dd2, timedemo, against a rerun of the unchanged
build) before it merges; "audit #n" is the finding number in that doc's section 4.

| order | item | audit | fidelity | status |
|---|---|---|---|---|
| 1 | 48. CODE-SIZE: `-Os` (or `-O2 -fno-inline-functions`) for `src/PR/tengine/`; then hot-function ordering at link | #1 | none (codegen) | **refuted on HW**: `-Os` on the game tree is slower (8491 51.0 -> 52.1 ms, 4002 75.2 -> 77.0); the host I-cache model is not confirmed. Next: on-device CP15 counters (I/D-cache misses, stalls) before any code-layout work (`docs/merge-evidence/p4-48-49-hw.md`) |
| 2 | 49. NMTX-UNROLL: `turok_nmtx_mul` unrolled, same summation order | #2 | bit-identical | measured: 8491 game -0.8 ms, stage -0.7, total -0.4; 4002 game -0.8, stage -0.9, total ~0 (`docs/merge-evidence/p4-48-49-hw.md`) |
| 3 | 50. MP-CACHE: cache MV x P per matrix generation instead of 220 full multiplies per frame | #3 | none if a pure cache | closed, no win: every miss is a new modelview; any pure cache saves at most 1.3 % / 3.2 % of the multiplies (`docs/merge-evidence/p4-50-mpcache.md`) |
| 4 | 51. ENV-EARLY-OUT: enclosing-volume reject before the per-plane tests in `CScene__DrawEnvironment` | #5 | visibility set must be identical | open |
| 5 | 52. MTX-FUSE: produce the 16.16 `Mtx` words and the float matrix in one pass per node | #4 | same integers -> none | closed: saving ~0.03 ms (est.), docs/merge-evidence/p4-52-mtxfuse.md |
| 6 | 53. COLL-LIST: compact per-instance bounds for `CScene__BuildInstanceCollisionList` | #6 | same list order -> none | measured, not taken: 0.1-0.2 ms, and the layout move pads the struct on ARM (docs/merge-evidence/p4-53-colllist.md) |
| 7 | 54. NO-DOUBLES: source conversion, `defs.h` macros first, then per file (`f` literals, float types, `*f` libm; `NormalizeRotation`, `acos` -> float) | #8, #9, section 5 | golden check; attract-demo desync acceptable (owner) | open |
| 8 | 55. SMALL: `turokRetKey` key build, `CCartCache__ResetAge` coalescing, light normal reciprocal | #10-#12 | per item | open |
| 9 | 56. PHASE-BATCH: per-object pipelines -> phase batches (all anim, then matrices, then stage) to fit the 16 KB I-cache | #1(c) | structural; golden + state hash | blocked on the CP15 counter evidence (48 refuted the I-cache premise as modelled) |

## 0. Read this first

### 0.1 What the hardware says (Old 3DS appliance, warp 2000, fakeinput 7, census muted)

Run B2 (fps 60 + tick 30, 265 samples) is the baseline every item is measured against.

| | p10 | p50 | p90 | max |
|---|---|---|---|---|
| tot (present to present) | 16 | 17 | 33 | 285 |
| game | 3 | 4 | 9 | 258 |
| replay (includes the vblank wait) | 7 | 10 | 19 | |
| end | 2 | 3 | 7 | 23 |
| gpu (`C3D_GetDrawingTime`) | 4.7 | 6.7 | 9.7 | |
| c3dcpu (`FrameBegin` return to `FrameEnd`) | 4.0 | 6.4 | 17.0 | |
| GPU drain inside `FrameBegin(0)` | 0 | 0 | 0 | 3 |

- 181/265 frames are fast (<= 17 ms): CPU work (tot - fbw) mean **10.2 ms**.
- 76/265 frames are slow (>= 25 ms): CPU work mean **31.8 ms**. They are CPU spikes, not near-misses.
- The GPU is finished before the next frame begins. **The problem is CPU work only.**
- Target: CPU work reliably < ~15 ms on logic frames AND render-only frames.

### 0.2 What is established, what is estimated, what was refuted

Established by reading source / disassembly / host measurement:

- `replay` = `turokGfxRun` = `C3D_FrameBegin(SYNCDRAW)` + record-only staging
  (`tgfx_native_replay_all`). The real C3D submission is in `end` (`gfx_citro3d_end_frame`).
- The fps-cap sleep (`port/src/os_shim.c:299`) sits between the `replay` and `end` marks. It is
  inside `c3dcpu` and inside "tot - fbw", so **"CPU work" as currently computed includes any cap
  sleep**. No field reports it today (item 1 adds `pace`).
- `[hwtime]` logs every 10th present. With fps 60 + tick 30 logic and render-only frames alternate,
  so the sample is (almost) always the same parity. **B2 describes one frame class only**; nobody
  knows which (item 1 adds `lt=`).
- Material staging hashes 736 bytes per draw with a byte-wise 64-bit FNV loop. Compiled for ARM it
  is `ldrb/eor/lsl/mla/umull/cmp/add/bne` per byte (`tgfx_c3d.c:3406-3413`); `sizeof(C3dNatMat)` is
  808 bytes, plan 552, material 44, light set 140 (read from the object code).
- Host census of a standing frame (deterministic, PC GL arm, same staged list as 3DS):

| warp | staged draws | unique material+state+lights | verts copied to the VBO per frame | unique indexed verts | live textures | owner ledger |
|---|---|---|---|---|---|---|
| 2000 | 33 | 20 | 2,817 (113 KB) | 384 | 40 | 120 |
| 0 | 62 | 48 | 4,215 (169 KB) | 995 | — | 169 |
| 6000 | 150 | 124 | 16,749 (670 KB) | 4,870 | 201 | 295 |

Estimated (not measured on device; item 1 exists to confirm or kill them):

- Per-draw staging cost ≈ 135 µs (material ≈ 60–75, VBO copy ≈ 50, capture ≈ 8). 33 draws × 135 µs
  ≈ 4.5 ms against a measured stage p50 of 5 ms.
- Per-draw-per-eye submit ≈ 25–35 µs.
- All "est. gain" figures below. "light" = the ~33-draw view, "heavy" = a ~120-draw view.
- **Working hypothesis for the slow frames:** they are heavy views (gpu is also higher in them,
  8.9 vs 6.7), so per-draw cost × draw count is the lever. Item 1 logs draws/verts per frame so
  this can be regressed instead of assumed.

Refuted — do not implement:

- **PIPE** (stage before `FrameBegin`): the measured GPU drain is 0. No benefit. Dropped.
- **`C3D_FrameEnd(0)` whole-linear-heap flush**: real in the library, but `fe` ≈ 0 ms.
- **Redundant C3D state writes**: already deduplicated (`tgfx_c3d.c:2394-2461`, `2832-2880`,
  `3625-3648`).
- **Moving CPU transform/lighting to the shader**: none is left on the CPU.

Parked (not in the 30, reasons in §4): bottom-screen skip, indexed 16-byte vertices, draw
batching, LTO, trig LUTs, `-fno-math-errno`, double removal, texture warming.

### 0.3 Rules every implementer follows

- One item = one commit on its own branch off `perf/o3ds-60fps`, in its own worktree. Commit message
  carries the before/after `[hwtime]` numbers the coordinator measured. No commit without them.
- No band-aids: fix the cost where it is created. No frame skipping, no draw dropping, no quality
  reduction, no thread/priority/affinity changes (AGENTS.md §9c P4).
- PC GL is the ground truth. The F3DEX interpreter must not return (`tools/check_no_fast3d.sh`).
- Game-source edits stay behind `PLATFORM_PORT` / `PLATFORM_3DS`.
- ARM11 rules are AGENTS.md §9c (IDs R1–R11, T1/T2, P1–P6). Briefs cite the ones they touch. Do not
  retype ported float game math (R4 standing exemption), do not rewrite pinned predicates (R3).
- Never contact the console. Never run `make -f Makefile.3ds` in `/tmp/kilo/wt_perf`.
- NFS defeats `make`: build with `tools/build_port.sh` into a unique `TUROK_OUT`.

### 0.4 Shared gates (briefs refer to these by name)

**HOST-GATE** (every item):

```sh
cd <your worktree>
ln -sf /mnt/nas/Development/turok/baserom.us.v12.z64 .
ln -sf /mnt/nas/Development/turok/src/PR/cartdata.dat src/PR/cartdata.dat
TUROK_OUT=/tmp/tbx_<ID> GFX=egl tools/build_port.sh release
tools/check_no_fast3d.sh            # must pass
tools/gbi_census.sh | tail -1       # must be CLEAN
```

**IDENTITY-GATE** (items that touch code the PC build compiles; proves bit-identity base vs change):

```sh
# base = perf/o3ds-60fps built the same way into /tmp/tbx_base
tools/golden_capture.sh --no-build --bin /tmp/tbx_base/turok  --out /tmp/caps_base
tools/golden_capture.sh --no-build --bin /tmp/tbx_<ID>/turok --out /tmp/caps_<ID>
for s in title w0 w0-nohud w2000 w6000 w8000 pause map sun tint fx6000 particles; do
  python3 tools/ppm_ab.py /tmp/caps_base/$s.png /tmp/caps_<ID>/$s.png   # require max_delta 0
done
```

Base-vs-change is an identity check, not parity. Parity is the committed goldens
(`docs/gbi-free/golden/`, gate `mae <= 2.0`, `bad_pct <= 0.5%`); it must not get worse than base.
The open `title`/`fx6000` regression is pre-existing — compare against base, not against zero.
Captures run `TUROK_TICK_FPS=0 TUROK_FPS=0`, so they contain **no render-only frames**; items that
change render-only-frame behaviour additionally need **DETTICK-GATE** (item 2).

**3DS-GATE** (items that touch 3DS-only code — `port/src/tgfx_c3d.c`, `port/fast3d/gfx_citro3d.cpp`,
`port/fast3d/gfx_3ds.c`; host goldens cannot see these):

```sh
make -f Makefile.3ds            # in YOUR worktree only
tools/ralph_emu_check.sh        # last line must be BOOT_OK
```

plus an **old==new assert mode**: keep the old computation alive behind a `turok.cfg` debug key
for one commit, compare with the new result per call, log the first 8 mismatches with
`plat3dsBootLog`, and remove the old path in a follow-up commit once the coordinator's run shows 0
mismatches. Pixel identity on device is the coordinator's `capture_frame` A/B (AE 0 vs base).

**APPLIANCE** (the coordinator runs it; the brief says which `[hwtime]` fields must move): Old 3DS,
fps 60 + tick 30, warp 2000 fakeinput 7 and warp 6000 patrol, census muted, slider position
recorded, >= 250 samples, compared with the item-1 baseline taken on the same day.

---

## 0.5 Results ledger (Old 3DS appliance, stereo on; updated as items land)

**Method.** Timedemo: fps 0, tick 0, realstep 0, fakeinput 7, harness logging to RAM. The same
binary repeats frame for frame: paired cpu diff 0.00 ms, sd 0.46. Items are compared on paired
present numbers whose draw and vertex counts are identical.
- **Pixel A/B uses a standing camera** (fakeinput 0, capture_frame 600). The scripted walk is
  clocked by synthesized retraces, so builds of different speed take slightly different walks.
- **Warp 3000 frame content shifts** whenever an item changes memory use. There, compare per-draw
  fits, not paired frames.

| Item | Verdict | cpu Δ/frame (paired, warp 2000 unless noted) | Proof |
|---|---|---|---|
| 3 MATREG-LOOKUP | merged | −0.88 ms (stage −1.10) | 161,492 lookups, 0 mismatches |
| 5–7 TXIDC/TEXLOOKUP/OWNER O(1) | merged | −0.47 ms | 327,680 checks, 0 mismatches |
| 8+14 HUD/FONT caches | merged | −0.21 ms (hud 0.46→0.11) | 20,480 checks, 0 mismatches |
| 22 DEBRIS + 31 MATH-ERRNO | merged | −0.11 ms | host identical; bl sqrtf 20→0 |
| 23 RESETAGE | merged | −0.19 ms (warp 3000) | warp 3000 frames identical |
| 4 VBO-RETAIN | merged | −1.51 ms (stage −34%) | 256 draws memcmp 0; standing capture identical; 512 KB linear |
| 17 VIEWPORT-DEDUP | **rejected** | +0.1 ms on eye submit | no gain |
| 21 INLINE | **rejected** | +0.40 ms (warp 3000) | identical but slower: I-cache (16 KB, L2 off) |
| 18 CAPTURE-LEAN | **rejected** | +0.38 ms (warp 2000), +0.70 (warp 3000) | interning costs more than the copy |
| 9 MATREG-SPLIT | **rejected** | +0.26 ms (stage +0.09, end +0.20; 988 paired frames) | 118,784 checks, 0 mismatches; standing capture identical |
| 10+26 REPLAY-UNIFORMS/SETTERS | **rejected** | no measurable gain | — |
| 13 NEARESTREGION | parked | n/a (not hit by the timedemo walks) | 789k host self-test queries, 0 mismatches |

All merged items together, before item 4 (paired, warp 2000): cpu 17.23 → 14.83 ms (−2.40);
frames ≤ 17 ms 186 → 259 of 549. In 60 fps mode the cpu-per-draw fit is ~280 µs, down from ~368.

**Fine buckets (perf/instr2, timedemo warp 2000, 39.4 draws/frame), 2026-12-08.** Per frame: game 6.35 ms
(scene draw-list walk `g_dl` 5.66, of which `s_inst` 1.77, `s_self` 0.84, `s_setup` 0.31, `s_fx` 0.20 and
≈ 2.2 ms not yet attributed); stage 2.97 (mat 1.55, cap 0.71); apply 2.68 for both eyes (tev 0.50, unif 0.56,
tex 0.16, state 0.14, rest 1.12); dcall 1.91; eyeL 2.70, eyeR 2.59. Counters: 2.0 applies, 1.7 TEV rebuilds,
6.3 uniform uploads per draw. The right eye costs as much as the left for an identical draw list: item 33.

**Item 32 A/B (fps 60 + tick 30, warp 2000; walks differ, not paired).** audio_voices 0: mix 16–19 ms per
audio frame, real time 73–86 %, gap max ≈ 190 ms, 27/1024 frames ≤ 17 ms. audio_voices 1: mix 2.4 ms, real
time 100 %, starve 0, dropped 0, 1–11 steals per 300 frames, gap max ≈ 10 ms, 205/1024 frames ≤ 17 ms.
Audio is no longer the 60 fps blocker; merge waits on the owner's listening test.

**Lesson recorded.** On the Old 3DS, code-size growth in hot paths costs measurable time (items 17
and 21, and about +0.1 ms in end/eye on several items), and so do per-draw hash/lookup layers that
replace a cheap copy (item 18). Prefer deleting work to adding indirection.

**Audio blocker for 60 fps (item 32).** In fps 60 + tick 30 the software mix runs at 16–19 ms per
16.7 ms audio frame with underruns, on the base build too. The cause is libaudio splitting voices
at every parameter update. Item 32 (hardware voices) is required before 60 fps becomes the default.

## 0.6 Real-play benchmark set

The scripted warp-2000 walk (40–70 draws) hid what real play shows (120–370 draws per frame, and a heap
shredded by a level change after idling in the attract demo). This section is the replacement set.

### fakeinput 11 — front-end, attract demo, new game, patrol

One deterministic script for the path a player takes. Every phase advances on the controller-poll count
(one per game frame) and on engine state (`turok_qa_main_mode`, `tengine.c`), never on wall-clock time:

1. Boot with no input through legal, intros and the title (MODE_TITLE).
2. Idle in the title until the attract demo has started and ended (the demo is a MODE_GAME level with
   the attract flag set; the engine then returns through legal and intros to the title again). Falls
   back to pressing START after 12,000 polls if no demo ever starts.
3. Pulse START (3 polls down, 37 up) until the title is left; the engine loads the intro level (warp
   32100, the jungle start) through MODE_RESETLEVEL, which is the level change the heap bug needed.
4. Stand still 240 polls once MODE_GAME is reached, then run the mode-7 patrol (forward plus a
   ±40 sweep turn, 240-poll period).

Measured on host (fps 0, tick 0): title at poll 522, attract demo polls 928–1418, START at poll 2101,
MODE_GAME at poll 2180, patrol from poll 2420. With `TUROK_TICK_DIV=3` a poll is one logic tick, so
presents are about 3 per poll; with `TICK_DIV` unset about 2.3. Pick the capture or run length in
presents accordingly.

Invocations:

```sh
# host (headless EGL build), deterministic timedemo
TUROK_FAKEINPUT=11 TUROK_FPS=0 TUROK_TICK_FPS=0 TUROK_MAX_FRAMES=9020 $TUROK_OUT/turok
# 3DS / Mandarine: turok.cfg (harness builds bake TUROK_HW_FAKEINPUT)
fakeinput 11
```

Do not set `warp`: a warp skips the front-end, which is the point. The same script must not be run with
`forcemap`. Proof on host (`TUROK_TICK_DIV=3 TUROK_STATEHASH=1`, `TUROK_PAK` a fresh file, 9,020
presents): two runs give 2,997 `[statehash]` lines, byte-identical, and a byte-identical capture at
present 9000 (level 1, `gf=407`).

### Heavy warps (host draw census)

`TUROK_DRAWSTATS=1` prints `[drawstats] f= draws= dyn= dynverts=` for every replayed frame (host only;
`draws` is the staged draw count including HUD, `dyn` the dynamic draws, `dynverts` their vertices; the
static meshes' own vertex counts are not tracked on the host). `tools/drawstats_sweep.sh` summarizes a
warp list. Measured with the GFX=egl build, fakeinput 7, fps 0, tick 0, 1,200 presents, first 100
dropped. Every run is deterministic: two runs give identical per-frame lines. The warp table has 203
distinct ids (levels 0–49); a 500-frame sweep of all of them put the heaviest in-level ids at 200–235
mean draws. The 1000-step entry points are light (0: 34, 1000: 76, 2000: 40, 3000: 88, 4000: 56,
5000: 53, 6000: 113, 7000: 62, 8000: 32; 9000 is the same scene as 6000), which is why the warp-2000
benchmark never reached real-play load.

| Warp | Level | draws mean | p50 | p95 | max | dyn draws mean | dyn verts mean / max | Role |
|---|---|---|---|---|---|---|---|---|
| 2000 | 1 | 36 | 30 | 77 | 89 | 9 | 48 / 158 | old baseline, continuity only |
| 6000 | 4 | 108 | 103 | 116 | 185 | 16 | 63 / 264 | moderate |
| **7999** | 5 | 196 | 144 | 367 | 491 | 46 | 281 / 780 | spiky: crosses from light to 490 draws |
| **2252** | 9 | 205 | 210 | 239 | 334 | 78 | 404 / 786 | sustained 200+, dynamic-heavy |
| **4008** | 13 | 149 | 145 | 273 | 403 | 6 | 24 / 42 | static-heavy, almost no dynamic draws |
| 3903 | 11 | 184 | 100 | 363 | 459 | 37 | 218 / 768 | alternate to 7999 |

The benchmark set is **7999, 2252 and 4008**: together they cover the spiky, the sustained dynamic-heavy
and the static-heavy cases, with p95 of 239–367 draws (the owner's 120–370 range). Warp 3903 is the
alternate if 7999 fails to load on a build. Other ids above 200 mean draws in the sweep: 8492, 7463,
7466, 5505, 751. The levels are indices into the cart's level table, not the in-game level numbers.
Ids 32003/32004/32400 (intro, legal, credits) and 10000 (training) also draw a lot but are not play.

Coordinator invocations (timedemo, one scenario per run, harness build):

```sh
# hw_measure-style environment
WARP=7999 FAKE=7 FPS=0 TICK=0 TUROK_HW_REALSTEP=0   # likewise WARP=2252 and WARP=4008
# equivalent turok.cfg keys
warp 7999
fakeinput 7
fps 0
tick 0
realstep 0
# entry-path scenario: no warp
FAKE=11 FPS=0 TICK=0 TUROK_HW_REALSTEP=0            # cfg: fakeinput 11, warp -1
```

Compare arms on paired presents with identical draw and vertex counts (section 0.5). A frame budget claim
needs all three warps plus the fakeinput-11 run; the first three are poll-for-poll repeatable, the
fakeinput-11 run is repeatable from the title on.

Host command to reproduce the table:

```sh
TUROK_BIN=$TUROK_OUT/turok FRAMES=1200 tools/drawstats_sweep.sh 2000 6000 7999 2252 4008 3903
```

## 1. The 30 items, ranked

Order = expected Old-3DS CPU ms removed from the frames that miss (heavy views and spikes) plus
constant per-frame cost, discounted by cost and risk. Items 1–2 are instruments and go first
because every later estimate is unconfirmed without them.

### 1. INSTR — sub-bucket instrumentation, all-frame ring, frame-class flag

- **Why:** `stage` and `end` are single numbers; the slow frames are unexplained; the sample is
  parity-biased; the cap sleep is counted as CPU work (§0.2).
- **Files:** call sites on the perf branch, all under
  `#if defined(PLATFORM_3DS) && defined(TUROK_HW_HARNESS)`:
  `port/src/tgfx_c3d.c` (`tgfx_draw_mesh_mvp` :5145, :5361; `c3d_dyn_submit` :6142;
  `tgfx_c3d_native_frame_reset` :3221), `port/fast3d/gfx_citro3d.cpp` (`replayRange` :3408–:3523;
  `gfx_citro3d_end_frame` :4142, :4160), `port/src/os_shim.c` (:299 sleep, :389–:398 tail),
  `port/src/tgfx_common.c` (:1449, :1494 capture),
  `src/PR/tengine/textload.c` (`CTextureLoader__LoadTexture` :645),
  `src/PR/tengine/onscrn.c` (`COnScreen__Draw` :854),
  `src/PR/tengine/scene.c` (`CScene__DrawEnvironment` :3622),
  `src/PR/tengine/romstruc.c` (`DoAI` call sites :8747, :8806; `Advance` :8815),
  `src/PR/tengine/cart.c` (`CCartCache__BlockReceived` :1776).
  Definitions and the `[hwtime]` line live in the harness overlay's `port/src/sys_3ds.c`
  (`plat3dsHwPresentTick`, in the coordinator's harness tree, e.g. `/tmp/kilo/wt_hwsynth`): deliver
  that part as a patch file, do not commit it to the perf branch.
- **Change:**
  1. New accumulators (ticks): `cap` (stage-time capture), `mat` (`c3d_native_stage_mat`), `vbo`
     (`gfx_citro3d_native_queue`), `apply` (`tgfx_c3d_apply_native_draw`), `dcall`
     (`C3D_DrawArrays`), `eyeL`, `eyeR`, `tail` (`gfx_end_frame` return to `plat3dsHwPresentTick`),
     `pace` (time inside `port_sleep_ns` at os_shim.c:299), `ltex` (LoadTexture), `hud`
     (`COnScreen__Draw`), `env` (`DrawEnvironment`), `ai` (DoAI), `adv` (Advance), `blk`
     (BlockReceived, plus a count). For item 11 stage 0 also record per block event: requester type
     (geometry / animation / texture / raw), compressed and decompressed size, and the time in the
     pure unpack (`CMP_DecompressData`, `cart.c:2580`) separately from the rest of `pfnDecompress`
     and from `pfnBlockReceived`. The worker in item 11 can only remove the pure-unpack part, so
     this split, measured on the device, is what justifies or kills it.
  2. Counters per frame: `draws`, `dyn` (dynamic draws), `verts`, `mats` (`s_nat_mat_count` before
     reset), `behind` (`s_near_skip`), `stereo` (0/1), `lt` (`g_turok_logic_tick`).
  3. Record **every** frame into a RAM ring (>= 512 entries of packed u16 100-µs units, no
     logging in the frame), and dump it on harness exit and on request. Keep the every-10th line,
     but change the stride to a prime (7) so both frame classes are sampled.
  4. Keep the existing `fbw`/`fe`/`gpu`/`c3dcpu` fields. Do not re-add the drain split (measured 0).
- **Cost note:** `svcGetSystemTick` is an SVC. Per-draw brackets add a few µs per draw; use at most
  two reads per draw per phase, and state the overhead (run with and without the per-draw
  brackets via a `TUROK_HW_FINE` compile switch).
- **Gain:** none; it converts every estimate below into a measurement.
- **Parity risk:** none (harness-only, compiled out of release; `Makefile.3ds:280` already refuses a
  release build with the harness on).
- **Host check:** HOST-GATE; `make -f Makefile.3ds` without the harness define must produce a
  byte-identical `.elf` text size to base (`arm-none-eabi-size`).
- **Appliance:** new baseline B3 = B2 config with the new fields; additionally the same run at
  `fps 0` + `tick 30` (see item 16).
- **Deps:** none. **Size:** sonnet. **Wave:** 0.

### 2. DETTICK — deterministic render-only frames on the host + state hash

- **Why:** fps 60 + tick 30 makes half the frames render-only, and this project has been bitten
  four times by render-only frames (portal-to-void, respawn loop, enemy regen, falling death). The
  golden captures run tick 0 and contain no render-only frames, so they cannot test items 15 and
  16 or any future interpolation change.
- **Files:** `port/src/os_shim.c` (`turok_render_alpha` :117, tick block :305–:347),
  `tools/` (new `tools/dettick_ab.sh`), `port/src/turok_main.c` (state-hash print).
- **Change:** host-only env `TUROK_TICK_DIV=N`: the logic tick fires on every Nth present, and
  `turok_render_alpha()` returns `k/N` for the k-th render-only frame — no wall clock anywhere.
  Add `TUROK_STATEHASH=1`: at each logic tick print a CRC32 of player position/rotation, RNG seed,
  `game_frame_number` and each active instance's position + health. `tools/dettick_ab.sh A B` runs
  both binaries for 600 presents at `TUROK_TICK_DIV=2` on warps 0/2000/6000 and diffs the hash
  streams and one captured frame per warp.
- **Gain:** none directly; it is the only bit-identity proof available for render-only-frame work.
- **Parity risk:** none (host-only, env-gated, default off).
- **Host check:** HOST-GATE + IDENTITY-GATE (default path unchanged); run `dettick_ab.sh` base vs
  base twice — the streams must be identical run to run, or the mode is not deterministic.
- **Appliance:** none.
- **Deps:** none (touches `os_shim.c`, like items 1 and 16 — land after item 1). **Size:** sonnet.
  **Wave:** 0.

### 3. MATREG-LOOKUP — make the native material lookup cheap

- **Why:** `c3d_native_stage_mat` runs once per draw and is the largest estimated staging term
  (≈ 60–75 µs/draw). Three avoidable costs: the byte-wise FNV-64 over 736 bytes (≈ 10 cycles/byte
  ≈ 29 µs — ARMv6 has no cheap 64-bit multiply), the linear registry scan at an 808-byte stride
  (one cache miss per probe; L1D is 16 KB and there is no L2), and three `memcmp`s over a cold
  entry on every hit.
- **Files:** `port/src/tgfx_c3d.c` only — `c3d_native_stage_mat` :3287–:3470 (hash :3404–:3415,
  scan :3417–:3423), `C3dNatMat` :3116, `tgfx_c3d_native_frame_reset` :3221.
- **Change:**
  1. Hash 32-bit words with one 32-bit multiply per word (the three structs are `memset` to 0
     before fill, so padding is defined; sizes are multiples of 4). The hash stays a prefilter only.
  2. Try the entry the previous draw resolved to first.
  3. Replace the linear scan with a per-frame open-addressing table of `uint16_t` registry indices
     (512 slots, cleared in `tgfx_c3d_native_frame_reset`), probing on the 32-bit hash.
  4. Keep the three `memcmp` confirms unchanged — the returned index must be the same entry the
     old scan would have returned (first match in insertion order; assert it).
- **Gain (est.):** ≈ 1.0 ms light, 4–6 ms heavy.
- **Parity risk:** none if the confirm stays; registry order is unchanged because inserts still
  append. **Proof:** old==new assert mode (run the old scan under a cfg key, compare indices).
- **Host check:** HOST-GATE + 3DS-GATE. (3DS-only file; host goldens do not exercise it.)
- **Appliance:** `mat` and `stage` fall; `mats` unchanged; `capture_frame` AE 0.
- **Rules:** R11 (no runtime `%` for the table index — power-of-two mask), R5.
- **Deps:** item 1. **Size:** sonnet. **Wave:** 1.

### 4. VBO-RETAIN — stop copying static meshes into the streaming VBO every frame

- **Why:** every mesh draw `memcpy`s `ni × 40` bytes of de-indexed floats into `sVbo`
  (`gfx_citro3d.cpp:3125`): 113 KB/frame at warp 2000, 670 KB at warp 6000, all of it cache-missing
  on both sides. The source (`C3dMesh.exp`) is already a frame-independent cache.
- **Files:** `port/src/tgfx_c3d.c` (`tgfx_draw_mesh_mvp` :5102–:5127 and :5361; `tgfx_mesh_create`
  :1244; `tgfx_mesh_update_verts` :1359; `tgfx_mesh_release` :1372; shutdown :319),
  `port/fast3d/gfx_citro3d.cpp` (`VBO_MAX_VERTS` :111, `gfx_citro3d_native_queue` :3118–:3146,
  `setupPipeline` :3682–:3691, alloc :3768).
- **Change:**
  1. Allocate `exp` with `linearAlloc` instead of `malloc`, expand once, and call
     `GSPGPU_FlushDataCache(exp, bytes)` once after the expansion.
  2. Keep exactly one BufInfo, never edited mid-frame (vault
     `citro3d-bufinfo-edits-after-the-first-draw-are-never-sent`): register the buffer at the
     linear heap base (`__ctru_linear_heap`) with the existing 40-byte stride and attribute
     permutation, and draw every span with `first = (ptr - base) / 40`. Guarantee divisibility by
     over-allocating 40 bytes and rounding the start pointer up (store both pointers; free the
     original). `sVbo` itself gets the same treatment so streaming spans keep working.
  3. Add a queue entry point that records a `DrawCmd` with a retained `vboOffset` and no copy.
     Dynamic draws, depth-clear quads and the probe paths keep using the streaming region.
  4. Lower `VBO_MAX_VERTS` to pay for the retained data (the streaming region then only holds
     dynamic verts). Log linear-heap free before/after (`linearSpaceFree`).
  5. On `linearAlloc` failure fall back to the existing copy path for that mesh — a slower draw,
     never a dropped one.
- **Gain (est.):** ≈ 1.2 ms light, 4+ ms heavy.
- **Parity risk:** none in principle (same bytes, same order). Hardware risks: linear-heap budget;
  the retained span must stay valid until the GPU is done (P3) — `tgfx_mesh_release` is already
  deferred to end of frame by the owner ledger (`tgfx_owner_flush`), verify that this is still
  true for the linear free. **Proof:** assert mode that, per draw, `memcmp`s the retained span
  against what the copy path would have written; device `capture_frame` AE 0.
- **Host check:** HOST-GATE + 3DS-GATE; boot warp 6000 in Mandarine and confirm no
  `QUEUE REJECTED` / `expansion alloc FAILED` lines.
- **Appliance:** `vbo` → near 0, `stage` falls, `verts` unchanged; MEM line `linFreeKB` stays
  above its current minimum; 10-minute patrol soak with no texture-upload OOM.
- **Rules:** P3 (cache visibility and GPU completion are separate obligations), P6.
- **Deps:** item 1. Same file as items 3/9/10 but disjoint regions except `tgfx_draw_mesh_mvp`.
  **Size:** sonnet. **Wave:** 2.

### 5. TXIDC-O1 — O(1) texture-index cache lookup *(sim analyst #2a)*

- **Why:** `CTextureLoader__LoadTexture` runs once per textured section per frame.
  `turokTxidcLookup` scans 256 entries × 40 bytes linearly. Sim analyst: the three LoadTexture
  scans together cost 0.6 ms (warp 2000) to 4 ms (warp 0) every frame.
- **Files:** `src/PR/tengine/textload.c` only (`turokTxidcLookup` :362–:370 and its insert path).
- **Change:** index the cache with a small open-addressing table keyed on
  `(set, bmp, pal, w, h, fmt)`; keep the entry array, eviction order and replacement policy exactly
  as they are (the table stores entry indices and is updated wherever an entry is written).
- **Gain (est., sim analyst):** part of 0.6–4 ms/frame; this scan is the largest of the three.
- **Parity risk:** none if the same entry is returned. **Proof:** assert mode — run the linear scan
  too and compare pointers (host build, all golden scenes, 0 mismatches), then IDENTITY-GATE.
- **Host check:** HOST-GATE + IDENTITY-GATE.
- **Appliance:** `ltex` and `game` fall on both warps.
- **Rules:** R11 (mask, not `%`).
- **Deps:** item 1. **Size:** sonnet. **Wave:** 1.

### 6. TEXLOOKUP-O1 — O(1) `tgfx_tex_lookup` *(sim analyst #2b)*

- **Why:** `tgfx_tex_create` is called per textured section per frame and resolves the content
  hash with a linear scan of `s_textures` (120-byte stride — one cache miss per probe; 201 live
  textures at warp 6000).
- **Files:** `port/src/tgfx_c3d.c` only (`tgfx_tex_lookup` :1223, `tgfx_tex_create` :1097,
  `tgfx_tex_release` :1233).
- **Change:** maintain a hash→slot open-addressing table updated at create and release (tombstones
  or rebuild-on-release; releases are rare). `tgfx_tex_lookup` must return the same slot the scan
  returns (lowest index with that hash — assert it).
- **Gain (est.):** ≈ 0.1 ms light, ≈ 2 ms at 200 textures.
- **Parity risk:** none. **Proof:** old==new assert mode on device; 3DS-GATE.
- **Host check:** HOST-GATE + 3DS-GATE. (The GL arm has its own lookup; leave it.)
- **Appliance:** `ltex` falls, most at warp 6000.
- **Deps:** item 1. Same file as item 3, disjoint region. **Size:** sonnet. **Wave:** 1.

### 7. OWNER-O1 — O(1) ownership-ledger adopt *(sim analyst #2c + render)*

- **Why:** `tgfx_owner_adopt` scans the whole ledger (120–295 entries) on every call. It is called
  per textured section from `tgfx_tex_create` and again per draw from the frame-texture adopt in
  `c3d_native_stage_mat` (`tgfx_c3d.c:3451-3463`), where the match is always at the tail, so the
  scan is always full length. ≈ 250 calls/frame at warp 6000.
- **Files:** `port/src/tgfx_common.c` only (`tgfx_owner_adopt` :432, `tgfx_owner_adopt_as` :447,
  `sref_push` :412, `tgfx_owner_release` :457).
- **Change:** add a hash set over `(owner, kind, handle)` beside the ledger array (insert in
  `sref_push`, rebuild in `tgfx_owner_release` after it compacts). `tgfx_owner_adopt` consults the
  set and returns the same 0/1 as today. The ledger array and its order are unchanged.
- **Gain (est.):** ≈ 0.2 ms light, 1.5–2 ms heavy.
- **Parity risk:** none (refcounts depend only on the 0/1 result). **Proof:**
  `TUROK_NATIVE_OWNERTEST=1` self-test must pass; assert mode comparing with the scan on host over
  all golden scenes; IDENTITY-GATE; `TUROK_NATIVE_RESLOG=1` live counts identical to base.
- **Host check:** HOST-GATE + IDENTITY-GATE.
- **Appliance:** `ltex` and `mat` both fall.
- **Deps:** item 1. **Size:** sonnet. **Wave:** 1.

### 8. HUDCACHE — front cache for HUD overlay textures *(sim analyst #3)*

- **Why:** `on16_tex` re-hashes both source blocks of every HUD overlay every frame with a
  byte-wise FNV-64 (`on16_hash`, `w*h*2.5` bytes each) before it can find the already-built
  texture. Sim analyst: 0.9–1.5 ms **every frame**, light or heavy.
- **Files:** `src/PR/tengine/onscrn.c` only (`on16_hash` :3102–:3115, `on16_tex` :3129).
- **Change:** a small front cache keyed on the inputs that determine the hash — `(image ptr,
  opacity ptr, w, h, env[4])` plus a validity token proving the source bytes are unchanged (the
  owning cart block's cache entry/generation if reachable; otherwise a cheap sampled checksum is
  NOT acceptable — it would be a band-aid). On a front-cache hit return the stored `TGfxTex`
  without hashing; on a miss fall through to the existing code and record the result. Do **not**
  change `on16_hash` itself: its value is a content key shared with the texture registry.
- **Gain (est., sim analyst):** 0.9–1.5 ms on every frame.
- **Parity risk:** stale texture if a source block is rewritten in place under the same pointer.
  **Proof:** assert mode — on every front-cache hit also compute `on16_hash` and require equality
  (host, all golden scenes + a 2,000-frame `TUROK_FAKEINPUT` run with pickups/damage so the HUD
  changes); IDENTITY-GATE (`w0`, `pause`, `tint`, `particles` carry the HUD).
- **Host check:** HOST-GATE + IDENTITY-GATE.
- **Appliance:** `hud` and `game` fall by a constant on every frame.
- **Deps:** item 1. **Size:** sonnet. **Wave:** 1.

### 9. MATREG-SPLIT — take lights out of the material key; cache the plan

- **Why:** the registry key includes the light set, and lights are per object, so 124 of 150 draws
  at warp 6000 create their own 808-byte entry — the "registry" deduplicates almost nothing in
  heavy views, and `c3d_plan_build` (552-byte memset + stage planning) is redone for every draw
  although its inputs repeat.
- **Files:** `port/src/tgfx_c3d.c` (`C3dLitSet`/`C3dNatMat` :3108–:3116, `c3d_native_stage_mat`
  :3287–:3470, `c3d_plan_build` :1886, `tgfx_c3d_apply_native_draw` :3584 light block),
  `port/fast3d/gfx_citro3d.cpp` (`NatDraw` struct, `gfx_citro3d_native_queue` :3118 signature and
  the `replayRange` call :3432/:3434).
- **Change:**
  1. Intern light sets in their own small per-frame table; `NatDraw` carries `matIdx` + `litIdx`.
  2. Key the material registry on plan + material only.
  3. Cache plans keyed on the real inputs of `c3d_plan_build`: `key.combine`, `key.render`,
     `key.flags`, 2-cycle bit, depth test/write/compare/src-prim/zmode, fog mode, fog rgba/mul/off,
     and the cfg values it reads (`g_cfg_nativefog*`, `g_cfg_natcull`). Per-draw `fog_alpha` is
     applied after the cache lookup, as now.
- **Gain (est.):** a further ≈ 0.5 ms light, 2–3 ms heavy after item 3 (fewer, smaller entries;
  no per-draw plan build).
- **Parity risk:** medium — the same uniforms and TEV state must reach the GPU for every draw.
  **Proof:** assert mode that rebuilds the old combined entry per draw and compares the plan bytes,
  the material bytes and the light arrays actually uploaded; `tgfx_c3d_mat_selftest` must pass;
  device `capture_frame` AE 0 on warps 0/2000/6000.
- **Host check:** HOST-GATE + 3DS-GATE.
- **Appliance:** `mat` falls again; `mats` drops sharply at warp 6000 (expect ~20–40, not ~124).
- **Deps:** items 1, 3. **Size:** sonnet. **Wave:** 3.

### 10. REPLAY-UNIFORMS — build the per-draw uniform block once, not once per eye

- **Why:** `tgfx_c3d_apply_native_draw` runs per draw **per eye** and rebuilds `uvx`/`tgv`/`lights`
  from scratch each time (224 bytes of memset, float work, a 144-byte `memcmp` in
  `c3d_native_upload`), although nothing in them depends on the eye. Only the MVP does.
- **Files:** `port/src/tgfx_c3d.c` only (`tgfx_c3d_apply_native_draw` :3584–:3915, in particular
  :3799–:3900; `c3d_native_upload` :2827; `tgfx_c3d_apply_native_uv` :5424).
- **Change:** compute the `uvx`/`tgv`/bools block when the material entry is created and the
  light block when the light set is interned (item 9); at replay compare small integer ids against
  the last uploaded ids instead of `memcmp`ing the arrays, and upload only on change. The MVP stays
  per draw per eye. Texture size inputs (`pw`/`ph`/`us`/`vs`) are stable for a frame; resolve them
  at stage time.
- **Gain (est.):** 0.3–0.5 ms light, 1.5–2 ms heavy **per eye** (doubles with the slider up).
- **Parity risk:** low. **Proof:** assert mode comparing the precomputed block with the block the
  old code builds, for every draw of both eyes; device AE 0 in mono and stereo.
- **Host check:** HOST-GATE + 3DS-GATE.
- **Appliance:** `apply`, `eyeL`, `eyeR`, `end` fall; run once with the slider down and once up.
- **Rules:** P2 (both-eye targets preserved), R4 (no doubles introduced).
- **Deps:** items 1, 9. **Size:** sonnet. **Wave:** 4.

### 11. ASSET-WORKER — asynchronous cart-block decompression (the shared asset worker) *(sim analyst #4; owner decision)*

**Owner decision (2026-12-08):** streamed cart blocks are decompressed **asynchronously**, not
merely budgeted, and the worker is built so the same one later pages in HD textures (roadmap
`docs/RENDER_FEATURES_ROADMAP.md` §4.1).

**Rank note.** This is the first of the spike items. It stays at 11, behind the per-draw items,
for two reasons the implementer must keep in view. It is the most expensive and riskiest item in
the plan. And run B2's own percentiles bound how many slow frames it can explain: `game` is >= 9 ms
in at most 10% of samples, while 29% of samples are slow and `c3dcpu` p90 is 17 ms — so most slow
frames are not cart-block frames. This item is aimed at the `game` tail (including the 258 ms
outlier). Its measurement runs in wave 0 and its audit in wave 1, so the long pole starts early.

- **Why:** `CCartCache__RequestBlock` (`src/PR/tengine/cart.c:1597`) copies the block from the ROM
  image and calls `CCartCache__BlockReceived` (`:1776`, call at `:1727`) immediately, which runs the
  requester's `pfnDecompress` and `pfnBlockReceived` inside the frame. Per the sim analyst (host
  callgrind, scaled):
  - `CGeometry__Decompress` 6–12 ms, of which `UnpackRNC` 3–5; `DecompressAnim` 2; texture
    decompress 1.6 per block;
  - 0.07–0.35 blocks per frame.

  One block is most of a 60 fps frame. Fast frames idle ~6–8 ms in the vblank wait (measured
  FrameSync wait p50 8 ms); that idle time can do the decompression.

- **A correction to the stated rationale — read before designing.** The rationale given for this
  item was "the N64 engine was built for asynchronous DMA and the port made it synchronous". The
  source does not support the second half. The synchronous request is in the engine's own code:
  the non-`WIN32` path at `cart.c:1705-1727` is commented `// FOR NOW, REQUEST IS SYNCHRONOUS`, is
  not `PLATFORM_PORT`-gated, and the commented-out `osPiStartDma` variant beside it also blocks on
  the DMA message. What **is** original is the asynchronous *interface*: the notify list, the two
  callbacks, the comment at `:1631` ("DON'T clear target address pointer! This way it can continue
  using old data until new data comes back"), and callers that return "do I have it yet"
  (`textload.c:67-73`). So the design intent supports late arrival, but **no code path in this
  tree has ever delivered a block late**; the only exercised analogue is the allocation-failure
  path, where a request also returns without data. Tolerance of lateness is a hypothesis to prove
  per call site (stage A), not a given. The owner should know this before the worker is built: it
  raises the risk, it does not change the decision.

- **Facts that shape the design (read from source at `1594a35`):**
  - 43 `CCartCache__RequestBlock` call sites: `scene.c` 24, `romstruc.c` 15, and one each in
    `geometry.c:1954`, `textload.c:67`, `particle.c:1848`, `cart.c`.
  - The ROM is in memory on every target (`romPiRead` is a `memcpy`, `port/src/romdata.c:181`). No
    file I/O is involved; the worker can read compressed bytes straight from the ROM image.
  - The RNC unpacker keeps **file-scope global state** (`unpack.c:25-28` bit buffers,
    `huffman.c:14-21` tables). It is not re-entrant: two threads must never be inside it at once.
  - `CGeometry__Decompress` (`geometry.c:2129`) is more than an unpack. After
    `CCacheEntry__DecompressTemp` it restructures the block, allocates from the game pool
    (`CCartCache__Alloc`, `cart.c:1441`, which can **discard cache entries**) and builds native
    meshes (`tgfx_mesh_create`, `linearAlloc`, the owner ledger). None of that is thread-safe.
    **Only the pure byte transform — the RNC unpack (3–5 of the 6–12 ms) and the texture and
    animation unpacks — can move to a worker without a much larger refactor.** The remainder still
    runs on the main thread at completion. Do not promise more than that.
  - Worker precedent and its rules: the audio thread (`port/src/audio_3ds.c:373-386`, core 1 with
    `APT_SetAppCpuTimeLimit`), the facade-bake worker (`port/fast3d/gfx_citro3d.cpp:1328-1383`,
    `LightLock` + `LightEvent`), and the linear-heap lock (`port/src/linheap_3ds.c`,
    `--wrap=linearAlloc` at `Makefile.3ds:111`).

- **Files:** `src/PR/tengine/cart.c` (:1597–:1900), new `port/src/asset_worker.{c,h}` (3DS thread;
  on PC a host thread or a synchronous fallback behind the same API), a new wrapper TU that
  compiles a private copy of the unpacker for the worker, `Makefile.3ds` and `tools/build_port.sh`
  (new TUs), the 3DS exit path in `port/fast3d/gfx_3ds.c` (`gfx_3ds_handle_events` :203), and
  call-site edits only where stage A proves they are needed.

- **Change — four stages, each its own commit, each gated on the previous one's data:**

  **Stage 0 (inside item 1, wave 0): measure on the device first.** Per frame: `blk` time and
  count. Per event: requester type (geometry / animation / texture / raw), compressed and
  decompressed size, and the time in the pure unpack (`CMP_DecompressData`, `cart.c:2580`)
  separately from the rest of `pfnDecompress` and from `pfnBlockReceived`. Also the vblank idle the
  same frame had. **Go/no-go:** continue only if the pure-unpack time is material in the frames
  that miss (suggested bar: >= 3 ms in >= 5% of frames on the walk run). If the cost is mostly the
  non-unpack remainder, a worker cannot remove it and the item returns to the planner. This is the
  device data P4 requires before a thread is added.

  **Stage A (wave 1): call-site audit + deterministic late delivery, no thread.**
  1. Classify all 43 call sites as *tolerant* (the caller tests its target entry and skips use
     until it is present) or *immediate* (it dereferences the result in the same call chain), and
     record the table in the commit. This is "find where the engine waits": there is no explicit
     wait anywhere, every site implicitly waits today.
  2. Add `CCartCache__RequestBlockNow` (today's behaviour). Route through it every *immediate*
     site, every request made outside `MODE_GAME`, and every request during level load.
  3. Add a deferred mode common to host and 3DS behind a key (`TUROK_CART_LATE=N` / cfg
     `assetworker`): a *tolerant* request is queued and its `BlockReceived` is delivered N frames
     later, on the main thread, at one defined drain point (top of the frame pump, before any
     request of that frame), in request order. Buffers are allocated at request time exactly as
     now, so allocation and discard order do not change. N=0 is today's code path, bit-identical.
  4. Prove tolerance: ASan and UBSan builds (`tools/build_port.sh asan|ubsan`) over scripted
     fakeinput walks on warps 0/2000/6000 at N=1, 3, 10 with no fault; log each block's request
     frame and publish frame and show no request starves; after the walk stops, a captured frame
     equals the N=0 frame (max_delta 0). A same-address request made while one is in flight joins
     it (the existing `alreadyRetreiving` path, `:1647-1659`), or, through `RequestBlockNow`,
     completes the pending one first.

  **Stage B (wave 3): split the work, still single-threaded.** A deferred request becomes a job
  with two halves. `transform` = "unpack these ROM bytes into this pre-allocated buffer": pure — no
  cache, no allocator, no globals except the unpacker's. `publish` = everything else (cache-entry
  bookkeeping, the non-pure rest of `pfnDecompress`, `pfnBlockReceived`), run at the drain point.
  The decompressed size comes from the RNC header (`CMP_GetDecompressedSize`, `cart.c:2559`), so
  the main thread allocates the output from the game pool at request time. An in-flight buffer is
  pinned (not in the cache lists) until it is published. Prove on host that N=1 with the split
  equals N=1 without it (state hash, item 2).

  **Stage C (wave 4): the worker.**
  1. One thread, created at init with `threadCreate`, **on core 0 (the app core), one priority
     step below the main thread** (read the main priority with `svcGetThreadPriority`, as the
     existing workers do). Horizon scheduling is strict priority: the worker runs only while the
     main thread is blocked — the FrameSync vblank wait and the cap sleep — and is preempted the
     moment the vblank event wakes the main thread. Decompression therefore uses idle time only.
  2. The worker waits on a `LightEvent`, takes one job from a bounded FIFO, runs `transform` with
     **its own private copy of the unpacker state** (build `unpack.c`/`huffman.c` a second time
     through a wrapper TU that renames their globals and entry points — no edit to the original
     files), marks the job done, loops. It performs no `malloc`/`free`, no `linearAlloc`, no stdio,
     no logging and no cache-structure access, which makes the newlib-heap and linear-heap locking
     questions moot by construction; assert it rather than assume it. Queue operations take a
     `LightLock` held for O(1) work only. No lock is ever held across the unpack (P4).
  3. Drain point (main thread): publish finished jobs in **request order**. A later job is never
     published before an earlier one, even if it finished first. If the oldest job is not
     finished, stop for this frame. Callback order therefore matches today's.
  4. Starvation and "need it now". When the main thread is saturated the worker gets no time, so a
     low-priority worker alone would never deliver during a heavy stretch. A job older than K
     frames (start with K=2), or one whose address is requested through `RequestBlockNow`, is
     finished on the main thread: if the worker has not started it, the main thread takes it and
     runs `transform` itself with the main copy of the unpacker; if the worker is mid-job, the
     main thread blocks on that job's completion event — it is then asleep, so the worker has
     core 0 to itself and finishes at full speed. This is the only place the main thread waits on
     the worker, it is bounded by one block, and it is instrumented. The frame never silently
     draws without a block it needs.
  5. Bounds: queue depth <= 8 jobs, static job slots, and a stated cap on pinned in-flight bytes
     in the game pool; when either is hit, further requests take the synchronous path. The Old-3DS
     main heap is 10 MB — the worker adds no heap use. Size the worker stack against the
     unpacker's real depth (thread stacks come from the linear heap — `linheap_3ds.c:232`).
  6. Shutdown: signal, wake and `threadJoin` the worker before the cart cache or ROM image is
     released and before `exit(0)` in the HOME/quit path (the joinable-thread crash on
     `svcExitProcess` is documented at `gfx_3ds.c:203-222`). Do not block `aptMainLoop` on it.
  7. Instrument in `[hwtime]` (harness-only): queue depth per frame (max), worker busy ms per
     frame, main-thread wait ms in step 4, blocks published per frame, jobs stolen vs completed by
     the worker, and frames-late per block.
  8. API shape for the later HD-texture page-in: the job is "transform bytes A into buffer B, then
     publish on the main thread"; keep the cart-specific parts out of `asset_worker.{c,h}`.

- **Core 1 is a measured alternative only.** It is the Old-3DS system core, capped at 30% by
  `APT_SetAppCpuTimeLimit`, and the audio mix already uses ~2–9 ms of every 16.7 ms there; a second
  consumer risks audio underruns. Try it only if stage C's data shows core-0 idle is insufficient,
  as its own commit, with the `[audio]` report showing 0 underruns.

- **Gain (est.):** removes the pure-unpack share of a block from the frame it lands in — up to 3–5
  ms per geometry block, ~2 ms per animation block, ~1.6 ms per texture block — where the idle time
  covers it, and spreads bursts over frames. It does **not** remove the main-thread publish of a
  geometry block (est. 3–7 ms of the 6–12). Stage 0 replaces these with device numbers. It is also
  the foundation for HD page-in.

- **Parity risk: the highest in the plan.**
  - Pixels: an asset can appear one or more frames later than on PC GL (pop-in on transition
    frames). It changes **when** an asset appears, never **what** is drawn once it is present;
    settled frames must be identical. The host default is synchronous (worker compiled but
    inline), so the committed goldens stay deterministic; cfg `assetworker` A/Bs it.
  - Gameplay: an instance whose animation block is late skips its advance on those frames
    (`romstruc.c:8814`), so timing can shift by frames. Report the measured frames-late
    distribution so the owner's acceptance of asynchronous arrival is informed.
  - Threading: a use-after-free of a pinned buffer, a re-entered unpacker, or a cache structure
    touched off-thread is silent memory corruption on a target with no fault handler.
  - **Proof:** IDENTITY-GATE at default settings after every stage (max_delta 0); stage A's
    ASan/UBSan walks at N=1/3/10; DETTICK-GATE and item 2's state hash for stage B; a host TSan run
    with the worker forced on (`tools/build_port.sh` with `-fsanitize=thread`, or note why it is
    not possible); on device a `capture_frame` A/B of a settled frame (AE 0 vs base) and a
    30-minute walk soak with the worker on, including HOME return, lid sleep/wake and clean exit
    (P6).

- **Host check:** HOST-GATE + IDENTITY-GATE after each stage; stages A/B add the sanitizer walks and
  the DETTICK-GATE; stage C adds the TSan run and the 3DS-GATE.

- **Appliance:** stage 0 — the block fields of item 1 on the walk run. Stage C — `blk` (main-thread
  cart time) max and `game` p90/p99/max fall on the walk run, p50 unchanged; worker busy <= the
  vblank idle; main-thread wait ~0; 0 audio underruns (the `[audio]` line); 0 C3D/linear-heap
  failures.

- **Rules:** P4 (documented ownership of every shared object, no lock across slow work, no
  busy-spin, bounded queue, join on shutdown; **the thread count, priority and affinity change is
  justified by the stage-0 data and the commit carries the before/after device numbers**), P3
  (pinned buffers stay valid until published), P5 (no decode added to frame-critical work), P1,
  R1 (read FPSCR back at worker entry and comment it, even though the unpack is integer-only).

- **Deps:** item 1 (stage 0), item 2 (DETTICK, state hash). Same file as items 21 and 23
  (`cart.c`, disjoint regions). **Size:** sonnet for stages A and B. Stage C is threading work on a
  target with no fault handler: give it to the strongest implementer available, and the coordinator
  reviews the diff before any hardware run. **Waves:** 0 (stage 0, in item 1), 1 (A), 3 (B), 4 (C).

### 12. SEQ-PRELOAD — move music-sequence decompression off the region-crossing frame

- **Why:** vault note `10-projects/turok/findings/combat-frame-protocol.md` Addendum 2 measured `simM` p95 = 111 ms
  as the player crosses region boundaries: a one-time-per-tune decompress landing mid-gameplay. It
  already has a harness bucket (`plat3dsHwSimMusAdd`, `tengine.c:5419-5424`).
- **Files:** the sequence load path reached from `UpdateSeq` (`src/PR/tengine/tengine.c:5424`) and
  the cart cache request it issues; level-load code that knows the level's tune set.
- **Change:** request the level's region tunes during level load so they are resident in the cart
  cache before play. The finding warns that the sequence state machine and the cache's eviction
  budget are both involved: show the cache budget before/after and that preloaded tunes are not
  evicted by the first minute of play.
- **Gain (measured spike):** removes a ≈ 100 ms hitch per first region crossing.
- **Parity risk:** audio timing only. **Proof:** IDENTITY-GATE (pixels unchanged); the same tune
  starts at the same `game_frame_number` on a scripted host walk (log sequence starts).
- **Host check:** HOST-GATE + IDENTITY-GATE.
- **Appliance:** `simM` p95/max fall on the warp 2000 patrol run.
- **Rules:** P5.
- **Deps:** item 1. **Size:** sonnet. **Wave:** 3.

### 13. NEARESTREGION — grid lookup instead of a 3,260-region scan *(sim analyst #6)*

- **Why:** `CScene__NearestRegion` tests every region in the level linearly (sim analyst: ≈ 4 ms
  per call). Callers include `pickup.c:1460` (every spawned pickup, i.e. combat) and the cinematic
  camera.
- **Files:** `src/PR/tengine/scene.c` only (`CScene__NearestRegion` :4549).
- **Change:** use the region-block grid the engine already has (the pattern in
  `CGameRegion__FindNextLowerRegion`, `romstruc.c:5373`) to enumerate candidate regions, then apply
  the existing in-region / ground-height / closest test to the candidates only. If the grid query
  finds no containing region, fall back to the full scan (the function's no-hit behaviour must not
  change).
- **Gain (est., sim analyst):** ≈ 4 ms per call → well under 0.1 ms.
- **Parity risk:** gameplay — a different region for a position on a boundary. **Proof:** assert
  mode on host: run old and new on every call and compare pointers over the golden scenes plus a
  5,000-frame fakeinput run on warps 0/2000/6000 (0 mismatches); DETTICK-GATE state hash identical.
  Tie-breaking (first region at equal distance) must match the scan order — iterate candidates in
  ascending region index.
- **Host check:** HOST-GATE + IDENTITY-GATE + the assert run.
- **Appliance:** `game` max falls in a combat run with pickups.
- **Rules:** R3 (the in-region float predicates are ported gameplay tests — do not touch them).
- **Deps:** none. **Size:** sonnet. **Wave:** 1.

### 14. FONTCACHE — front cache for font glyph textures *(sim analyst #5)*

- **Why:** `onfont_tex2` / `COnScreen__WriteText` rebuild the glyph pixel block and hash it with a
  byte-wise FNV-64 for every glyph drawn, every frame text is on screen. Sim analyst: 1.4–2.8 ms on
  text frames.
- **Files:** `src/PR/tengine/onscrn.c` only (glyph hash :3266–:3280 and :3343–:3354, `onfont_tex2`
  call sites :2535, :2761, :2800).
- **Change:** same shape as item 8: a front cache keyed on `(glyph tile ptr, ramp ptr, gw, gh,
  prim rgb, env rgba)` that returns the stored texture handles before any pixel build or hash.
  Leave the hash and the texture content untouched.
- **Gain (est., sim analyst):** 1.4–2.8 ms on frames that draw text.
- **Parity risk / proof:** as item 8 (assert: on a hit, the full path produces the same hash);
  IDENTITY-GATE with `title`, `pause`, `map` (text-bearing scenes).
- **Host check:** HOST-GATE + IDENTITY-GATE.
- **Appliance:** `hud` falls on a run with text up (pause menu, pickup messages).
- **Deps:** item 1; same file as item 8 — run after it. **Size:** sonnet. **Wave:** 2.

### 15. SIMGATE — do not run simulation on render-only frames *(sim analyst #1)*

- **Why:** on render-only frames `frame_increment` is forced to 0 (`tengine.c:5155`) but the draw
  traversal still calls the simulation: `CGameObjectInstance__DoAI` (`romstruc.c:8747`, `:8806`),
  `CGameObjectInstance__Advance` (`:8815`), `CScene__BuildInstanceCollisionList` (`scene.c:2674`),
  `CScene__SendStaticEvents` (`:2744`), `CSimplePool__Advance` (`:2750`),
  `CParticleSystem__Advance` (`:2773`), `CTMove__UpdateTurokInstance` (`tengine.c:5170`).
  Sim analyst: 0.5–2.5 ms per render-only frame.
- **Files:** `src/PR/tengine/romstruc.c`, `src/PR/tengine/scene.c`, `src/PR/tengine/tengine.c`.
- **Change:** gate each call on `g_turok_logic_tick`, one call site per commit, in that order of
  cost. A call may only be gated if running it with `frame_increment == 0` leaves the state hash
  unchanged (item 2); if it does not, it is doing real work on render-only frames today and the
  finding goes to the coordinator instead of being gated.
- **Gain (est., sim analyst):** 0.5–2.5 ms on render-only frames. **It does not lower the cost of
  logic frames**, which are the binding ones — this ranks below the per-draw items for that reason.
- **Parity risk:** high for this codebase: exact-equality timers and position snapshots keyed to
  `frame_increment` have broken three times. **Proof:** DETTICK-GATE — state-hash stream and the
  captured frames identical to base at `TUROK_TICK_DIV=2` and `=4`, 600 presents, warps
  0/2000/6000, plus a respawn and a warp in the script. IDENTITY-GATE alone proves nothing here.
- **Host check:** HOST-GATE + IDENTITY-GATE + DETTICK-GATE.
- **Appliance:** `ai`, `adv`, `game` fall on `lt=0` frames only; `lt=1` frames unchanged.
- **Deps:** items 1, 2. **Size:** sonnet. **Wave:** 2.

### 16. PACE — the fps-60 sleep cap and the vblank wait are two pacers *(hypothesis)*

- **Why:** at `fps 60` the cap in `osViSwapBuffer` (`os_shim.c:290-303`) sleeps until 16.67 ms after
  the previous swap point, and `C3D_FrameBegin(SYNCDRAW)` then also waits for vblank. The swap
  point sits mid-frame (after staging). From the code: once a long frame moves the swap point late
  in the vblank interval, the sleep holds it there on the following frames, which removes slack
  for `end` + `game` and can push an otherwise fast frame over the vblank. The sleep is also
  counted as CPU work in every figure so far. **This is derived from reading the code, not
  measured.** AGENTS.md P3: no redundant vblank waits; measure wait separately from CPU.
- **Files:** `port/src/os_shim.c` only (:282–:303).
- **Change:**
  1. No code: the coordinator runs `fps 0` + `tick 30` against `fps 60` + `tick 30` with item 1's
     `pace` field. If `pace` is ~0 and the slow-frame count is equal, close this item as refuted.
  2. If confirmed: on 3DS, when the cap is at or above the display rate, do not sleep — SYNCDRAW is
     the pacer. Caps below the display rate (the default 30) keep the sleep.
- **Gain:** unknown until step 1; upper bound is every follow-on slow frame.
- **Parity risk:** none for pixels; frame pacing changes. **Proof:** DETTICK-GATE unaffected (host
  path untouched: `PLATFORM_3DS` only); appliance present-interval histogram (`diagperf 1`).
- **Host check:** HOST-GATE.
- **Appliance:** `pace` → 0; count of frames >= 25 ms falls with CPU fields unchanged.
- **Deps:** item 1. Touches `os_shim.c` (items 1, 2). **Size:** haiku for step 2. **Wave:** 1
  (step 1 is an appliance run, no implementer).

### 17. VIEWPORT-DEDUP — do not re-send an unchanged viewport/scissor per draw

- **Why:** `applyViewport` calls `C3D_SetViewport` and `C3D_SetScissor` for every draw of every eye
  (`gfx_citro3d.cpp:3408`, `:3559`). Each call runs two `f32tof24` and two `f32tof31` conversions
  and marks the viewport and scissor dirty, so every draw re-emits ≈ 12 GPU command words. The
  rectangle changes a handful of times per frame.
- **Files:** `port/fast3d/gfx_citro3d.cpp` only (`applyViewport` :3042–:3080; the range start in
  `replayRange` :3294; the depth-clear branch :3359–:3360 which sets its own viewport).
- **Change:** shadow the last applied portrait rect + scissor; skip both calls when equal;
  invalidate the shadow at the start of each `replayRange`, after the depth-clear branch, after
  `C3D_FrameDrawOn`, and in `replayBottom`/`fbBlit` (every place that calls `C3D_SetViewport`
  directly — grep them all).
- **Gain (est.):** 0.1 ms light, 0.4 ms heavy per eye.
- **Parity risk:** a missed invalidation draws with a stale viewport. **Proof:** assert mode (cfg
  key that re-applies always and counts skipped-but-different events — must be 0); device AE 0
  including the `pause` and `map` scenes and stereo.
- **Host check:** HOST-GATE + 3DS-GATE.
- **Appliance:** `dcall`/`eyeL` fall slightly; the `[c3d] replay ... gpuwords=` figure falls by
  ≈ 12 × draws.
- **Deps:** item 1. **Size:** haiku. **Wave:** 1.

### 18. CAPTURE-LEAN — stop copying the light set into every staged record

- **Why:** every staged draw calls `turok_native_publish_lights` and copies 8 light coefficient
  rows, colours and look-at axes into a 312-byte `TGfxNativeDraw`, then replay copies them back
  through `tgfx_native_set_lights` (`tgfx_common.c:1136`, `:871`, `:1664-1671`). Most consecutive
  draws publish an identical set.
- **Files:** `port/src/tgfx_common.c` only (`turok_native_capture_lights` :1136,
  `turok_native_publish_lights` :871, `TGfxNativeDraw` :990–:1023, the replay block :1664–:1671).
- **Change:** keep a per-frame table of distinct published light sets; the record stores an index.
  `turok_native_publish_lights` must still run at every stage (it advances the coefficient cache —
  see the comment at :1133) but may skip the table insert when the published set equals the last.
  Replay resolves the index and calls the same setters only when the index differs from the
  previous draw's.
- **Gain (est.):** 0.2 ms light, 0.8 ms heavy.
- **Parity risk:** low; shared TU, so the PC build proves it. **Proof:** IDENTITY-GATE (max_delta
  0 on all scenes, `w6000`/`fxglare` exercise per-object lights).
- **Host check:** HOST-GATE + IDENTITY-GATE.
- **Appliance:** `cap` and `stage` fall.
- **Deps:** item 1. Same file as item 7 (disjoint regions) — schedule in a later wave.
  **Size:** sonnet. **Wave:** 2.

### 19. EARLY-BEHIND — drop behind-the-eye meshes at stage time, not at replay

- **Why:** the 3DS arm drops a mesh wholly behind the eye in `tgfx_draw_mesh_mvp`
  (`tgfx_c3d.c:5087`), after the record was captured, lights published and the replay setters run.
  vault `10-projects/turok/findings/pd-revision-3-native-near-clip.md` measured 35 of 126 draws fully behind at warp 6000
  (0 at warp 2000).
- **Files:** `port/src/tgfx_common.c` only (`turok_native_stage_impl` :1437–:1460).
- **Change:** after `turok_native_mtx_get_mp`, call `tgfx_mesh_near_state(m, mp)`; on
  `TGFX_NEAR_BEHIND` return 0 without consuming a record — but still call
  `turok_native_publish_lights()` first, because skipping it drifts the coefficient cache (comment
  at :1133). Both backends already drop BEHIND (GL at `tgfx_gl.c:2613`, 3DS at `tgfx_c3d.c:5087`), so
  the drawn set is unchanged. Check every caller's handling of a 0 return (`geometry.c:1703`
  treats it as "not staged" — confirm that has no fallback draw).
- **Gain (est.):** 0 light; 0.5–1.5 ms where a quarter of the sections are behind.
- **Parity risk:** low. **Proof:** IDENTITY-GATE; `TUROK_NATIVE_NEARLOG=1` behind-counts equal to
  base.
- **Host check:** HOST-GATE + IDENTITY-GATE.
- **Appliance:** `draws` unchanged (it counts queued draws), `behind` → 0, `cap`/`stage` fall at
  warp 6000.
- **Deps:** item 18 (same function region). **Size:** haiku. **Wave:** 3.

### 20. DYN-DIRECT — expand dynamic draws straight into the VBO

- **Why:** `c3d_dyn_submit` expands each dynamic draw into a scratch buffer and then
  `gfx_citro3d_native_queue` copies it again. Particles and HUD quads are one draw each, so combat
  and text frames pay this per quad.
- **Files:** `port/src/tgfx_c3d.c` (`c3d_dyn_submit` :6142–:6190),
  `port/fast3d/gfx_citro3d.cpp` (a reserve/commit pair beside `gfx_citro3d_native_queue` :3118).
- **Change:** reserve `nv` vertices in the streaming region, expand directly into it, then stage
  the material against that span and commit the `DrawCmd`. If material staging fails, roll the
  reservation back.
- **Gain (est.):** ≈ 2–4 µs per dynamic draw; 0.1–0.3 ms in particle-heavy frames.
- **Parity risk:** none (same bytes). **Proof:** assert mode `memcmp` vs the old scratch; device AE
  0 on `particles`/`fx6000`.
- **Host check:** HOST-GATE + 3DS-GATE.
- **Appliance:** `vbo` falls on a firing run; `dyn` unchanged.
- **Deps:** item 4 (same queue code). **Size:** haiku. **Wave:** 4.

### 21. INLINE — header-inline four hot cross-TU helpers *(sim analyst #7)*

- **Why:** sim analyst call counts per frame: `CVector3__Subtract` 996 (from `volume.c:99-124`),
  `CIndexedSet__GetAddress` 1,433, `CIndexedSet__ConstructFromRawData` 1,058,
  `CCacheEntry__GetData` 430. Each is a few instructions behind a cross-TU call. >= 256 calls/frame
  makes them HOT under AGENTS.md §9c.
- **Files:** `src/PR/tengine/graphu64.c` :736 + its header, `src/PR/tengine/cart.c` :57, :121, :1162
  + `src/PR/tengine/cart.h` :198, :224, :286.
- **Change:** provide `static inline` definitions in the headers (keeping one out-of-line
  definition for any address-taken use), with identical bodies. Do **not** enable LTO instead —
  that is a flag change needing its own R10 evidence.
- **Gain (est., sim analyst):** 0.2–0.5 ms/frame.
- **Parity risk:** none if bodies are identical; float results could differ only if the compiler
  contracts differently after inlining. **Proof:** IDENTITY-GATE max_delta 0 and DETTICK-GATE
  state hash; disassemble one caller on ARM to show the call is gone (P6).
- **Host check:** HOST-GATE + IDENTITY-GATE + a clean `make -f Makefile.3ds`.
- **Appliance:** `game`/`env` fall slightly.
- **Rules:** R10 (no flag change), R4.
- **Deps:** none. Touches `cart.c`/`cart.h` (items 11, 23) — schedule apart. **Size:** sonnet.
  **Wave:** 1.

### 22. DEBRIS — remove debug-only work that runs with debugging off

- **Why:** `c3d_census_patch_reset` (`tgfx_c3d.c:3266`, body :4782) clears ≈ 30 KB of census grids
  and writes 1,920 floats every frame even when no census can run; `memset(sFbCopiedInStream)` and
  the 60-frame blocks in `gfx_citro3d_start_frame` (`gfx_citro3d.cpp:3922`, `:3947`) sit before
  `FrameBegin`. In harness runs (`debug 1`) `plat3dsHeapProbe` (:3950) walks the heap every 60
  frames and pollutes the measurement it is part of.
- **Files:** `port/src/tgfx_c3d.c` (:3221–:3286), `port/fast3d/gfx_citro3d.cpp` (:3835–:3960).
- **Change:** run the census resets only when `g_cfg_debug && !g_cfg_nocensus`; gate the heap probe
  on `g_cfg_memlog` alone (not `g_cfg_debug`) so a muted-census harness run does not include it.
- **Gain (est.):** ≈ 0.1 ms/frame; removes a periodic hitch from harness data.
- **Parity risk:** none. **Proof:** 3DS-GATE; with `debug 1` and census on, the census output for
  a `capture_frame` is byte-identical to base.
- **Host check:** HOST-GATE + 3DS-GATE.
- **Appliance:** `replay - fbw` falls by a constant; the every-60-frames spike disappears.
- **Deps:** none. Same files as items 3/17, disjoint regions. **Size:** haiku. **Wave:** 1.

### 23. RESETAGE — early-out when the entry is already at the head *(sim analyst #8)*

- **Why:** `CCartCache__ResetAge` (`cart.c:1344`) relinks the entry on every touch; sim analyst:
  ≈ 0.2 ms/frame, most calls being for an entry already at the head.
- **Files:** `src/PR/tengine/cart.c` only.
- **Change:** return immediately when the entry is already the list head and its age is already
  the reset value. The list order after the call must be identical to today's.
- **Gain (est., sim analyst):** ≈ 0.2 ms.
- **Parity risk:** cache eviction order. **Proof:** host assert comparing the full list order
  against the old routine on every call over the golden scenes; IDENTITY-GATE.
- **Host check:** HOST-GATE + IDENTITY-GATE.
- **Appliance:** `game` falls slightly.
- **Deps:** none. Same file as items 11, 21. **Size:** haiku. **Wave:** 1.

### 24. MORPH-INPLACE — re-expand morph meshes in place

- **Why:** `tgfx_mesh_update_verts` frees the cached expansion every frame for morphing sections
  (`tgfx_c3d.c:1364`), so the next draw `malloc`s and re-expands, and the AABB is recomputed from
  scratch.
- **Files:** `port/src/tgfx_c3d.c` only (:1359–:1371, :5102–:5127).
- **Change:** mark the expansion stale instead of freeing it; re-expand into the same block on the
  next draw (after item 4 that block is in linear memory — flush the rewritten range). The write
  happens at replay time, after `FrameBegin`, when the previous frame's GPU work is complete (P3).
- **Gain (est.):** removes one malloc/free pair and its fragmentation per morph mesh per frame.
- **Parity risk:** none. **Proof:** assert mode `memcmp` vs a fresh expansion; device AE 0 on a
  scene with a morphing object.
- **Host check:** HOST-GATE + 3DS-GATE.
- **Appliance:** `vbo`/`stage` fall slightly in scenes with animated geometry.
- **Deps:** item 4. **Size:** haiku. **Wave:** 4.

### 25. FOGALPHA-LEAN — cheaper per-draw fog sampling

- **Why:** materials planned with per-draw fog call `c3d_nat_fog_alpha` (`tgfx_c3d.c:3029`), which
  builds a full mono transform and full MVP and then uses only rows 2 and 3, and samples up to 63
  vertices with one `vdiv` each.
- **Files:** `port/src/tgfx_c3d.c` only (:3029–:3060).
- **Change:** compute only the z and w rows directly from `mp` (the mono transform is a fixed
  permutation — fold it algebraically and show the two rows are the same floats). Keep the sample
  set, the divide and the accumulation order exactly as they are: the result is an 8-bit constant
  on screen and must not move.
- **Gain (est.):** ≈ 1–2 µs per fogged draw; 0.05–0.3 ms.
- **Parity risk:** the 8-bit `fog_alpha` must be bit-identical. **Proof:** assert mode comparing
  old and new `fog_alpha` for every draw (0 mismatches over the device capture run).
- **Rules:** R7 (the divide stays: it is per-sample `cz/cw`, not hoistable), R2 (the final
  float→int stays outside the loop, as now).
- **Host check:** HOST-GATE + 3DS-GATE.
- **Appliance:** `mat` falls slightly.
- **Deps:** items 3, 9 (same function neighbourhood). **Size:** haiku. **Wave:** 4.

### 26. REPLAY-SETTERS — skip unchanged per-draw state setters in the staged replay

- **Why:** `tgfx_native_replay` calls eight state setters and several env-flag checks for every
  draw (`tgfx_common.c:1664-1671`, `rng_parse` :1624), although consecutive records usually carry
  identical fog/depth/aspect state.
- **Files:** `port/src/tgfx_common.c` only (:1600–:1730).
- **Change:** compare the record's state block with the previous record's and call the setters
  only on change (first draw of a frame always applies). Hoist the cached env checks out of the
  per-draw path into `tgfx_native_replay_all`.
- **Gain (est.):** 1–2 µs per draw; ≤ 0.2 ms.
- **Parity risk:** low; shared TU. **Proof:** IDENTITY-GATE max_delta 0.
- **Host check:** HOST-GATE + IDENTITY-GATE.
- **Appliance:** `replay - fbw - stage` falls slightly.
- **Deps:** item 18 (same region). **Size:** haiku. **Wave:** 4.

### 27. IDIV — remove runtime integer divides from per-section paths *(sim analyst #10)*

- **Why:** the ARM11 has no integer divide instruction (R11). `geometry.c:1235-1243` divides and
  takes two remainders per animated-texture section per frame; `hash.c:208` and `:272` take a
  remainder by a runtime table size per lookup (twice at :272, with the hash recomputed).
- **Files:** `src/PR/tengine/geometry.c` (:1233–:1243), `src/PR/tengine/hash.c` (:208, :272).
- **Change:** in `hash.c` compute the bucket once and reuse it; if the table size is always a
  power of two, prove it at construction and mask, otherwise leave the single `%`. In
  `geometry.c` skip the divide when `m_PlaybackSpeed == 1` and the remainder when
  `m_nBitmaps == 1` (exact identities).
- **Gain (est., sim analyst):** ≈ 0.1 ms.
- **Parity risk:** none (integer identities). **Proof:** IDENTITY-GATE; ARM disassembly showing
  the `__aeabi_idivmod` calls removed (P6).
- **Host check:** HOST-GATE + IDENTITY-GATE.
- **Appliance:** `drawp` falls slightly.
- **Deps:** none. **Size:** haiku. **Wave:** 2.

### 28. MEMCPY12 — fixed-size unaligned copy *(sim analyst #9)*

- **Why:** `turok_memcpy_unaligned` is called with a constant 12-byte size on hot collision paths
  (`wradcol.c:77-78`, `map.c:133-134`) and goes through a generic byte loop / library call.
- **Files:** wherever `turok_memcpy_unaligned` is defined (grep; `port/include/turok_align.h` is
  the documented home of the alignment accessors) — one definition.
- **Change:** when the size is a compile-time constant, use `__builtin_memcpy` (the compiler emits
  unaligned-safe byte/word loads for ARMv6 without `-mno-unaligned-access`). Do not introduce a
  misaligned word load: ARM11 faults on those — run the `ubsan` build.
- **Gain (est., sim analyst):** ≈ 0.05 ms.
- **Parity risk:** none. **Proof:** `tools/build_port.sh ubsan` clean on warps 0/2000;
  IDENTITY-GATE.
- **Host check:** HOST-GATE + IDENTITY-GATE + ubsan run.
- **Appliance:** within noise; accept on host evidence + no regression.
- **Deps:** none. **Size:** haiku. **Wave:** 2.

### 29. GETENV — cache per-call `getenv` lookups *(sim analyst #11)*

- **Why:** `ai.c:1882` and `onscrn.c:1221` call `getenv` on a per-frame/per-AI path; on newlib it
  walks the environment under a lock each time.
- **Files:** `src/PR/tengine/ai.c` (:1882), `src/PR/tengine/onscrn.c` (:1221).
- **Change:** read once into a function-static tri-state, as the rest of the port does.
- **Gain (est.):** small.
- **Parity risk:** none (the variables do not change at run time). **Proof:** IDENTITY-GATE.
- **Host check:** HOST-GATE + IDENTITY-GATE.
- **Appliance:** within noise.
- **Deps:** none. `onscrn.c` is shared with items 8 and 14 (distant line). **Size:** haiku.
  **Wave:** 3.

### 30. PARTBATCH-DESIGN — measure, then design, a batched particle transport

- **Why:** every particle is its own staged draw with its own material (per-particle alpha in
  `prim[3]`, `particle.c:3029`) — its own LoadTexture, record, registry entry, VBO span and C3D
  draw. In the combat protocol (Addendum 3, stereo) firing added ~14 ms to the median frame. Items 3–10
  lower the per-draw cost for particles too; whether a dedicated batch is still worth its risk is
  not knowable before item 1 reports `dyn` and per-draw cost on a firing run.
- **Files:** none in the first step (analysis); candidates are `src/PR/tengine/particle.c`
  :2930–:3040 and the dynamic transport in `tgfx_common.c`/`tgfx_c3d.c`/`tgfx_gl.c`.
- **Change:** step 1 — from item-1 data on a firing run, report dynamic draws per frame and their
  share of `stage` + `end` + `ltex` after items 3–10 have landed. Step 2 only if that share exceeds
  ~2 ms: write a design that keeps PC GL as ground truth (alpha moved to vertex colour requires a
  combiner change on **both** arms and a new golden for `particles`/`pflame`) and bring it back for
  approval. No implementation in this item.
- **Gain:** unknown by construction.
- **Parity risk:** high if implemented; none for the measurement.
- **Deps:** items 1, 3–10. **Size:** sonnet. **Wave:** 5.

---

### 31. MATH-ERRNO — `-fno-math-errno` on the 3DS build *(owner request; tail item)*

- **Why:** the owner asked for it explicitly. Every inline `vsqrt.f32` (76 sites) carries a
  compare-and-branch to one of 20 `bl sqrtf` errno fallbacks, which exist only to set `errno` on a
  negative input. Nothing in Turok reads math `errno`: `control.c:98` is a controller-status
  struct field, and `net3ds_log.c` handles socket errors.
- **Change:** add `-fno-math-errno` to the 3DS C/C++ flags in `Makefile.3ds`. This is the only R10
  build-flag change and needs R10's evidence: the real compile line, plus the `bl sqrtf` count
  before and after (it should be 0 after).
- **Gain (est.):** under 0.01 ms (sim analyst). Measured anyway.
- **Parity risk:** none for results. Unlike `-ffast-math`, no float value changes. **Proof:**
  IDENTITY-GATE on a host build with the same flag, and a `capture_frame` A/B on the appliance.
- **Appliance:** no regression in `game`/`tot`; record whether p50 moves.
- **Deps:** none. **Size:** haiku. **Wave:** 1 (touches only `Makefile.3ds`).

### 32. AUDIO-HW — synth as control engine, voices on hardware, one shared pack *(owner request)*

- **Why:** the software mix (VADPCM decode, resample, envelope, mix) costs about 12 ms of each
  16.7 ms audio frame on core 1 in the timedemo scene (`[audio] mix=`). At 60 fps, voice activity
  rises, and that headroom is the underrun risk. Moving voice playback to the 3DS DSP frees
  core 1, and core 1 could then host item 11's asset worker. The game thread gets no direct
  frame-time gain; audio already runs on the other core.
- **Precedent:** Perfect Dark, Old 3DS. Audio-thread work went from ~8,100 µs to 159 µs per call,
  staying ≥99.6% real time.
  - Recipe and traps: vault `30-architecture/patterns/keep-the-n64-synth-as-a-control-engine-and-play-its-voices-on-hardware.md`.
  - PD in-repo doc: `docs/dsp-sound-system.md` on its `dsp-audio` branch.
- **Owner constraints:**
  - The original synthesizer stays the control engine (sequencer, envelopes, voice allocation and
    stealing, pitch, pan, fx sends). Game behaviour must not change.
  - The **repacked samples must play on PC too**: the PC uses the same pack through a software
    voice model, so the repack is tested on the host.
  - The architecture is shared and tidy.
- **Architecture:**
  - Shared control engine: libaudio's frame with the audio-producing steps removed.
  - One small interface, `port/include/turok_voice.h`: start (sample, loop), rate, mix (front L/R +
    aux), stop.
  - Two backends of one file each: `voice_3ds.c` (ndsp channels; the DSP decodes DSP-ADPCM) and
    `voice_soft.c` (PC: DSP-ADPCM decode + resample + mix into the existing output).
  - Reverb (`AL_FX_CUSTOM`) stays one shared CPU implementation per bus.
  - **One pack format and one build tool** (`tools/`): dump every wave through the game's own
    loader on the headless host build, decode exactly as the N64 decoder does, and re-encode as
    DSP-ADPCM.
  - Key on (sample-table offset, decoded sample count, loop points), never on a ROM/host pointer.
  - Encode each loop from the history it wraps from (PD trap).
  - Ships in RomFS on 3DS and as a file on PC.
- **Steps (separate commits):**
  1. **Measure:** peak concurrent physical voices (Turok allows 32 via `maxPVoices`,
     `src/PR/tengine/audio.c:190`; the DSP has 24), the sample set and its total size.
  2. **Pack:** the tool plus a host decode check against the VADPCM decode, as a per-sample error
     report.
  3. **Interface and PC backend:** behind `audio_voices 0/1`, A/B against the current software
     mixer; envelope-aligned level and band comparison (PD: within 0.2 dB).
  4. **3DS backend:** ndsp channels, plus a voice-steal policy if the step-1 peak exceeds 24. Also
     a one-pole ~6 kHz low-pass per voice to match the N64 resampler's tone (PD finding).
  5. **Delete:** once proven on hardware, delete the software Acmd mixer path (`turok_amixer.c`,
     `turok_amixer_ref.inc`, the self-test), so the tree gets smaller.
- **Parity risk:** audible tone and levels, not game logic. Proof: the PC A/B metrics, then owner
  listening on the appliance.
- **Appliance:**
  - `[audio]` audio-thread busy time drops by an order of magnitude;
  - 0 underruns and 0 dropped DSP frames;
  - peak voices ≤ 24 (or steals logged);
  - no change in the game-thread buckets.
- **Deps:** none on the render items (audio files only); can run in parallel with the waves.
  **Size:** steps 1–2 sonnet; steps 3–4 sonnet with coordinator review; it is a design-heavy item.
  **Wave:** parallel track.

### 33. EYE-REPLAY — the right eye resubmits the left eye's GPU command list

- **Why:** with the slider up, the right eye re-runs the whole per-draw replay (material apply,
  texture bind, uniform upload, `C3D_DrawArrays`) for the identical draw list. Measured on the
  appliance (stereo on, timedemo, 39.4 draws): eyeL 2.70 ms, eyeR 2.59 ms; apply 2.68 and dcall
  1.91 are both-eye figures. That is ~66 µs per draw per eye, ~7 ms per frame at 110–120 draws.
  Items 10 and 26 tried to make the second apply cheaper and bought nothing; this item deletes it.
- **What made the eyes' commands differ:** only the clip transform. `buildTransform` gives the two
  eyes the same rows 0, 2 and 3; row 1 differs in its z and w terms (the shear). Rows 2 and 3 are
  pass-through, so for every vertex `y_R = y_L + dz·z + dw·w`, with `z`, `w` the clip values the
  left-eye mvp already produces (`dz`, `dw` = the difference of the two eyes' row-1 z and w).
  Everything else a draw sends (material, TEV, textures, viewport, uniforms) is eye-independent.
- **Change** (`tgfx_native.v.pica`, `tgfx_c3d.c`, `gfx_citro3d.cpp` end_frame):
  1. The native shader gets `eye` (c20, set once per eye pass) and a per-draw bool `eye3d` (false for
     2-D draws, which have no parallax): `ifu eye3d: r0.y += dp4(eye, r0)`. With `eye = 0` the add
     is exact, so mono and the left eye are bit-identical to before.
  2. The left eye's draws become a command list of their own, bounded by `C3D_FrameSplit`, that
     reads no GPU state written before it. In front of the boundary: the render target and `eye`
     (`C3Di_UpdateContext`, citro3d's own state flush, so nothing per-eye is inside the list). At the
     list start: every native shadow is dropped (material + TEV, uniform blocks, texture bind) and a
     program switch is left pending, so the first draws re-send what they read. At the end: the
     range's trailing program/transform state is flushed inside the list.
  3. The right eye clears its target, binds it, sets `eye = (0, 0, dz, dw)`, flushes, splits and
     queues the same list again (`GX_ProcessCommandList`). No per-draw CPU work.
  4. Fallback to the per-draw right eye: mono, the indirect (lens/blur) path, a `nativedrawprobe`
     build, no open citro3d frame, or a split inside the left range (the list base moved).
- **Exactness argument.** Each list run starts from "target + `eye`" and writes every other
  register it reads before reading it; citro3d's dirty flags are respected, not bypassed, so after
  the second run citro3d's record equals the GPU except viewport/scissor, which are re-flagged. The
  GPU reads the same vertex and texture memory twice: the queue runs only at `C3D_FrameEnd`, after
  every CPU write of the frame. The depth-clear quad (compatibility program, ±1.5 clip, constant far
  depth) keeps the left shear in the right eye; the shear moves it by row 1's w term (≤ 0.024 NDC at
  default tuning and 4× warp zoom, against a 0.5 margin), so coverage and the written depth are
  unchanged. The right eye's `y` is now `f24(y_L) + f24(dz·z + dw·w)` rather than
  `f24` of a premultiplied row: equal in real arithmetic, not in rounding. The right eye can differ
  from the old build by sub-pixel edge flips; the left eye and mono cannot.
- **Gain (est.):** eyeR 2.59 → ~0.1 ms at 39 draws (clear, target bind, one flush, two splits, one
  queue entry); ~7 ms at 110–120 draws. Added cost: one full state re-send per frame at the left
  list start (6 TEV stages, effect block, all native uniform blocks), the `ifu` + 2 instructions per
  3-D vertex on the GPU in both eyes, and 3 more GX queue entries per stereo frame (limit 32; ~11 used).
- **Parity risk:** low for the left eye and mono (exact); low-medium for the right eye (rounding).
  Hardware-only risk: the once-per-frame identical TEV/effect re-send at the list start is the
  register pattern the PICA opaque-alpha quirk is sensitive to (per-draw repeats are the known
  trigger; once per pass is what the replay already did for the compatibility shadows). Watch torch
  flames / billboards in the right eye.
- **Switch:** none. The A/B arms (`EYEREPLAY=0|2`, `CAPTURE_RIGHT`) were removed after the exactness proof;
  the resubmit path (former `EYEREPLAY=1`) is the only path.
- **Proof** (slider up and recorded for every arm; standing camera, `fakeinput 0`, `capture_frame 600`;
  one `BUILD=` directory per arm):
  1. Mechanism: `EYEREPLAY=1 CAPTURE_RIGHT=1` vs `EYEREPLAY=2 CAPTURE_RIGHT=1` → AE 0. Same math,
     list resubmitted vs drawn per draw.
  2. Left eye untouched: base vs `EYEREPLAY=1` (left capture) → AE 0, slider up. Mono: base vs
     `EYEREPLAY=1`, slider down → AE 0.
  3. Right-eye rounding: `EYEREPLAY=0 CAPTURE_RIGHT=1` vs `EYEREPLAY=1 CAPTURE_RIGHT=1` → report mae /
     bad_pct / max_delta; expect small, edge-only.
  4. Look at the right eye on the console in a torch/billboard scene (quirk watch).
- **Emulator pre-check (not proof; Mandarine, emurun config `factor_3d=50` so stereo is live, warp
  2000, `capture_frame 120`):** right eye 1 vs 2 identical; 1 vs 1 rerun identical; base vs 0
  identical; base vs 1 mae 0.0016, diff 0.30 %, bad 0.002 %, max 16. Left eye: base, 0 and 1 all
  identical. Right differs from left (mae 3.0), so the right capture is the right eye.
- **Host check:** 3DS-GATE. PC objects are unaffected (`tgfx_c3d.c`, `sys_3ds.c` are empty TUs on
  the host; `gfx_citro3d.cpp` and the shader are not built there).
- **Appliance:** `eyeR` falls to ~0.1 ms; `n_apply`, `a_*` and `dcall` halve; `eyeL` rises slightly
  (the list-start re-send); `gpu` unchanged or slightly up. Run slider up and slider down.
- **Deps:** none. **Size:** sonnet with coordinator review (hardware-only risks).

## 2. Waves

Within a wave no two items edit the same lines; where two items share a file the regions are
disjoint and named. Merge order inside a wave is the item order.

| Wave | Items | Shared-file notes |
|---|---|---|
| 0 | 1 INSTR (includes item 11 stage 0: per-block cost on the device), then 2 DETTICK; appliance baseline B3; PACE step 1 (config-only run) | 1 touches many files — land it alone, first. 2 follows (both edit `os_shim.c`). |
| 1 | 3 MATREG-LOOKUP · 5 TXIDC-O1 · 6 TEXLOOKUP-O1 · 7 OWNER-O1 · 8 HUDCACHE · 11 ASSET-WORKER stage A (if stage 0 says go) · 13 NEARESTREGION · 17 VIEWPORT-DEDUP · 21 INLINE · 22 DEBRIS · 23 RESETAGE · 16 PACE step 2 (if confirmed) | `tgfx_c3d.c`: 3 (:3287–:3470), 6 (:1097–:1243), 22 (:3221–:3286). `gfx_citro3d.cpp`: 17 (:3042–:3560), 22 (:3835–:3960). `cart.c`: 21 (:57, :121, :1162), 23 (:1344), 11A (:1597–:1900) — merge in that order. |
| 2 | 4 VBO-RETAIN · 14 FONTCACHE · 15 SIMGATE · 18 CAPTURE-LEAN · 27 IDIV · 28 MEMCPY12 | 4 owns `tgfx_c3d.c` :1244–:1380, :5041–:5370 and `gfx_citro3d.cpp` :111, :3118–:3146, :3682–:3691. 15 owns `romstruc.c`, `scene.c` :2664–:2775, `tengine.c`. |
| 3 | 9 MATREG-SPLIT · 11 ASSET-WORKER stage B · 12 SEQ-PRELOAD · 19 EARLY-BEHIND · 29 GETENV | 9 owns `tgfx_c3d.c` :3079–:3470 and :3584–:3915 plus `NatDraw` in `gfx_citro3d.cpp`. 12 and 15 both touch `tengine.c` — 15 is merged by then. |
| 4 | 10 REPLAY-UNIFORMS · 11 ASSET-WORKER stage C (the worker; coordinator review before hardware) · 20 DYN-DIRECT · 24 MORPH-INPLACE · 25 FOGALPHA-LEAN · 26 REPLAY-SETTERS | `tgfx_c3d.c`: 10 (:2822–:2896, :3584–:3915), 20 (:6142–:6190), 24 (:1359–:1371, :5102–:5127), 25 (:3029–:3060). |
| 5 | 30 PARTBATCH-DESIGN | Needs the post-wave-4 measurements. |

Re-measure on the appliance after every wave and re-rank the remaining items from the new
sub-buckets before starting the next one.

## 3. Expected outcome (estimates, to be replaced by item-1 data)

| | light view | heavy view |
|---|---|---|
| CPU work today (measured means) | 10.2 ms | 31.8 ms |
| Render staging: items 3, 4, 9, 18, 19 | −2.5 to −3.5 | −9 to −13 |
| Render submit: items 10, 17 (per eye) | −0.4 to −0.6 | −2 to −2.5 |
| Game-side per section: items 5, 6, 7, 21, 23, 27 | −0.8 to −1.2 | −3 to −6 |
| Constant: items 8, 22 (+14 on text frames) | −1 to −1.6 | −1 to −1.6 |
| Sum | ≈ −5 to −7 | ≈ −15 to −23 |

The light view would land around 4–5 ms and the heavy view around 9–17 ms. The heavy-view range
straddles the 15 ms target, so whether the plan is sufficient depends on numbers only item 1 can
give — chiefly the real draw count of the slow frames and the slider position. Spike items (11,
12, 13) are separate: they remove isolated long frames and do not change these means. Item 11's
ceiling is the pure-unpack share of each block, which item 1 measures on the device before any of
it is built.

## 4. Parked, with reasons

- **PIPE (stage before FrameBegin):** refuted by the measured 0 ms GPU drain.
- **Bottom-screen clear/transfer skip:** GPU-only saving; the GPU is not limiting in the measured
  mode. Revisit only if a stereo run shows GPU drain > 0.
- **Indexed 16-byte vertices (`C3D_DrawElements`):** cuts vertex count ≈ 7× and VBO bytes ≈ 18×,
  but after item 4 the CPU no longer touches those bytes per frame; it needs a second attribute
  layout and integer attributes (vault `citro3d-three-silent-pitfalls-...`). GPU-only gain.
- **Draw batching:** bounded by draws − unique materials (≤ 13 of 33, ≤ 26 of 150), and item 4
  removes the VBO contiguity it would need.
- **LTO / sinf-cosf LUT / double removal** (`-fno-math-errno` is item 31 at the owner's request): sim analyst measured ≤ 0.1 ms each;
  LUTs change gameplay (R6 forbids a 3DS-only fork), flags need R10 evidence. Not worth the risk.
- **Texture cache warming:** already tried and retired on Old 3DS (it worked and bought nothing).
- **Replacing the content hashes themselves** (`on16_hash`, texture/mesh content keys): they are
  shared keys (texture registry, baked-asset lookups). Items 8 and 14 avoid computing them; they do
  not change them.

---

# Phase 2 plan (real-play data, 2026-12-08)

Branch `perf/phase2-plan` (= `perf/o3ds-60fps` + `perf/realplay-bench`). Written by the Phase 2 planner from
the coordinator's appliance runs at warps 7999 / 2252 / 4008 (Old 3DS, stereo on, item 33 active, timedemo
fps 0 tick 0 realstep 0 fakeinput 7, harness RAM ring, ~1020 frames each;
`/tmp/turok_hw_bf_{7999,2252,4008}/logs/hw_ring.csv.log`) and from host attribution done for this plan.
Rules §0.3 and gates §0.4 apply unchanged. New item ids start at 36 (34 and 35 are the `ltex` and `texlru`
branches). Everything marked *model* or *est.* is not a device measurement.

## P2.0 Summary

- **The frame is a per-draw problem in three places.** CPU work (tot − fbw) is 60 / 51 / 36 ms at 248 / 251 /
  134 draws: 243 / 204 / 266 µs per draw. Of that the scene walk is 109 / 70 / 125 µs per draw, replay-phase
  staging 65, the eye submit 60–65.
- **`env` is not sky, weather or texture regeneration. It is the static world**: 75–88 % of
  `CScene__DrawEnvironment` is `CGameStaticInstance__Draw` (host: 32–62 instances per frame, 1.5–2.5 sections
  each). It is also the whole "unattributed" scene-walk time: the INSTR2 `S_*` brackets do not cover the
  `CScene__DrawEnvironment` call (unattributed 13.7 / 5.0 / 10.4 ms against `env` 13.4 / 4.7 / 10.2).
- **Nothing in the walk is one hot loop.** A section costs ≈ 3.6k host instructions and ≈ 82 simulated L1
  misses, about 60 of them instruction-cache misses: the per-section call chain is larger than a 16 KB L1I, so
  every section re-faults its own code. That is the lesson of ledger items 17/18/21 seen from the other
  side: the fix is to not run the chain, not to tune a function in it.
- **Draws are tiny.** 21.9k / 8.6k / 5.4k vertices per frame over 248 / 251 / 134 draws; on the host 52–79 %
  of draws have ≤ 48 vertices and 33–62 % have ≤ 12.
- **Phase 2 as ranked below is a 30 fps plan for the heavy scenes and a 60 fps plan for views up to about
  100–110 draws.** Modelled result: 60 → ~29 ms (7999), 51 → ~26 ms (2252), 36 → ~18 ms (4008). 60 fps at 250
  draws needs 67 µs per draw all-in; Phase 2 reaches about 115. What could close the rest is in §P2.6.
- **The GPU is co-critical at 60 fps in stereo**: 15.8 / 11.6 / 13.3 ms mean, p95 24.6 / 15.2 / 20.2. It is
  not attributed between vertex work and fill. Item 42 measures that before any GPU item is built.

## P2.1 Cost model

### P2.1.1 Where the device frame goes (coordinator's table, per frame, ms)

| | 7999 (L5) | 2252 (L9) | 4008 (L13) | per draw (µs) |
|---|---|---|---|---|
| draws (dynamic) | 247.6 (51) | 250.8 (84) | 133.7 (6) | |
| tot / CPU (tot − fbw) | 68.4 / 60.2 | 59.4 / 51.1 | 44.3 / 35.6 | 243 / 204 / 266 |
| **Scene walk `g_dl`** | 27.1 | 17.6 | 16.7 | 109 / 70 / 125 |
| — `env` (static world) | 13.4 | 4.7 | 10.2 | ≈ 100 per static section (est.) |
| — `s_inst` (actors, simple pool, events) | 5.1 | 9.0 | 4.9 | |
| — `s_self` + `s_fx` + `s_setup` | 8.1 | 2.0 | 1.15 | |
| — inside all of the above: `ltex` / `cap` | 3.5 / 4.4 | 2.4 / 3.7 | 2.4 / 2.6 | 14 / 18 |
| **Replay-phase staging** (stage − cap) | 13.2 | 13.2 | 7.1 | 53 |
| — `mat` (`c3d_native_stage_mat`) | 9.7 | 9.4 | 5.1 | 39 |
| — `vbo` + rest of `tgfx_draw_mesh_mvp` | 3.5 | 3.8 | 2.0 | 14 |
| Replay phase outside the stage bracket (ring: replay − fbw − (stage − cap)) | 3.1 | 2.9 | 1.4 | 11–13 |
| **Eye submit `eyeL`** | 14.9 | 15.9 | 8.7 | 60–65 |
| — citro3d setters: `a_tex` + `a_tev` + `a_state` + `a_unif` | 4.4 | 4.6 | 2.5 | 18 |
| — `dcall` (`C3D_DrawArrays`, which runs citro3d's dirty-state flush) | 5.1 | 5.6 | 3.0 | 21–22 |
| — `a_rest` (own code in the apply) | 3.6 | 3.7 | 1.9 | 14.5 |
| — rest of `replayRange` | 1.7 | 1.8 | 1.1 | 7–8 |
| gpu | 15.8 | 11.6 | 13.3 | |

Two cautions on these numbers:
- **FINE brackets are not free.** Every `HWF_`/`HWX_` pair is two `svcGetSystemTick` calls, and a FINE build
  takes about 20 tick reads per draw (cap, ltex, texdec, stage, mat, vbo, apply and its four sub-buckets,
  dcall). `a_rest` in particular contains the eight tick reads of the four apply sub-buckets. Item 36
  calibrates the tick cost and adds a non-FINE total for every arm; until then sub-bucket sums are upper
  bounds.
- The coordinator's table and the plain ring means differ by up to 4 ms in `game`/`tot` at 7999 (ring mean
  72.4 / 32.3). The table is used here.

### P2.1.2 Host attribution: method

- Binary: `TUROK_OUT=/tmp/tbx_p2plan GFX=egl tools/build_port.sh release` (i386, `-O1 -g`), this branch.
- Profile: `valgrind --tool=callgrind --cache-sim=yes --I1=16384,4,32 --D1=16384,4,32 --LL=2097152,8,32`
  (valgrind 3.22) under the §0.6 timedemo environment (fakeinput 7, fps 0, tick 0). The simulated L1 has the
  ARM11's size and shape; the instruction stream is x86, so miss counts are an indication, not ARM counts.
- Window: one run stops at present 258 (level load plus settle); a second run is dumped with
  `callgrind_control -d` at presents ~610 / ~585 / ~462 and the first is subtracted (334 / 314 / 183 scene
  frames). A later incremental dump (106–170 further frames) gave the same per-call costs.
- Conversion, used for shares only: **2.0 cycles per host instruction + 95 cycles per simulated L1 miss**, at
  268 MHz. After scaling by the draw-count ratio it reproduces the device `s_all` at 0.94× / 1.24× / 0.99×.
  A two-parameter least-squares fit over the buckets was tried and is not usable (it returns a negative miss
  cost), because **the host walk and the device walk are different frames**: the device walk is clocked by
  synthesized retraces (§0.5) and the best frame alignment still differs by 29–51 draws per frame. So
  per-call costs transfer and per-bucket totals do not. Per bucket the model is off by up to 2×, and `env`
  specifically is under-predicted at 7999 and 4008 (0.58× and 0.49×; 0.90× at 2252). Candidates for that
  device-only excess, none verified: more static instances inside the 5:3 cull volume, VFP compare cost in
  the cull and sort loops, TLB and D-cache behaviour of the cart-cache blocks the walk hops between. Item 36
  measures it.
- Draw census: a temporary host instrument printed one line per staged record (owner class, mesh, index
  count, material key, texture, prim/env, hashes of MP / lights / state) for 1,700 presents per warp. It is
  not committed; the patch and the analysis scripts are in `/tmp/turok_p2plan/`.

### P2.1.3 Host attribution: results

**Per call (stable across the three scenes and both windows):**

| Function | host instr | simulated L1 misses (I / D) | model µs |
|---|---|---|---|
| `CGeometry__DrawSection` (every mesh section, static or actor) | 3.2–3.8k | 80–86 (≈ 60 / 21) | 55–58 |
| `CGameStaticInstance__Draw` (1.5–2.5 sections) | 6.9–10.5k | 121–207 | 96–151 |
| `CParticle__Draw` | 3.6k | 85 | 57 |
| `CTextureLoader__LoadTexture` | 0.97k | 17 | 13 |
| `turok_native_publish_lights` (once per staged draw) | 0.44k | 16 | 9 |

**Inside `CGeometry__DrawSection`** (share of model cost, the three scenes): `tgfx_native_stage_state` 38–39 %
(of which the light capture and publish 56 %, `turok_nmtx_mul` for the MP 33 %, the 312-byte record 11 %),
`CTextureLoader__LoadTexture` 27–30 %, the function's own decision tree 11 %, `turokMaterialFromSection`
8–9 %, `CTextureLoader__RequestTextureSet` 3–5 %, `CTextureLoader__GetTextureInfo` 4 %, `turokRecordPrimColor`
2.5 %. No decode and no decompression: `CCartCache__BlockReceived` runs 0.6 times per frame and
`LoadTexture` resolves through the identity cache.

**Inside `CScene__DrawEnvironment`**: `CGameStaticInstance__Draw` 88 % / 84 % / 75 %;
`CGameSimpleInstance__Draw` 0 / 3 / 16 %; `CViewVolume__IsOverlappingBounds` 6 / 6 / 4 % (113 / 55 / 86 tests
per frame); own loop and sorts 3–4 %. Inside `CGameStaticInstance__Draw`: `CGeometry__DrawPart` 80–85 %,
`CGeometry__RequestBlock` 2–5 %, the matrix load 7–9 %.

**Inside `CScene__Draw`** (7999): `env` 30 %, `CScene__DrawInstances` 22 %, `CParticleSystem__Draw` 18 %,
`CScene__DrawSelf` 16 %, `CParticleSystem__Advance` 6 %, the collision list 2.5 %.

**Draw census (host, the ring's present window, means per frame):**

| | 7999 | 2252 | 4008 |
|---|---|---|---|
| staged draws | 197 | 208 | 104 |
| static world / actors / simple / dynamic | 91 / 58 / 0 / 48 | 38 / 89 / 0 / 82 | 66 / 22 / 10 / 6 |
| static: instances (distinct MP) | 61 | 24 | 37 |
| static: distinct materials without / with the light set | 18 / 45 | 23 / 25 | 22 / 35 |
| static: runs of equal material in draw order | 68 | 31 | 55 |
| static: vertices | 8,900 | 3,400 | 2,290 |
| actors: draws / distinct MP / distinct material + lights | 58 / 41 / 50 | 89 / 47 / 79 | 22 / 13 / 20 |
| dynamic: draws / runs if prim and env may differ inside a batch / runs if env must match | 48 / 4.5 / 47 | 82 / 63 / 72 | 6 / 5.7 / 5.7 |
| draws with ≤ 12 vertices / ≤ 48 | 66 / 102 | 130 / 163 | 50 / 82 |

Readings:
- The device draws about 25 % more than the host in the same present window (248 / 251 / 134). The device
  has no per-class counter; item 36 adds one. Scaling the host shares gives about 120 / 50 / 100 static
  sections.
- **Static draws are 46 % / 18 % / 63 % of the frame.** At 2252 the frame is actors (93 draws over 48 node
  matrices, constant) and dynamic draws.
- **Dynamic draws at 7999 are particles** (`TGFX_CC_PSEUDOCOLOR_PRIMALPHA`, 6 vertices, 44 per frame, up to
  127): each has its own matrix, its own prim colour and its own env colour. **At 2252 they are HUD blocks**
  (`TGFX_CC_MULTIBIT_ALPHA_PASS2`, 4 vertices, 51 per frame over about 25 textures, plus 10 `MODULATERGBA`
  quads).
- The 3DS material registry keys on the light set, and the light set is per instance even for unlit
  sections (the static kinds `(12, 9, 0x5)` and `(13, 9, 0x1005)` carry no `TGFX_MF_LIGHTING`): 18 materials
  become 45 entries at 7999.
- `c3d_ref_chain` (the per-draw vertex scan in `mat`) was checked as a suspect and cleared: it scans in
  17–40 % of mesh draws and stops after 4.6–5.2 vertices on average.

### P2.1.4 What the model cannot see

`tgfx_c3d.c` and `gfx_citro3d.cpp` do not build on the host, so the 125 µs per draw of the 3DS backend is
attributed only as far as the device buckets go. The inside of `mat` (39 µs: canonicalize, `c3d_plan_build`
with its 552-byte clear, the per-draw fog sample, the 808-byte candidate, the 736-byte hash, the 736-byte
confirm, the 808-byte insert, the owner adopt) is one number. Item 9 cached the plan and skipped the
candidate for repeats and bought nothing, so the plan build is not the bulk; which part is, is not known.
Item 36 splits it.

## P2.2 The ideas on the table, evaluated

| Idea | Verdict | Why |
|---|---|---|
| Static batching (merge opaque static geometry per region and material) | **Parked, not in Phase 2** | The upper bound is draws − materials = 73 / 15 / 44 static draws. After items 37–39 a static draw costs ≈ 50 µs, so the ceiling is 3.6 / 0.75 / 2.2 ms. It needs world-space vertices: every instance has its own matrix (61 / 24 / 37 per frame), so memory is per instance, not per mesh, against a 2 MB retained budget; it gives up per-instance culling while the GPU is at budget; and PICA shader registers are 24-bit floats with a 16-bit mantissa, so world-space positions lose the exactness the s16 model-space positions have (needs a precision study before anything else). Item 38 removes the same per-draw game cost without touching a vertex. |
| Sort opaque draws by material | **Rejected** | It saves state re-sends only (68 → 18 runs at 7999), ≈ 0.2 ms after item 37, and it breaks the engine's front-to-back order and any coplanar or decal pair. |
| Prebuilt per-draw command blocks, called by a PICA jump | **Pre-encoded words yes (item 37), jump no** | `GPUREG_CMDBUF_SIZE0/1`, `ADDR0/1`, `JUMP0/1` (0x238–0x23D) are in libctru's `registers.h`, and Citra's `command_processor.cpp` implements the trigger (a jump replaces the current list; a return is a second jump through the other channel), so Mandarine could test it. But a block may not contain state: per-draw identical state writes are the PICA alpha quirk's trigger and state dedup is its fix. A state-free block is the ≈ 22 words of the draw itself, and a call is ≥ 5 register writes plus 8-byte alignment plus a patched return size. Copying 22 words inline is cheaper. What does pay is not running citro3d's per-draw state machine: item 37. |
| `env` attribution | **Done (§P2.1.3)** | The static world walk. Item 38. |
| Unattributed scene walk | **Done** | It is `env`. |
| 12 SEQ-PRELOAD | Keep, spike item | Not in a timedemo mean. Needed for the soak and for real play. Brief unchanged. |
| 15 SIMGATE | Keep, mode-specific | Zero in the timedemo (tick 0). In fps 60 + tick 30 it applies to render-only frames; at 4008 `DoAI` + `Advance` are 28 % of the actor draw on the host. DETTICK-GATE required. After item 38. |
| 16 PACE | Coordinator run | `pace` = 0 in these runs (fps 0). Step 1 is still a config-only A/B in fps 60 mode. |
| 19 EARLY-BEHIND | Drop | `nbehind` is 5.8 / 0.08 / 0.16 per frame: ≤ 0.35 ms at 7999, nothing elsewhere. |
| 20 DYN-DIRECT | Superseded | `vbo` is 0.9 / 1.0 / 0.4 ms in total; item 39 removes the second copy together with the queue. |
| 24 MORPH-INPLACE | Park | No morph population is measured in the three scenes. Item 36 adds the counter; revisit above 5 per frame. |
| 25 FOGALPHA-LEAN | Fold into 39 | Per-draw fog belongs to the alpha-test kinds `(13, 6, 0x14xx)`: 7 / 22 / 1.4 draws per frame, ≤ 0.4 ms. |
| 30 PARTBATCH | **Refuted as a merge; replaced by item 43** | A PICA draw has one interpolated vertex colour. Pseudocolour needs prim and env, and both differ per particle (47 runs for 48 draws when env must match). Particles get cheap draws (37, 39) and a leaner game path (43), not merged draws. |
| 11 stage C asset worker | Keep, spike item, after Phase 2 | `blk` is 1.0 ms mean at 7999 and ≈ 0 elsewhere. It removes hitches and the HD pack needs it; it does not move these means. |
| GPU: overdraw, sky, fog, formats, depth-clear quad | **Measure first: item 42** | No GPU bucket separates vertex work from fill. |

## P2.3 Ranked items

Savings are CPU ms per frame at 7999 / 2252 / 4008, standalone unless noted, from the device buckets times
the host shares. §P2.5 removes the overlaps.

| # | Item | Saving (est.) | Risk | Proof | Size | Deps |
|---|---|---|---|---|---|---|
| 0 | **36 INSTR3 + STAGEHASH** — split `mat`, the apply rest and `env`; per-class draw counters; tick-cost calibration; a host hash of the staged records | none (instrument) | none | n/a | sonnet | — |
| 1 | **38 WORLD-RETAIN** — a static instance replays its own staged records instead of re-walking its geometry | 8–10 / 3–3.6 / 6–7.8 | medium (engine state trackers); exact | STAGEHASH identical on host + per-instance assert mode; IDENTITY-GATE | sonnet + review | 36 (STAGEHASH) |
| 2 | **37 DIRECT-CMD** — native draws write GPU command words themselves; citro3d's per-draw setters and `C3D_DrawArrays` are not called | 6.5–7.5 / 7–8 / 3.5–4.2 | medium-high (register level, hardware only) | command-list identity old vs new (emulator and device) + device AE 0 | fable | 36 |
| 3 | **39 STAGE-FUSE** — emit at stage time; delete the registry, `NatDraw`/`DrawCmd` for native draws and the second pass | 8–11 / 8–11 / 4–6 (the range depends on item 36's split of `mat`) | high (core of the backend) | command-list identity again; device AE 0 mono + stereo; soak | fable | 37, 36 |
| 4 | **41 SECTION-FAST** — per shared section keep the built material; skip texture info / request / load and the material build while its inputs repeat | 2.5–3.5 / 2.5–3.5 / 1–1.5 (non-static sections, i.e. after 38) | medium; exact | STAGEHASH + assert mode | sonnet + review | 38 (same proof tools, same file region) |
| 5 | **40 CAP-ONCE** — publish lights and build the MP once per matrix load, not once per section | 1.3–1.5 / 0.8–1.2 / 0.8–0.9 (about a third of `cap`) | low; exact by construction | STAGEHASH | sonnet | 36 |
| 6 | **43 PART-LEAN** — particle runs skip the repeated texture and state work | 1–1.8 / 0.3 / 0 | low-medium; exact | STAGEHASH | sonnet | 36 |
| 7 | **45 LIT-CANON** — zero the light set in the registry key for unlit materials | 0.3–0.6 / 0.1 / 0.2–0.4 (moot once 39 lands) | low; exact | old==new assert; device AE 0 | sonnet (small) | — |
| 8 | **42 GPU-ATTR**, then one GPU item | GPU ms, unknown until measured | none for the measurement | n/a | sonnet + coordinator | — |
| 9 | 15 SIMGATE · 12 SEQ-PRELOAD · 11C | mode- and spike-specific (§P2.2) | as in their briefs | as in their briefs | sonnet | 38 for 15 |
| 10 | **44 HUD-COMPOSE** — one texture and one quad per HUD graphic instead of one per TMEM block | 1.5–4 in HUD-heavy frames (2252: 51 block quads) | visual change at block seams under bilinear filtering: **owner decision**, not exact | new golden; owner look | sonnet | owner |

Not in the list, with reasons: static batching, material sorting and command jumps (§P2.2); skinned actor
draws (§P2.6).

### P2.3.1 Parallelism (file ownership)

| Track | Items, in order | Files | Can start tonight |
|---|---|---|---|
| A — game side, host-provable | 36 (STAGEHASH half) → 40 → 38 → 41 → 43 | `port/src/tgfx_common.c`, `port/include/turok_gfx.h`, new `port/src/tgfx_retain.c`, `src/PR/tengine/romstruc.c`/`.h`, `geometry.c`, `textload.c`, `particle.c`; the handle-generation accessors in `port/src/gl/04_resources.inc` and in the mesh/texture tables of `tgfx_c3d.c` only | 36 STAGEHASH + 40 as one sonnet. 38 as a second, in its own worktree, rebased on the first before its proof runs. |
| B — 3DS backend | 36 (INSTR3 half) → 37 → 39 (45 only if 39 slips) | `port/src/tgfx_c3d.c` from `c3d_plan_build` down, `port/fast3d/gfx_citro3d.cpp` (`replayRange`, `end_frame`), `port/include/turok_hwinstr.h`, the harness overlay patch | 36 INSTR3 as one sonnet. 37 step 0 (list dump + diff tool: `end_frame` in `gfx_citro3d.cpp` and `tools/` only) as a second. |
| C — coordinator | 42 runs, non-FINE totals, a slider-down run, 16 PACE step 1 | none (42's probe key lands in 37 step 0's commit) | yes, after 37 step 0 for 42; the rest now |
| D — independent | 12 SEQ-PRELOAD | `tengine.c` sequence path | yes |

Tracks A and B meet in one file, `tgfx_c3d.c`, in disjoint regions. 37 and 39 are sequential by design. Four
implementers can run tonight without a file conflict: A1 (STAGEHASH + 40), A2 (38), B1 (INSTR3), B2 (37
step 0). If the fan-out should be two, take A1 and B1: every other item waits on one of them.

## P2.4 Gates added for Phase 2

- **STAGEHASH-GATE** (host; items 38, 40, 41, 43). `TUROK_STAGEHASH=1` prints one line per replayed frame: a
  hash over every staged `TGfxNativeDraw` and the dynamic vertex pool (field list in item 36). Both backends
  consume nothing else from the game, so an identical line stream is identical input to the renderer. Run
  base and change at warps 7999, 2252, 4008, 2000 and 6000 (1,700 presents, fakeinput 7) and fakeinput 11
  (9,020 presents, a fresh `TUROK_PAK`), with `TUROK_FPS=0 TUROK_TICK_FPS=0` and again with
  `TUROK_TICK_DIV=3`. Zero differing lines. IDENTITY-GATE still runs: it covers the capture scenes these
  walks do not reach.
- **CMDLIST-GATE** (3DS; items 37, 39). The left-eye command list between its two `C3D_FrameSplit`s is
  written to SD at `capture_frame` (harness or `debug 1` only). `tools/pica_cmd_diff.py` compares old and new:
  byte-identical words is a pass; otherwise it interprets both lists into a register file and requires, at
  every `GPUREG_DRAWARRAYS` trigger, an equal register state **and** an equal set of registers written since
  the previous trigger. The second condition keeps the redundant-write pattern, and with it the behaviour
  of the alpha quirk, unchanged. The emulator runs the same ARM code that produces the words, so a Mandarine
  dump is valid evidence for them; one device dump is still taken.
- **P2-APPLIANCE** (coordinator; every item). Paired timedemo at 7999, 2252 and 4008 (§0.6 invocations,
  ≥ 1,020 frames, base and change built the same day), each arm built twice: FINE for buckets, non-FINE for
  `tot` / `game` / `replay` / `end`. Compare paired presents with identical `ndraws` and `nverts`. Standing
  captures (fakeinput 0, `capture_frame 600`) at 7999, 2252, 4008, 2000 and 6000, slider up and slider down:
  AE 0 against base unless the item's brief states a bound. Soak before merge: 15 minutes intro → attract
  (fakeinput 11, no warp) plus 10 minutes at 7999: `[memw]` free linear returns to the same level every
  attract cycle, zero failed uploads, zero untextured draws, and the item's own counters flat.

## P2.5 Expected outcome (model; replaces §3 for the heavy scenes)

| CPU ms per frame (tot − fbw) | 7999 | 2252 | 4008 |
|---|---|---|---|
| today | 60.2 | 51.1 | 35.6 |
| 38 WORLD-RETAIN | −9 | −3.3 | −6.9 |
| 37 DIRECT-CMD | −7 | −7.5 | −3.8 |
| 39 STAGE-FUSE | −10 | −9.5 | −5 |
| 41 SECTION-FAST (non-static sections) | −2.8 | −3 | −1.2 |
| 40 CAP-ONCE (what is left of it after 38) | −1 | −1.2 | −0.5 |
| 43 PART-LEAN | −1.8 | −0.6 | −0.3 |
| **after Phase 2** | **≈ 29** | **≈ 26** | **≈ 18** |
| per draw | 115 µs | 104 µs | 134 µs |

- 30 fps needs the CPU under about 30 ms with the GPU done inside the same two vblanks: reached at 2252 and
  4008, marginal at 7999 on the mean (and 7999's p95 is 367 draws).
- 60 fps needs the CPU under about 15 ms: reached for views up to about 100–110 draws (the warp 6000 class),
  not for these three.
- Every figure is a model until item 36 and the first paired runs replace it. The two largest uncertainties
  are the inside of `mat` (item 39's range) and the device-only excess in `env` (item 38's range).

## P2.6 After Phase 2 (not planned in detail)

- **Skinned actor draws.** 2252 holds 93 actor draws over 48 node matrices. One draw per actor and material
  with a matrix palette in the vertex shader would remove about 70 draws there. It changes the vertex format
  and the shader on both backends and is not exact in rounding: a Phase 3 design item.
- **Particle instancing.** Particles cannot merge under the fixed-function combiner (§P2.2). A geometry
  shader or point-sprite transport is the only route to fewer particle draws.
- **GPU items**, chosen by item 42.
- **Slider down.** Mono halves the fill and removes the list resubmission. Measure it as the 60 fps mode for
  heavy scenes.

## P2.7 Item briefs

### 36. INSTR3 + STAGEHASH — instruments (do first)

**INSTR3** (3DS harness only: `PLATFORM_3DS && TUROK_HW_HARNESS`; sub-buckets need `TUROK_HW_FINE`):
- **Files:** `port/include/turok_hwinstr.h` (extend the `HWX_`/`HWY_` enums), `port/src/tgfx_c3d.c`
  (`c3d_native_stage_mat`, `tgfx_draw_mesh_mvp`, `tgfx_mesh_update_verts`), `src/PR/tengine/scene.c`
  (`CScene__DrawEnvironment`, the body under the `_hwinner` rename), `port/src/tgfx_common.c`
  (`turok_native_stage_impl`, `turok_native_stage_dyn_impl`, `tgfx_native_replay`). The ring columns are a
  patch file for the harness overlay (`plat3dsHwAccX` / `plat3dsHwCntX`), not committed here.
- **Buckets (`HWX_`):** `M_PLAN` (canonicalize + `c3d_plan_build`), `M_FOGA` (`c3d_nat_fog_alpha`), `M_KEY`
  (candidate fill + `matreg_hash_words`), `M_FIND` (probe + `c3d_matreg_confirm`), `M_INS` (grow + insert),
  `M_ADOPT` (the two `tgfx_owner_adopt_as` blocks); `R_SET` (the eight setters at the top of
  `tgfx_native_replay`), `R_NEAR` (`tgfx_mesh_near_state`); `E_CULL` (`CScene__GetGridSections`, the `qsort`s
  and the bounds loop of `env`), `E_STAT` (the `CGameStaticInstance__Draw` calls), `E_SIMP` (the
  `CGameSimpleInstance__Draw` calls).
- **Counters (`HWY_`):** staged draws by `g_tgfx_stage_owner` class (static / actor / simple) and dynamic;
  static instances drawn; registry inserts; plans with `fog == 2`; morph re-expansions.
- **Tick calibration:** at boot, time 1,024 back-to-back `plat3dsTick()` pairs and log the mean
  (`[hwcal] tick_pair_ns=`). The analysis reports every sub-bucket raw and with `pairs × that` subtracted.
- **Acceptance:** the touched objects of a non-harness build are byte-identical to base (the macros vanish);
  in a FINE run at 7999 the `M_*` buckets sum to `mat` within 10 %.

**STAGEHASH** (host and 3DS, env-gated, off by default):
- **Files:** `port/src/tgfx_common.c` (`tgfx_native_end_frame`, before the list is rewound, beside the
  `TUROK_DRAWSTATS` block), `port/include/turok_env.h` and `port/src/turok_env.c` (`TENV_STAGEHASH`).
- **What:** 64-bit FNV-1a over, for each of the `s_native_count` records in order: `mesh`; the material
  field by field (`key`, `tex`, `tex1` only when `TGFX_MF_TEX1` is set, `prim`, `env`, `prim_lod`, the four
  floats) — never the struct's bytes, because producers leave padding and an unused `tex1` unset;
  `dyn_off`, `ndyn`, `prim`, `kind`; `mp`; every `st_*` field; `lit_n`, `la_en`, `lit_coeff`, `lit_col`,
  `la_coeff`; then the first `s_dynn` entries of `s_dynpool`. Print
  `[stagehash] f=<s_idxlog_frame> n=<count> h=<16 hex>`.
- **Acceptance:** two runs of one binary give identical streams at the five warps and under fakeinput 11.

**Size:** sonnet; two commits. **Appliance:** one FINE run per warp; the coordinator finalizes item 39's
contents from `M_*` and item 38's range from `E_*`.

### 38. WORLD-RETAIN — a static instance replays its staged records

- **Why:** `env` is 13.4 / 4.7 / 10.2 ms, and 75–88 % of it re-derives, for every visible static instance,
  records that equal last frame's except for the MP: cart requests, texture info / request / load, the
  material build, light publish, state capture (§P2.1.3). The inputs are the instance's static data plus a
  short list of engine state.
- **Idea:** capture the records the existing path stages for an instance. On later frames, when the inputs
  are unchanged, append those records again with a fresh MP, fresh lights and fresh frame state, and do
  not call `CGeometry__DrawPart`. The retained bytes are the slow path's own output: there is no second
  implementation of the material logic.
- **Files and symbols:**
  - `src/PR/tengine/romstruc.h`: `CGameStaticInstance` gets `DWORD m_tgfxRetain;` under `PLATFORM_PORT`
    (slot index + 1, 0 = none). It is a runtime struct sized by `sizeof` and built by
    `CGameStaticInstance__TakeFrom*`, like `CGameSection::m_tgfxMesh`. Zero the field in both `TakeFrom*`.
  - `src/PR/tengine/romstruc.c`, `CGameStaticInstance__Draw`, under `PLATFORM_PORT`: after the
    pickup-cinema early return, `if (tgfx_retain_replay(pThis, pCache)) return;`; then
    `tgfx_retain_capture_begin(pThis)` before the object-index request and `tgfx_retain_capture_end(pThis)`
    at every exit. Nothing else in the function changes.
  - new `port/src/tgfx_retain.c`, declared in `port/include/turok_gfx.h` (both `tools/build_port.sh` and
    `Makefile.3ds` glob `port/src/*.c`, so no build-file edit).
  - `port/src/tgfx_common.c`: move `TGfxNativeDraw` to a private header `port/src/tgfx_native_draw.h`; add
    `tgfx_native_staged_count()`, `tgfx_native_staged_at(i)` and
    `tgfx_native_stage_copy(const TGfxNativeDraw *tmpl, const TGfxDrawState *st)`, which appends a record
    from the template and then fills state, lights and MP through the same calls
    `turok_native_stage_impl` makes (`turok_native_capture_state`, `turok_native_mtx_get_mp`).
  - Handle generations, both backends (`port/src/gl/04_resources.inc`; the mesh and texture tables of
    `port/src/tgfx_c3d.c`): `uint16_t tgfx_mesh_gen(TGfxMesh)`, `uint16_t tgfx_tex_gen(TGfxTex)` (a per-slot
    counter incremented where the slot is released) and `int tgfx_tex_resident(TGfxTex)` (1 on GL; "GPU
    image present" on 3DS — roadmap §4.2 rule 2: an eviction keeps the handle and frees the image).
- **Data structures (`tgfx_retain.c`):**
  ```c
  typedef struct {              /* what the slow path read besides the instance and the camera        */
      uint8_t  inter, better;   /* the two BOOLs CGameStaticInstance__Draw passes to DrawPart          */
      uint8_t  fx_mode, draw_intersect, lit_override, app_mode;
      uint8_t  fx_color[4];
      uint32_t cfg_gen;         /* bumped when a cfg value the material path reads is changed          */
  } TGfxRetKey;
  typedef struct {
      TGfxNativeDraw tmpl;      /* as staged; state, lights and mp are rewritten on replay             */
      uint32_t rm_word;         /* resolved render-mode word (tgfx_drawstate_apply_rendermode input)   */
      uint16_t mesh_gen, tex_gen, tex1_gen;
      uint8_t  gf;
  } TGfxRetSect;
  typedef struct {              /* engine trackers after the instance's last section (step 5)          */
      uint32_t rm_cur, rm_staged, geom_mode, combine_cur;
      uint8_t  ac_thresh, prim[5], env[4];
  } TGfxRetExit;
  typedef struct {
      const void  *owner;       /* the instance; the slot is dead unless owner->m_tgfxRetain == index+1 */
      TGfxRetKey   key;
      CCacheEntry *touch[2 + TGFX_RET_MAX_SECT];        /* object index, geometry, each texture set    */
      ROMAddress  *touch_addr[2 + TGFX_RET_MAX_SECT];
      uint32_t     last_frame;
      uint8_t      nsect, ntouch, volatile_;            /* volatile_: never replay                      */
      TGfxRetExit  exit;        /* tracker state the slow path leaves behind (step 5)                  */
      TGfxRetSect  sect[TGFX_RET_MAX_SECT];             /* 4; an instance with more is volatile        */
  } TGfxRetSlot;
  ```
  A fixed pool of 256 slots (≈ 1.4 KB each, ≈ 370 KB of main heap, allocated at first use and logged). When
  the pool is full, reuse the slot with the oldest `last_frame`. Nothing is keyed or hashed: the instance
  holds its slot index and the slot's `owner` back-pointer says whether it is still that instance's.
- **Capture** (`capture_begin` notes the staged count; `capture_end` runs as the slow path returns):
  1. If the instance staged 1–4 records and all are mesh draws, fill a slot: copy the records; store `key`,
     the handle generations, each section's resolved render-mode word and `gf`; store the cache entries the
     slow path used (`pThis->m_pceObjectIndex`, `CGeometry__GetCacheEntry(&pThis->m_Geometry)`, each
     section's `m_TextureLoader.m_pceTextureSet`) with their `m_rpAddress`; store the exit tracker state.
  2. Mark the slot `volatile_` when any section is animated (`m_nBitmaps > 1` or `m_nPalettes > 1`), has
     `TGFX_MF_TEXGEN` (the look-at axes are camera state), when the instance staged a dynamic record, or
     when it staged a different record count than its previous capture.
- **Replay** (`tgfx_retain_replay`; returning 0 falls through to the unchanged slow path):
  1. Slot checks, all direct loads: index valid, `owner == pThis`, not volatile, `key` equal to the current
     values (`memcmp`).
  2. Each `touch[i]`: `m_Allocated == CACHEENTRY_ALLOCATED && m_rpAddress == touch_addr[i]`, then
     `CCartCache__ResetAge`. The slow path's `CCartCache__RequestBlock` and `CCacheEntry__GetData` reset the
     age; without it the blocks are evicted while still drawn. Set `pThis->m_pceObjectIndex = touch[0]` as
     the slow path would. Any failure → return 0.
  3. Each section: `tgfx_mesh_gen` and `tgfx_tex_gen` equal, `tgfx_tex_resident` true. Any failure →
     return 0: the slow path rehydrates an evicted texture, a replay cannot.
  4. Run the state-carrying lines of the slow path as they are: the `TUROK_MATRIX(ppDLP,
     &pThis->m_mOrientation, …)` line, the `tgfx_load_n64mtx` line under `TGFX_SEAM_S3`, and
     `g_tgfx_stage_owner = 0`. Then for each section build the state as `CGeometry__DrawSection` does
     (`ds = *tgfx_drawstate_get_frame(); tgfx_drawstate_apply_rendermode(&ds, rm_word); ds.gf = gf;`), call
     `tgfx_native_stage_copy(&sect[i].tmpl, &ds)` and the stage tally (`turokStageTally` is static in
     `geometry.c`: reach it through the tracker accessor of step 5). Lights are published by the
     copy's `turok_native_capture_state`, exactly as on the slow path, so the light cache and its dirty
     flag end in the same state.
  5. Restore the trackers the slow path would have left: the render-mode funnel
     (`CGeometry__SetRenderMode`'s current mode and `s_native_staged_rm`), the geometry-mode mirror,
     `s_dl_ac_thresh`, the recorded prim and env colours, the combine-mode tracker; and clear
     `rp_current_textureset` in `textload.c` so the next slow draw loads its texture instead of trusting
     the "current texture" statics. They are statics of `geometry.c` and `textload.c`: add one
     `PLATFORM_PORT` accessor pair per file (`turokGeomTrackersGet/Set(TGfxRetExit *)`,
     `turokTexLoadForget()`), nothing more.
- **The input list is the proof obligation.** Read `CGameStaticInstance__Draw`, `CGeometry__DrawPart` and
  `CGeometry__DrawSection` (geometry.c :1067–:1760) and list every global they read. Known so far: `Inter`
  and `Better` (functions of `GetApp()->m_Mode` and `m_bPause`), `pThis->ih.m_pEA->m_nModel` and `m_nTexture`
  (static), `fx_mode`, `fx_color`, `draw_intersect_geometry`, the lighting override
  (`MODE_GAME` with `CTurokMovement.SpiritualTime > 0` or `CHEATFLAG_DISCO`), `g_turok_tex_anim_frame`
  (animated sections only → volatile), the frame draw state (re-derived, not cached), lights and modelview
  (re-published, not cached), `g_cfg_*` values read by the material path. Anything else found goes into
  `TGfxRetKey` or makes the slot volatile.
- **Proof:**
  1. Assert mode `TUROK_RETAIN_CHECK=1` (host env; on 3DS a parsed-not-saved cfg key that is removed in the
     follow-up commit): on a replay hit also run the slow path, compare its records with the replayed ones
     field by field (STAGEHASH's field list) and the tracker state after both, then drop the duplicate
     records. Log the first 8 mismatches and a counter line every 4,096 checks. Required: 0 mismatches over
     the STAGEHASH-GATE run set; print the hit rate (expect above 90 % of static instances after the first
     second of a level).
  2. STAGEHASH-GATE with the feature on: stream identical to base. This also proves the draws that follow
     each replayed instance, which the assert mode cannot.
  3. IDENTITY-GATE max_delta 0; `tools/check_no_fast3d.sh`; `tools/gbi_census.sh`.
  4. 3DS: 3DS-GATE; the texture stress mode (roadmap §4.2: evict every texture not used this frame) still
     shows zero untextured draws — it forces step 3's fallback on every frame.
- **Appliance (P2-APPLIANCE):** `env` and `g_dl` fall by the amounts in §P2.3; `ltex` and `cap` fall with
  them; `ndraws`, `nverts`, `stage` and `eyeL` unchanged; standing captures AE 0. Soak: slot-pool high-water
  and replay hit rate in the `[memw]` line, flat across attract cycles.
- **Rules:** game-source edits behind `PLATFORM_PORT`; P5 (cart blocks stay resident through the age reset;
  loading behaviour unchanged); no new float compare in the hot path (the key compare is `memcmp`).
- **Deps:** 36 (STAGEHASH). **Size:** sonnet, with the coordinator reviewing the input list and step 5
  before the appliance run. **Follow-up, separate commit:** simple instances (`CGameSimpleInstance__Draw`,
  16 % of `env` at 4008) with the same slot type.

**Implemented (branch `perf/p2-a2-worldretain`), deviations from the brief.** The code is one block in `geometry.c`
(it needs the file's statics, so no `tgfx_retain.c` and no tracker accessor pairs) plus three hooks in
`CGameStaticInstance__Draw`. The slot stores mesh + material (not whole `TGfxNativeDraw`); replay calls the
unchanged `tgfx_native_stage_state`. Handle identity is the content hash (`tgfx_mesh_hash`, `tgfx_tex_hash`), not a
generation counter, and residency is `tgfx_tex_alive` (which on the 3DS already stamps last use). Geometry mode is
restored as the six bits DrawSection writes, which the last section fully determines. Animated textures are volatile only
when `nFrame < 0` (the animation clock); an instance with `m_nTexture >= 0` is static. Look-at sections and more than
four sections are volatile. Check mode: `TUROK_RETAIN_CHECK=1` (host) runs the slow path after every replay and compares
the STAGEHASH field hash and the trackers; `=2` prints counters only.

### 37. DIRECT-CMD — native draws bypass citro3d's per-draw state machine

- **Why:** per native draw the apply calls `C3D_TexBind` / `C3D_TexSetWrap` / `C3D_TexSetFilter`,
  `C3D_SetTexEnv` and friends, the blend / depth / cull / alpha setters, `C3D_FVUnifSet` /
  `C3D_FVUnifMtx4x4`, and then `C3D_DrawArrays`, whose context update re-derives what changed by scanning
  its dirty flags (texture units, six TEV stages, the float-uniform registers). Measured: 18 µs in the
  setters and 21–22 µs in `dcall` per draw, 9.5 / 10.2 / 5.5 ms per frame. The backend already knows what
  changed: it dedups before it calls (`c3d_mat_apply`, `s_bind0_*`, `c3d_native_upload`).
- **Change:** for native draws only, write the GPU command words directly (`GPUCMD_AddWrite`,
  `GPUCMD_AddIncrementalWrites`, `GPUCMD_AddMaskedWrite`) at the points where the code calls citro3d today,
  under the same dedup conditions. Compatibility-program draws (depth-clear quad, framebuffer blit, bottom
  screen, probes) stay on citro3d. **Every register sequence is taken from the citro3d source of the
  installed library version, not from memory and not from this brief.**
- **Step 0 (own commit; can start now): the instrument.**
  - `port/fast3d/gfx_citro3d.cpp`, `gfx_citro3d_end_frame`: where item 33 reads the list bounds
    (`GPUCMD_GetBuffer` around the `C3D_FrameSplit` calls; `sEyeList`, `eyeWords`), when the render frame
    equals `g_cfg_capture_frame` and `g_cfg_debug` is set, write the left-eye list words to
    `sdmc:/3ds/turok/cmdlist_<frame>.bin`.
  - `tools/pica_cmd_diff.py`: parse PICA command lists (parameter word first, then the header word:
    register id in the low bits, byte mask 16–19, extra-parameter count 20–27, consecutive-write bit 31;
    commands padded to 8 bytes — take the layout from libctru's `GPUCMD_HEADER` and `GPUCMD_Add`), print a
    per-draw table
    (registers written since the last `GPUREG_DRAWARRAYS`, vertex offset and count) and compare two dumps
    as CMDLIST-GATE describes.
  - Acceptance: two dumps of one build at the same standing frame are byte-identical.
  - In the same commit: item 42's `gpuprobe` key.
- **Step 1: the draw.** Replace the native `C3D_DrawArrays(GPU_TRIANGLES, first, count)` calls in
  `replayRange` (the `curNat` branch) with a local `natDrawArrays(first, count)` that calls
  `C3Di_UpdateContext()` (already declared in this file for item 33) and then writes the register writes
  `C3D_DrawArrays` writes (`source/drawArrays.c`). `C3D_DrawArrays` also sets an internal "draw used"
  context flag: find what reads it, and if anything does, keep the first native draw of each list on
  `C3D_DrawArrays`. CMDLIST-GATE must be byte-identical. This step buys nothing; it proves the encoder and
  the gate.
- **Step 2: uniforms.** In `c3d_native_upload` (`tgfx_c3d.c`) replace the `C3D_FVUnif*` and
  `C3D_BoolUnifSet` calls with direct writes of the float-uniform config/data registers and the bool
  register, mirroring `C3D_UpdateUniforms`. citro3d's shadow must not go stale for the compatibility draws:
  when a native run ends (`bindCompatProgram` in `replayRange`), mark the ranges the native program wrote
  dirty through the public `C3D_FVUnifDirty` arrays and re-set the bools. CMDLIST-GATE: equal register
  state and written-set per draw.
- **Step 3: TEV, texture units, fixed state.** In `c3d_mat_apply` and the texture-bind block of
  `tgfx_c3d_apply_native_draw`, replace the citro3d setters with the register writes citro3d's context
  update emits for them (`GPUREG_TEXENV*`, `GPUREG_TEXUNIT0_*` / `TEXUNIT1_*`, `GPUREG_TEXUNIT_CONFIG`, the
  blend, depth / colour-mask, depth-map, cull and alpha-test registers). Encode the TEV block once per
  registry entry, when the entry is created, and copy the words in the apply. When a native run ends, tell
  citro3d what it no longer knows: `C3D_DirtyTexEnv` for the six stages, the texture binding
  (`tgfx_c3d_texbind_invalidate` already covers the native side), and the fixed state
  (`cmdStateInvalidate`). After this step `natDrawArrays` skips `C3Di_UpdateContext` for a native draw that
  follows a native draw with no citro3d call in between.
- **What must not change:** which registers are written before each draw. Redundant state writes are the
  PICA alpha quirk's trigger and the dedup in this tree is its fix; CMDLIST-GATE's written-set condition is
  the guard. Item 33's list contract also stands: at the list start every native shadow is dropped
  (`tgfx_c3d_native_list_begin`), so the first draws re-send everything they read.
- **Code size:** this adds an encoder to two hot functions. Keep it table-driven (register id, word
  pointer, count), not one call per register, and report `arm-none-eabi-size` of `tgfx_c3d.o` and
  `gfx_citro3d.o` before and after. Ledger items 17 and 21 lost on exactly this.
- **Proof:** CMDLIST-GATE at standing frames of warps 2000, 6000, 7999, 2252 and 4008, mono and stereo, in
  Mandarine and once on the device; device standing captures AE 0 for mono, left eye and right eye; torch
  and billboard scenes looked at on the console (quirk watch); 3DS-GATE.
- **Appliance:** `a_tex`, `a_tev`, `a_state`, `a_unif` and `dcall` fall (expected: the five together from
  ≈ 39 to ≈ 8 µs per draw); `gpu` unchanged; `n_tev`, `n_state`, `n_tbind`, `n_unif` unchanged — they count
  writes, and the writes must not move.
- **Rules:** P2 (one owner of Citro3D state: the hand-off between the native encoder and citro3d is made
  explicit at run boundaries), P3 (what is flushed, and when, does not change), P6.
- **Deps:** 36 for the tick calibration. **Size:** fable. Each step is its own commit with its own
  CMDLIST-GATE result; stop at the first step that fails the gate on hardware.

### 37 as built — citro3d stays the record, the flush is replaced (branch `perf/p3-37-directcmd`, 2026-12-09)

Appliance verdict pending at the time of writing: everything below is Mandarine and host proof.

**What changed from the brief.** Steps 1 and 2 are as written. Step 3 keeps citro3d's setters. The native
apply still calls `C3D_SetTexEnv`, `C3D_TexBind` and the effect setters, and `replayRange` still calls
`C3D_SetViewport` / `C3D_SetScissor` (and the viewmodel's depth override), so citro3d's context remains the
one record of GPU state (P2). What is gone is the flush: `tgfx_c3d_native_draw_arrays` (`tgfx_c3d.c`) reads
the context's dirty flags and writes, in `C3Di_UpdateContext`'s order and from the context's own words, the
blocks a native draw can have pending (viewport, scissor, effect, texture units and their status word,
combiner stages), then the native uniforms, then the draw packets. Anything else pending (a program or
render-target switch, the attribute or buffer record, the fog unit's registers, a uniform word of citro3d's
own, a light environment, a fixed attribute) sends the whole draw to `C3D_DrawArrays`. That is two draws per
frame in the scenes measured: the first native draw of the range and the first after the mid-frame depth
clear.

- **Why not direct writes at the setter sites.** The brief's hand-off (`C3D_DirtyTexEnv` for the six stages,
  re-dirtying the uniform ranges when a native run ends) makes citro3d re-send those blocks before the next
  compatibility draw. Master does not write them there, so CMDLIST-GATE's written-set test fails on that
  draw, and a redundant TEV write is the quirk's trigger. Flushing from the record needs no hand-off: every
  list is byte-identical to master's, not merely equivalent, and a HOME-menu return still finds a current
  context for citro3d to restore.
- **The bridge.** `C3D_Context` is private to the library and the library is built with short enums while
  the game uses `-fno-short-enums`, so the game cannot include `internal.h`. `port/src/c3d_ctx_3ds.c` is a
  game file compiled with the library's flags (`Makefile.3ds`); it exports the addresses of the fields the
  encoder reads (`port/include/c3d_ctx.h`), the effect record as the eighteen parameter words of
  `C3Di_EffectBind`, and compile-time asserts of the flag values against `internal.h`. `lib/citro3d` is not
  touched. This is a second dependency on the exact vendored version, next to the eye-list replay.
- **Uniforms.** `c3d_native_upload` writes the values into citro3d's public arrays (`C3D_FVUnif`,
  `C3D_BoolUnifs`) without their dirty flags and keeps its own five-bit block mask. The draw writes the
  dirty blocks as `C3D_UpdateUniforms` would (ascending registers, adjacent blocks joined into one run). On
  a draw citro3d takes, the mask is turned into citro3d's dirty flags first, so its own scan merges them
  with the program constants as before.
- **The encoder is tables plus forced unrolling.** Register, mask and parameter count of every packet are in
  `static const` tables (`s_pkt_*`, `s_hdr_*`, `s_draw_words`); `c3d_put` is always inlined with both loops
  unrolled, so each block compiles to its stores. `tgfx_c3d_native_draw_arrays` is 1,872 bytes and replaces,
  for 99 % of native draws, `DietUpdateContext` (6,820) + `C3Di_GdxUpdateUniforms` (1,700) in the loop.
- **Also in these commits, exact and covered by the same gate:** the uniform shadows and the TEV signature
  are compared with an inline word compare instead of `memcmp`; the MVP is composed in place in `C3D_FVUnif`
  (and its dead zero fill removed); a native draw whose viewport and scissor equal the previous native
  draw's queues the re-send without calling `C3D_SetViewport` again (four float conversions per call).
- **Steps 1 and 2 alone are slower than master**: they still call `C3Di_UpdateContext`, which is the stock
  update, not the diet's (static in `gdx_submit.c`). Only step 3 is a performance point.

**Proof.** CMDLIST-GATE in Mandarine, base `1d519ab`, timedemo settings, `debug 1`, `nocensus 1`.
- Standing frame 120 at warps 2000 / 6000 / 7999 / 4008 / 8491 (40 / 145 / 175 / 281 / 146 draws), mono and
  stereo, after every step: `diff` IDENTICAL (byte-identical lists) and `data` IDENTICAL at all ten.
- Step 3 also at fakeinput 7 frame 600 (7999 / 4008 / 6000, stereo), the title at frame 300 (stereo) and the
  attract walk (fakeinput 11) at frame 900 (mono and stereo): IDENTICAL in `diff` and `data`.
- Controls: two base dumps of one scene are byte-identical; step 3 built with `CMDDUMP_PERTURB=3` is
  DIFFERENT (`TEXENV2_COLOR`, draw 0).
- Builds without the dump instrument (mono there never opens the eye list, so the native shadows live across
  frames): captures at frame 120 of warps 7999 / 2000 / 4008 in mono, and after a 1,500-frame fakeinput 7
  walk at 7999 in mono and in stereo, are byte-identical to base's capture of the same frame.
- Host: the loadable code and data segments of the `GFX=egl` binary are byte-identical to base's (the files
  touched are 3DS-only), 3,000 frames run clean.
- Size (`arm-none-eabi-size` text, base → steps 1 / 2 / 3): `tgfx_c3d.c.o` 41,589 → 41,845 / 42,698 /
  43,950; `gfx_citro3d.cpp.o` 14,696 → 14,688 / 14,688 / 15,014; `c3d_ctx_3ds.c.o` 4 / 4 / 220;
  `turok.elf` 883,004 → 883,260 / 884,108 / 885,916.

**Emulated cost** (Mandarine's tick model follows the instruction count, not the caches: it ranks, it does
not predict microseconds). Ticks per native draw at warp 7999 / 4008, stereo, standing, each of the three
zones including about 180 ticks of probe overhead:

| | viewport | apply | draw call | sum |
|---|---|---|---|---|
| base | 413 / 413 | 3,659 / 3,688 | 3,032 / 2,956 | 7,104 / 7,057 |
| step 1 | 413 / 413 | 3,659 / 3,688 | 5,634 / 5,312 | 9,706 / 9,413 |
| step 2 | 413 / 413 | 3,159 / 3,222 | 5,077 / 4,762 | 8,649 / 8,397 |
| step 3 | 247 / 246 | 2,935 / 2,979 | 1,155 / 1,092 | 4,337 / 4,317 |

What is left in the apply at step 3 (7999, same overhead per zone): `c3d_mat_apply` 1,001, the texture bind
block 334, zeroing and filling the uv / light blocks 599, the MVP compose 544, bind + upload 1,022. None of it
is citro3d any more.

**Not built.** The brief's "encode the TEV block once per plan": `c3d_mat_apply` still builds each stage's
signature from the plan's `C3dTevStage` (seventeen `int`s) on every draw. Storing the four signature words
per stage in the pooled plan would remove most of its 1,001 ticks, at 96 bytes per plan, but every site that
builds a plan would have to fill them; it belongs with a plan-record diet, not with the encoder.

### 40. CAP-ONCE — publish lights and build the MP once per matrix load

- **Why:** `tgfx_native_stage_state` is 38–39 % of a section, and almost nine tenths of that is the light
  publish (`turok_native_capture_lights` → `turok_native_publish_lights`: 0.44k instructions and 16 I-cache
  misses for every staged draw) and `turok_native_mtx_get_mp` (a 4×4 multiply for every staged draw).
  Sections of one instance share the modelview, the projection and the lights, so every call after the
  first recomputes what the first produced.
- **File:** `port/src/tgfx_common.c` only.
- **Change:**
  1. `static int s_nat_pub_valid;`, set at the end of `turok_native_publish_lights` and cleared wherever an
     input of the publish changes: every site that sets `s_nat_mtx_dirty`, `turok_native_walk_light`,
     `turok_native_walk_num_lights`, `turok_native_walk_lookat`, `turok_native_lit_cache_cleared`, and
     `tgfx_native_end_frame` (the replay overwrites the backend's published lights, so no frame starts
     valid). `turok_native_publish_lights` returns at once when it is set: `s_nat_pub_*` already hold what
     it would write and the backend setters would receive the same values.
  2. `static float s_nat_mp[16]; static int s_nat_mp_valid;`, cleared by every write to `s_nmtx_stack`,
     `s_nmtx_depth` or `s_nmtx_proj`; `turok_native_mtx_get_mp` copies the cached product when valid.
  Find the invalidation sites by grepping every assignment to those statics, not by function name.
- **Exactness:** the skipped work is a pure function of inputs that did not change, and its outputs are
  still stored. No float is computed differently.
- **Proof:** STAGEHASH-GATE identical to base; IDENTITY-GATE max_delta 0. For the proof runs only, a
  self-check `TUROK_CAPONCE_CHECK=1`: on a skipped publish or MP, recompute into locals and `memcmp` with
  the cached values; 0 mismatches; remove it in the follow-up commit.
- **Appliance:** `cap` falls by about a third and `game` with it; everything else unchanged.
- **Deps:** 36 (STAGEHASH). **Size:** sonnet. Lands before 38 is rebased (same file, different functions).

### 39. STAGE-FUSE — emit at stage time (outline; finalized from items 36 and 37)

- **Why:** a native draw is handled twice on the 3DS. The replay phase builds a frame-wide registry entry
  (808 bytes: plan, material, UV record, light set), hashes and compares 736 bytes of it and queues a
  `NatDraw` + `DrawCmd`; the end phase walks the queue and applies the entry. The split existed so that each
  eye could replay the queue. Since item 33 the right eye resubmits the left eye's command list, so on the
  normal path the queue is read once. 65 µs per draw sit in the first pass.
- **Change:** on the stereo-list and mono paths, run the staged-record loop (`tgfx_native_replay_all`) from
  inside the eye pass of `gfx_citro3d_end_frame`, and let `tgfx_draw_mesh_mvp` / `c3d_dyn_submit` build the
  plan on the stack and hand it to item 37's encoder, which dedups against the last emitted state field by
  field (TEV signature, texture binding, fixed state, uniform blocks) as the apply does today. No registry
  insert, no hash, no confirm, no `NatDraw`. The per-draw fallback paths (lens / indirect,
  `nativedrawprobe`, a split inside the left range) keep the existing queue; they are cold.
- **Folded in:** 25 (keep 32 fog sample positions in the `C3dMesh` instead of reading the retained span),
  26 (the eight setters become reads of the record), 45 (no key, so no light set in one), 20 (dynamic
  vertices are expanded once, straight into the stream).
- **Proof:** CMDLIST-GATE against the post-37 build; device AE 0 mono and stereo; each fallback path
  exercised once (a lens scene, slider down, a forced split) with AE 0; soak.
- **Deps:** 37 merged; 36's `M_*` data. **Size:** fable. Not started before 37's step 3 has an appliance
  result.

### 39 finalized — records without a registry, plans from a pool (branch `perf/p2-39-stagefuse`, 2026-12-09)

Built from INSTR3 on the device (Old 3DS, stereo, eye replay on; warps 7999 / 2252 / 4008 at about 250 / 250 /
140 draws). `mat` is 40–41 µs per draw: `m_plan` 12.3, `m_key` 15.1, `m_find` 5–6.6, `m_ins` 3.4–4.9, `m_adopt`
3.9–4.2, `m_tail` 1.6, `m_foga` 1.3. The registry inserts 160–185 entries per frame (`n_ins`): it deduplicates
almost nothing, and items 38 and 41 do not change that because their replays still end in
`tgfx_native_stage_state`.

**What changed from the outline.** The registry, the plan rebuild and the per-draw ledger call are gone. The
two passes stay two loops: the outline's "emit at stage time" is not built, on the cost model's own terms.

- **Why the passes are not fused.** Text sizes in the base ELF: the stage loop is `tgfx_native_replay` 1.8 KB +
  setters 0.8 + `tgfx_mesh_near_state` 0.3 + the hot part of `tgfx_draw_mesh_mvp` (15.0 KB with its census
  blocks) + `c3d_native_stage_mat` 4.2 + `c3d_plan_build` / `c3d_plan_stage` 3.8 + ledger 0.7 + queue 0.8; the
  apply loop is `replayRange` 2.7 + `tgfx_c3d_apply_native_draw` 3.7 + `c3d_mat_apply` 1.4 +
  `c3d_native_upload` 1.4 + `c3d_native_mvp` 0.3 + citro3d's context update, uniform update and draw 2.2 +
  setters. Each loop alone is of the order of the 16 KB L1I; one fused loop is both, per draw, with L2 off.
  That is the configuration ledger items 17 and 21 lost on. What fusing would save is the data that crosses
  the passes, and that is removed directly instead: the per-draw record is 232 bytes, down from 808, and a draw
  of an unlit material writes about 60 of them.
- **Step 1, no registry** (`5e3bf34`). `c3d_native_stage_mat` writes the canonical material and the light set
  straight into the draw's own record. No candidate, no hash, no table, no confirm. Exact because the apply
  shadows GPU state by value (`c3d_mat_apply`, `c3d_native_upload`): equal records emit equal commands whether
  or not they are one record. `c3d_ref_chain` runs only for the census line that prints it.
- **Step 2, plan pool** (`73cb823`). A plan is a pure function of `C3dPlanKey` (28 bytes: material key, fog
  mode, 2-cycle and depth state, and fog colour / slope / offset when fogged). Plans live in a pool that
  persists across frames. No draw looks one up: `C3dMesh.pm` remembers the pool slot of the mesh's previous
  draw, the dynamic transport remembers its own, and a draw whose key equals that slot's key uses it (one
  28-byte compare). Only a draw whose key changed asks the pool (`c3d_plan_intern`, a 7-word hash and probe),
  and only a new key builds. The per-draw fog factor of fog mode 2 moved from the plan to the record. The
  light set is written only for lit or texgen materials, the only ones the apply reads it for (item 45's
  effect). The pool is emptied at the frame boundary when it holds more than 256 plans or when a planner cfg
  lever changed; the ceiling is 512 (297 KB), and a draw that needs slot 513 is rejected and counted, like the
  registry's ceiling was.
- **Step 3, hold once** (`488afbf`). A texture the frame owner already holds is stamped with the hold
  generation; a second draw of it in the same frame skips `tgfx_owner_adopt_as`, which would have found the
  ledger record and changed nothing.
- **Step 4, census tallies** (`10075e8`). The per-draw tallies that only the census report reads run under
  `debug 1` only.
- **Not built, with reasons.** 20 DYN-DIRECT: `vbo` is ≤ 1 ms in total and the copy is a fraction of it. 25
  FOGALPHA-LEAN: `m_foga` is 1.3 µs per draw averaged, 7 / 22 / 1.4 fog-mode-2 draws per frame. 26: the eight
  setters stay; `tgfx_native_set_lights` could become lazy for unlit draws, but that holds a pointer into the
  staged record past the call, and item 26 measured nothing. All three can be revisited from a FINE run on
  this branch.

**Proof.** CMDLIST-GATE gained a second file: `cmddata_<N>.log`, per draw the hashes of the vertex bytes and
of each bound texture image (`be8e637`; `tools/pica_cmd_diff.py data`), because the list names both by address.
All runs are Mandarine, base `be8e637` (= `perf/p2-41-sectionfast` + the instruments), timedemo settings
(fps 0, tick 0, realstep 0), `debug 1`, `nocensus 1`.
- Standing frame 120 (fakeinput 0) at warps 2000 / 7999 / 2252 / 4008 (40 / 175 / 55 / 281 draws), after every
  step: `diff` IDENTICAL (byte-identical lists), `data` IDENTICAL, `frame_capture.ppm` byte-identical.
- `FUSECHECK=1` proof build (in the tree up to `a43513c`, removed by the commit after it; every draw also
  builds its plan the old way and compares 552 bytes; every skipped adopt is still made and must return 0):
  fakeinput 7 × 1,700 presents at 2000 / 7999 / 2252 / 4008 / 6000 and
  fakeinput 11 × 9,020 presents. Plans: 2.35 M draws, 0 mismatches; 3.6 % of draws asked the pool; 1,671
  plans were built in all (31 / 53 / 71 / 1,227 / 51 / 238), 4008 being the one scene whose fog slope moves.
  Holds: 1.93 M skipped adopts, 0 mismatches.
- Pool limits forced (`FUSECHECK_POOL="512 16"`): the pool is emptied up to 186 times before frame 120 and the
  four standing frames are still IDENTICAL in `diff`, `data` and pixels; the 4008 walk empties it 762 times
  with 0 mismatches. `FUSECHECK_POOL="32 16"`: 60 draws rejected and counted at 2252, no fault.
- Controls: the key without fog slope and offset gives 236,434 mismatches of 303,104 at 4008; the hold
  generation never advanced gives 26,966 of 143,360 at 7999; `data` of frame 120 against frame 121 at 7999 is
  DIFFERENT (1 of 175 draws).
- Census on (`nocensus 0`) at 2000 and 4008: `diff`, `data` and pixels IDENTICAL as well. The census lines
  themselves change: its "material" index is a draw ordinal now, so its ≤ 64 limits cover the first 64 draws.
- Host: the only files touched are 3DS-only (`tgfx_c3d.c` is one `#if defined(PLATFORM_3DS)` block,
  `gfx_citro3d.cpp`, `Makefile.3ds`); the loadable sections of the `GFX=egl` release binary are byte-identical
  to base, STAGEHASH is IDENTICAL at the five warps × 1,700 frames, the 16 golden captures are byte-identical
  between the two binaries, and the ubsan build runs 600 frames at 7999 with no report.
- Size: `tgfx_c3d.c.o` `.text` 75,359 → 75,629 (base → tip); per step 73,743 / 75,291 / 75,455 / 75,629.
  `turok.elf` `.text` 961,744 → 962,000. `c3d_native_stage_mat` 4,216 → 2,352 bytes, and `c3d_plan_build` +
  `c3d_plan_stage` (3.8 KB) run only for a new key.

**Expected on the appliance (model, from the INSTR3 split).** `mat` 40–41 → about 6–10 µs per draw: `m_plan` 12.3 → ≈ 2.5 (material copy, key build, one compare; 3.6 %
of draws add a hash and probe), `m_key` 15.1 → ≈ 1–2 (the light set for lit draws only), `m_find` → 0,
`m_ins` → ≈ 0.2, `m_adopt` ≈ 4 → ≈ 1.4 (the first draw of each texture still pays), `m_tail` → 0 with the
census muted, `m_foga` unchanged. That is 30–35 µs per draw: **−7.5 to −9 ms at 7999 and 2252, −4 to −5 ms
at 4008** in `stage`. `eyeL` should not rise: the apply reads a 232-byte record and a pooled plan where it
read an 808-byte entry. The `mats` ring column now counts material records (one per queued draw); with the
INSTR3 companion branch `n_ins` counts plans built, which is ≈ 0 in a steady view.

**The standing capture is one frame loose.** `plat3dsCaptureTopFB` waits one VBlank and reads
`gfxGetFramebuffer`, while citro3d swaps when the GPU queue finishes: the PPM holds frame N or frame N−1
depending on how long the frame took. Seen at warp 4008, where the viewmodel animates: a faster build's
`capture_frame 120` was byte-identical to the base build's `capture_frame 121`, with identical command lists
and identical vertex and texture bytes for frame 120. Compare captures of builds of different speed at N and
N+1, or trust CMDLIST-GATE's `diff` + `data`, which read the frame's own GPU input.

### 41, 43, 45, 42, 44 — short briefs

- **41 SECTION-FAST** (`src/PR/tengine/geometry.c` `CGeometry__DrawSection`; `romstruc.h` `CGameSection`):
  per shared section keep the last built `TGfxMaterial`, its texture handle and generation and the resolved
  render-mode word, with the inputs they were built from (`Inter`, `Better`, the bitmap and palette index,
  `fx_mode`, `fx_color`, the lighting override, the cart entry of the texture set). On a match skip
  `CTextureLoader__GetTextureInfo` / `RequestTextureSet` / `LoadTexture`, `turokMaterialFromSection` and the
  prim/env records; reset the texture set's age; restore the trackers as in 38 step 5; stage. It covers
  actor sections and every static instance that 38 marks volatile. Proof and assert mode as 38.
  **Implemented (branch `perf/p2-41-sectionfast`), deviations.** `CGeometry__DrawSection` is now a wrapper over the unchanged
  body (`CGeometry__DrawSectionSlow`), in `geometry.c` next to WORLD-RETAIN, sharing its tracker restore and
  `turokRetainSect` (now takes plain flags instead of the texture info). The slot lives in a 512-entry pool addressed by
  `CGameSection.m_tgfxFast` (index + 1, owner back-pointer, same scheme as 38). Key = cheat bits (QUACKMODE, DISCO), game
  mode and spirit time, Inter, Better, draw_transparent / draw_intersect, `s_dl_ac_thresh` on entry, and the texture frame
  only for multi-bitmap/palette sets. Two kinds: a staged section, and one the slow path skips after loading its texture
  (transparent pass): the second replays only the age reset and colour/combine trackers. `fx_mode != NONE` always takes the
  slow path. Check mode `TUROK_SECT_CHECK=1` (host only, compiled out of the 3DS build) replays, hashes records and trackers,
  rewinds, runs the slow path and compares; `=2` prints the hit-rate counters.

- **43 PART-LEAN** (`src/PR/tengine/particle.c`, `CParticle__Draw` :2622–:3040): consecutive particles of one
  texture frame repeat `GetTextureInfo`, `RequestTextureSet`, `LoadTexture` and the draw-state derivation.
  Keep the previous particle's results while the texture loader, the frame index and the render-mode
  decision are equal; only prim/env, the matrix and the six vertices are per particle. STAGEHASH-GATE.
- **45 LIT-CANON** (`port/src/tgfx_c3d.c`, the candidate fill in `c3d_native_stage_mat`): leave
  `cand.lit.n`, `amb`, `dir` and `col` zero unless `TGFX_MF_LIGHTING`, and `lk` / `lk_valid` zero unless
  `TGFX_MF_TEXGEN`. The apply reads the light set only under those flags, so the output is unchanged and
  unlit sections of different instances share an entry (45 → 18 entries for the static world at 7999).
  Old==new assert on the uniform blocks uploaded; device AE 0. Build it only if 39 slips.
- **42 GPU-ATTR** (coordinator runs; a probe in `replayRange`, harness only, parsed-not-saved key
  `gpuprobe`): `1` = scissor every native draw to one pixel (vertex and command cost only), `2` = bind one
  8×8 texture for every native draw (texture-fetch cost), `0` = off. Runs: each value at 7999, 2252 and
  4008, slider up and slider down, reading `gpu`. Decision rule: vertex share above half → the 16-byte
  vertex format (parked in §4 as GPU-only; it now has a GPU reason) and a look at the native vertex
  shader's per-vertex branches; fill share above half → `C3D_EarlyDepthTest` for opaque, non-alpha-test
  draws as a hardware-only experiment (the engine already submits static instances front to back), then
  roadmap R1 16-bit originals for texture bandwidth. No GPU item is built before this.
- **44 HUD-COMPOSE** (`src/PR/tengine/onscrn.c`, `COnScreen__Draw16BitGraphic` and the block staging near
  :3590–:3650): compose a HUD graphic's blocks into one texture at first use and stage one quad. Under
  bilinear filtering the block seams change (each block clamps at its own edges today), so it needs the
  owner's look and a new golden. Until then HUD quads get items 37 and 39 like every other draw.

### 47. VTX-LEAN — native vertices in their source types, a shorter vertex program (branch `perf/p2-47-vtxlean`, 2026-12-09)

**Why.** Item 42's split on the Old 3DS (stereo, warp 7999, ~215 draws): gpu 14.3 ms per frame, 9.3 ms
with fill removed (1×1 scissor), 8.2 ms with the right eye skipped. The frame is bound by per-vertex and
per-command work, paid once per eye. Two inputs to that work were avoidable: every native vertex was
fetched as ten floats (40 bytes), and the vertex program executed 47 instructions for a world-section
vertex and 67 for a lit one, a third of them bookkeeping. Everything below is exact: the shader receives
and produces the same floats.

**Step 1, vertex formats** (`port/fast3d/gfx_citro3d.cpp`, `port/src/tgfx_c3d.c`).

| Format | Bytes | Attributes (v0, v1, v2) | Used by |
|---|---|---|---|
| `TGFX3DS_VF_MESH` = `TGfxVtxN64` | 16 | `GPU_SHORT`×4 (x, y, z, `flag` = 1 as w), `GPU_SHORT`×2, `GPU_UNSIGNED_BYTE`×4 | retained spans; the de-index scratch of morph and refused meshes |
| `TGFX3DS_VF_DYN` = `TGfxVtxDyn` | 24 | `GPU_FLOAT`×3 (w defaults to 1), `GPU_FLOAT`×2, `GPU_UNSIGNED_BYTE`×4 | dynamic draws, queued straight from the caller |
| compatibility | 40 | `GPU_FLOAT`×4, ×2, ×4 | the depth-clear quad and the framebuffer blit |

- The stride is not one constant, and that is deliberate: a dynamic vertex is a true float (clip-space
  HUD quads, world-space particles) that s16 cannot carry. One buffer record still serves every draw
  (base = linear heap base, `first = offset / stride`, never a private per-mesh record). The formats
  differ in two registers, `GPUREG_ATTRIBBUFFERS_FORMAT_LOW` (0x201) and `GPUREG_ATTRIBBUFFER0_CONFIG2`
  (0x205); `vtxFormat` writes both when the next draw's format differs: 3 to 5 times per frame at the
  gate scenes, 4 command words each. citro3d's own attribute and buffer records are edited in place
  with the writes, so its re-sends (program switch, frame start, APT restore) carry the current format.
- The eye list re-sends both registers at its first draw, so the right eye's resubmission does not depend
  on the format the left eye ended in. The CMDLIST dump decodes vertices from the list's own writes of
  0x201 / 0x205, which is the proof that every draw's format is set inside the list.
- The streaming buffer is byte-addressed, starts on a multiple of 240 from the heap base (so each stride
  indexes it exactly) and is sized for 64K vertices of the widest native format: 2,560 KB → 1,536 KB of
  linear heap, with at least the vertex capacity it had. Emulator, `[memw]` linFreeKB at frame 598,
  base → tip: warp 2252 46,642 → 48,469; 7999 49,371 → 50,730; 4008 48,941 → 50,300.
- CPU: `c3d_expand` is a 16-byte copy per vertex (17 instructions, no VFP) instead of ten int→float
  conversions; `c3d_dyn_submit` has no expansion; the queue copies 16 or 24 bytes per vertex, not 40.
- Memory: a retained mesh costs 16 bytes per vertex instead of 40 (plus 40 per mesh before), so the
  2,048 KB VBO-RETAIN budget holds 2.5 times the vertices. Emulator, `[memw]` retKB at frame 598:
  warp 2252 1,313 → 518; 7999 548 → 217; 4008 546 → 216.

**Step 2, vertex program** (`port/fast3d/shaders/tgfx_native.v.pica`; `c3d_native_upload`).

| Instructions executed per vertex | before | after |
|---|---|---|
| unlit, quantised uv, fog, 3-D (a world section) | 47 | 35 |
| lit by one light, quantised uv, fog, 3-D | 67 | 46 |
| lit by one light, reflect map, fog, 3-D | 66 | 52 |
| 2-D, plain uv, no fog (HUD) | 28 | 21 |

- Two-component texcoord operations instead of one per component; no zero-fill of the texcoord
  register (the outputs map only u and v).
- Each bool tested once per path (the shade block runs before the texcoord block instead of being split
  around it), and no padding `nop`s: picasso pads a block that ends where its enclosing block ends, and
  three such `nop`s ran per vertex.
- The fog block's behind-the-eye substitution is a compare and a conditional move instead of five
  arithmetic instructions. Identical for every finite ratio; where the arithmetic form met inf × 0 the
  PICA yields 0, hence −1 as well.
- Bool `light_more`: lights 1..3 run only when a second directional light is present. The game sets one
  light plus ambient everywhere (`gSPSetLights1`), and an absent light adds exactly +0.
- Left in: the dev levers `shade_white` (`nativeshade`) and `fogwinv` (`nativefogwinv`) cost one `ifu`
  each on every vertex. Retiring the two keys would take the world-section path to 33.

**Gates.**
- `tools/pica_cmd_diff.py`: the `data` file hashes the ten floats per vertex the shader receives, decoded
  from the buffer by the dumped registers; `data --ignore-first` and
  `diff --ignore-addr --ignore-reg 0x201,0x22A` compare two builds with different vertex formats.
  Positive control: on the float format the decoded hash equals the old raw-byte hash (473 draws).
  Negative control: one flipped texcoord bit per 48-vertex mesh is reported (13 of 175 draws) while the
  capture stays identical.
- `tools/pica_vsh_equiv.py OLD.shbin NEW.shbin`: interprets both programs on the same random vertices,
  matrices, light sets and every combination of the shared bools; every mapped output component must be
  bit-identical. `count` prints the table above. Controls: `selftest`; a clamp in place of the fog select
  is reported.
- Emulator (Mandarine, CMDDUMP=1, fps 0 tick 0 realstep 0), 14 scenes: warps 2000 / 7999 / 2252 / 4008 at
  `capture_frame` 120 and 600 standing, 6000 f600, 7999 / 2252 / 4008 under fakeinput 7, 7999 / 2252 with
  `nocensus 1`. Captures byte-identical to base 14/14, lists EQUIVALENT and data IDENTICAL 14/14, at every
  step. The item was built on `cc9acfc` and rebased onto `24a047c`: every step was proven on the first,
  and step 0, step 1 and the tip again on the second.
- Those scenes draw retained meshes, up to 130 dynamic draws (6000) and the compatibility quad, but no
  streamed mesh. The streamed mesh path (morph destinations, meshes refused a span) is proven by test
  builds of base, step 1 and the tip with `C3D_RET_BUDGET_KB 0`, which stream every mesh (292 draws /
  26,763 vertices / 419 KB at 2252): captures byte-identical (and identical to the retained captures),
  lists EQUIVALENT, data IDENTICAL at 2000 / 7999 / 2252 / 4008.
- Stereo (Mandarine side-by-side, slider up, ordinary builds, so the right eye is the resubmitted list):
  the frame-locked left-eye capture and a frame-locked right-eye capture (a test build that reads
  `GFX_RIGHT`) are byte-identical to base at 4008 / 7999 / 2252; left and right differ from each other.
- Host: `tools/verify_identical.sh` IDENTICAL (no host file changes code).

**Expected, not measured.** Per eye the vertex and command share is about 4.6 ms for ~22k vertices and
~215 draws. If all of it were shader steps, the instruction counts above (−26 % unlit, −31 % lit, 41 % of
the draws lit at 7999) would remove about 2.6 ms of the 9.3; the command stream (≈ 112 words per draw) and
the vertex fetch share that time in unknown proportion, so the estimate is 1 to 2.5 ms of gpu per stereo
frame from step 2 and 0 to 0.5 ms from step 1 (60 % fewer bytes fetched per mesh vertex). CPU: `stage`
falls by the expansion work of streamed meshes and dynamic draws; `apply` is unchanged.

**Appliance A/B** (coordinator): three builds from the same day, base, the step 1 commit and the tip.
Paired timedemo at 7999 / 2252 / 4008 (fakeinput 7, ≥ 1,020 frames), compare `gpu` and cpu
(`stage`, `vbo`, `apply`, `end`) on presents with identical `ndraws` / `nverts`; repeat the `gpu` read
under `gpuprobe 1` (item 42's 1×1 scissor arm), which isolates the vertex and command share from fill.
Standing captures (fakeinput 0, `capture_frame 600`) at 7999, 2252, 4008, 2000 and 6000, slider up and
down: AE 0. One device CMDLIST dump per warp against the emulator's. `[memw]` linear free rises by about
1 MB plus the retained saving.

**Follow-up worth an item.** The de-indexed meshes carry each vertex 2.2 times (ni / nv over the first
draws of the three warps). With `flag` = 1 written at create, a mesh's retained `verts` are already
`TGFX3DS_VF_MESH`, so `GPUREG_DRAWELEMENTS` over the mesh's own index list would need no expansion at all
(16 bytes per vertex plus 2 per index) and, if the PICA's post-vertex cache serves repeated indices, would
run the program on under half the vertices. Hardware-only question; the `data` gate would decode through
the index list.
