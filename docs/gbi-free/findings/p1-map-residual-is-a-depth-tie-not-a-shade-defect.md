# The `map` scene residual is a depth-tie winner flip, not a shade or material defect

- status: settled (measurement) — *attribution* settled, *fix* not yet applied
- date: 2026-12-01 (iter 63)
- seams: S2 (material/draw), plus the S6/S8 dynamic-draw seam (`tgfx_native_stage_dyn`)
- contradicts the *inference* in `s11-map-residual-is-s1s2-world-shading.md` (iter 61) — the
  observations there stand, the conclusion does not
- instrument introduced: `TUROK_NATIVE_WATCH="x,y"` (the PIXEL-WATCH probe)

## What iter 61 concluded, and which part was wrong

`findings/s11-map-residual-is-s1s2-world-shading.md` read the covering draw 101 through
`TUROK_NATIVE_IDBUF=1`, saw `cc=6`, decoded that as **`G_CC_SHADE` (untextured, shade-only)**, and
inferred "a *per-draw lighting evaluation*, not a silhouette or a missing primitive", with the next
probe named as `TUROK_NATIVE_ONLYMESH=101`.

The observations were right (draw 101 covers the differ pixels; its whole footprint is off). The
`cc=6` decode was **wrong**: combine id 6 is `TGFX_CC_SELFILLUM_TEXTURE_PASS2`
(`G_CC_ROB_SELFILLUM_TEXTURE__G_CC_PASS2`, `src/PR/tengine/geometry.h:160`), i.e. `TEXEL0` with the
`G_CC_PASS2` passthrough — a **textured second pass**, not shade-only. And `ONLYMESH=101`, run as
named, is the probe that *falsifies* the shading inference outright.

## What was measured (one binary, EGL 640x480, `TUROK_WARP=0 TUROK_FAKEINPUT=10`, frame 200)

| arm | mae | bad px | pixel (320,300) |
|---|---|---|---|
| reference (all GBI) | — | — | (112, 96, 68) |
| `TUROK_NATIVE=all` | 0.93 | 6536 | (62, 52, 36) |
| `ONLYMESH=999999` (every mesh draw on the GBI path) | **0.00** | **0** | (112, 96, 68) |
| `ONLYMESH=101` (native draws mesh 101 only) | **0.00** | **0** | (112, 96, 68) |
| `ONLYMESH=97,152,101` | 530 | (112, 96, 68) |

So: (a) the *entire* residual comes from mesh records — the visible world of this frame is drawn by
non-mesh (`dyn`) records, which already match; and (b) mesh 101's own draw is at **parity** with the
interpreter when it is the only native draw. A shading bug cannot be at parity on its own and wrong
in company; a winner flip can.

`TUROK_NATIVE_WATCH="320,300"` (new, below) then named every draw that touched the pixel, in order,
with its depth:

```
all:    #0 M97  cc=13 rm=9  tex=47  z=1.000000  -> (74,90,123)   sky
        #1 M152 cc=12 rm=9  tex=65  z=0.995726  -> (39,41,39)    world
        #2 M101 cc=6  rm=8  tex=51  z=0.995425  -> (62,52,36)    world pass 2
        #3 D-1  cc=33 rm=13 tex=21  z=0.995425  -> (62,52,36)    NOT written (no colour change)
only3:  #0 D-1  cc=33 rm=13 tex=21  z=0.995425  -> (112,96,68)    the reference value
```

`D-1` (a dynamic draw, `cc=33 rm=13 tex=21`, 64x64) lands at **exactly** the same depth as the world's
second pass (`0.995425` to the six digits the probe prints) and is the draw that authors the reference
pixel (112,96,68). In the all-native arm it is at the same depth, runs after M101, and **does not
win**; in the reference it wins. Both arms emit identical records in identical order, so the only
variable left is the *depth value each path computes for the same vertex* — the interpreter projects
on the CPU (`port/fast3d/gfx_pc.cpp:1494-1497`, a fixed `ob·MP[:,c]` float expression), the native
path hands GL the MVP and object-space vertices and lets GL evaluate the same product with its own
rounding. Different ULPs, and a tie at equal depth is decided by whichever is smaller.

That is the same mechanism already recorded for the w0 blob ("interpolated-depth / pixel-winner
flip", iters 57-58); this note extends it to **dyn-vs-mesh** ties, which is why the handle-ablation
probes could not see it: skipping either side of the tie changes the frame into a state the native
path never produces.

## Why the three existing instruments all missed it

- `TUROK_NATIVE_IDBUF` paints handles into RGB, but it forces depth-writes on and blending off, so the
  tie's loser is hidden behind the depth winner — it showed *who covers*, not *who won*.
- `SKIPMESH`/`ONLYMESH` are handle ablations: both arms of a tie move together, and mesh handles are
  creation-order dependent (`s7-shadow-seam-breaks-under-native-world.md`).
- `MESHLOG`/`BOXLOG` bound what a draw *can* cover (projected NDC box), which is necessary but silent
  on *why* it lost.

## The instrument (landed this iteration)

`TUROK_NATIVE_WATCH="x,y"` (+ `TUROK_NATIVE_WATCH_FRAME`, default 200; `TUROK_NATIVE_WATCH_SIZE`,
default 640x480), `port/src/tgfx_gl.c`, frame number from `tgfx_native_frame_no()`
(`port/src/tgfx_common.c`). After **every** draw of the watched frame it reads that pixel's colour
*and* depth and logs the draw that changed either: kind/handle, `cc`/`rm`/flags/`tex` (with the
texture's dims + content hash resolved at replay time), `tex_scale`, the mesh's UV span, and the
before/after RGBA. Env-gated and frame-gated because each readback is a pipeline sync; ~5.8k
readbacks for one frame, i.e. seconds.

It answers the one question the other probes cannot: **which draw wrote this pixel, in order, with
nothing projected or inferred** — including a draw that moved only the depth (which is the whole
class above).

## Next (the fix, not yet applied)

Have the native GL mesh/dyn path compute the clip-space position **in C with the interpreter's exact
expression** (`gfx_pc.cpp:1494-1497`), submit it as pre-projected `(x,y,z,w)` and pass an identity
MVP. Then the two paths' depth values are bit-identical and every tie resolves the same way; a
non-tie pixel cannot change (the same number is fed to the same rasteriser). This is also what the
C3D backend wants anyway (it already transforms on the CPU), and it lets the CPU near-clipper consume
the clip position it needs instead of re-deriving it.

## Lessons

1. **A residual whose covering draw is at parity *alone* but wrong *in company* is an ordering/winner
   defect, not a shading defect.** Run the parity-isolation probe (`ONLYMESH=<the named handle>`)
   *before* writing a lighting hypothesis — it is one 40 s run and it splits the whole class.
2. **Two draws at the same printed depth are a tie, not a coincidence.** When the reference winner and
   the native winner are decided at equal `z`, the difference is in how each path *computed* that `z`
   (CPU float expression vs GL's own evaluation), and no amount of combiner/blend/LOD work will move
   it.
3. **A decode is an inference, not an observation.** `cc=6` was read as `G_CC_SHADE` from memory; the
   table (`geometry.h:160`) says `G_CC_ROB_SELFILLUM_TEXTURE__G_CC_PASS2`. Grep the macro next to the
   enum before it becomes the premise of a probe.
