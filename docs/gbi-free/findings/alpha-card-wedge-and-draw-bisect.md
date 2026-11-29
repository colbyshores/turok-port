---
title: "The native w0 'giant pale wedge' is ONE alpha-card mesh (foliage family), not a transform bug — plus the draw-bisect method that proved it"
type: finding
status: active
created: 2026-11-28
updated: 2026-11-28
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# The native w0 "giant pale wedge" is ONE alpha-card mesh (foliage family), not a transform bug

## Finding

The dominating error in the S2 native frame at warp 0 (`TUROK_NATIVE=s1,s2`, `diff_pct=99.68%`,
`mae=24.89`) is **not** a transform/projection bug and **not** a fog bug: it is a single retained
mesh handle (`TGfxMesh` #185) replayed ~24 times per frame with **24 different textures**, drawn
with `combine=4` (`TGFX_CC_SELFILLUM_PSEUDO_LIT`) + `render=1` (`TGFX_RM_FOG_SHADE_A_XLU_SURF`) and
`flags=0x3 (FOG|LIGHTING)`. Skipping that ONE mesh handle removes the pale wedge completely and the
frame becomes recognisably the reference scene (textured rock walls, green shapes, horizon).

The wedge is the classic "alpha card rendered opaque, then fogged" signature: cover geometry that
should be a mostly-transparent leaf/plant card rasterises with full coverage, and because the
material is fog-enabled and the cards are far/near-camera it mixes to the **fog colour** (pale
blue-white at warp 0) — which is why it reads as a "pale blue translucent shard over the sky".
The shape is a fan because a 50-tri card cluster seen near-full-screen is wedge-shaped, not
rectangular.

So the `Combiner fidelity` item should be worked as an **alpha/coverage** problem
(texture-texel alpha and/or the combiner alpha pipe for the card family), not as an
MVP or fog-factor problem. This *supersedes* the "wrong transform / degenerate polygon"
hypothesis recorded in the PROGRESS note from iter 12's inspection.

## Evidence

Measured at warp 0, `TUROK_NATIVE=s1,s2`, `TUROK_WARP=0`, frame 120, 640x480 (EGL).

- Staged native draws per frame: **364** (`[natcount] frame N staged=364`).
- The `[box]` probe (per-draw projected object-AABB) shows `mesh=185 tris=50 cc=4 rm=1 fl=00000003`
  appearing **with 24 distinct texture handles** in one frame (`tex=74,76,78,…,112`) — i.e. one
  shared geometry handle, 24 materials. Same for `mesh=195 tris=8 fl=00000001` (`tex=75,77,…`)
  and the two-pass opaque pair `mesh=196..202 cc=13 rm=10 rm=11 tex=114`.
- `TUROK_NATIVE_SKIPMESH=185` alone → the pale wedge is gone (montage compare, `/tmp/only185.png`).
  `SKIPMESH=185,195,196,197,198,199,200,201,202` → gone as well.
- Counter-check that the *other* big projected AABBs are innocent: `mesh=68` (`wmin=0.762`, ndc
  `4.6..104.8, 11.5..211.8`) and `mesh=1,2,7` were each skipped individually and changed nothing.
  A huge projected AABB is therefore **not** evidence of a bad draw here — several world sections
  legitimately project far off-screen.
- `mesh=7` has a corner behind the eye (`wmin=-153.8`, ndc `y=-0.16` flat). This does **not**
  produce an artifact on GL (GL clips against the eye plane correctly); it is only a hazard for the
  C3D native draw — which is exactly why PD-revision 3 (near-clip) exists and why its census found
  `12/126 straddle + 35/126 behind` at warp 6000.

Method (reusable, now built into the tree — all env-gated, default off):
- `TUROK_NATIVE_BOXLOG=1` — per-draw line: `mesh, tris, combined/viewport render+combine ids, flags,
  tex handle, projected NDC bbox of the object AABB, min w`. Highlights the draws that can possibly
  paint a large region.
- `TUROK_NATIVE_RANGE=a,b` — replay only staged records `[a,b)`. Staging order is deterministic at
  `TUROK_TICK_FPS=0`, so `log2(364) ≈ 9` captures bisect any artifact down to one record.
- `TUROK_NATIVE_SKIPMESH="185,195"` — skip draws by mesh handle. Faster than the range bisect when
  the probe already names candidates, and it isolates "one mesh, many materials" families.

## Applies to

- Turok `S2` native draw + the `Combiner fidelity` (gating P1) item: work the **alpha pipe** for
  `cc=4/… SELFILLUM_PSEUDO_*` + `rm=1 XLU_SURF` cards (and the `TEX_EDGE` cutout variants) before
  touching the MVP, fog factor or texgen.
- Any Fast3D→native port bisecting a "big shard / wedge over the sky" artifact: it is far more often
  an alpha-coverage draw than a transform bug. Bisect by *draw*, not by inspecting one screenshot.
- Generalizable: `diff_pct` and region means are **poor detectors for translucent overlays** — a
  50%-alpha pale overlay only shifts a 320x200 region mean by ~10/255 (measured: ref R=69/G=74/B=77
  vs native R=61/G=75/B=102), which looks like "no big deal" numerically while dominating the frame
  visually. Use per-mesh skip + a montage, then report numbers.

## Implications

1. Next step on P1 is to prove the alpha source: instrument the card draw for
   `c.a` (texel alpha vs combiner alpha selector vs `u_opaque`/`u_edge`) in `tgfx_gl.c`, and check
   `tgfx_tex_create`'s decoded RGBA alpha for the formats those 24 textures use. If the texel alpha
   arrives as 255, the defect is in the decode/format path (`textload.c` → `tgfx_tex_create`), not
   the shader.
2. The "one geometry handle, N textures per frame" pattern is legitimate under content-hash dedup,
   but it means a per-mesh skip is a very sharp bisect tool — keep it.
3. Do **not** chase the `wmin<0` draw as the cause of the wedge on GL; keep the near-clip work
   scoped to the C3D draw where PICA cannot clip it.

## Referenced artifacts (paths)

* PD-revision 3 — `findings/pd-revision-3-native-near-clip.md`
