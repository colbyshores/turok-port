# Gray world: 3DS builds rasterize clear-color + HUD, no world pixels

Date: 2026-12-05 (overnight). Branch: exp/fog-lut (diagnostics; RESOLVED below
with one render-state fix). Console was DOWN (ARP-dead) for the emulator-only
investigation that starts below; the gray world was later reproduced and fixed
on the real device (see RESOLVED). PC (osmesa) renders fine at matched cadence.

## Symptom

3DS harness build (and plain build) at warp 2000 AND warp 6000, ticks 120/300/
3000: frame is flat fog/clear color (82,82,66) + a HUD sliver at the left edge.
183 distinct colors, center pixel = clear. PC at identical tick (FPS=30/TICK=30,
frame 120) shows the foggy canyon correctly (weapon, HUD, rock walls, haze).

## What is ruled OUT (measured)

- Fog system: `fog 0` (master off) gives the identical gray frame. Not TEV fog,
  not FogLut fog. Fog transfer itself sane (`factor(zw=0)=0.000 (0.5)=0.392`).
- Staging: fog plan covers 2016 draws (1680 per-vertex + 336 per-draw), PASS.
- Submission: replay submits ~78 draws / ~7542 verts per frame (new `[c3d]
  replay f= submit= skiptex= verts= of cmds=` counters in
  port/fast3d/gfx_citro3d.cpp), skiptex=0 — nothing skipped for bad textures.
- Textures: uploads succeed (`[nattx]`, `[tgfx3ds] tex: 1 uploaded`), texOOM=0.
- Camera/game state: `[campos]` (new, harness-gated, in CEngineApp__UpdateGAME)
  shows player (0,0,-13548) camera (0,55,-13548) mode 7 rotY=3.141 — BYTE
  IDENTICAL to the PC twin run at the same tick. Not a spawn/sim divergence.
- Renderstub: off by default and unset (g_cfg_renderstub=0); not the cause.
- Culling: natcull=0 default (off); not the cause.
- Harness-vs-plain: plain build (no harness flags) stages draws with the same
  left-shifted NDC extents (see below). Not a harness regression.

## The actual lead: everything projects left-down off-screen

Census vmd NDC extents (plain build, 28k samples, 4 unique draws repeating):
x in [-1.92,-0.57] (left half + off-screen left), y in [-0.98,-0.21]
(bottom + below). Nothing at x > -0.5 or y > 0. Screen sliver matches the
visible fringe (x in [-1,-0.6]). Native draw mp[0] translation
(-834,-125,69)/w=76.6 = object-minus-eye — i.e. the composed matrix DOES
contain the view translation, and the world sits beside/behind the frustum
edge, not in front of it.

Prime suspects (unproven, in order): eye/panel transform composition
(buildTransform / c3d_native_mvp CPU fold), depth setup, VBO upload
emptiness, viewport/scissor. The fog unit is exonerated; the TEV fog work
(June, user-confirmed on HW) is untouched.

## Consequences for existing verdicts

- The warp-2000 frame-300 device-vs-emulator accuracy verdict (mae 0.70, bad
  3.63%) is VACUOUS if both sides rendered the same gray fade: matching blank
  screens, not matching scenes. Re-run against a verified-nonblank frame once
  the world renders (or on HW if HW differs — see below).
- The ~3560-present emulator wedge (guest stops presenting, main thread stuck
  between gfx/done, present=0) is a separate Mandarine-side stall at ~2 min
  game time; HW never reaches that frame count per cycle. Noted, not chased.

## 2026-12-05 mode-9 probe verdict (device, warp 2000 frame 120)

`nativedrawprobe 9` (flat-red TEV on the first 64 world draws, real plan/
transform/depth) renders a red field with a flat fog-gray canyon-shaped window
(exactly 2 colors frame-wide). Why this matters: the probe only swaps the TEV
chain — transform, cull, depth, viewport are untouched — so red pixels prove
world draws RASTERIZE at the right place. The 64-copy cap explains the window:
draws 65+ render with their normal TEV. Both regions implicate the SHADING
path, not rasterization: red = probe constant, gray window = draws 65+
rendering (something fully fog-colored?). Leading candidate is now a railed
fog factor (factor=255 on every vertex: shade-alpha leak if `fog_en` never
lands, or garbage fm/fo from the G_MOVEMEM decode), NOT the transform (the
[mvpchk] compose verified bit-exact against tf*g on hardware data, including
a live stereo shear term). Decisive follow-up queued: mode 10 (TEV =
REPLACE(TEXTURE0), ignores the fog factor) — a textured canyon there convicts
the fog factor; continued gray acquits it. (Mandarine wedges on any probe mode,
so this A/B is device-only.)

## 2026-12-05 mode-10 verdict (device): TRANSFORM/Raster/TEXTURE/DEPTH ALL GOOD

Mode 10 renders the full textured canyon (16,679 colors; rock walls, floor,
distant haze, HUD, weapon) with correct placement and depth order. Why this
settles the transform debate: mode 10 keeps the composed mvp, viewport,
cull, and depth state and swaps only the TEV chain to raw texel — so every
stage upstream of the combiner is exonerated in one frame, including the
shadow-stack MP composition, the tf fold, the panel rotation, and the VBO
path. The defect is strictly inside the TEV chain: lighting/shade and/or fog.
Since mode-10 output equals texel with NO fog applied, the remaining
suspects are (a) a railed fog factor (factor=255 everywhere forces the fog
stage to output fog color over any shade — consistent with the flat-gray
normal frame), or (b) a broken shade (black) combined with a working fog
stage (fog color over black is still fog color at factor=1, but near geometry
at factor~0 would show black, not gray — and no black is observed, so (a) is
strongly favored). Discriminator queued: `nativeshade 1` (force shade to 1.0,
keep the real fog stage) — a correctly fog-graded textured world convicts
the shade/lighting; continued full gray convicts the fog factor outright.
Note: the capture reads portrait (240x400) while the game is landscape —
content verified correct, orientation is a capture-path detail, not a
render bug (June HW confirmation showed correct orientation on glass).

## 2026-12-05 nodedup verdict (DEVICE ONLY): stale pipe state is the bug

Forcing full pipe-state re-emit every draw (`g_cfg_nodedup`, `s_st.valid = 0`
at the top of `c3d_mat_apply`) restores the full world on real hardware:
textured canyon, correct placement and depth, correctly graded fog, HUD,
weapon (frame 120, warp 2000). Why this decides it:
the forced path changes NO uniforms, NO matrices, NO textures, NO TEV stages
(those use the separate `s_applied_*` shadow, untouched by this knob) — only
depth test/func/mask, depth map, cull, alpha test, and blend are re-emitted.
So the planned TEV chain was correct all along; the GPU was running with
stale pipe state that the dedup shadow believed to be current. Open
follow-up: which pipe state's shadow diverges — prime suspects are the depth
map (wrong space after a Fast3D/native switch) or a stale alpha-test from
the HUD path. The knob is diagnostic, default off, and must NOT ship: find
the divergent write, fix the shadow, delete the knob.
**(RESOLVED 2026-12-05: the depth map; the mid-frame depth clear. See the
RESOLVED section.)**

CORRECTION (same day, pre-registration of error): the commit that added this
section claimed "AND Mandarine". That half is RETRACTED. Every emulator run
behind it passed `--no-build`, so the guest was a stale 3dsx from 06:03 with
zero `nodedup` strings in it — the knob was inert and the canyon-vs-gray
difference across those runs came from the identical knobless binary, i.e.
emulator run-to-run nondeterminism (or frame-timing drift), NOT the knob.
The per-block bitmask "bisect" on the emulator is likewise VOID for the same
reason. Follow-up with fresh knobbed builds confirmed it: frame-120 captures
fall into THREE clusters (canyon vista / textured wall close-up / uniform
gray) independent of the knob, and a frame-600 knob-off capture is
pixel-identical to a frame-120 wall capture — so the scene is static
post-load and the variance is in which game state frame 120 lands in (enemy
RNG shoving the camera is the prime suspect), not in rendering. The emulator
renders textured world correctly; there is NO emulator-side gray-world bug to
chase, and the emulator is unfit for knob A/B at this warp until captures
are camera-locked. Lessons (both now enforced in `tools/ralph_emu_check.sh`):
(1) never `--no-build` when a knob is under test — a `.knobs` manifest
records the baked TUROK_HW_* values and a stale guest is a hard error;
(2) knobbed runs persist `nodedup` into the SD turok.cfg via settings
write-back, so always pass the knob explicitly — an absent env is NOT a
clean control. A device-side control (same binary, knob off, expect gray) is
still owed to lock the A/B — device timing is deterministic, so the bisect
moves there.

## 2026-12-05 RESOLVED (device): the mid-frame depth clear desynced the native shadow

The owed device control reproduced the gray world (knob off: 95.8 % of pixels
the clear colour, entropy 0.69), locking the A/B. A single-bit bisect on
hardware (same binary, warp 2000, frame-120 capture) then located the divergent
shadow field: forcing ONLY the depth map to re-emit (`g_cfg_nodedup & 8`)
produced a frame **pixel-identical** to full nodedup (md5 `0044fbd0c4…`, 7466
colours); the blend / depth-test / cull / alpha-test bits were not needed.

Cause, in `gfx_citro3d.cpp`'s mid-frame viewmodel depth reset: that path writes
`C3D_DepthMap(true, 0.0f, 1.0f)` and `C3D_DepthTest(…)` **directly**, then
invalidated only the Fast3D shadow (`cmdStateInvalidate`). The NATIVE material
shadow (`s_st`, `tgfx_c3d.c`) was left believing its `(1.0, zoff)` map and
compare were still on the GPU, so the next native world draw dedup-skipped
`C3D_DepthMap` (code comment at `gfx_citro3d.cpp:3088`) and compared in the
clear quad's `(0.0, 1.0)` space. Every world fragment failed and the frame fell
back to fog/clear colour. On device the native draws occupy the world span and
the clear sits at the frame tail (`natfogref … of 0 fast3d cmds`), so nothing
between them re-invalidates the native shadow: the stale map survives the frame
boundary into the **next** frame's first native draw (`tgfx_c3d_native_frame_reset`
does not reset `s_st`).

Fix: the depth-clear branch now calls `cmdStateInvalidate()` (Fast3D shadow) and
the new `tgfx_mat_invalidate_depth()` (native DEPTH block only: forces the next
native draw to re-emit the depth compare/write-mask and map). It deliberately
does **not** reset the TEV-stage shadow — re-issuing an identical `C3D_SetTexEnv`
burst is the PICA opaque-alpha quirk the stage dedup exists to avoid, and the
clear touches no TEV state. Measured on device with the diagnostic knob REMOVED
entirely: frame 120 is pixel-identical to the knob-on reference (`0044fbd0c4…`),
i.e. no per-draw re-emit, only one depth-block re-apply per eye per frame after
the clear. A 3-boot soak at frame 120 reproduced the textured world every cycle
(cycles 1–2 byte-identical to the reference; cycle 3 differed only by median
|Δ|=1 in a bounded region, 18 px >32, same palette/entropy — dither, not a
shading/alpha-blend collapse). No PICA opaque-alpha regression from the re-apply. All `g_cfg_nodedup` plumbing (`TUROK_HW_NODEDUP`, the `nodedup` cfg
key, the emu staleness guard) is deleted; the built binary contains zero
`nodedup` strings.

This is a device-only proof: Mandarine never reproduced the gray world, so the
emulator A/B retraction above stands.

Evidence (device PPM captures, md5 is of the PPM **payload** after the 15-byte
`P6\n240 400\n255\n` header; files were ephemeral under `/tmp`):

- control, knob off: `a19980002d30b39e56224fe5b2b2034f` — `golden/grayworld_control.png`
- knob-on / bit-8 / post-fix (all byte-identical): `0044fbd0c4712fb314e107128260af17`
  — `golden/grayworld_fixed.png`

### Direct writers and the shadow contract (all fixed in `4501be4`)

The same audit found three more paths that program PICA state directly and would
desync a dedup shadow. They are latent — not implicated in the gray world and not
exercised by the world-120 capture — but `4501be4` fixed all three under the same
rule: **after any direct PICA write, drop the shadow slice it touched so the next
draw re-emits it.** Pick the narrowest drop; re-issuing unchanged
`C3D_SetTexEnv` is the PICA opaque-alpha hazard the TEV dedup avoids.

| writer | direct writes | invalidation (as shipped) | device status |
|---|---|---|---|
| `nativeProbeState()` / `nativeProbeTexState()` (`gfx_citro3d.cpp:~3165/~3191`) | blend/alpha/depth/cull + all six TEV stages | `tgfx_mat_invalidate()` in the probe dispatch (`:3360`) | diagnostic only (`nativedrawprobe`, off) |
| `fbBlit()` (`gfx_citro3d.cpp:~3448`) | six TEV stages + depth/blend/alpha-test/fog | `cmdStateInvalidate()` + `tgfx_mat_invalidate()` after the draw (`:3487`) | **not separately captured** — the `renderEyeIndirect` effect/blur (`useIndirect`) frame is still owed a device capture |
| `setupPipeline()` (`gfx_citro3d.cpp:~3499`) | cull only (`C3D_CullFace(GPU_CULL_NONE)`) | `tgfx_mat_invalidate_cull()` (`:3505`) | benign at default cull; matters only under `natcull 1/2` |

The only one still unproven on hardware is `fbBlit()` reached from an effect/blur
frame: the code drops both shadows, but no capture has put a native draw
immediately after such a frame. That is the next device capture.

## Emulator-vs-hardware question: resolved

The Dec-4 emulator ownermap (real structure, warp 8000) versus the gray runs was
not a renderer regression. The device renders the textured world at frame 120
pixel-identically to the reference, and the 3-boot soak holds, so the renderer is
not broken. The emulator variance was the camera/scene state at the capture warp
(the three clusters independent of the knob, above), which is why the emulator is
unfit for this A/B. Hardware is the ground truth, and it is green.

## Diagnostics kept in tree (cheap, gated, useful on HW too)

- `[c3d] replay f= submit= skiptex= verts= of cmds=` every 120 frames
  (port/fast3d/gfx_citro3d.cpp).
- `[campos] f= ppos= cam= mode= rotY=` every 120 ticks
  (src/PR/tengine/tengine.c, PLATFORM_3DS harness gate only).
- PC twin of campos was used for the comparison and REVERTED (no PC residue).
- tools/ralph_emu_check.sh: fixed the frame_capture.ppm vs .ppm.log filename
  mismatch that made every --capture-out run report CAPTURE_FAIL.
- nativedrawprobe (any mode) WEDGES Mandarine deterministically (guest stops
  after the probe draw, no further presents). Default off; do not use on emu.
