# p4-53 COLL-LIST

## Finding (corrects HOTPATH_AUDIT_2026-12 section 4 row 6)
The D1 misses in `CScene__BuildInstanceCollisionList` are mostly not the `CGameObjectInstance` walk
(about 250 per frame). They are the grid-section static-instance walk: each `CGameStaticInstance`
cost two misses, one for `ih.m_pEA` and one for `m_dwFlags`, which sat after the matrix and geometry.

## Change
Under PLATFORM_PORT, `m_dwFlags` now follows `ih`. No logic change; the struct is runtime-built
field by field and its size is the same. No side array and no prefetch.

## Measurement (host callgrind, D1 16 KB/4-way/32 B, warp 8491, drawdist 2, fakeinput 7, 600 minus 300 presents)
D1 read misses in the function, per frame: 2732 -> 1644 (-1088). At 95 cycles and 268 MHz that is
about 0.39 ms modelled. Instruction count unchanged. Not yet measured on hardware.

## Identity (temporary, uncommitted trace: counts + hash of all three lists on every build)
Old layout vs new layout identical at warps 0, 4002, 8491, 8997, 7999 and fake input 11, 900 frames,
FPS=0/TICK=0, both plain and TUROK_TICK_DIV=4 (render-only frames). TUROK_FPS=120 TICK=30 follows
the wall clock and the old binary does not match itself there, so it cannot be compared.

## Gates
- host build: pass
- golden A/B vs master: 16/16 AE 0
- stagehash_ab 8491 4002 7999 2252: IDENTICAL
- gbi_census: CLEAN; check_no_fast3d (build_3ds_native): pass
- 3DS build (build_3ds_coll): pass

## Old 3DS A/B (2026-12-10, master d37242a, draw distance 2, timedemo, standing player, CP15 counters)

| warp | arm | total ms | game ms | game cycles | D read misses |
|---|---|---|---|---|---|
| 8491 | base | 67.8 | 41.3 | 10.08 M | 37.0k |
| 8491 | new | 67.6 | 41.6 | 10.02 M | 35.9k |
| 4002 | base | 53.9 | 34.9 | 10.28 M | 38.7k |
| 4002 | new | 53.8 | 34.8 | 10.25 M | 38.1k |

The miss reduction is real (~1.1k at 8491); the time saved is only about 0.1-0.2 ms.

## Verdict: not taken (merge gate FAIL, 2026-12-10)

On ARM, `Mtx` (a union with `long long`) is 8-byte aligned, so moving `m_dwFlags` after `ih` adds padding to
`CGameStaticInstance` and grows every instance by 8 bytes in the 4 MB 3DS cart-cache pool, which drops loads
silently when full. The host gates ran a different layout and could not see it. For a 0.1-0.2 ms gain the
change was reverted. If revisited: move `m_tgfxRetain` up beside `m_dwFlags` (no padding on either target),
pin it with `_Static_assert` on `sizeof`/`offsetof`, and verify on the ARM ELF.
