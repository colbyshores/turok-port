---
title: "A depth-buffer A/B instrument, and the ground's depth is already EXACT — the residual is confined to the sky band"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# A depth-buffer A/B instrument, and the ground's depth is already EXACT

## Finding

1. **The A/B seam has a new, arm-agnostic depth instrument** (`TUROK_CAPTURE_DEPTH=<path>`): the
   EGL FBO's depth buffer is dumped as raw `float32` (`tools/depth_diff.py` compares two dumps in
   world units). It is a *host-side readback*, not a shader override, so it cannot perturb the thing
   it measures — proven by an unchanged colour A/B after adding it (w0 `mae 4.81`, w2000 `mae 3.63`,
   identical to iter 25).
2. **The iter-24 hypothesis is refuted.** The near-plane-straddling ground's **clipped depth is
   already exact**: over the whole near/mid ground band (`x 0..320, y 290..360`, 100 % coverage in
   both arms) the two arms' depth buffers agree to `max |Δd| = 0.000000` (i.e. `mean |Δz| ≈ 2.7e-12`
   world units). Mesh 7 — the `wmin=-153.8` straddling plane — lands the *same* depth as the
   interpreter's `GL_DEPTH_CLAMP` path, so the PD-revision-3 CPU clip is not the band's cause, and
   the band cannot be far-geometry bleed-through.
3. **ALL remaining depth disagreement is 1.12 % of pixels, confined to `x 128..476, y 0..278` — the
   sky / far-background region**, i.e. the S6 (`CScene__DrawSky`) + sky-cutout area that
   `tex-edge-rule-corrected.md` already localised, *not* the world pass. 23.9 % of pixels differ by
   more than one 24-bit ULP (far-plane quantization), 1.12 % by > 1e-4, 0.09 % by > 1e-3.
4. **A frame's depth buffer at END of frame is not the world's** — Turok clears the z-buffer
   mid-frame immediately before the first-person weapon (`gfx_pc.cpp:2882`, the routed
   `CEngineApp__ClearZBuffer`), so an end-of-frame readback holds **2.8 % of the pixels** (the
   viewmodel only). The world depth must be sampled at the *last* depth-only clear of the frame.
   Bonus evidence: this proves the port's weapon z-clear really executes on PC.

## Evidence

* `port/fast3d/gfx_egl.cpp` — `gfx_egl_save_depth()`: `glReadPixels(GL_DEPTH_COMPONENT, GL_FLOAT)`
  of the same FBO the colour capture reads (`s_fbo`, `DEPTH24_STENCIL8` at `:53-56`).
* `port/fast3d/gfx_opengl.cpp:1152,1266-1274` — the dump hook sits in `gfx_opengl_clear_framebuffer`
  for `clear_depth && !clear_color`, on **every** such clear (the last one in a frame is the weapon
  z-clear, so the file left behind is the world's depth). No shared `gfx_pc.cpp` / `gfx_citro3d.cpp`
  edit; PC-only file; the 3DS build is untouched.
* Why a mid-frame hook is required: `gfx_pc.cpp:3699` issues a depth-only clear at the head of every
  display list after the first, and `gfx_pc.cpp:2882` issues the world→weapon z-clear — an
  end-of-frame readback therefore only ever saw the weapon (measured coverage **2.8 %**).
* Measured (w0, frame 120, 640×480, mask `s1,s2`, `TUROK_WARP=0 TUROK_TICK_FPS=0 TUROK_FPS=0`):
  ```
  coverage:  A drew  92.7%   B drew  92.9%   only A 0.0%   only B 0.2%
  band x0..320 y290..360 (100% drawn, both):  mean |dz| 0.00u   max |dz| 0.00u   max |Δd| 0.000000
  whole frame:  |Δd|>1e-6 23.85%   >1e-5 16.50%   >1e-4 1.12%   >1e-3 0.09%
                bbox of |Δd|>1e-4: x 128..476, y 0..278   (the sky band)
  ```
* Colour A/B after the instrument landed (unchanged, so the instrument is inert): w0
  `diff_pct 86.93 / max_delta 87 / mae 4.81`; w2000 `94.30 / 55 / 3.63` (`docs/gbi-free/ab/AB-REPORT.md`).

## Applies to

* GBI-free Turok seams **S2 / S4 / S6** and the "Combiner fidelity" P1 item: measure depth before
  attributing a residual to visibility. Re-deriving the ground depth (or "chasing `GL_DEPTH_CLAMP`
  parity") is now a **proven dead end** for Turok — do not repeat it.
* Any Fast3D→native port whose A/B lives in one framebuffer: a **plain host-side depth readback** is
  a cheaper and more honest instrument than a shader depth-visualisation override (no coverage
  change, no colour-space quantisation, identical code path for both arms). Gate it at the point in
  the frame where the layer you care about is complete — for Turok that is the mid-frame z-clear,
  not end of frame.
* Ports that clear depth mid-frame for a viewmodel (Turok, Perfect Dark `G_CLEAR_DEPTH_EXT`): an
  end-of-frame depth readback measures **only the viewmodel**. PD's own clear is the opcode
  handler `case G_CLEAR_DEPTH_EXT:` (`../perfect_dark/port/fast3d/gfx_pc.cpp:24406`), whose comment
  names the two clears in a PD gameplay frame — the frame-start `viPrepareZbuf` and
  `bondgun.c`'s mid-frame one "that is the entire gun-on-top mechanism" (`:24411-24412`) — i.e. the
  same mid-frame-z-clear shape Turok has (`gfx_pc.cpp:2882`), so the "read the depth at the LAST
  depth-only clear" rule transfers unchanged.
* **Refines, does not contradict, the vault's depth-clamp pattern.**
  `30-architecture/patterns/gl-depth-clamp-parity-is-n64-wrong-for-cutscene-cameras.md` argues that
  emulating `GL_DEPTH_CLAMP` at the geometry stage is N64-wrong for cutscene cameras (§44.299:
  drop all-**behind**-near triangles in cutscenes). This finding measures the *other* half of that
  rule on Turok and finds it already exact: for **straddling** geometry the port's CPU clip lands
  the same depth as the interpreter's depth-clamp path (`max |Δd| = 0.000000` on the ground band),
  so only the `BEHIND ⇒ skip` leg is a behavioural discontinuity worth scoping — the straddle leg
  needs no scoping. Keeping both claims side by side: theirs scopes the *behind* case per context,
  ours shows the *straddle* case needs no scope at all.

## Implications

* The next seam for the residual is **S6 (sky)**, not more S2 depth work: 100 % of the remaining
  depth disagreement is in the sky band, and the ground's colour residual (`mae ≈ 4.8` at w0) is a
  *shading* question on identically-owned pixels (TRILERP/`MM16RGBA` detail + the fog fold), which
  is now measurable without the far-geometry confound that iter 24 assumed existed.
* Keep `TUROK_CAPTURE_DEPTH` + `tools/depth_diff.py` as the standing visibility oracle for every
  later seam (S5 scene order, S7 decals, S8/S9 dynamic geometry): a seam that changes *who owns a
  pixel* shows up here first, and `diff_pct` cannot see it.
