---
title: "P3/S8: the particle billboards DO paint — with the reference's exact colour — once the S2 world is suppressed; the rejection is a world-depth TIE, and iter 76's Z_CMP/Z_UPD decode was arithmetically wrong"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p3, s8, s2, depth-tie, pixel-watch, retraction]
---
# P3/S8: the particles paint once the world is out of the way

## 1. The one experiment that settles it

`p3-the-blobs-are-s8-particles-depth-compared-where-the-reference-does-not.md` ended with
"the next step is a one-line experiment, not an argument". The cheapest form of it needs **no code at
all**, because one existing probe already ablates the S2 world: `TUROK_NATIVE_ONLYMESH` (the
per-handle ablation, `port/src/tgfx_common.c:718`) drops every staged mesh while leaving the
`gDPNoOpTag` transport — and therefore every staged **dynamic** draw — intact.

Same binary, same scene (`particles`: `TUROK_WARP=0 TUROK_FAKEINPUT=5`, 640×480, frame 200), pixel
`(320,116)`:

| arm | pixel | provenance |
|---|---|---|
| reference (`TUROK_NATIVE=0`) | **(93,77,45)** | `[gbiwatch] #2 flush tris=8 … -> (93,77,45,255)` |
| native, full frame (`TUROK_NATIVE=all`) | **(61,49,28)** | `[watch] #3.. #25 D-1 … was -> (61,49,28,255)` |
| native, `TUROK_NATIVE_ONLYMESH=101` | **(93,77,45)** | `[watch] #0 D-1 cc=33 rm=13 … init -> (93,77,45,255)` |

So the S8 billboards are **built, textured, combined, blended and coloured correctly**: the first
dynamic draw that covers the pixel (`cc=33 rm=13 prim=ffffffff tex=21(64x64)`) reproduces the
reference's pixel **exactly**, and the remaining 20+ dynamically-drawn sprites leave it untouched in
both configurations (they are the same billboard at later animation frames / other particles).

`(61,49,28) + (32,28,17) = (93,77,45)`: the missing contribution is additive-looking, i.e. exactly
what a small translucent sprite over a world surface looks like.

## 2. Why they are rejected in the full frame — a depth TIE, not a missing compare

The full-frame native watch reports the depth-buffer value at the pixel with every dynamic draw, and
all of them carry the *same* 24-bit code as the covering S2 mesh:

```
[watch] #2 M101 cc=6 rm=8 … z=0.991939 z24=4260347389        <- depth-writing S2 mesh
[watch] #3 D-1 cc=33 rm=13 … z=0.991939 z24=4260347389 (no *z)  <- dyn draw covers, depth unchanged
[watch] #4 D-1 cc=29 rm=13 … z=0.991939 z24=4260347389 (no *z)
…
```

The dynamic draws run `dst=1,0,1,0,2` → `test/update/compare/src_prim/zmode = 1/0/1/0/2`, and
`zmode 2 == TGFX_ZMODE_XLU` (`port/include/turok_gfx.h:321`), which `apply_depth_state`
(`port/src/tgfx_gl.c:700`) maps through its `default:` arm to **`GL_LESS`** — confirmed live by the
probe's `glf=0x201` (`GL_DEPTH_FUNC = GL_LESS`) on every `D` row. A fragment at a depth that *ties*
the stored value therefore fails `GL_LESS` and paints nothing. `GL_LESS` is the faithful mapping
(`gfx_opengl_set_depth_mode`, `port/fast3d/gfx_opengl.cpp:813-822`, uses the same arm for
`ZMODE_OPA`/`ZMODE_XLU`) — so the state is right and the **tie** is the problem.

The reference does not have that tie at this pixel: its world surface there is `depth 0.992718279`
(`[gbiwatch] #1 … depth=0.992718279`) and its particle batch then writes `0.991939425`
(`#2 … depth=0.991939425`), i.e. the sprite is ~13,000 z24 units **in front of** its world. In the
native arm the S2 mesh `M101` already sits *at* the sprite's depth, so the sprite is exactly coplanar
with it and loses.

**Therefore the residual is not "S8 compares depth where the reference does not" — it is "the S2 world
is a measurable step nearer at this pixel than the reference's world is".** The S8 seam is a victim,
not the culprit.

## 3. Retraction — iter 76's depth-state decode was wrong

That finding's table claimed, for the reference batch `rm=0xc8112478`:

| term | claimed | measured (`lib/ultralib/include/PR/gbi.h:655` `Z_CMP 0x10`, `Z_UPD 0x20`, `ZMODE_*` `0x000/0x400/0x800/0xc00`) |
|---|---|---|
| `update = rm & Z_UPD (0x20)` | 0 | `0x2478 & 0x20 = 0x20` → **1** |
| `compare = rm & Z_CMP (0x10)` | 0 | `0x2478 & 0x10 = 0x10` → **1** |
| `zmode` | INTER | INTER (`0x2478 & 0xc00 = 0x400`) → `GL_LEQUAL` |

`0x2478` ends in `0x78 = 0x40|0x20|0x10|0x08`, so both `Z_CMP` and `Z_UPD` are **set**; the reference's
covering batch runs depth test + compare + **write**, exactly as the native world mesh does. The
"reference runs `GL_ALWAYS`" mechanism is refuted by the reference's own logged word, and the proposed
fix (snapshot a per-record depth state) would have changed nothing — the state published at the marker
for those draws is the particle's own `ZMODE_XLU`, which is what a `G_RM_ZB_CLD_SURF` billboard carries
(`lib/ultralib/include/PR/gbi.h:853`).

Two mechanical consequences were also measured this turn:

- `tools/golden_ab.sh --no-build --mask s1,s2 --only particles` gives **`mae 1.48 / bad_pct 0.5788 %`**,
  i.e. statistically identical to `--mask all` (`1.48 / 0.5804 %`). The S8 seam currently moves the
  gate by **nothing** — which is consistent with "every billboard is rejected under the world" and is
  *not* evidence that the seam is correct.
- The probe's `uv=0.00..0.00` on every `D` row is an **instrument artifact** (the UV range is only
  filled for `kind == 'M'`, `port/src/tgfx_gl.c:1698`), not a degenerate-UV defect. Do not read it as
  one.

## 4. Next step (named, not argued)

Attribute `M101` and compare its depth with the reference's covering batch *for the same surface*.
`M101` is an S2 staged mesh (`cc=6 rm=8 fl=0000000f prim=e3f517ff tex=51(32x32)`,
`dst=1,1,1,0,1` = depth test+write+compare, `GL_LEQUAL`) whose 24-bit depth equals the sprite's to the
last bit. Two candidates, both cheap to separate with the instruments already in the tree:

1. `M101` is a surface that the reference draws **farther** (a pre-projection/quantization difference
   in the S2 path — `tgfx_native_quant` bit 4 is ON by default, `port/src/tgfx_gl.c:63-75`); compare
   `TUROK_NATIVE_QUANT=0` against the default at this pixel.
2. `M101` is a **decal/second-pass** draw the reference issues *after* its particles (order, not
   depth); check the reference's flush order for its `e3f517ff` batch relative to the world batch that
   owns the pixel (`gbiwatch` prints flushes in submission order — `#1` world, `#2` sprite).

Whichever it is, the S8 seam needs **no** change to become visible; the residual is an S2 depth/order
divergence that the particles merely expose.

## Applies to

P3 (this measurement), S8 (seam exonerated as a *mechanism*: it renders the reference's colour once
unoccluded), S2 (the actual open question: one mesh's depth/order at one pixel), and the iter-76
finding above (**partially retracted**: the blob attribution stands, the Z_CMP mechanism does not).
Cross-project pattern applied and extended:
`30-architecture/patterns/absence-must-not-read-as-zero.md` — the `--mask s1,s2` number is the
"absence" measurement that showed S8 is currently contributing nothing, and the `ONLYMESH` arm is the
positive control that proves the code path itself is sound.
