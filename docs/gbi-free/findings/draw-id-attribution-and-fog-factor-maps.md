---
title: "Draw-ID attribution + a paired fog-factor map: the w0 band's blue over-tint is ~3k pixels of FAR geometry that survives the native depth test, not a fog-factor error on the ground"
project: turok
branch: experimental/gbi-free
date: 2026-11-29
updated: 2026-11-29
status: validated
confidence: high
tags: [gbi-free, combiner-fidelity, fog, draw-attribution, depth, diagnostics, measurement]
related:
  - native-fog-and-uv-units.md
  - residual-localization-per-draw-probes.md
  - near-clip-consumer-and-ae-vs-mae.md
  - game-fed-transform-seam.md
---

# Draw-ID attribution + paired fog-factor maps

## Why this existed

`Combiner fidelity` (the P1 item) had one stubborn, well-localised residual: on **w0**
(`TUROK_WARP=0`, frame 120, 640×480, mask `s1,s2`, EGL) a **horizontal band at
y≈304-352, x≈0-290** renders with a consistent **blue over-tint** (mean signed delta
`+6.6 R / +7.5 G / +19.1 B`, `mae≈13.8`), and `TUROK_TGFX_NOFOG=1` both shrinks it
(`mae 13.81 → 9.85`) and collapses the delta to `+2.6/0/+2.7`. Every candidate so far was a
**hypothesis about the fog factor** (wrong `mul`/`off`, `z/w` precision, a missing `G_FOG` gate,
TRILERP texture detail). The pixel diff cannot separate "the factor is wrong" from "a different
draw owns these pixels", so two instruments were built to answer it directly.

## Instrument 1 — draw-ID attribution (`TUROK_NATIVE_IDBUF=1`)

The native fragment shader gains `uniform vec4 u_idc`; when `.a > 0.5` every fragment of the draw
is painted with that draw's **mesh index** encoded in RGB (blending off, depth-test + depth-write
forced, so the frame becomes a "who owns this pixel" map). The index is the same one
`TUROK_NATIVE_BOXLOG=1` prints (`mesh=…`), so an owned region resolves straight to a material
(`cc/rm/fl/~tex`). This is the same per-subject isolating idea as `residual-localization-per-draw-probes.md`,
but without "skip one mesh and diff" — it attributes *all* draws in one capture.

## Instrument 2 — paired fog-factor maps

The fog factor is painted as greyscale, once on each side of the seam:

* `TUROK_GBI_FOGVIS=1` → Fast3D's own factor (`gfx_opengl.cpp`, the `opt_fog` shader variant emits
  `OUTPUT_COLOR = vec4(vec3(vFog.a),1)`).
* `TUROK_TGFX_FOGVIS=1` → the native path's factor (same trick in `tgfx_gl.c`).

Both read the *same* `G_MW_FOG` `mul/off` and the same live MVP, so an image diff of the two maps is
a direct answer to "does the native path fog the same pixels by the same amount", independent of any
texture or combiner difference.

## What they measured (w0, frame 120, 640×480, mask `s1,s2`)

**The band is one big draw plus ~3k px of far geometry.**

```
mesh    7 px 10729 fog_mean    4.8      (tris=18 cc=12 rm=9 fl=5 tex=8, near-plane straddling, wmin=-153.8)
mesh   15 px  1783 fog_mean  171.3
mesh  124 px   535 fog_mean  240.8
mesh  136 px   449 fog_mean  238.5
mesh  163 px   246 fog_mean  240.2
mesh  147 px   166 fog_mean  245.3
```

Whole-band native fog mean is **54.3/255 (21 %)** — but mesh 7, the ground plane that owns 75 % of
the band, is only **4.8/255 (1.9 %)**. The 21 % average comes entirely from the **~22 % of the band
that those small far draws (fog 171-245) claim**.

**The interpreter's own fog map for the same band is 0.0 — everywhere.**

```
native fog px in band 14259/14259   mean 54.3
GBI    fog          same pixels     mean  0.0
```

So the reference does **not** draw that far geometry in this band at all: its near ground occludes
it. The native path draws the ground (fog 4.8, i.e. essentially the reference's 0) but the far draws
survive in front of / over it and then blend ~90 % fog colour over 22 % of the band. **The blue
over-tint is far-geometry bleed-through, not a factor error on the ground** — which is exactly why
`NOFOG` "fixed" the tint (it removed the fog from those far draws, not from the ground) while making
the rest of the frame much worse (`mae 5.20 → 13.84`).

`TUROK_NATIVE_FOGGATE` (landed this iteration) also measured **inert** on w0: `tgfx_set_geom_fog()`
shows `rsp.geometry_mode & G_FOG` is set for these sections, so Fast3D and the native path are
gating fog identically — refuting the "we fog draws the interpreter does not" hypothesis for the
world pass. (The gate is still the faithful rule and is kept for the 2D/UI passes that clear `G_FOG`,
e.g. `scene.c:3982`, `fx.c:1296`, `pause.c:1628`.)

## Where that leaves the next step

The residual decomposes into two independent, now-measured populations:

1. **Depth/visibility (~22 % of the band, the blue tint).** Far geometry (fog ≥ 171) must fail the
   depth test against the near ground plane. Candidates, in order: (a) the ground's own depth in the
   **near-plane-straddling** path (`wmin=-153.8`; our near-clip split / clip-space-z clamp must land
   the same depth the interpreter's `GL_DEPTH_CLAMP` path lands), (b) draw order *within* the native
   batch (the ground must be submitted before the far draws that it occludes — `PD-revision 2`'s
   end-of-frame rewind is about the opposite direction), (c) `rm=9`'s depth-write state (correct:
   opaque writes depth, `tgfx_gl.c:779-784`).
2. **Texture detail (`mae≈9.85` even fog-free).** `cc=12` is TRILERP_MODULATERGB over a
   `TEXTURE_FORMAT_MM16RGBA` format, and the native sampler collapses `t1 = t0` (no two-tile LOD
   blend), so the ground loses detail regardless of fog. (`native-texture-lod-parity.md`.)

The two must be fixed in that order: the depth question decides *which pixels* the ground owns, so
any texture-detail measurement taken before it is polluted by far-geometry pixels.

## Reproduce

```bash
GFX=egl TUROK_OUT=/tmp/turok_ralph bash tools/build_port.sh release
E="TUROK_CARTDATA=$PWD/src/PR/cartdata.dat TUROK_ROM=$PWD/baserom.us.v12.z64 \
   TUROK_WIN_W=640 TUROK_WIN_H=480 TUROK_FPS=0 TUROK_TICK_FPS=0 TUROK_MAX_FRAMES=200 \
   TUROK_CAPTURE_FRAME=120 TUROK_WARP=0 TUROK_NATIVE=s1,s2"
env -u DISPLAY $E TUROK_NATIVE_IDBUF=1        TUROK_CAPTURE_PATH=/tmp/id.png  /tmp/turok_ralph/turok
env -u DISPLAY $E TUROK_TGFX_FOGVIS=1         TUROK_CAPTURE_PATH=/tmp/fn.png  /tmp/turok_ralph/turok
env -u DISPLAY $E TUROK_GBI_FOGVIS=1          TUROK_CAPTURE_PATH=/tmp/fg.png  /tmp/turok_ralph/turok
```

⚠ `TUROK_NATIVE_ONLYMESH` takes the **mesh handle** (`tgfx_common.c:592`, compared against
`TGfxMesh`), while `BOXLOG` prints the **array index** = handle−1. `ONLYMESH=7` therefore isolates
`mesh=6`. Getting this backwards makes an "inert" measurement look real (it cost one iteration here).

## Referenced artifacts (paths)

* PD-revision 2 — `findings/pd-revision-2-end-of-frame-rewind.md`
