---
title: "3DS-6 — the native arm never got the PICA depth remap, and the census that proves the transform is now sane"
type: finding
status: accepted
created: 2026-11-29
updated: 2026-11-29
source: session
iteration: 126
project: turok
tags: [gbi-free, 3ds, citro3d, depth-clip, native-draw, census, 3ds-6]
---

# 3DS-6 — the native arm never got the PICA depth remap, and the census that proves the transform is now sane

Iter 123 established that the native world arm draws **nothing the eye can see** (`warp 2000`, frame 300:
mae 13.71 / bad_pct 51.09 % vs Fast3D, 7396 colours collapsing to 485). This iteration found and fixed a
real bug in that path (**the PICA depth remap was never applied to native vertices**), built the
clip-space census that finding asked for, and measured it. The world is **still** invisible — but the
census now rules the transform out, which is a much smaller remaining surface than "parity".

## The bug: `mp` in a shader is not the interpreter's CPU vertex path

`gfx_pc` remaps every Fast3D vertex's clip z to PICA's volume on the CPU for `PLATFORM_3DS` —
`z = (z_orig - w) / 2` → `z/w ∈ [-1, 0]` — because the PICA clips at `[-w, 0]`
([gfx_pc.cpp:2132-2144](port/fast3d/gfx_pc.cpp#L2132)). `gfx_citro3d`'s `buildTransform` therefore leaves
row 2 a **pass-through** ([gfx_citro3d.cpp:2501](port/fast3d/gfx_citro3d.cpp#L2501)).

The native arm gets the opposite input. `gfx_citro3d` replays a queued native cmd with the RAW mesh
vertices plus `mp`, and the vertex shader does `dp4 mvp[i], inpos`
([tgfx_native.v.pica:97-100](port/fast3d/shaders/tgfx_native.v.pica#L97)), so its `c.z` is GL-range
`z_orig ∈ [-w, +w]`. Fed through a pass-through `tf`, `z/w` lands in `[-1, +1]` and the hardware
depth-clips everything past the mid-plane — at Turok's `nearclip 4` / far 1024 the mid-plane is ≈8 world
units out, i.e. the whole level.

3DS-5a removed the `0.5*(row2-row3)` term from the composition as a "double remap", which is true for the
vertices *Fast3D's* shader receives and false for the ones the native shader receives. The probes never
caught it because a probe quad sits at `z = 0`, exactly on the far clip edge.

**Fix** ([tgfx_c3d.c](port/src/tgfx_c3d.c), `c3d_native_mvp`): fold the remap into **row 2 of the input
matrix**, before `tf`, not onto the output —

```
for (j = 0; j < 4; j++) g[2][j] = 0.5f * (g[2][j] - g[3][j]);
```

Input-side matters: `tf.r[1].z` carries the stereo shear coefficient
([gfx_citro3d.cpp:2499](port/fast3d/gfx_citro3d.cpp#L2499)), which multiplies `c.z`, and Fast3D's own
shader multiplies it by the **already-remapped** z. Remapping after the compose would shear by the
un-remapped depth and desync the eyes' parallax. Two knock-on adjustments, both needed for the same reason:

* the fog uniforms are conversions of the same fact — the shader's `z/w` changed range, so
  `clamp(zw*fm + fo, 0, 255)/255` with `zw ∈ [-1,0]` needs `(2*fm, fm + fo)`
  ([tgfx_c3d.c](port/src/tgfx_c3d.c), `c3d_native_upload`), and the per-draw factor reduction converts back
  to the reference range before calling `c3d_fog_factor` (`c3d_nat_fog_alpha`).
* `tgfx_c3d_stereo_selftest` now asserts `out.z == 0.5*(c.z - c.w)` and that the shear reads that lane —
  it PASSES on device, so the selftest stayed a falsifiable instrument rather than being relaxed.

## The census (the instrument the previous finding asked for)

`c3d_census_draw` ([tgfx_c3d.c:1957](port/src/tgfx_c3d.c#L1957)) composes the same `mvp` the shader
executes (`c3d_native_mvp` with the mono `tf`), and per staged draw counts vertices with `w<=0`,
`|x/w|>1`, `|y/w|>1`, and `z/w` outside `[-1,0]` — reporting the **raw** (pre-fix) z as well, so the two
regimes are separable in one run. It prints once every 60 stager calls and only under `debug 1`, so a play
build computes nothing.

Measured in Mandarine, `warp 2000`, `native s1,s2,s3,s5,s7`, steady state (f=420 of the trace):

```
[tgfx3ds] census f=420 draws=60 fullyOut=23 inPanel=37 verts=6912 w<=0=1.3%
          |x/w|>1=52.5% |y/w|>1=20.7% zNear=0.0% zFar=18.0% (raw zFar=98.7%)
```

* **`raw zFar 98.7 % → zFar 18.0 %`** — before the fix, 98.7 % of native vertices were outside PICA's
  depth volume (all of them far-side); after it, 87 % of that population is in range. The diagnosis is
  confirmed by measurement, not by argument.
* **`w<=0` 1.3 %, `inPanel` 37/60 draws** — the transform is sane: most staged draws have at least one
  vertex inside the panel, and almost nothing is behind the eye. A transform bug is no longer tenable.
* The residual 18 % `zFar` is far-plane clipping shader-side (`z/w > 0` ⇒ beyond far), which the Fast3D
  arm clips identically; it is not the missing world.

## What is still open

The frame is **unchanged**: `/tmp/iter126_B2.ppm` vs the Fast3D arm `/tmp/iter125_A1.ppm` is
`mae 13.7997 / bad_pct 51.86 %`, 483 unique colours vs 7396, one colour covering 72.5 %. So the draws are
submitted, in-panel, and still leave no fragments. Remaining surface, now *narrowed to state* rather than
transform:

1. **Depth map.** `C3D_DepthMap(true, 1.0f, zoff)` is programmed **only** by the Fast3D `applyCmdState`
   ([gfx_citro3d.cpp:2614](port/fast3d/gfx_citro3d.cpp#L2614)) and by the mid-frame clear-depth quad
   ([gfx_citro3d.cpp:2989](port/fast3d/gfx_citro3d.cpp#L2989), which leaves it at `(0.0, 1.0)` = constant
   far). `c3d_mat_apply` sets depth test/write but **never** the map, so a native draw inherits whatever
   the last Fast3D draw left.
2. **Alpha.** `c3d_mat_apply` forces `C3D_AlphaTest(true, GPU_GREATER, 0)` whenever the plan carries
   `at_en` or `zero_cov` ([tgfx_c3d.c](port/src/tgfx_c3d.c), the `at_ref` line). If a world material's plan
   resolves its alpha pipe to 0, every fragment is discarded — the same plan family 3DS-3c found when the
   `d` slot was zeroed (REPLACE(0) = BLACK). A REPLACE-probe material cannot see this; the world can.
3. **Blend.** `zero_cov` puts the discard on every blended plan by design; a plan whose `blend_src` is
   `SRC_ALPHA` with a 0 alpha pipe is an invisible draw even without the test.

Each is one line of state print plus a forced-state arm, so the next unit is **one boot**: log the
resolved plan (combine id, `nstages`, blend src/dst, `depth_test`/`depth_write`, `at_ref`, fog mode, and
whether the material's texture handle resolved) for the first three native draws, and add a
`nativedrawprobe`-style forced-flat arm so "the plan's state" and "everything else" separate in a single
run. That is what turns this from a third of the frame's pixels missing into a specific register.

## Build / verification

* PC: green (`TUROK_OUT=/tmp/turok_iter126_pc tools/build_port.sh release`). `port/src/tgfx_c3d.c` is not
  in the PC build; no shared header changed.
* 3DS: green (`make -f Makefile.3ds` → `build_3ds/turok.3dsx`).
* Emulator (`tools/ralph_emu_check.sh --no-build --capture-out`): two frame-locked arms, both `BOOT_OK` —
  one for the remap fix (`/tmp/iter126_B.ppm`), one for the census build (`/tmp/iter126_B2.ppm`); the two
  are **pixel-identical** (`mae 0.0`), i.e. the census is diagnostic only.
* Artifacts: `/tmp/iter125_A1.ppm` (Fast3D reference), `/tmp/iter126_B.ppm`, `/tmp/iter126_B2.ppm`;
  census + selftest lines in the device `boot.log` (all quoted above).
