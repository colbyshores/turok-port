---
title: "P3: mesh M101 is the torch, and the native arm omits the additive pass that makes the reference pixel — while iter 77's ONLYMESH=101 'positive control' is invalid (handle renumbering)"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
iteration: 79
confidence: high
project: turok
tags: [finding, gbi-free, p3, s8, s2, pixel-watch, retraction, onlymesh, combiner]
---
# P3: M101 is the torch, and the native arm is missing an additive pass

Continues [p3-particles-paint-once-the-world-is-out-of-the-way.md](p3-particles-paint-once-the-world-is-out-of-the-way.md).
Every number below is from the one binary in `/tmp/turok_ralph/turok`, `particles` scene
(`TUROK_WARP=0 TUROK_FAKEINPUT=5`, frame 200), EGL 640x480, pixel **(320,116)**.

## 1. iter 77's probe #1 (quantisation) is refuted by measurement

`TUROK_NATIVE_WATCH="320,116"` prints the raw depth code beside the colour. With the default
`TUROK_NATIVE_QUANT=4` and with `TUROK_NATIVE_QUANT=0` the particle's draw reports the **identical**
`z=0.991939 z24=4260347389` and the pixel stays `(61,49,28)`. Quantisation is not the variable. (Probe
#1 of the previous finding named `TUROK_NATIVE_QUANT=0` as its first suspect; it is closed.)

## 2. Who actually owns the pixel — both arms, in draw order

| arm | painter | material | depth | pixel |
|---|---|---|---|---|
| reference | flush #1 (46 tris) | `rm=c8112438` prim `000000ff` env `ffffff64` 32x32 | `0.992718279` | `(47,47,36)` |
| reference | **flush #2 (8 tris)** | `rm=c8112478` prim **`e3f517ff`** env **`ffffff64`** 32x32 **fmt=0200 (CI4)** | `0.991939425` | **`(93,77,45)`** |
| native | `M152` | `cc=12 rm=9` prim `000000ff` env `ffffffff` 32x32 | `0.992718` | `(47,47,36)` |
| native | **`M101`** | `cc=6 rm=8` prim **`e3f517ff`** env **`ffffffff`** 32x32 `ts=1/32768` | `0.991939` | **`(61,49,28)`** |
| native | `D-1` ×N (dynamic) | `cc=33/29 rm=13` tex 64x64 / 32x32 | `0.991939` (tie) | **rejected** |

The world rows match exactly (`0.992718` / `(47,47,36)` — an independent confirmation that S2's world
depth is right at this pixel, *contra* iter 77's "the S2 world is a measurable step nearer"). The
divergence is entirely in the **second** draw.

## 3. `M101` is a world model drawn at many placements — not a phantom

`TUROK_NATIVE_MESHLOG=101` (frame 200) prints one row per draw of handle 101:

```
[mesh] d=0..11 mesh=101 hash=5ec50fe3c1797a0e ni=60 nv=12 cc=6 rm=8 prim=e3f517ff tex=51 depth=1,1,1,0
       aabb_re=((-9.0,0.0,-33.0)..(9.0,70.0,33.0))
```

12 vertices / 20 triangles, an 18 x 70 x 66 unit box-ish model, **content-hash stable across 12+
placements** — i.e. a reused world prop, and `prim=e3f517ff` = (227,245,23) is a flame yellow. It is the
torch/flame prop, and the reference draws the *same* prop at the *same* depth with the *same* prim
(flush #2). So this is one surface rendered by both arms, differing only in material.

## 4. The difference is ADDITIVE, and it is the reference that has the extra term

`(61,49,28) + (32,28,17) = (93,77,45)` exactly (the previous finding computed this and did not name what
it meant). A uniform additive term is not fog (`fogCol=(72,88,120)` would move the channels *unevenly*
and toward blue) and not a shade gain (a gain would scale, not add). It is a second, additive pass that
the reference emits at this pixel and the native arm does not. `M101` carries `fl=0000000f` (TEXGEN, the
self-illumination flag set) — that is the pass-1 draw of a two-pass (diffuse then additive self-illum)
material; the pass-2 additive draw is what is missing on the native side at `(320,116)`.

## 5. RETRACTION — the iter-77 `ONLYMESH=101` positive control was invalid

iter 77 recorded: *"Positive control `TUROK_NATIVE_ONLYMESH=101` makes billboards paint the reference's
exact pixel `(93,77,45)` vs `(61,49,28)`"* and used it as proof the S8 code path is sound. **It is not a
control for `M101`.** Arming the watch in that same configuration shows the painter is `D-1` (dynamic),
**not** `M101`:

```
[watch] #0 D-1 cc=33 rm=13 tex=21(64x64) z=0.991939 ... init -> (93,77,45,255)
```

`mesh_skipped()` is consulted at STAGE time, so skipping meshes **renumbers the surviving handles** — the
documented handle-creation-order trap (`s7-shadow-seam-breaks-under-native-world.md` §45). `ONLYMESH=101`
therefore does not isolate the mesh the full frame calls 101; it merely removes *an* occluder and lets the
dynamic billboards paint first. The observation stands and is valuable: **the native dynamic particle draws
produce the reference pixel exactly when nothing occludes them** — but the conclusion drawn from it in iter
77 (that the S8 seam is proven correct by handle 101) is withdrawn. The correct statement is narrower:
the S8 *submission* is right; whether the S8 draws are the reference's flush #2 or an extra pass over the
torch is still open.

Supporting ablation, same scene, final pixel at `(320,116)`:

| config | pixel | note |
|---|---|---|
| reference (`TUROK_NATIVE=0`) | `(93,77,45)` | |
| native `all` | `(61,49,28)` | `M101` wins the tie |
| native `all` `SKIPMESH=101` | `(47,47,36)` | torch gone, world shows |
| native `all` `SKIPMESH=101,152` | `(67,81,101)` | sky only |
| native `all` `ONLYMESH=101` | `(93,77,45)` | **NOT a control** (§5) |

## 6. Next step (named, not argued)

The missing additive term is a **draw that the reference emits and the native arm does not**. Two cheap
separations with instruments already in the tree:

1. Count the reference's draws in the `e3f517ff`/torch material family vs the native arm's over the whole
   `particles` frame (`TUROK_GBI_WATCH` gives one pixel; `TUROK_NATIVE_MESHLOG=-1` + `TUROK_GBI_TEXCEN`
   give the population). If the reference has *two* torch passes and native has one, the defect is an S2
   pass-emission gap, not S8.
2. If the populations match, `M101`'s **combiner** (`cc=6`) is the suspect: decode `cc=6` against the 35-row
   table (`src/PR/tengine/geometry.c:623`) and check whether the native mapping drops the second cycle.
   `env=ffffffff` vs the reference's `env=ffffff64` is the one field already known to differ and a
   2-cycle combiner reads `env` — verify it is not the alpha input to the missing pass.

Either way this is an **S2 material/pass** question. S8 needs no change to become visible, which is the
same conclusion iter 77 reached by a different route — but now with the owning draw named.

## Applies to

P3 (still partial: this rules out quantisation and names the owning draw), S2 (a two-pass material's
second pass is absent), S8 (seam submission vindicated, sole-ownership claim retracted), and the
ONLYMESH/SKIPMESH probes themselves (**handle ablation is only valid within one handle-allocation order**).
Cross-project pattern applied: `30-architecture/patterns/absence-must-not-read-as-zero.md` — a *missing
draw* and a *draw that renders nothing* are indistinguishable in a pixel diff, which is why the additive
arithmetic `(61,49,28)+(32,28,17)=(93,77,45)` had to be done before the phrase "missing pass" was allowed.
