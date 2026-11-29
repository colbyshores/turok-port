# The `map` scene residual is S1/S2 world shading — S11 is at PARITY (retraction)

- status: settled (measurement)
- date: 2026-11-29 (iter 61)
- seams: S11 (automap), S1, S2
- supersedes the attribution in `s11-map-residual-is-missing-segments.md`

## What the previous attribution said

Iter 60 read the full-mask `map` scene failure (mae 1.74, bad_pct 2.404 %, max_delta 184) as an
**S11** defect and named two silent drop sites as the next probe: the staged-batch cap
(`MAP_NATIVE_MAX_VTX`, `map.c:470`) and the two `continue`s in `expand_lines_ndc`
(`port/src/tgfx_gl.c`). The stated reasoning: the reference paints whole authored
map-colour segments (`[119,59,0]`, `[0,178,0]`, `[0,0,150]`) where the native arm shows
underlying content.

## What we measured (same binary, same scene, frame 200, 640x480 EGL)

Measured additively from `s1` (each mask capture is one run of the *current* binary):

| mask | mae (0-255) | bad_pct (>10/255) |
|---|---|---|
| `s1` | 0.00 | 0.0000 % |
| `s1,s2` | 0.92 | 0.9775 % |
| `s1,s2,s3` | 0.92 | 0.9775 % |
| `…,s5` | 0.92 | 0.9775 % |
| `…,s6` | 0.92 | 0.9775 % |
| `…,s7` | 0.92 | 0.9775 % |
| `…,s8,s9` | 0.92 | 0.9775 % |
| `…,s11` | 0.92 | 0.9775 % |
| `all` | 0.92 | 0.9775 % |

**`TUROK_NATIVE=s11` alone is pixel-IDENTICAL to the GBI reference** (`compare -metric MAE` →
`0 (0)`, and the two PNGs are the same size). The entire `map`-scene residual appears the moment
**S2** joins S1 and does not move again for any later seam, including S11.

⇒ The two named S11 drop sites are **not** reachable on this data and were never the cause. Do not
spend a probe on `MAP_NATIVE_MAX_VTX`: the staged map batch is measured at **nv=162 in the
region/player/enemy scope and nv=12 in the compass scope** (`TUROK_NATIVE_DYNLOG=1`), i.e. 87
segments, and `MAP_NATIVE_MAX_VTX` is 1096. Every `MAP_LINE` appends exactly 2 verts, so the staged
count equals the reference's `gSPLine3D` count by construction.

(The residual attribution to S11 in iter 60 came from `--mask s11 --only map`, which measures S11
*without* S2 native — a different frame state. Idempotence under mask growth is what makes the
additive bisect the trustworthy reading; this is the second time in this project that a
single-seam ablation pointed at the wrong owner — cf. `s7-shadow-seam-breaks-under-native-world.md`.)

## Why S11 is at parity: the fix is already IN the working tree (uncommitted)

The measurement above was taken on the current working tree, which carries **two uncommitted S11 edits**
(both in the binary under test, `\`/tmp/turok_ralph/turok\``):

1. `port/src/tgfx_gl.c` `expand_lines_ndc` — the four quad corners now live in their own `TGfxVtxDyn q[4]`
   instead of aliasing `s_lnv[n..n+3]`. The fan-out writes `s_lnv[n..n+5]`, so an aliased `q` had `q[3]`
   overwritten by the `k=3` write *before* the `k=4` read, collapsing the reference's second triangle
   `(1,3,2)` into a degenerate `(1,1,2)`: **every segment rasterised as half its quad** (~1 px wide
   instead of 3), which is also why the player marker's wedge came out hollow.
2. `src/PR/tengine/map.c` `MapNativeFlush` — the map's render mode is `G_RM_AA_XLU_LINE` =
   `…CVG_X_ALPHA…` (`lib/ultralib/include/PR/gbi.h:795`, the `RM_AA_XLU_LINE` macro — same
   definition in the leak's own copy at `src/PR/tengine/u64inc/gbi.h:731`), and the
   interpreter's rule for that bit is the TEX_EDGE rule
   (`if (texel.a > 0.19) texel.a = 1.0; else discard`, `gfx_opengl.cpp:537`) — i.e. the map's lines are
   **opaque** wherever the per-vertex `cn[3]` clears 0.19. It was mapped to `TGFX_RM_XLU_SURF_NODEPTH`
   (blend by `cn[3]`), which rendered every line at ~40-95 % of the reference's brightness; now
   `TGFX_RM_TEX_EDGE_NODEPTH`.

So the iter-60 "missing segments" reading was a *rendering* symptom of (1)+(2), not dropped geometry —
which is exactly why every count check comes back equal. Both edits still need to be committed by the
loop before the next iteration measures S11 on a clean tree.

## What the residual actually is (S1/S2 world shading)

- Differing pixels: **6 533 px** at >10/255 (2.13 % of 640x480), bbox spans the whole frame
  (x 43..639, y 0..477) but concentrates in horizontal bands at y≈343-365 / y≈433 and a vertical band
  at x≈317-324.
- Direction is **unambiguous and consistent**: natives are *darker* on 5 019 of 6 533 px (1 514
  brighter). Mean of the differing pixels: reference (69.8, 79.1, 65.3) vs native (54.4, 66.4, 48.7)
  — the same hue, ~15-20 LSB lower. That is a **shading/lighting difference, not a missing draw**
  (a missing draw shows the *underlying* surface, as in the w0 blob story).
- `TUROK_NATIVE_IDBUF=1` names the owning staged draws: **101 (1447/1696 of its own px differ = 85 %),
  159 (964/3803), 126 (812/2348), 127 (699/8855), 156 (658/3040), 151 (511/1280), 160 (404/1334)**.
  A draw whose *whole* footprint is off by ~20 LSB is a per-draw shade decision, not a silhouette
  edge.
- `TUROK_NATIVE_MESHLOG` at the captured frame shows those slots are repeated **instanced world
  sections**: mesh 101 = `hash 5ec50fe3c1797a0e cc=6 rm=8 tex=51 zm=1`, mesh 126 = `hash
  35ccb5e951515a7b cc=13 rm=6 tex=59 zm=0`, mesh 159/160 = `cc=13 rm=6 tex=69/70`, each drawn
  hundreds of times per frame (~5 780 native draws/frame). `cc=6` is `G_CC_SHADE` (untextured,
  shade-only) — a pure lighting evaluation, which is exactly where a "whole draw uniformly darker"
  lives.

## Next probe (cheapest, one turn)

The map scene is the *same camera family* as w0 but with the player walked, so this is very likely
the **known S1/S2 depth-winner/shade class** rather than a new bug — but the size (2 % of frame, one
uniform direction) deserves one decisive reading. Two candidate owners, both cheap:

1. **Shade evaluation**: `TUROK_NATIVE_ONLYMESH="101"` (parity isolation — everything else stays
   GBI) on this scene. If that one mesh's footprint matches the reference, the shade path is fine
   and the residual is the covering/winner flip; if it is still ~20 LSB dark, the per-vertex shade
   (light vector / normal) is the bug and it should be read against `gfx_pc`'s `gfx_sp_vertex`
   light transform for the same vertex.
2. **Coverage/winner**: `TUROK_NATIVE_SKIPMESH="101"` — if the reference colour appears underneath,
   the native draw is winning a depth tie it should lose (the w0 story).

## Commands (verbatim)

```
BIN=/tmp/turok_ralph/turok
run(){ env -u DISPLAY TUROK_CARTDATA=$PWD/src/PR/cartdata.dat TUROK_ROM=$PWD/baserom.us.v12.z64 \
  TUROK_WIN_W=640 TUROK_WIN_H=480 TUROK_FPS=0 TUROK_TICK_FPS=0 TUROK_NATIVE="$1" \
  TUROK_WARP=0 TUROK_FAKEINPUT=10 TUROK_MAX_FRAMES=240 TUROK_CAPTURE_FRAME=200 \
  TUROK_CAPTURE_PATH="$2" timeout 240 $BIN; }   # + TUROK_NATIVE_DYNLOG / _IDBUF / _MESHLOG
```

## Iter 62 — the residual is created entirely by MESH draws (ONLYMESH probe)

Added `TUROK_NATIVE_ONLYMESH="101"` to `port/src/tgfx_gl.c` (the complement of `SKIPMESH`, the probe
named above so it can be run without the hole an ablation leaves). Measured on the iter-61 recipe
(`TUROK_WARP=0 TUROK_FAKEINPUT=10 TUROK_CAPTURE_FRAME=200`, 640x480 EGL), three arms, same binary:

| arm | mae | bad_pct | max_delta |
|---|---|---|---|
| `TUROK_NATIVE=all` | 0.93 | 0.9775 (gate recipe) / 6536 px on the iter-61 recipe | 102 |
| `TUROK_NATIVE=all TUROK_NATIVE_ONLYMESH=101` | **0.00** | **0.0000** | **0.00** |

Two facts, both new:

1. **With every mesh draw skipped the native frame is BYTE-IDENTICAL to the Fast3D reference**
   (`map-native.png` == `map-ref.png`, same file size, mae 0.00, diff image uniformly white). So on
   the `map` scene the reference paints **no visible world geometry at all** — the frame is the flat
   backdrop plus the S11 map lines. Every one of the 6536 differing pixels is therefore produced by a
   mesh draw; no non-mesh seam contributes.
2. **The native arm is uniformly DARKER on 5018 of those 6536 pixels** (1518 brighter), e.g. reference
   `(74,90,123)` → native `(57,70,92)` — a ~23 % darkening, not an edge/AA fringe. A uniform
   multiplicative darkening on scattered world pixels is the fingerprint of the native path **painting
   world geometry over the map backdrop where the reference leaves backdrop**, or of a whole-frame
   brightness term (fog/ambient shade) applied only on the native path.

This *refines* iter 61 rather than contradicting it: iter 61 measured that mesh 101's own footprint is
off, which is consistent with (2) — the mesh draws the reference does not. It **does** contradict the
"natives render the same geometry, one draw's shade is wrong" reading: the reference has nothing there
to shade.

Next probe (not yet run): `TUROK_NATIVE_MESHLOG` on the same recipe to list exactly which handles draw,
then `ONLYMESH` one at a time on the largest contributors — if a single handle reproduces the whole
darkening, the question becomes "why is this section drawn during the map task at all?" (the map frame
is a *separate gfx task*; check whether the native staging list is reset per task, cf. the
last-task/present semantics in CLAUDE.md §10 1b-1d).
