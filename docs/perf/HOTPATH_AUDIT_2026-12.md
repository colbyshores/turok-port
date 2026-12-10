# Hot-path audit, Old 3DS "game" phase (2026-12-10)

Branch `audit/vfp-hotpath` (base `master` 8aa57d7). Question: the game no longer does vertex T&L or audio on the
main core, yet the Old 3DS game phase costs ~31.5 ms at warp 8491 / drawdist 2. What is unoptimized?

**Short answer.** It is not doubles and not libm. The engine's draw-build walk is bound by *cache misses*, not
instruction count. A host callgrind model with the ARM11's 16 KB I1/D1 geometry puts 56 % of the 8491 draw-build
cycles in L1 misses, and the model total (29.8 ms) lands on the measured 31.5 ms. The code that runs per frame is a
long chain of different small functions per object (animation node walk, quaternion blend, matrix build, collision,
geometry walk, staging), whose combined footprint is far over 16 KB of I-cache. The fixed-point round trip the owner
suspected is present (`CMtxF__ToMtxFast` pack, then `turok_n64mtx_to_float` unpack, then `turok_nmtx_mul`) but is
about 12 % of instructions, not the bulk, and the part of it that was easy to fix is committed here.

## 1. Method

* Host build: `TUROK_OUT=... GFX=egl tools/build_port.sh release` (i386, -O1 -g). Run
  `TUROK_WARP=<id> TUROK_CFG=<cfg: drawdist 2> TUROK_FAKEINPUT=7 TUROK_FPS=0 TUROK_TICK_FPS=0` (the §0.6 timedemo).
  The host reads `TUROK_WARP` from the environment; the cfg `warp` key is 3DS-only. `drawdist 2` is honoured on the
  host (`turok_drawdist_max()` is 3 there).
* `valgrind --tool=callgrind --separate-threads=yes --cache-sim=yes --I1=16384,4,32 --D1=16384,4,32
  --LL=2097152,8,32 --toggle-collect=<fn>`. Two runs per scene (300 and 700 presents) and the per-frame figure is
  (700 minus 300) / 400, so level load and settle are excluded. `--separate-threads` keeps the host audio mixer
  (51 % of Ir in an unscoped run) out of the numbers. The toggle functions are `CEngineApp__DrawGAME` (the engine
  scene-graph walk plus the port's staging) and `CScene__DrawEnvironment`.
* The replay phase (`tgfx_native_replay*`, 82 % of all Ir on the host) is the host GL driver and is out of scope; it
  is not what the 3DS "game" phase measures.
* Cost model, taken from `docs/PERF_O3DS_60FPS_PLAN.md` P2.1.2: cycles = 2.0 x host Ir + 95 x (I1 miss + D1 miss),
  at 268 MHz. It reproduces the device within a few percent here (below), but see the caveats in section 6.
* ARM side: `make -f Makefile.3ds BUILD=build_3ds_vfpaudit` with `-Wdouble-promotion -Wfloat-conversion` (warnings
  only; the build flags are otherwise unchanged), `arm-none-eabi-objdump -d` of the ELF, counts per function
  (`.f64`, `vcvt`, `vmrs`, libm and helper calls).
* Scripts are throwaway (`/tmp/kilo/run/cgp.py`, `cgr.py`, `calls.py`, `fnstat.sh`); they are not committed.

## 2. Profile: DrawGAME subtree (per frame, drawdist 2, fakeinput 7)

| | 8491 | 4002 |
|---|---|---|
| host Ir per frame | 1.75 M | 2.51 M |
| I1 misses per frame | 30.7 k | 48.1 k |
| D1 misses per frame | 16.7 k | 24.2 k |
| modelled cycles | 8.00 M = **29.8 ms** | 11.89 M = **44.4 ms** |
| of which misses (95 cyc each) | 4.5 M = 56 % | 6.7 M = 56 % |
| staged draws (mean after warm-up) | 162 | 260 |

Device (coordinator, a7e4710): game phase ~31.5 ms at 8491, `env` zone 12.4 ms average and 25-28 ms in heavy frames.

Inclusive, 8491 (Ir/frame, I1mr, D1m; the subtrees overlap, they are not additive):

| function | Ir | % | I1mr | D1m | model ms |
|---|---|---|---|---|---|
| `CScene__Draw` | 1.726 M | 98.8 | 30.0 k | 16.3 k | 29.5 |
| `CGameObjectInstance__Draw` (all actor-class draws) | 0.909 M | 52 | 22.9 k | 6.5 k | 15.6 |
| `CScene__DrawInstances` | 0.708 M | 40.5 | 17.9 k | 5.1 k | 13.4 |
| `CScene__DrawEnvironment` | 0.667 M | 38.1 | 4.3 k | 4.7 k | 8.2 (device 12.4) |
| `CGameObjectInstance__DoDraw` | 0.637 M | 36.4 | 11.8 k | 3.9 k | 10.0 |
| `tgfx_native_stage_state` (port staging) | 0.490 M | 28.0 | 5.8 k | 3.0 k | 7.0 |
| `CGeometry__DrawPart` | 0.468 M | 26.8 | 8.7 k | 4.4 k | 7.3 |
| `CGameStaticInstance__Draw` | 0.446 M | 25.5 | 3.4 k | 3.5 k | 6.2 |
| `CGeometry__RetainReplay` | 0.331 M | 18.9 | 2.1 k | 2.1 k | 4.0 |
| `CScene__DrawTransparentInstances` | 0.223 M | 12.8 | 5.4 k | 2.0 k | 4.7 |
| `turok_nmtx_mul` (321.8 calls/frame) | 0.211 M | 12.1 | 0.1 k | 0.1 k | 1.6 |
| `turok_native_mtx_get_mp` (276/frame) | 0.159 M | 9.1 | 0.6 k | 0.7 k | 2.0 |
| `CViewVolume__IsOverlappingBounds` (279/frame) | 0.151 M | 8.7 | 0.05 k | 0.03 k | 1.1 |
| `CAnimInstanceHdr__Collision3` | 0.129 M | 7.4 | 2.8 k | 1.4 k | 3.2 |
| `CGameObjectInstance__Advance` | 0.114 M | 6.5 | 4.1 k | 1.2 k | 3.1 |
| `CGeometry__DrawSectionSlow` | 0.124 M | 7.1 | 3.2 k | 1.2 k | 2.7 |
| `turok_native_publish_lights` (287/frame) | 0.111 M | 6.3 | 2.5 k | 0.3 k | 2.0 |
| `CGameObjectInstance__DoAI` / `AI_Advance` | 0.084 M | 4.8 | 3.7 k | 0.6 k | 2.7 |
| `turok_native_capture_lights` | 0.075 M | 4.3 | 1.6 k | 0.9 k | 1.5 |
| `turok_n64mtx_to_float` (229/frame) | 0.073 M | 4.2 | 0.07 k | 0.14 k | 0.6 |
| `CTextureLoader__LoadTexture` | 0.070 M | 4.0 | 0.9 k | 1.0 k | 1.3 |

4002: `CScene__Draw` 2.50 M Ir; `CScene__DrawInstances` 1.477 M (59 %, 38.1 k I1mr, 11.5 k D1m, model 28.6 ms);
`CScene__DrawEnvironment` 0.80 M (32 %, model 11.0 ms); `CGameObjectInstance__DoDraw` 0.92 M; `CGeometry__DrawSection`
0.81 M; `tgfx_native_stage_state` 0.65 M (26 %).

### Exclusive leaves, 8491, DrawGAME subtree (Ir/frame; I1mr / D1m)

`turok_nmtx_mul` 211 k (12.1 %); `tgfx_native_stage_state` 188 k (10.8 %; 1.3 k / 0.8 k); `turok_n64mtx_to_float` 73 k;
`CPlane__Inside` 64 k (2558 calls/frame, called only from `CViewVolume__IsOverlapping`); `CGameObjectInstance__DoDraw`
58 k (0.9 k I1); `turok_native_publish_lights` 46 k; `CViewVolume__IsOverlapping` 42 k; `turok_native_calculate_normal_dir`
40 k; `CVector3__Subtract` 38 k (2946 calls/frame, 87 % from `CPlane__Inside`); `memset` 36 k (300 calls/frame: 159 from the
port, 98 from `turokRetKey`, 26 from `turokMaterialFromSection`); `CCartCache__ResetAge` 35 k (1432 calls/frame);
`n64mtx_to_float` (tgfx_c3d copy of the decode) 34 k; `CCollide__InstanceCollision` 33 k (1.0 k D1m);
`CScene__BuildInstanceCollisionList` 22.5 k Ir but **2.75 k D1 misses** (largest D1-miss source in the engine proper:
one linear walk over every `CGameObjectInstance`, a very large struct, one cache line per instance, ~1 ms modelled).

Under `CScene__DrawEnvironment` alone (8491): `tgfx_native_stage_state` 14 % exclusive (37 % inclusive), view-volume
culling 22 % inclusive (279 tests, 2558 plane tests), mtx decode/mul/MP 25 % (`turok_nmtx_mul` 74 k excl,
`n64mtx_to_float` + `turok_n64mtx_to_float` 69 k), `CVector3__Subtract` 4.8 %, `memset` 4.4 %,
`turok_qsort`/`RevSortCompare` 2.5 % (9.3 sorts/frame), light capture/publish ~8 %.

### Game logic vs engine walk vs port staging (8491, DrawGAME subtree, Ir; rough, summed by hand from the exclusive and inclusive tables, not a tool-exact partition)

| bucket | share |
|---|---|
| port staging (`tgfx_native_stage_state`, light capture/publish, `turok_nmtx_mul`, mtx decode, retain/replay glue) | ~45 % |
| engine scene traversal, culling, geometry walk, node matrices, animation blend | ~40 % |
| game logic inside the draw walk (`DoAI`, `Advance`, `Collision3`, `CastYeThyRay`, `AI_Can_See_Target`) | ~13 % |
| libc (`memset`, `memcpy`) | ~3 % |

The simulation itself outside `DrawGAME` is ~0.04 M Ir per frame in the timedemo; the engine runs AI, advance and
collision from inside the object draw loop. That is why the device zones `advance` (2-4.5 ms) and `AI` (1.5-2 ms)
are small relative to the walk.

## 3. ARM codegen of the hot set (devkitARM 15.2, -O2, `-fno-math-errno` already on)

Per-function counts from `arm-none-eabi-objdump` on `build_3ds_vfpaudit/turok.elf` (static instruction counts):

| function | insns | `.f64` | f64<->f32 cvt | float->int cvt | `vmrs` | notes |
|---|---|---|---|---|---|---|
| `turok_nmtx_mul` (before) | 44 | 0 | 0 | 0 | 0 | **not unrolled**: 3-level loop, one 4-term `vmla.f32` dependent chain per output, 64 chained vmla per call, plus a 64 B stack temp and copy |
| `turok_n64mtx_to_float` | 37 | 0 | 0 | 0 | 0 | 2 `vcvt.f32.s32` per 2 elements, mul by 1/65536; fine |
| `tgfx_native_stage_state` | 334 | 0 | 0 | 0 | 12 | |
| `CViewVolume__IsOverlapping(Bounds)` | 40 / 65 | 0 | 0 | 0 | 1 | `CPlane__Inside` is inlined (no symbol) |
| `CMtxF__ToMtxFast` | 119 | 0 | 0 | 16 | 0 | the N64 Mtx 16.16 pack, 138 calls/frame |
| `CGameObjectInstance__DoDraw` | 850 | 5 | 5 | 3 | 3 | 4 `vdiv` |
| `CGameObjectInstance__Draw` | 835 | 0 | 0 | 0 | 20 | |
| `CCollide__InstanceCollision` | 478 | 0 | 0 | 0 | 22 | gameplay predicates, exempt from R3 |
| `CQuatern__BlendThreshold` | 147 | 2 | 1 | 0 | 4 | 1 `acos` double call |
| `turok_native_calculate_normal_dir` | 52 | 0 | 0 | 0 | 0 | 6 `vdiv`, 1 `vsqrt` (R7: reciprocal not hoisted; per light, 287 calls/frame) |

Findings from the codegen:

* **Doubles are essentially absent from the hot walk.** The whole-binary count is 3618 `.f64` instructions in 303
  functions, but in the profiled draw subtree the only functions with any `.f64` are `DoDraw` (5), `Collision3` (11),
  `AI_Advance` (21), `CastYeThyRay` (8), `CQuatern__BlendThreshold` (2), `CParticle__Advance` (14) and
  `DrawShadow` (9): a few hundred dynamic double ops per frame at most. The coordinator's `-fsingle-precision-constant`
  experiment (3618 -> 492 `.f64`, <1 ms change at 8491/3996/0) agrees.
* **libm in the hot set (per frame, dynamic, 8491 / 4002):**
  `acos` (double, newlib) 62 / 73 calls (`AI_GetAngle` 33, `CInstanceHdr__GetGroundRotation` 23-40,
  `CQuatern__BlendThreshold`); `fmodf` 101 / 153 calls, all from `NormalizeRotation` (below); `sqrtf` 288 / 496 calls
  (the 3DS lowers it inline to `vsqrt.f32`; the host counts are calls). `sinf`/`cosf` are not in the draw walk
  (0 calls/frame), they are 156 call sites elsewhere (cold or sim). No `floorf`/`atan2f` in the walk on the ARM side
  (`floor` is the int-cast macro in `defs.h`).
* **`NormalizeRotation` (`graphu64.c:1204`, `PLATFORM_PORT` branch)** is a port-introduced cost: it computes
  `fmodf(*p + ANGLE_PI, 2.0f*ANGLE_PI)` where `ANGLE_PI` is a **double** macro, so each call is
  `vcvt.f64.f32`, `vadd.f64`, `vcvt.f32.f64`, a `bl fmodf`, a possible second double add, two more cvt, two `vmrs`.
  100-150 calls per frame. Not bit-identical to the original (the float result of `(x + PI) - PI` is rounded), so any
  speedup (range-check fast path, float constants) is `needs-golden-check`.
* Integer divide: no `__aeabi_idiv` in the draw walk (the 110 runtime divides in the binary are cold). `RANDOM()` is
  `% range` with a runtime range, but it is not in the profiled subtree.
* No `__aeabi_*` helper, no `guMtxF2L`/`guMtxL2F` calls: the N64 matrix conversion is the in-tree
  `CMtxF__ToMtxFast` (pack) plus the port's decode (`turok_n64mtx_to_float`, duplicated as `n64mtx_to_float` in
  `tgfx_c3d.c`). Byte-swapping per frame was **not found** in the draw walk (no swap function in the top 60 named
  leaves; payloads stay big-endian and are read through `turok_align.h` accessors at their point of use).

## 4. Ranked findings

Shares are of the DrawGAME subtree on the host; ms are modelled on the Old 3DS from the host profile and unmeasured
on hardware. "Exempt" = ported gameplay predicate or mechanics-gated double (the original standing exemption; the
owner has since ruled doubles in as findings, see section 5).

| # | function (file:line) | rule / waste | evidence | share (8491 / 4002) | proposed fix | fidelity risk |
|---|---|---|---|---|---|---|
| 1 | whole draw build: `CGameObjectInstance__Draw` -> `DoDraw` -> `Advance`/`DoAI`/`Collision3` -> `DrawSection` -> `tgfx_native_stage_state` | I-cache footprint (waste beyond the rules) | 30.7 k / 48.1 k I1 misses per frame; 56 % of modelled cycles are misses; 75 % of the I1 misses are under `CGameObjectInstance__Draw` | ~11 ms / ~17 ms of I-miss | (a) try `-Os` (or `-O2` with `-fno-inline-functions`, `-fno-unroll-loops`) on `src/PR/tengine/` only and measure on the Old 3DS; (b) order hot functions contiguously (`-ffunction-sections` + linker order from the profile); (c) longer term: phase-batch per-object work (all anim nodes, then all matrices, then all stages) instead of per-object pipelines | none (codegen only); needs HW measurement |
| 2 | `turok_nmtx_mul` `port/src/tgfx_common.c:653` | R9/latency: rolled 64-deep dependent `vmla` chain | 322 calls/frame (221 from `turok_native_mtx_get_mp`, 101 from `walk_matrix`), 211 k Ir, 12.1 % of Ir | 12 % / 10 % of Ir; est. 0.8-1.5 ms saved on the device | **committed `719a137`**: unrolled, same summation order | none (bit-identical, verified) |
| 3 | `turok_native_mtx_get_mp` `tgfx_common.c:781` | recomputing a product per draw | 276 calls/frame, 220 of them a full 4x4 mul MV x P, every staged draw has its own MV | 9 % Ir | cache MV x P keyed on the MV generation counter (already `s_nat_mp_valid`), or multiply P into the camera once per frame and compose per instance (changes rounding, `needs-golden-check`) | none for a pure cache; needs-golden-check for re-association |
| 4 | `CMtxF__ToMtxFast` `graphu64.c:2298` then `turok_n64mtx_to_float` | R8: float -> 16.16 -> float round trip per node | 138 packs (16 `vcvt.s32.f32` each) + 229 decodes (16 `vcvt.f32.s32`) per frame; `tgfx_load_n64mtx`/`n64mtx_to_float` 42 k Ir | 6 % Ir | fuse the pack and the decode for the build-then-stage sites (compute the quantized integer once, produce both the `Mtx` words and the float) so the decode does not re-read memory; the quantization itself must stay (it is the output) | none if the same integers are produced; `needs-golden-check` |
| 5 | `CViewVolume__IsOverlapping` / `CPlane__Inside` (`scene.c` env loop) | per-frame work, no early reject | 279 tests, 2558 plane tests, 2946 `CVector3__Subtract` per frame; 22 % of `env` Ir | 8.7 % Ir (1.1 ms modelled; env is 12.4 ms on the device) | test an enclosing sphere/AABB against the frustum first, or reuse the previous frame's visibility for statics when the camera pose is unchanged; precomputed plane offsets change rounding | needs-golden-check (visibility set must be identical) |
| 6 | `CScene__BuildInstanceCollisionList` `scene.c:3496` | linear walk over every `CGameObjectInstance`, one cache line each | 2.75 k D1 misses per frame, 22 k Ir | ~1 ms modelled (D-miss) | keep a compact SoA of `{bounds rect, flags}` per instance, or skip dormant instances via a region-activation list | none if the same list order results |
| 7 | `CCollide__InstanceCollision` `Collision3` (`tmove`/`collide.c`) | D-miss + gameplay predicates | 124 k Ir and 3.0 k D1 misses at 4002 | 5 % Ir at 4002 | structural only; predicates are exempt (R3) | gameplay-predicate-exempt |
| 8 | `NormalizeRotation` `graphu64.c:1204` | R4/R6: double add + `fmodf` | 101 / 153 calls/frame; 5 `vcvt` + `bl fmodf` each | ~0.2 ms | float constants and a range check before `fmodf` | needs-golden-check (rounding changes) |
| 9 | `acos(double)` callers (`AI_GetAngle`, `CInstanceHdr__GetGroundRotation`, `CQuatern__BlendThreshold`) | R6 | 62 / 73 double `acos` calls per frame, newlib double polynomial | ~0.3-0.4 ms | `acosf` (different last-bit results) or the in-tree polynomial `acos(float)` (`graphu64.c:1233`, currently compiled out) | needs-golden-check |
| 10 | `turok_native_calculate_normal_dir` `tgfx_common.c` | R7: 6 `vdiv` + `vsqrt` per light | 287 calls/frame | 2.3 % Ir | hoist one reciprocal (changes rounding) | needs-golden-check |
| 11 | `turokRetKey` `geometry.c:1144` | `memset` + `memcmp` of a 48 B key per retained instance | 98 memsets and 92 memcmps per frame | ~1 % | build the key field by field without the memset; compare words | none (the key has no padding that matters; verify) |
| 12 | `CCartCache__ResetAge` | per-access bookkeeping | 1432 calls/frame, 35 k Ir | 2 % | coalesce per section | none |
| 13 | `turok_qsort` + `RevSortCompare` in `DrawEnvironment` | sort | 9.3 sorts/frame, 17 k Ir, 2.5 % of env | small | n/a | n/a |
| 14 | `tgfx_native_stage_state` and light capture/publish | 312-byte record, per-draw light capture | 276 calls/frame, 188 k excl / 490 k incl Ir | 28 % inclusive | already worked on by the P2 plan items (37-39, 45); measure what is left | n/a |

Not found: per-frame byte swapping, `guMtxF2L`/`guMtxL2F` calls, runtime integer division in the walk, linear
searches by name, O(n^2) object loops (the instance walks are O(n)), debug/telemetry in the release path (the
`turokEnv()` and `s_caponce_check` hooks are `!PLATFORM_3DS` or cached).

## 5. Double inventory and conversion plan (owner ruling: no doubles in the 3DS build)

The request was `-Wdouble-promotion -Wfloat-conversion` on every compiled 3DS TU. Total: 1846 `-Wdouble-promotion`
and 2823 `-Wfloat-conversion` diagnostics, 3925 after discarding header lines (`defs.h`, `graphu64.h`, `scaling.h`,
`gbi.h` repeat once per including TU).

Sources, in order of weight:

1. **Unsuffixed float literals** (`0.5`, `1.0`, `2.0*x`): the bulk. Fix: `f` suffix.
2. **Double macros in `defs.h`**: `ANGLE_PI` (3.14159...), `ANGLE_DTOR`, `ANGLE_RTOD`, `ANGLE_COS_60`, `INVERSE_SQR_TWEEN`,
   `COSINE_TWEEN` (lines 244-252). Every use promotes. Fix at the macro: `((float)3.14159265358979323846)` as `ANGLE_PI`
   and `f` literals in the others. This single change removes a large share of both warning classes.
3. **Explicit `double`**: none in game logic. `(double)` casts only in `fprintf` arguments (varargs promotion, cold:
   `sun.c`, `onscrn.c`, `pause.c`, `ai.c` debug prints, `turok_statetrace.c`, `tgfx_c3d.c:2307,3757`,
   `voice_soft.c:301`). Explicit `double` variables: `config.c:494,512` (cfg parse), `audio.c:152,206,225` (PC audio),
   `tgfx_common.c:173-210` (`tgfx_selftest`, host self-test, cold). `tengine.c:5430` `sqrt((double)...)` is a redundant
   cast around `sqrtf`.
4. **Double libm**: `acos` (15 call sites, newlib double), `frexp` (2), `fmodf` fed with double arguments.
   `sin`/`cos`/`sqrt` are already macro-mapped to the `f` variants in `defs.h:231-233`.
5. **int <-> double**: follows from (1) and (2); 1714 f64<->f32 `vcvt` in the binary.

By file (the `.c` diagnostics, headers excluded; promotion + float-conversion):
`tmove.c` 750, `frontend.c` 415, `cinecam.c` 307, `romstruc.c` 187, `ai.c` 174, `audiocfx.c` 148, `loadsave.c` 123,
`tengine.c` 118, `mantis.c` 118, `introcam.c` 116, `particle.c` 110, `trex.c` 106, `camera.c` 104, `pause.c` 100,
`onscrn.c` 82, `options.c` 73, `unicol.c` 67, `campaign.c` 66, `humvee.c` 63, `aiweap.c` 63, `map.c` 57, `aistand.c` 49,
`longhunt.c` 45, `scene.c` 41, `fx.c` 35, `simppool.c` 34, `collinfo.c` 33, `boss.c` 33, `graphu64.c` 32,
`tgfx_common.c` 29, then 22 or fewer in `cheats.c`, `aidoor.c`, `crdcam.c`, `tgfx_c3d.c`, `pickup.c`, `audio.c`,
`train.c`, `hedtrack.c`, `control.c`, `regicol.c`. (Raw list: `-Wdouble-promotion`/`-Wfloat-conversion` build log from
`make -f Makefile.3ds BUILD=build_3ds_vfpaudit WARN="-Wno-... -Wdouble-promotion -Wfloat-conversion"`.)

**In the profiled hot set** (functions with `.f64` in the ELF that appear under DrawGAME): `CGameObjectInstance__DoDraw`
(5 f64 ops), `CAnimInstanceHdr__Collision3` (11), `AI_Advance` (21), `AI_Can_See_Target` (7), `CAnimInstanceHdr__CastYeThyRay`
(8), `CParticleSystem__Draw` (3), `CParticle__Advance` (14), `CGameSimpleInstance__DrawShadow` (9), `CQuatern__BlendThreshold`
(2 plus `acos`), `NormalizeRotation` (double add, `fmodf`), `CCollide__RegionCollision` (3). Hot tmove/camera code is
not in the draw walk. The heaviest double users in the binary are cold or per-tick: `CTMove__ControlSwimMovement` (90),
`CCamera__Code_CINEMATIC_END_SEQUENCE2` (85), `CCamera__Update` (77), `CTMove__UpdateTurokInstance` (76),
`CScene__DrawSky` (67), `CParticleSystem__CreateParticle` (64), `tgfx_native_init` (64, init), `Mantis_WallAtSide` (60),
`Campaigner_Code_Movement` (56). `_dtoa_r`/`_strtod_l`/`_getRate` are newlib/libaudio internals.

**Conversion plan (reviewable per-file commits).** Expected gain is small (the hardware experiment bounds it near
1 ms or less); do it for the policy, not for the frame time.

1. `defs.h` macros: float `ANGLE_PI` and friends. One commit, then rebuild the warning list: it will roughly halve.
2. Per file, in this order, hot first: `graphu64.c` (quaternion/vector math, `acos`, `NormalizeRotation`), `scene.c`,
   `camera.c`, `particle.c`, `ai.c`/`aistand.c`/`aiweap.c`, `romstruc.c` (AI and region code), `tmove.c`, then the cold
   files (`frontend.c`, `cinecam.c`, `introcam.c`, `audiocfx.c`, `loadsave.c`, `options.c`, `pause.c`, `onscrn.c`, ...).
   Each commit: only `f` suffixes, `float` locals, `*f` libm; no refactors.
3. `acos` -> `acosf` goes in its own commit (it changes last-bit results, unlike a pure literal suffix).
4. Strip the `(double)` casts only where they are not feeding `printf`.
5. Gate per commit: host goldens (`tools/golden_capture.sh`) within float-rounding noise (`tools/ppm_ab.py`
   `mae <= 2.0`, `bad_pct <= 0.5 %`); `tools/stagehash_ab.sh` at 8491/4002/7999/2252 (it will differ; the interesting
   result is that it differs by a tiny amount and then converges, so check `TUROK_STATEHASH` divergence frame count
   rather than equality); a fake-input run 7 for 3000+ frames with no new asserts, NaNs, or stuck AI; the attract demo
   sync check (expected to drift, the owner accepts that; report whether it holds).
6. Host verification of the 3DS arithmetic: because the conversion makes host and 3DS agree on `float` math (x86
   already evaluates `float` in SSE), the host goldens are a faithful proxy.

## 6. Caveats: where host callgrind does not represent the ARM11

* The instruction stream is x86 (-O1, i386); the ARM build is -O2 with different inlining (`CPlane__Inside` is inlined
  on ARM and visible on the host). Per-function Ir is indicative, not exact; per-call costs transfer better than totals.
* The 95-cycle miss cost and 2.0 cycles/instruction are the plan's calibration, not a measurement of this scene. The
  match to the device (29.8 vs 31.5 ms at 8491) is encouraging but the device walks a different frame sequence
  (`docs/PERF_O3DS_60FPS_PLAN.md` P2.1.2), and the model under-predicts `env` (8.2 modelled vs 12.4 measured). Candidate
  reasons, not verified: VFP11 result latency (no instruction scheduling help: the dependent `vmla` chains in
  `nmtx_mul`, the cull `vcmp`+`vmrs` pairs), TLB behaviour, and device frames with more static instances.
* The host D1 sees x86 stack and spill traffic that the ARM does not (and the reverse for 32-bit-pointer structs).
* Nothing here was run on the appliance; no ms figure in this document is a hardware measurement.
* The host replay phase (the GL driver) and the host audio mixer are excluded by construction; the 3DS `stage` and
  `replay` buckets are in `tgfx_c3d.c`, which does not build on the host.

## 7. Top 5 to try first (expected Old 3DS ms saved per unit of risk)

1. **Instruction-cache footprint experiment**: build `src/PR/tengine/` with `-Os` (and separately with
   `-fno-inline-functions`), keep `port/` at `-O2`. Zero source change, no fidelity risk; I-misses are ~11 ms of the 8491
   modelled frame. Measure at 8491 and 4002 on the appliance. Potentially several ms, may also lose some.
2. **`turok_nmtx_mul` unroll** (done, `719a137`): est. 0.8-1.5 ms, risk none, bit-identical.
3. **Cache or skip the per-draw MV x P multiply** (`turok_native_mtx_get_mp`, 220 full muls per frame): up to 1 ms,
   risk none for a keyed cache; the rest of the matrix chain (`ToMtxFast` pack + decode) another ~0.5-1 ms.
4. **Frustum early-out in `CScene__DrawEnvironment`** (279 tests, 2558 plane tests per frame): ~1 ms at 8491 (more in
   heavy frames where `env` is 25-28 ms), needs the visibility-set-identical check.
5. **`CScene__BuildInstanceCollisionList` D-miss walk** (2.75 k D1 misses) and the `NormalizeRotation`/`acos` pair
   (about 0.5 ms together, `needs-golden-check`).

## 8. Commits on this branch

* `719a137` `port: unroll turok_nmtx_mul` (bit-identical). Evidence: 16 golden captures byte-identical against a
  master build (`tools/golden_capture.sh --bin` A/B, `cmp` on all 17 output files); `tools/stagehash_ab.sh` IDENTICAL at
  warps 8491 (1197 frames), 4002 (1197), 7999 (1187), 2252 (1191); `tools/gbi_census.sh | tail -1` CLEAN;
  `tools/check_no_fast3d.sh build_3ds_vfpaudit/turok.elf` PASS; `make -f Makefile.3ds BUILD=build_3ds_vfpaudit` links.
  ARM: the unrolled function has 64 independent-chain FP ops (no vmla dependency across the four column sums).
