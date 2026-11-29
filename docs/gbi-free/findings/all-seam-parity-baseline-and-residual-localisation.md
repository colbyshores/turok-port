---
title: "All-seam parity baseline: every scene is now mae<=2.9, the residual is max_delta from small localized pixel classes (S1/S2 object colour, S6 sky, S11 line pixel)"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# All-seam parity baseline, and what is actually left

## Finding
Re-measured the whole golden set with **every implemented seam armed** (`TUROK_NATIVE=all`) on one
binary (`/tmp/turok_ralph/turok`, release, `GFX=egl`, 640x480, `TICK=0 FPS=0`). Two results matter:

1. **`mae` is solved across the board.** All ten scenes are at `mae <= 2.86`, six of them `<= 1.74`:
   w0 1.23, w0-nohud 1.27, w2000 1.65, w6000 0.67, w8000 1.50, pause 0.84, map 1.74, sun 2.86,
   tint 0.45, fx6000 0.51. The old "irreducible AA/dither floor" reading is gone; what is left is
   *localized*, i.e. a specific draw, not shading state spread over the frame.
2. **`max_delta` is now the failing metric, and it is diagnostic, not a floor.** Every non-passing
   scene fails on a handful of pixels: `>32` deltas cover 0.00–2.31% of the frame and `>64` at most
   1.34%. Clustering them (`scipy.ndimage.label` on the max-channel diff, `>40`) names the owner:

   | scene | `>40` clusters | shape / colours | owner |
   |---|---|---|---|
   | w0 | 91 clusters, **132 px total** | one 8x3 blob + neighbours, x[143,167] y[212,246]; ref grey `[83,88,92]`, native green `[44,62,40]` | **S1/S2** |
   | w0-nohud, tint | same coordinates | same blob (`tint` ref `[188,61,61]` vs native `[153,37,18]`) | **S1/S2** |
   | sun | 155 clusters, 3228 px | blobs confined to the sky band (y<300; **0 diff below the horizon**) | **S6** |
   | map | 531 clusters, 5769 px | map line/region blobs + one `[200,200,0]` yellow pixel present in ref, **absent** in native | **S11** |
   | w6000 / fx6000 | ~400 px | ref `[1,108,153]` cyan vs native dark | S9 dynamic FX |

Nothing else is left: with the world seams alone (`--mask s1,s2`) on w0 the result is *identical*
to the all-seam run (mae 1.23), and `--mask s3`, `--mask s5`, `--mask s7`, `--mask s8,s9` each
report `mae 0.00` on w0 — the control that keeps the A/B from being vacuous
(vault: `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`).

**Per-seam attribution on the two worst scenes** (`--only <scene>`, one seam at a time):

| scene | mask | mae | max_delta |
|---|---|---|---|
| w0 | s1,s2 | 1.23 | 87 |
| sun | s1,s2 | 0.46 | 93 |
| sun | **s6** | **2.41** | 48.95 |
| map | s1,s2 | 0.92 | 102 |
| map | **s11** | 0.82 | **184** |
| map | s6 / s8 / s9 | 0.00 | 0 |
| sun | s11 | 0.00 | 0 |

So the sun scene's residual is **the sky, not the sun** (S12 is not even armed), and the map's
`max_delta 184` is the automap's line rasterisation, not the world.

### The S6 sky residual: three hypotheses falsified by measurement
The sky band's native/reference difference is *not* a transform or a UV-scale error:

* **no translation** — best-over-all-shifts `mae` over the sky region is the unshifted `mae`
  (5.63 L8 at the time of the probe, dx=dy=0);
* **no UV scale** — sweeping a resample scale `su,sv` over 0.94..1.065 about the sky anchor found
  no improvement (best = identity);
* **no global gain/offset** — per-channel means agree to `<= 0.94` LSB (ref `[64.8,70.2,79.6]` vs
  native `[65.8,71.1,80.3]`), while 24% of sky pixels still move by >8 and 2.7% by >32, and the
  native gradient energy is slightly *lower* (`|dx| 2.97` vs `3.25`).

Structure preserved, mean preserved, high-frequency energy down, blobs inside the sky only ⇒ the
shading/`overdraw` of the **single staged sky draw** is what differs, not where its texels land. The
sky is staged as ONE draw for every fan triangle of the frame
(`src/PR/tengine/scene.c:4403-4440`: `tgfx_native_stage_dyn(skyDyn, nSkyDyn, &mat, TGFX_PRIM_TRIS)`
with `flags = 0` "unlit, unfogged, wrapping"; `tex_scale = mult/65536/32/texW`), whereas the GBI path
emits `gSP1Triangle` per `(even_odd, level, side)` group (`scene.c:4357-4361`) with authored per-vertex
alpha 0→200 (`TOP_OPAC`). A single blended list of all triangles is order- and overdraw-sensitive in a
way the reference's interleaved emission is not — consistent with the measured signature (largest
where fans overlap, zero below the horizon). Also unverified: whether the reference's
`G_TX_WRAP`/`G_TEXTURE_GEN`-free fan and the native `flags=0` "wrapping" agree on tile bounds.
Next instrument: `TUROK_NATIVE_SKYLOG=1` prints one line per staged fan
(`scene.c:4406`), and `TUROK_NATIVE_DYNLOG=1` prints the resolved material/dims/ndc for the dynamic
draw (`port/src/tgfx_gl.c` `dynlog_draw`) — split the fan into per-group draws and re-measure.

### S11 automap: `max_delta 184` is one line pixel
`--mask s11` on the `map` scene: `mae 0.82`, `max_delta 184`, with a **single** reference pixel of
`[200,200,0]` (saturated yellow, i.e. a `gspL3DEX` line) that the native arm leaves as background
`[16,21,23]`, plus 3-px-tall horizontal line bands that are orange in ref and green in native. The
native automap expands each segment to a screen-space quad with the interpreter's own
`gfx_sp_line3d` formula; this is a **coverage/width** difference in that expansion (a dropped end
pixel), exactly the class the vault calls out for line emulation — one pixel is enough to own
`max_delta` on the whole scene.

### S1/S2: the small-object colour class (the only remaining world defect)
`w0`'s 132 differing pixels are one small object at x[143,167] y[212,246], *at the same screen
position in both arms* — ref renders it grey `[83,88,92]`, native green `[44,62,40]` (and in the
`tint` scene red-shifted but still a brightness/colour difference, not a displacement). Same position
⇒ not a transform, matrix or cull bug; the section's **colour source** differs: a lit section whose
shade/normal is not reaching the combiner would render as its prelit/env colour, which is exactly a
grey-vs-green substitution. Next instrument: probe the section's material key at that pixel
(`TUROK_NATIVE_IDBUF`/per-draw census) and compare with the GBI draw's `gDPSetCombineMode` +
`gSPLight`/`G_LIGHTING` state at the same `(x,y)`.

## Evidence
- `tools/golden_ab.sh --mask all` (all 10 scenes) and `--mask s1,s2|s3|s5|s7|s8,s9|s6|s11` per
  scene; report (with the attribution tables) at `docs/gbi-free/ab/AB-REPORT.md`.
- Cluster analysis: `scipy.ndimage.label` over `max_channel(|ref-native|) > 40`, plus per-cell
  8x6 mean-diff grids and blob colour means (numbers above).
- Sky staged draw: `src/PR/tengine/scene.c:4403-4440`; GBI fan emission `scene.c:4357-4361`;
  sky log hook `scene.c:4406`.
- Automap: `docs/gbi-free/findings/s11-automap-line-seam.md` (the `gfx_sp_line3d` expansion this
  measurement now bounds).
- **S12 is not implemented at all on this port**: `CSun__ReadZDepth`'s whole readback DL is skipped
  under `PLATFORM_PORT` and all eight depth samples are hard-set to the far value
  (`src/PR/tengine/sun.c:150-160`), so the sun is always "unoccluded" whenever it is in the frustum.
  That means the `sun` scene **cannot** be measuring the flare; it measures the sky (confirmed by the
  per-seam attribution: `--mask s6` alone reproduces it, `--mask s11` is 0.00).
- Also noted while reading `sun.c`: two hot-path debug prints survive in the shipped source —
  `sun.c:61` (per frame, `[SUN] RDPComplete`) and `sun.c:129` (first 4 frames, `[SUN] sunpos`) —
  leftover scaffolding for the Phase-6 perf pass to strip, since `CSunFrameData__RDPComplete` runs
  every frame.

## Applies to
P1/P2/P3/P4 acceptance measurement for this port, and the general GBI-removal method: once `mae`
reaches ~1 LSB the gate has to move to **localized-cluster attribution** (`max_delta` + connected
components), because a diffuse-metric floor cannot distinguish "one draw is wrong" from "the shading
model is wrong". Per-seam `--mask <one seam>` runs are the cheap falsifier that keeps the A/B honest,
and a scene whose seam is *unimplemented* (here the sun) measures whatever else is in frame — read
the attribution table before concluding a seam is fine.

## Implications
- P1's remaining work is **not** the world pass (mae 1.23/1.65/0.67/1.50) — it is three named
  pixel classes: the S1/S2 small-object colour (w0), the S6 sky overdraw (sun), the S11 line pixel
  (map). Each has an instrument named above.
- Do not re-open UV/transform hypotheses for the sky; they are measured negative.
- The `max_delta <= 32` gate is currently reachable: `w8000` (28) and `tint` (32.21) already sit at
  it, so it is a real threshold, not an unreachable one
  (vault: `50-tooling/a-check-whose-threshold-is-orders-of-magnitude-from-its-value-is-unreachable-not-passing.md`).
