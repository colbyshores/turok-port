---
title: "P3 residual: RETRACTED the lens-flare attribution — the 5 blobs are the S8 particle billboards, submitted by the native arm but depth-COMPARED there and not in the reference"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, p3, s8, texrect-census, pixel-watch]
---
# P3 residual: the blobs are S8 particles, and the native arm depth-COMPARES them where the reference does not

> **★★ PARTIALLY RETRACTED (iter 77) — the §4 mechanism is refuted by measurement; the blob attribution
> stands.** `0xc8112478 & 0x10 = 0x10` and `& 0x20 = 0x20`, so the reference's covering batch DOES run
> `Z_CMP`/`Z_UPD` (→ `GL_LEQUAL` + depth write, `lib/ultralib/include/PR/gbi.h:655`); it is not `GL_ALWAYS`. The particles fail on a
> depth **TIE** against an S2 world mesh, and they paint the reference's exact colour when that mesh is ablated
> (`TUROK_NATIVE_ONLYMESH=101` → `(93,77,45)` vs `(61,49,28)`). See
> [p3-particles-paint-once-the-world-is-out-of-the-way.md](p3-particles-paint-once-the-world-is-out-of-the-way.md).

## What this turn did

It ran the two measurements `p3-particle-scene-lands-and-the-residual-is-a-flare-ghost-chain.md`
asked for ("count whether the quads are submitted at all … because both branches of the logic that
would explain it — 'the quads are never built' vs 'the quads are built and dropped' — are
distinguishable by a count and not by argument"), and the count **retired that finding's
attribution**.

## 1. The lens-flare attribution is WRONG — retracted

New env-gated probe: `TUROK_GBI_TEXRECT=<n>|<a>-<b>|1`
(`port/fast3d/gfx_pc.cpp`, `gb_texrect_probe()`, called from `gfx_dp_texture_rectangle`; per-frame
totals from `gfx_end_frame`, printed even when zero). The `particles` scene, frame 200, 640×480:

| arm | rects at frame 200 | bilerp | envA=24 |
|---|---|---|---|
| reference (`TUROK_NATIVE=0`) | 8 | **0** | **0** |
| native (`TUROK_NATIVE=all`) | 8 | **0** | **0** |

The two lists are **byte-identical** (`diff` → IDENTICAL). All eight are HUD rects: point-filtered
(`lin=0`), `envA=255`, `fmt=0 siz=2` (RGBA/16b), at the bottom-left health cluster
(`18,204..50,226`, `39,204..71,224`, three `16x11` digits) and the top-right air bar
(`280,16..312,39`, `272,24..288,35`).

So in **both** arms `COnScreen__DrawLensFlare` (`src/PR/tengine/onscrn.c:1300`) drew **nothing** on
this frame. Its own tell would have been unmissable: it sets `gDPSetEnvColor(..., alpha[cnt]*Opacity)`
with `alpha[] = 24` (`onscrn.c:1312`) and `gDPSetTextureFilter(G_TF_BILERP)` (`:1322`), i.e. the only
bilerp / `envA=24` rects Turok can emit. Zero of those exist. The five blobs are therefore **not**
the flare ghost chain, and P3's residual is not S10/S12 territory. (Whether the flare path is live at
all is a separate question — see §5.)

## 2. What the blobs actually are: the S8 particle billboards

`TUROK_GBI_WATCH=320,116 TUROK_GBI_WATCH_FRAME=200` (the interpreter-arm pixel watch,
`port/fast3d/gfx_opengl.cpp:962`) on the **reference** arm names the covering draw at the centre of
the second blob:

```
#2 flush tris=8 cover=1 t2[z=419.880179678 z24=2749452752 ... depth=0.991939425] -> (93,77,45,255)
   mat cc=d000d00001088000 cm=001ff1fffef93fff cyc=1 rm=c8112478 geo=00072205
       prim=e3f517ff env=ffffff64 tex=3fdf5279 32x32 fmt=0200 bytes=512
```

`fmt=0200` = `fmt 2 (CI) / siz 0 (4b)` → a **32×32 CI4 sprite of 512 bytes**, not a `C16BitGraphic`
(those are `fmt=0 siz=2`, per §1). `(93,77,45)` is one of the five warm values the earlier finding
tabulated. Eight triangles = four 2-triangle billboards, i.e. the S8 particle draw batched by the
interpreter.

## 3. The native arm SUBMITS them and none of them paints

`TUROK_NATIVE_WATCH=320,116` (the native pixel watch, `port/src/tgfx_gl.c:1662`) on the native arm
logs **20+** dynamic draws that cover the pixel — all `D-1`, `cc=29 rm=13`, exactly the S8 particle
material — and every one of them ends `was -> (61,49,28,255)`, i.e. the pixel is *unchanged* by all
of them. Same depth reported in both arms (`z=0.991939`, ref `depth=0.991939425`). The draws reach
the GPU with the right texture (32×32/64×64 sprites, hashes logged), the right blend
(`glf=0x201` → `GL_BLEND` on) and the right z. They are **built and dropped**, not "never built".

## 4. The mechanism the two states name: a depth COMPARE the reference does not perform

Every logged dynamic draw reports `dst=1,0,1,0,2` — `test=1, update=0, **compare=1**,
src_prim=0, zmode=2`. Apply the interpreter's *own* decision function
(`gfx_pc.cpp:1769-1776`) to the reference's measured batch state (`rm=c8112478`,
`geo=00072205`, `cyc=1`):

| term | formula | reference | native |
|---|---|---|---|
| `test` | `(geo & G_ZBUFFER) && 2cycle` | **1** | 1 |
| `update` | `rm & Z_UPD` (0x20) | **0** | 0 |
| `compare` | `rm & Z_CMP` (0x10) | **0** | **1** |
| `zmode` | `rm & ZMODE_DEC` | `ZMODE_INTER` (0x400) | INTER |

`0xc8112478 & 0x10 == 0` → the reference runs these billboards with depth test ON but **no depth
compare** (`gfx_opengl_set_depth_mode` `:805` takes the `else` arm → `GL_ALWAYS`, `:799-832`), which
is why an alpha blend at the *same depth as the world* paints over it. The native replay instead
supplies `compare=1` and therefore `GL_LESS`/`GL_LEQUAL` — and since the billboards sit at
`0.991939` against a world surface the native arm puts at the same/nearer depth, all 20 are rejected.

Why the native number is the *stale* one: `tgfx_draw_dyn_mvp` (`port/src/tgfx_gl.c:2342`) calls `tgfx_bind_material(mat)` → `apply_render_state(mat->key.render)`,
which sets `glEnable(GL_DEPTH_TEST)`/depth-mask but **never the compare function**, then
`apply_depth_state()` (`:2343`) applies the interpreter state *published at the marker* — the state
of whatever batch happened to precede the marker (the world's), not the state of the particle draw
the record replaces. `TGfxMaterial`/the staged record (`tgfx_native_stage_dyn`,
`port/src/tgfx_common.c:742`) carries `mesh/mat/dyn/ndyn/prim` and **no depth state**, so the
information is not available at replay.

This is the same *class* as the S7 finding already recorded for the static path ("a native object
must leave the state its display list left"), one level down: the dynamic record must carry the
depth state its own draw would have set.

## Evidence

- Census: `TUROK_GBI_TEXRECT=200` + the `particles` scene env (`TUROK_WARP=0 TUROK_FAKEINPUT=5`,
  640×480, frame 200) in both arms → 8/8 rects, `bilerp=0`, `envA24=0`, `diff` of the two logs
  empty.
- Reference owner: `TUROK_GBI_WATCH=320,116 TUROK_GBI_WATCH_FRAME=200` → the `#2` row in §2.
- Native owner: `TUROK_NATIVE_WATCH=320,116 TUROK_NATIVE_WATCH_FRAME=200 TUROK_NATIVE_DYNLOG=1` →
  20+ `D-1 cc=29 rm=13 … was -> (61,49,28,255)` rows in §3.
- Depth decode: `gfx_compute_depth_state` (`port/fast3d/gfx_pc.cpp:1769-1776`) +
  `gfx_opengl_set_depth_mode` (`port/fast3d/gfx_opengl.cpp:799-832`).
- Gate unchanged by this turn: the probe is read-only, env-gated, and the `particles` scene still
  measures `mae 1.48 / bad_pct 0.5804 %` (FAIL on `bad_pct` only).

## Retracted / not claimed

- **Retracted:** the earlier claim that the five blobs are `COnScreen__DrawParticleLensFlares`' ghost
  chain, and the inference that the residual is S10/S12 work. §1 measures both arms emitting zero
  flare rects.
- **Not claimed:** that the depth-compare divergence is a *complete* explanation of the blob
  residual. It is consistent with every logged row (all 20 rejected, all at a depth that ties the
  world) but it has not been tested by changing it. The next step is a one-line experiment, not an
  argument: carry the per-record depth state (`tgfx_native_stage_dyn` gains a `depth` field; the
  seam snapshots `gfx_compute_depth_state()` at emit time; `apply_depth_state()` uses it for that
  record) and re-measure — if the blobs appear, this is the cause; if they do not, the residual is
  inside the particle draw's own combine/shade and §3's "unchanged pixel" needs a `glReadPixels`
  after each `D` draw with depth writes forced on.
- The remaining 42 % of the failing population is the ordinary world-shading residual every scene
  carries (unchanged by this turn).

## 5. Side observation worth recording

`COnScreen__DrawParticleLensFlares` iterates `m_ParticleSystem.m_pDrawHead` looking for
`PARTICLE_BEHAVIOR_HASLENSFLARE`. On this scene it draws nothing, so either no live particle carries
that flag here or the view-volume gate rejects all of them. That is *fine* — but it means the
"sun flare" golden scene (`sun|60|120|… TUROK_QA_SUN=1`) is currently the only oracle for any flare
code at all, and `COnScreen__DrawSunLensFlare` is **commented out** at `onscrn.c:1191`. So the flare
chain has no live oracle in the scene set. Worth a scene before S12 is claimed, not before.

## Applies to

P3 (this measurement — the gate is now attributable to S8), S8 (the seam that drops the draws; the
fix direction above), S10/S12 (**not** implicated by this residual, contrary to the retracted
attribution). Cross-project pattern applied:
`30-architecture/patterns/absence-must-not-read-as-zero.md` in both directions — the census prints
`bilerp=0` explicitly rather than omitting the line, which is what let it kill the flare hypothesis
instead of leaving it un-falsified.
