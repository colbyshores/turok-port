# Merge evidence: perf/p4-51-envcull (item 51 ENV-EARLY-OUT, audit #5)

Base `audit/vfp-hotpath` e3b5025. One code commit: `CViewVolume__IsOverlappingBounds` (`src/PR/tengine/volume.c`)
decides the box-against-frustum test with one corner per plane under `PLATFORM_PORT`, with the same result as
the 8-corner test on every input. No other file changes; `scene.c` is untouched.

## Where `CScene__DrawEnvironment` spends its time (host, base)

callgrind with the ARM11 cache geometry (`--I1=16384,4,32 --D1=16384,4,32 --LL=2097152,8,32`,
`--separate-threads=yes`, `--toggle-collect=CScene__DrawEnvironment`), `TUROK_FPS=0 TUROK_TICK_FPS=0`, fake input
7, drawdist 2, release `GFX=egl` (i386 `-O1`). Per frame = (700-present run minus 300-present run) / 400.
Model = 2 x Ir + 95 x (I1 miss + D1 miss) cycles at 268 MHz (`docs/perf/HOTPATH_AUDIT_2026-12.md` section 1).

| inclusive subtree | 8491 Ir/fr | 8491 model | 4002 Ir/fr | 4002 model |
|---|---|---|---|---|
| `CScene__DrawEnvironment` | 625 k | 7.51 ms | 758 k | 10.20 ms |
| `CGameStaticInstance__Draw` (102 calls/fr at 8491) | 381 k (61 %) | 4.73 ms | 484 k (64 %) | 6.55 ms |
| of it `CGeometry__RetainReplay` | 297 k | 3.50 ms | 202 k | 2.59 ms |
| `tgfx_native_stage_state` (retained and slow path) | 208 k (33 %) | 2.53 ms | 273 k (36 %) | 3.48 ms |
| `CViewVolume__IsOverlappingBounds` (culling) | 148 k (24 %) | 1.13 ms | 106 k (14 %) | 0.83 ms |
| `CGameSimpleInstance__Draw` | 66 k (11 %) | 1.02 ms | 154 k (20 %) | 2.36 ms |
| `turok_native_capture_lights` / `turok_native_publish_lights` (the second partly inside the first) | 46 k / 57 k | 0.69 / 0.58 ms | 59 k / 59 k | 0.97 / 0.62 ms |
| `turok_native_mtx_get_mp` | 40 k | 0.61 ms | 45 k | 0.72 ms |
| `turok_native_walk_matrix_n64` + `tgfx_load_n64mtx` | 89 k | 0.79 ms | 82 k | 0.76 ms |
| `turok_qsort` (9.3 sorts/fr) | 17 k | 0.15 ms | 14 k | 0.13 ms |
| `CScene__DrawEnvironment` exclusive (instance walk) | 18 k, 899 D1m | 0.49 ms | 14 k, 740 D1m | 0.41 ms |
| `CCartCache__RequestBlock` (per grid section) | 6 k | 0.13 ms | 21 k | 0.38 ms |

The walk is dominated by the port's staging of the drawn instances (retain replay, `tgfx_native_stage_state`,
lights, matrices: about 60 % of the subtree), not by culling, sorting or per-section setup. Those pieces belong
to other items or files: `tgfx_native_stage_state`, the lights and the MP product live in `port/src/tgfx_common.c`
(item 50, being edited concurrently), the matrix decode is item 52, `turokRetKey`/`memset` item 55.
`CGeometry__RetainReplay`'s own cost (0.4-0.5 ms modelled, mostly D1 misses on the slot, its cache entries and the
per-section `TGfxDrawState` copy) is port code outside any item and is the next candidate after those land.
Culling is the largest piece that belongs to this item, so it is the one changed here.

## The change

For each plane, `CPlane__Inside` computes `n.(V - P) >= 0` from correctly rounded operations (VFP single
precision on the 3DS, x87 extended on the i386 host); rounding is monotone, so the computed value is monotone in
each coordinate of V. The corner that takes `m_vMax` where the normal component's sign bit is clear and `m_vMin`
where it is set has the largest computed value of the 8 corners, so the plane has an inside corner exactly when
that corner is inside. The new code tests that corner with the same `CPlane__Inside` (same function, same inputs,
same rounding) instead of up to 8 corners, and needs no precomputed plane offset and no cache across frames.

- A plane passes on that corner unconditionally: it is one of the 8 corners the original tests.
- A plane fails only through the monotone argument, which needs `m_vMin <= m_vMax` on each axis and a finite
  `V - P` (coordinates within +-2^100, no NaN). A box that fails a plane and breaks that condition returns -1 and
  runs the original 8-corner code. This is not hypothetical: 8491 has a static instance whose box is inverted on
  all three axes (min `(2450.19 4215.18 4771.66)`, max `(2449.92 4214.78 4771.39)`), and it takes the fallback.
- The corner choice uses the sign bit as an integer (no float compare); the guard's 9 compares run only on the
  reject path.

ARM codegen (devkitARM 15.2, `-O2`): per plane 27 instructions plus the `CVector3__Subtract` call, one
`vcmp`/`vmrs`; no `.f64`, no float-to-int conversion. The original's 8-corner array build (24 stores) is gone
from the common path.

## Identity check (temporary instrument, not committed)

A check build ran both the new decision and the original 8-corner test on every call of
`CViewVolume__IsOverlappingBounds` (all callers: `CScene__DrawEnvironment` plus `CGameSimpleInstance__Draw`),
returned the original result, counted, and aborted on any mismatch. Runs: warps 8491, 4002, 3996, 0, 8997 (fake
input 7, 3000 presents) and the attract demo (fake input 11, 9020 presents), drawdist 1 and 2, `TUROK_FPS=0
TUROK_TICK_FPS=0`, fresh pak. Two builds: the release host flags (x87) and the same with `-msse2 -mfpmath=sse`
(strict single precision, the VFP semantics).

| build | tests | in DrawEnvironment | visible | 8-corner fallback | mismatches |
|---|---|---|---|---|---|
| x87 (release flags) | 3,538,648 | 3,256,286 | 1,818,384 | 12 | **0** |
| SSE single precision | 3,496,412 | 3,202,758 | 1,823,248 | 15 | **0** |

Per scene (x87): 8491 dd1 206,079 / dd2 749,126; 4002 281,803 / 549,912; 3996 80,115 / 264,232; 0 86,444 /
195,105; 8997 106,574 / 122,165; attract 320,803 / 576,290; 0 mismatches in each.

## Host Ir of the DrawEnvironment subtree, before / after (drawdist 2, fake input 7)

| scene | subtree Ir/fr | culling Ir/fr | `CPlane__Inside` calls/fr | model ms |
|---|---|---|---|---|
| 8491 | 625,393 -> 561,788 (-10.2 %) | 148,178 -> 84,447 (-43 %) | 2558.5 -> 1163.9 | 7.51 -> 7.04 |
| 4002 | 758,384 -> 718,530 (-5.3 %) | 106,260 -> 67,238 (-37 %) | 1980.5 -> 946.3 | 10.20 -> 9.91 |

The 8-corner fallback ran 0.0 times per frame in both profiles. `CGameStaticInstance__Draw` is unchanged
(381 k / 483 k Ir). Host Ir overstates the ARM cost of the culling (x87 compares and the non-inlined
`CPlane__Inside`); the device number needs the Old 3DS A/B.

## Gates (tip of perf/p4-51-envcull)

- `tools/build_port.sh` (sdl2) and `GFX=egl tools/build_port.sh`: build, 0 warnings.
- `tools/golden_capture.sh --no-build` base vs candidate: 16/16 PNGs byte-identical.
- `tools/stagehash_ab.sh` (300 frames, drawdist 1): 8491, 4002, 7999, 2252 IDENTICAL. Extra, drawdist 2, 600
  frames: 8491, 4002, 7999, 2252 and the attract demo (11) IDENTICAL.
- `tools/gbi_census.sh | tail -1`: CLEAN.
- `tools/check_no_fast3d.sh build_3ds_envcull/turok.elf`: PASS.
- `tools/check_hwi_sites.sh` PASS; `tools/pristine_census.sh` WITHIN BUDGET.
- `make -f Makefile.3ds BUILD=build_3ds_envcull`: builds `turok.3dsx`.

## Open

- Old 3DS A/B (dd2 timedemo, `env` zone) against a rerun of the base build: not run here (no hardware for this
  item).
- A further ARM-only step would compute `V - P` inline instead of calling `CVector3__Subtract` (bit-identical
  under `FLT_EVAL_METHOD == 0`, not on the x87 host), about 12 instructions per plane test; not taken, to keep one
  code path that the host check exercises.

## Old 3DS A/B (2026-12-10)

Appliance, stereo on, master a7e4710 + harness overlay, drawdist 2, timedemo (fps 0, tick 0, realstep 0), fake
input 7, 60 s, 1024-frame ring; "base1" is the same tree without this change (run-to-run noise <= 0.1 ms, see
`p4-48-49-hw.md`). `env` is the `CScene__DrawEnvironment` zone.

| warp | run | draws | total | game | env | stage | gpu | frames <= 33.4 ms |
|---|---|---|---|---|---|---|---|---|
| 8491 | base1 | 214 | 51.0 | 31.6 | 12.4 | 9.7 | 9.4 | 140 |
| 8491 | envcull | 213 | 50.5 | 30.8 | 11.7 | 9.7 | 9.4 | 153 |
| 4002 | base1 | 299 | 75.3 | 52.0 | 19.9 | 14.4 | 25.6 | 48 |
| 4002 | envcull | 299 | 75.2 | 51.8 | 19.6 | 14.5 | 25.6 | 49 |

Small and exact: `env` -0.7 ms at 8491, -0.3 ms at 4002. The CP15 counters (same day) show the walk is
fetch- and dependency-stall bound (8491 env: 3.1 M cycles for 0.78 M instructions), so trimming instructions
from the cull moves it less than the host instruction count suggests.
