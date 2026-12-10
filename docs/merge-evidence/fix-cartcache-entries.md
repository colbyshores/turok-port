# Merge evidence: fix/cartcache-entries (cart-cache entry table sized to the pool)

Commit 144b391 (behind PLATFORM_PORT; the N64 build keeps 512): `CARTCACHE_CACHEENTRY_COUNT` = one entry
per 2 KB of pool (3DS 2048, PC 16384; static assert against `MEMORY_POOL_SIZE` in cart.c); the cart cache's
hash table scaled the same way (one allocation block holding every entry; 1889 buckets 3DS / 15131 PC).
LRU / age behaviour, the hit age reset (0c29c52) and the level-reset owner release are unchanged; nothing
else in the tree depends on 512 (grepped: arrays, index types, loops, save paths).

## Host (from the commit message; scratch counters, fake input 7, fps 0 / tick 0, 3000 frames)

| run | requests/frame | misses before -> after | entry-full discards before -> after | max discards in one frame |
|---|---|---|---|---|
| warp 7999 | 392 | 3156 -> 3156 | 0 -> 0 | 0 |
| warp 4002 | 834 | 1842 -> 1817 | 103 -> 0 | 9 -> 0 |
| warp 8491 | 882 | 592 -> 592 | 0 -> 0 | 0 |
| attract, 15.9k frames, 37 resets | 177 | 5921 -> 5831 | 630 -> 0 | 19 -> 0 |

Memory-driven discards 0 in every run (pool peak ~2.4 of 4 MB at the 3DS size). The ~2.1 ms
`CCartCache__RequestBlock` cost at 7999 is the hit path (99.7 % hits), not thrash. State hash identical
(dettick warps 0/2000/6000; fake input 7 at 4002/7999/8491 over 3000 presents; attract 32k presents, 35
resets); goldens 16/16; all gates; ubsan clean. 3DS cost: BSS +79,872 B (linear heap ~68 KB lower), ~100 KB
more resident mesh in big levels.

## Old 3DS appliance (coordinator, 2026-12-09)

Combined soak (master 9eac7db + section cull + intro pacing + this, harness, voices on): 15-min attract
60 resets, 0 stall, 0 crash, 0 frames >= 500 ms, linFree 25034 -> 24775 KB, mainBigKB 5735 -> 4447 KB
(plateau as before); death runs 2252 fake 5 at 60/30 and 30/0: 23 resets each, 0 frames >= 4 s, 8 frames
>= 500 ms totalling 5.6 s (6.3 s on 6b5202d); warp 4002 fake 7 300 s: 0 frames >= 500 ms. No `texOOM`,
`evOOM` or `regFail`.
