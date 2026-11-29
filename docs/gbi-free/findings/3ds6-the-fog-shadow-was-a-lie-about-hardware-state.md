---
title: "3DS-6 — a state shadow that lies about the hardware, and the fog theory it kills"
type: finding
status: accepted
created: 2026-11-29
updated: 2026-11-29
source: session
iteration: 127
project: turok
tags: [gbi-free, 3ds, citro3d, state-shadow, fog, native-draw, 3ds-6]
---

# 3DS-6 — a state shadow that lies about the hardware, and the fog theory it kills

The previous finding (`3ds6-depth-remap-and-the-clip-census.md`) narrowed the invisible native world to
**state** and named three suspects, the first being "the depth map / state that `c3d_mat_apply` never
programs, so a native draw inherits whatever the last Fast3D draw left". This iteration went after the
strongest instance of that class — **not** the depth map, but the PICA **fixed-function fog unit**, which
the 3DS-3c finding had already caught fogging a native probe to the level's own fog colour. It found a
real defect in the port's state shadow, fixed it, and then **measured that the fix changes zero pixels** —
which removes fog from the 3DS-6 suspect list with evidence instead of argument.

## The defect: `sCurFogOn` describes the pass, not the silicon

`gfx_citro3d` shadows whether the fixed-function fog unit (the `C3D_FogGasMode` / FogLut path) is armed.
That unit is **global GPU state**: it survives the end of a `replayRange` and the end of a frame, and the
fragment unit applies it to whatever is drawn next — *including a native draw*, which does its fog in a TEV
stage and therefore disowns the unit
([gfx_citro3d.cpp](../../../port/fast3d/gfx_citro3d.cpp), the native-cmd branch).

`replayRange` opened with

```c
sCurFogOn = false;   // FOG: force the first fogged draw of this pass to (re)bind
```

which is a **claim about hardware that is not true**: nothing disarmed the unit, so when a range *opens*
with the native world — which is exactly what a Turok frame does, the world comes before the sky/HUD — the
FogLut was still armed by the previous frame's last fogged Fast3D draw, `sCurFogOn` said "off", the disown
never fired, and the world was fogged to the fog colour by a unit it never asked for. (Same fingerprint
3DS-3c measured on the probe: *"the REPLACE(prim 64,128,255) quad rendered as the level's own (80,80,64)
fog colour"*. The native arm's flat field is `(82,82,65)` — the fog colour of this level.)

**Fix:** the range start (and `replayBottom`'s start) now **disarms for real** instead of declaring the
hardware off — one cheap register write per range, 2-3 per frame, and a Fast3D fogged draw re-arms it
lazily on its own first use. A shadow that cannot drift is worth more than a saved register write.

**Instrument:** the native replay trace line now carries `fogwas=<0|1>`, the shadow *at entry*, so the
question "was the FogLut doing something to this draw" is answerable from a boot log rather than inferred
from pixels.

## The measurement — the diagnosis is confirmed, and then falsified

Device run (Mandarine, `warp 2000`, frame-locked `capture_frame 300`, `native s1,s2,s3,s5,s7`,
`debug 1`), boot log:

```
[c3d] replay native idx=1 cmd=2 verts=24  flags=00000004 fogwas=1
[c3d] replay native idx=2 cmd=3 verts=6   flags=00000004 fogwas=0
[c3d] replay native idx=3 cmd=4 verts=48  flags=00000004 fogwas=0
...
[c3d] replay native idx=8 cmd=9 verts=54  flags=00000004 fogwas=0
```

* **`fogwas=1` on the frame's first native draw** — the fog unit *was* armed when the world started, so the
  hypothesis is not speculative: the first native world draw of every frame was being fogged by hardware
  state left over from another pass.
* **`fogwas=0` from the second native draw on** — the disown does its job, and no Fast3D draw re-arms the
  unit in between. So on this arm the world now renders with the fixed-function fog OFF from draw 2 onward.

And the frame is **pixel-identical** to the pre-fix build:

| arm | file | unique colours | top colour | mae vs Fast3D | bad_pct (>10/255) |
|---|---|---|---|---|---|
| Fast3D reference | `/tmp/iter125_A1.ppm` | 7396 | (82,82,65) 7.1 % | — | — |
| native, pre-fix | `/tmp/iter126_B2.ppm` | 483 | (82,82,65) 72.5 % | 13.7997 | 51.86 % |
| native, fog shadow fixed | `/tmp/iter127_B.ppm` | 483 | (82,82,65) 72.5 % | 13.7997 | 51.86 % |

`iter127_B.ppm` vs `iter126_B2.ppm`: **max delta 0, zero pixels changed.**

So the fog theory is **dead as an explanation of the missing world**: at most one small draw was ever
fogged, and unfogging it (and every later draw, which never had it) moves nothing. That is worth having
written down — the previous finding had this theory in a queue of three and no measurement for it — and it
is the third suspect locally removed by measurement (transform: census; cull and depth-test: the TEMP arms
in `c3d_mat_plan_build`; fog: this run).

## Where the difference actually is, measured

`iter127_B` vs `iter125_A1`, thresholded at >10/255: the *large* differences are confined to one band of
**82 of the 240 columns** (34 % of the frame, which is 37.5 % of it by area) — and inside that band the
native arm paints the flat fog colour. Everything else in the two frames is (nearly) identical, which is
the expected shape: the sky/backdrop/fog fill and the HUD are Fast3D on this arm and are identical by
construction, and the band is the part of the frame the *world* occupies.

That is the sharpest statement available now: **the native arm's world band is painted the backdrop colour
while ~60 staged draws (≈2 300 triangles) are submitted with the CPU census reporting them in-panel.** The
disappearance is therefore downstream of the transform and upstream of nothing else — geometry in, nothing
out — and it is not the fog unit, not the cull, not the depth *test*.

## What is still open (and the instrument that decides it)

1. **The mesh/`mp` pair, not a quad.** The existing `nativedrawprobe 3` (the "matprobe") renders the
   planned material over the whole panel pixel-exactly — `rgb(64,128,255)`, 99.5 % of the frame — but it
   draws a **quad with an identity `mp`**, so it proves the plan/TEV/state and the queue, and nothing
   about a real section mesh with a real `MP_matrix`. The next unit is the probe that uses the *world's own
   mesh + mp* (the payload is already in `sNatDraws`), i.e. "draw native cmd #1 again with a flat
   REPLACE" — that separates "the material plan" from "the vertices the GPU received".
2. **Draw-count parity.** A staged section suppresses its Fast3D emit, so a section that never gets a mesh
   disappears entirely. Count staged native draws/frame against the Fast3D arm's draw count for the same
   frame; the boot log's `seam live: mesh #N` line is capped, so the count has to come from the census
   (`draws=`) plus the Fast3D tris counter, not from the log.
3. **Two TEMPs still in `c3d_mat_plan_build`** (`depth_test = 0`, `cull = GPU_CULL_NONE`, both marked
   `TEMP 3DS-6`) — they were measured to change nothing and must be restored to the plan's faithful values
   (`s_dp_test` / `TGFX_MF_CULL_BACK`) before parity numbers mean anything.

## Build / verification

* PC: unchanged by construction (`port/fast3d/gfx_citro3d.cpp` is the Citro3D backend, not in the PC build).
* 3DS: green (`make -f Makefile.3ds` → `build_3ds/turok.3dsx`).
* Emulator: `tools/ralph_emu_check.sh --no-build --capture-out /tmp/iter127_B.ppm` → `BOOT_OK`, frame
  captured at `capture_frame 300`, boot trace quoted above.
* Artifacts: `/tmp/iter127_B.ppm` (this fix), `/tmp/iter126_B2.ppm` (pre-fix, pixel-identical),
  `/tmp/iter125_A1.ppm` (Fast3D reference), `/tmp/iter126_probe3.ppm` (matprobe: 99.5 % `rgb(64,128,255)`).
