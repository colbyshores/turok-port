---
title: "3DS-6 — the wrap rule landed and moved nothing (1 clamped draw in 60, UVs in range)"
type: finding
status: accepted
created: 2026-11-29
updated: 2026-11-29
source: session
iteration: 130
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, texture-wrap, create-time-lever, parity, 3ds-6]
---

# 3DS-6 — the wrap rule landed and moved nothing (iter 130)

**Box NOT ticked.** The residual is *unchanged*: the native arm at `warp 2000` is **byte-identical** to iter
129's final arm (`cmp /tmp/iter130_B.ppm /tmp/iter129B_tex1.ppm` → identical; `mae 6.05`, `max_delta 98`,
7118 unique colours). This iteration closed the last *named* texture-policy divergence and, in doing so,
converted "the native upload consumes none of `CLAMP_S/T`/`MIRROR_S/T`" from an inference into a measurement
that also says **why it cannot be the residual's cause**.

---

## 1. The defect is real, and it is the repo's recurring one

The wrap on this backend lives on the `C3D_Tex` **object**, and the object is shared by **content hash**
(`tgfx_tex_lookup`, `port/src/tgfx_c3d.c`). `tgfx_c3d_tex_create` stamped it once:

```c
/* port/src/tgfx_c3d.c, in tgfx_c3d_tex_create */
C3D_TexSetWrap(&t->tex, GPU_REPEAT, GPU_REPEAT);
```

Nothing re-asserted it, so a material asking `G_TX_CLAMP`/`G_TX_MIRROR` got `REPEAT` — exactly the
"a lever written at create time is overwritten per draw" class this file has already paid for three times
(HUD point sampler, `TGFX_MF_CULL_BACK`, the world sampler). The reference implementation, one file away, does
it per draw *and says why*:

* `port/src/tgfx_gl.c:1459-1462` — GL resolves the wrap per material (`MIRROR → GL_MIRRORED_REPEAT`,
  `CLAMP → GL_CLAMP_TO_EDGE`, else `GL_REPEAT`);
* `port/fast3d/gfx_citro3d.cpp:1745-1756` (`cmToPica`) — the Fast3D 3DS arm maps the same two bits to
  `GPU_CLAMP_TO_EDGE` / `GPU_MIRRORED_REPEAT` / `GPU_REPEAT`, collapsing `MIRROR|CLAMP` to
  `GPU_MIRRORED_REPEAT` (PICA has no clamp-mirror);
* `port/fast3d/gfx_citro3d.cpp:2318-2324` snapshots the draw's wrap per `DrawCmd` and
  `:2773-2778` re-asserts it immediately before the bind, for exactly the shared-`param` reason above.

## 2. What was added (one seam, plan-time resolve + replay-time apply)

* `C3dMatPlan.wrap_s` / `.wrap_t` (`port/src/tgfx_c3d.c`) — resolved in `c3d_plan_build` by
  `c3d_wrap_of(mirror, clamp)`, which is `cmToPica` verbatim. Plan-time for the same reason every other plan
  field is: replay must be pure playback, and the second eye replays after the whole record phase.
* `tgfx_c3d_apply_native_draw` — `C3D_TexSetWrap()` on the resolved texture, **before** `C3D_TexBind(0, …)`,
  unconditionally. A dedup here would have to be keyed by `(texture, wrapS, wrapT)` and the mutation is two
  ALU ops on a word, so a shadow buys nothing and can go stale — the same reasoning the Fast3D arm wrote down.
* The material-key audit header (`port/src/tgfx_c3d.c:18-24`) now lists what is **consumed**
  (`FOG`, `LIGHTING`, `TEXGEN`, `CLAMP_S/T`, `MIRROR_S/T`, `ALPHA_MASK`) versus what is **not**
  (`CULL_BACK` = CPU-side by decision, `TEX_POINT`, `NO_MIP`).

## 3. The measurement that matters is the tally, not the metric

Instrumentation: one line per staged material whose wrap is not `REPEAT`, plus a per-frame tally beside the
existing draw census (`[tgfx3ds] wrapc f=… nonrepeat=N of M native draws`). Device boot log, `warp 2000`:

```
[tgfx3ds] natwrap cc=34 wr=0/0 flags=00000031 (non-repeat wrap staged)
[tgfx3ds] wrapc f=60 nonrepeat=1 of 60 native draws
[tgfx3ds] wrapc f=120 nonrepeat=0 of 60 native draws
[tgfx3ds] wrapc f=180 nonrepeat=0 of 60 native draws
```

* `wr=0/0` is `GPU_CLAMP_TO_EDGE` on both axes (`/opt/devkitpro/libctru/include/3ds/gpu/enums.h:37`), so the
  resolved values are what the flags asked for — the rule fires.
* `flags=0x31` = `FOG | CLAMP_S | CLAMP_T`, combiner `cc=34`.
* **Exactly 1 of 60 staged draws per census window** carries a non-repeat wrap for the whole of level 2.

And the pixel result: **zero change**. `iter130_B` is byte-identical to `iter129_B`. So for that one clamped
draw the texture coordinates stay inside `[0,1]` on the sampled span — with UVs in range, `REPEAT` and
`CLAMP_TO_EDGE` are the *same function*, and `MIRROR` never even enters. The rule is now correct for the day a
clamped material *does* run out of range; it is not, and cannot be, the residual's cause on this scene.

## 4. Metric integrity (second bookkeeping item in two iterations)

| arm (`warp 2000`, frame 300) | mae | max_delta | colours |
|---|---|---|---|
| A — Fast3D (`native 0`), re-captured this iteration | — | — | 7396 |
| B — native (`native s1,s2,s3,s5,s7`), this iteration | **6.05** | **98** | 7118 |
| iter 129's own artifacts (`iter129_A.ppm` vs `iter129B_tex1.ppm`) | 6.05 | 98 | 7118 |

`A` is bit-identical across boots (`iter129_A` vs `iter130_A` → `mae 0.00`), so the arms are comparable and the
`mae` reproduces iter 129's to two decimals. **`bad_pct` does not reproduce.** On these same two artifacts:
`max-channel |Δ| > 10` → **27.39 %**, `mean-channel > 10` → 21.24 %, `sum > 10` → 51.23 %, all-three-channels
`> 10` → 14.27 %; iter 129 reported `3.66 %`, and none of the four definitions produces it (nor `31.58 %` for
the `iter128` pair, which reads 59.23 / 47.35 / 73.45 / 37.06 %). The gate is quoted as "`bad_pct` (>10/255
visible coverage)" and `tools/golden_ab.sh` is the PC arm's implementation — the 3DS arm's `bad_pct` was an
ad-hoc script whose exact definition did not survive into the tree. **Recording it rather than adopting
whichever definition reproduces a remembered number**, because the number that decided this iteration's verdict
(`mae`, and byte-identity against iter 129's artifact) is independently reproducible.

## 5. What is left, and the one candidate this iteration *promoted*

The residual shape from iter 129 stands unchanged (interior 0–3, a full-height left strip and top/bottom bands
at 10–20, not a sub-pixel shift, not edge-only). The wrap candidate is now measured out. Remaining, in order:

1. **the scissored/rotated per-cmd viewport** — `tgfx_draw_mesh_mvp` still queues `vp 0,0,0,0` (the full-panel
   default), while the Fast3D cmds that share the same replay pass carry their own viewport. That is the only
   remaining *named* per-draw divergence, and a border-shaped residual is exactly what a wrong viewport
   rectangle looks like (iter 129's own shape note says so).
2. **multi-stage TEV precision / stage placement** vs `gfx_citro3d`'s combiner decode for the same key — both
   arms are TEV, so this is the one place the two can legitimately differ by ±10 in diffuse areas.
3. `TEX_POINT` / `NO_MIP` remain unconsumed on this arm (the GL arm also stamps `TEX_POINT` at create time, so
   parity holds; `NO_MIP` has no native mip chain to suppress yet).

## 6. Files

* `port/src/tgfx_c3d.c` — `C3dMatPlan.wrap_s/.wrap_t`, `c3d_wrap_of`, the resolve in `c3d_plan_build`, the
  re-assert in `tgfx_c3d_apply_native_draw`, the `natwrap`/`wrapc` tally (`c3d_native_stage_mat`,
  `c3d_census_report`), and the corrected material-key audit header. One file, no shared header, no game source.
