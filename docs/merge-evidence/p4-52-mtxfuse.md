# p4-52 MTX-FUSE: closed, no code change

## Counts (host, GFX=egl release, warp 8491, drawdist 2, FAKEINPUT=7, FPS=0, 600 frames)
Temporary return-address counters, removed afterwards. Per frame = total / 600 (includes load frames).

| `CMtxF__ToMtxFast` caller | calls | /frame | staged immediately? |
|---|---|---|---|
| `CGameObjectInstance__DoDraw` (node) | 64228 | 107 | yes |
| `CGameObjectInstance__CalculateOrientationMatrix` | 12143 | 20 | no |
| `CGameSimpleInstance__CalculateOrientationMatrix` / `__DrawShadow` | 3281 / 3281 | 5.5 / 5.5 | no |
| `CGameObjectInstance__DrawShadow` | 2494 | 4 | no |
| static-instance load, particle, camera | 3068 | 5 | no |

Decodes through `turok_n64mtx_to_float` (all via `turok_native_walk_matrix_n64`): 134317, 224/frame.
Of these `DoDraw` is 107, `CGeometry__RetainReplay` 82, other sites 35.

## Why closed
Only the `DoDraw` node site packs and then stages at once (107/frame). The decode reassembles exactly the
integers `e1`, `e2` that the pack split, so a fused path would be `(float)e / 65536.0f`: the 16 int->float
conversions, multiplies and stores remain. It would only drop the reload and re-split of 8 words that are
already in L1, plus a call and loop overhead. Estimate (not measured on hardware): under 100 instructions
per node, about 0.03 ms of the ~31.5 ms game phase; removing the whole decode at that site would be under
0.1 ms. Not worth a second copy of the quantisation or a game-source hook.

## Gates
No source file differs from master, so the golden A/B and `stagehash_ab.sh` were not run (nothing to compare).
`gbi_census.sh`: CLEAN. 3DS build (`BUILD=build_3ds_mtx`): ok. `check_no_fast3d.sh build_3ds_mtx/turok.elf`: pass.
The host build that succeeded carried the temporary counters.
