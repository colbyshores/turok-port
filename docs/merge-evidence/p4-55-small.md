# p4-55: small items (HOTPATH_AUDIT_2026-12 rows 10-12): all skipped

No code change. Each saves under the 0.2 ms floor. Figures are estimates from the audit's call counts
(268 MHz ARM11, assumed per-op cycle costs); nothing was measured on hardware.

| item | estimate | note |
|---|---|---|
| (a) `turokRetKey` | ~0.05 ms (98 memset + 92 memcmp of a key that is 10 words, 40 B) | skip |
| (b) `CCartCache__ResetAge` | under 0.2 ms: the whole function is 35 k host Ir, ~0.26 ms before misses, and only part is removable | item 23's head early-out is already in; skip |
| (c) `turok_native_calculate_normal_dir` | ~0.1 ms (287 calls x 6 vdiv at ~19 cycles, upper bound ~0.12 ms) | would also change rounding; skip |

Gates (build, golden A/B, stagehash, census, 3DS build) were not run: the branch differs from master only by this file.
