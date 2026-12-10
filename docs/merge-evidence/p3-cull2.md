# Merge evidence: perf/p3-cull2 (section cull follow-ups)

Two follow-ups to the per-section frustum cull (`docs/merge-evidence/p3-sectioncull.md`), one commit each,
base master 1285ee4, rebased onto master 25f1de1 (fix/tex-lifetime, 3DS-only) and re-verified there (see the
end).

## 7646f5d: culled records skip the light snapshot and their replay setters

A culled record keeps its mesh, material, MP and fog/depth/aspect fields (`turok_native_fill_state`) and still
calls `turok_native_publish_lights` (the coefficient cache advances exactly as before), but no longer copies
the published lights into the record, and `tgfx_native_replay` returns before the setters for it.

Why this is exact. Every record that draws applies all eight setters before it draws, so the backend state a
drawn record is drawn with does not depend on what earlier records set. The setters are assignments, with two
side effects that were checked: the GL `tgfx_set_geom_fog` / `tgfx_set_draw_fog` drop the material-bind shadow
on a change (so a skipped culled record can only remove a re-application of key-determined state; every
state-dependent uniform is uploaded per draw), and the C3D `tgfx_set_fog` sets a sticky valid flag (set by the
first drawn record either way). The readers of the backend state outside a draw are:

| reader | reads | when | handled |
|---|---|---|---|
| `tgfx_hud_ndc` (both backends) | aspect | stage time, i.e. after the last batch | last record of a batch applies its state |
| `c3d_stage_frame_clear_bands` (3DS letterbox) | depth compare/src/zmode, fog bits | frame open | same |
| `tgfx_get_published_state` (state trace) | all | per drawn record, after its setters | n/a |
| C3D draw record (`e->lit`) / GL `upload_material_uniforms` | lights, lookat | inside a draw, after its setters | n/a |

So the one exception is the record that ends a replay batch: a culled last record applies its captured
fog/depth/aspect setters (not lights; nothing outside a draw reads the backend's lights: the bands' material
has neither LIGHTING nor TEXGEN, and the GL immediate 2-D path has no caller). The stage hash still hashes every
field a culled record carries (everything but the light block).

The gate's alternative (make `tgfx_hud_ndc` read the frame's aspect, or stop DEPTH_CLEAR zeroing it) was not
taken: it changes behaviour in the latent DEPTH_CLEAR-last case rather than preserving it, and it would not
cover the letterbox bands, which read the previous frame's depth state at frame open.

Host proof (GFX=egl release):
- `tools/golden_capture.sh` 16/16 byte-identical to master.
- Census captures, every 16th present 35..1058, fake input 7, drawdist 1, 400x240, warps 0/8491/3996/4002/8997:
  320/320 byte-identical; per-frame `TUROK_DRAWSTATS` identical (scratch capture-every hook, not committed).
- `TUROK_STATETRACE`, 300 frames, fake input 7, all five warps (12631 / 39878 / 30860 / 51441 / 49645 base
  lines): every non-culled record's line is present, in the same order, and identical to master, except the
  lookat axes (`lax`/`lay`) of 582 records that draw with lookat disabled (`la=0`): the trace prints the
  backend's stored axes unconditionally, and they now hold the last drawn record's axes instead of a culled
  record's. Neither backend reads them with lookat off (GL: `s_tg_valid` gate; C3D: `lk_valid` gate, `tgv` is
  zeroed). The lines missing per frame equal drawstats' culled count per frame.
- `tools/dettick_ab.sh` IDENTICAL: DIV 1 and 2 at warps 0/2000/6000; fake input 7, DIV 1 and 2 at 4002/8491.
- `TUROK_RETAIN_CHECK=1` / `TUROK_SECT_CHECK=1`, 600 frames, fake input 7, five warps: mismatch=0, every
  counter equal to master.
- ubsan, 3000 frames, fake input 7, warps 4002 and 8997: clean exit, 0 runtime errors.

3DS proof (Mandarine, private instances, CMDLIST-GATE: `CMDDUMP=1`, `gpuprobe 1`, `capture_frame 600`, fps / tick /
realstep 0, audio off; warps 8997/4002/8491, no input and fake input 7; slider 0, 0.5 and 1.0): 18/18 command
lists byte-identical to master, `data` IDENTICAL, captures byte-identical. A second master run of one scene is
byte-identical (control). Note: Mandarine's `factor_3d=50` config, used as "mono" by earlier gates, is
stereo-active (slider 0.5); true mono needs `factor_3d=0`.

## 6d14135: the section cull tests the x planes per stereo eye (3DS)

With stereo on, the stage-time test leaves x out. A mesh record the stage test kept is now tested at replay:
eye s (-1 left, +1 right) puts panel x at `out.y = -x + s*(A*z' + B*w)` (`buildTransform` row 1, before the
warp zoom; `z' = (z - w)/2` is the depth remap `c3d_native_mvp` folds in; `A`, `B` are the right eye's row-1
terms from `gfx_citro3d_eye_shear`). The record is culled when every corner is outside an x plane for the left
eye and every corner is outside an x plane for the right eye (each a half-space, so the whole box is invisible
in both eyes). Margin: 2^-13 of `|x terms| + |w terms| + |A|*(|z terms| + |w terms|) + 2*|B|*|w terms|`, which
covers PICA's f24 MVP and the right eye's added `dz*z' + dw*w` delta. A warp zoom of 1 or more scales x only,
so a box outside at zoom 1 stays outside.

Why at replay, not at stage: `CEngineApp__BuildDispList` runs `CEngineApp__UpdatePause` after the world is
staged, and the options DISPLAY submenu calls `turok3dsRefreshStereo` from there, so the shear can change after
the sections were tested. The gfx task is sent after the whole build, and nothing runs between
`tgfx_native_replay_all` and `gfx_citro3d_end_frame`, so the replay sees the shear the eyes are drawn with. The
slider level and stereo flag are sampled at frame start (`gfx_3ds_handle_events`) and do not change mid-frame.

Proof:
- Host: 3DS-only code; the host binary's `.text`, `.rodata` and `.data` are byte-identical to 7646f5d, so the
  host results above carry over.
- Mandarine, slider 0 (true mono): 6/6 command lists byte-identical to 7646f5d and to master.
- Mandarine, slider 0.5 and 1.0: left-eye captures 12/12 byte-identical to 7646f5d. Right eye: a scratch probe
  (not committed) writes the right framebuffer next to the left capture; both eyes 12/12 byte-identical
  between 7646f5d+probe and 6d14135+probe (left and right differ by 48k-88k pixels, so the eyes are distinct).
- Command lists (scratch `subseq.py`): in all 12 stereo scenes the new list is the old list with whole draws
  removed, draws matched in order by vertex values, texture images and MVP uniform; at every kept draw the
  register state (address, vertex-offset and the VTX_FUNC restart strobe excluded) and the float-uniform file
  are identical. A kept draw's own words can differ: the state dedup writes, ahead of the kept draw, values a
  removed draw used to write, and streaming-buffer offsets move. Control: a list from another scene fails.

| scene (Mandarine, frame 600) | slider 0 | slider 0.5, master | slider 0.5, new | slider 1.0, new |
|---|---|---|---|---|
| 8997 no input | 159 | 165 | 159 | 159 |
| 8997 fake input 7 | 144 | 176 | 144 | 145 |
| 4002 no input | 125 | 270 | 125 | 125 |
| 4002 fake input 7 | 30 | 31 | 30 | 30 |
| 8491 no input | 73 | 143 | 73 | 73 |
| 8491 fake input 7 | 140 | 219 | 140 | 140 |

(command-list draws, left eye)

Culled per frame, host stereo simulation (scratch build: the 3DS blocks compiled on host with slider 1.0 or 0.5,
strength 3, swap 0; presents 35..1058, fake input 7, drawdist 1, 400x240):

| warp | staged | mono | stereo, x off (master) | stereo 0.5 | stereo 1.0 |
|---|---|---|---|---|---|
| 0 | 41.6 | 10.7 | 8.3 | 10.6 | 10.5 |
| 8491 | 141.5 | 63.7 | 45.0 | 63.3 | 62.9 |
| 3996 | 112.2 | 42.5 | 26.0 | 42.2 | 41.8 |
| 4002 | 181.9 | 83.2 | 65.4 | 82.6 | 82.1 |
| 8997 | 170.2 | 102.4 | 78.3 | 102.1 | 101.9 |

Gates (both commits): gbi_census CLEAN, check_no_fast3d PASS, check_hwi_sites PASS (96), check_unaligned_stores
PASS, pristine_census WITHIN BUDGET, `tools/test_*.sh` PASS, Makefile.3ds OK, every Mandarine launch BOOT_OK.
Generated code: the stereo test inlines into `tgfx_native_replay` (vabs.f32, no double, no conversion).

## Expected effect and the appliance A/B (coordinator)

- 7646f5d removes, per culled record, the light snapshot (about 150 bytes) at stage and eight setter calls at
  replay. That is small: the 0.3-1.5 ms `game`/`stage` rise attributed to it in p3-sectioncull.md also appears in
  an unrelated build against the same baseline (p3-37-directcmd.md), so part of it is build layout.
- 6d14135 adds 16-24 culled draws per frame with stereo on at 8491/3996/4002/8997; the saving should show in
  `end` (submit) and `gpu`, plus a replay-time test of about 8 corners per drawn mesh record.

A/B to run: harness builds of master 25f1de1, 7646f5d and 6d14135, stereo on (slider up), audio voices on, fake
input 7, timedemo (fps 0, tick 0, realstep 0), 60 s, warps 0/8491/3996/4002/8997, paired by present number
(`ndraws` should fall from master to 6d14135 only); then standing captures (no input, frame 600) at
8997/4002/8491/2000 with the slider up and with it down, each byte-identical to master.

## After the rebase onto 25f1de1

Host binary `.text`/`.rodata`/`.data` byte-identical to the pre-rebase build (the rebase touched only 3DS
files), so every host result above stands. 3DS rebuilt (CMDDUMP) for master 25f1de1, 7646f5d and 6d14135 and
the whole Mandarine matrix rerun (warps 8997/4002/8491, no input and fake input 7, slider 0 / 0.5 / 1.0, 54
launches, all BOOT_OK): 7646f5d vs master 18/18 command lists byte-identical, captures identical; 6d14135 vs
7646f5d slider 0 6/6 byte-identical, stereo 12/12 captures identical and 12/12 kept-draw state + uniforms
identical; every 6d14135 list is byte-identical to its pre-rebase counterpart. `check_no_fast3d` PASS on the
rebased release ELF.

## Old 3DS appliance (coordinator, 2026-12-10)

Harness builds of master 25f1de1 vs perf/p3-cull2 6d14135, stereo on (slider up), audio voices on.
Timedemo (fps 0, tick 0, realstep 0, fake input 7, 60 s), paired by present number:

| warp | pairs | draws | cpu | game | stage | end | gpu | frames <= 18.5 ms |
|---|---|---|---|---|---|---|---|---|
| 0 | 1024 | 34 -> 31 | -0.00 | +0.04 | +0.02 | -0.07 | -0.06 | 1022 -> 1022 |
| 8491 | 950 | 91 -> 76 | -0.85 | -0.00 | -0.19 | -0.49 | -0.20 | 440 -> 485 |
| 3996 | 946 | 95 -> 79 | -0.46 | +0.05 | -0.20 | -0.53 | -0.13 | 397 -> 423 |
| 4002 | 992 | 143 -> 119 | -0.96 | -0.02 | -0.26 | -0.80 | -0.25 | 67 -> 68 |
| 8997 | 885 | 87 -> 64 | -1.80 | -0.11 | -0.34 | -0.60 | -0.47 | 387 -> 482 |

Standing captures (no input, frame 600, with the capture fix on master): warps 8997, 4002, 8491, 2000
byte-identical to master. Slider-down captures not taken (the slider is physical; owner check).
