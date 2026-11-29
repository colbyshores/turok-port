# `map` residual: 80 % of the gate's population is 1-px-wide structure, and the compact interior share is ONE depth-identical draw pair whose only differing published field is env alpha

- status: **active** (iter 73) — two **new measurements**, no rendering change. The first decomposes the
  `map` failure by *shape*; the second is the first **both-arms, same-pixel, same-surface** material diff
  (all earlier pixel readings compared an observation against an inference). Neither moves the gate:
  `mae 0.90`, `bad_pct 0.9753 %` — still the only FAILing scene.
- date: 2026-12-01 (iter 73)
- seams: S1/S2 (mesh + material) — the residual itself; the instruments are S1/S2 + the GBI arm
- continues (iter 72) ← `p1-map-residual-refuted-shade-and-lit-flag-uv-quant-now-default-on.md`
- patterns: vault `30-architecture/patterns/a-residual-is-unstructured-only-until-joined-to-a-tag.md`
  (§2 adds a *geometric* tag — erode the difference mask — which is cheaper than any code instrument and
  splits the population in one line); `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-
  unless-the-arms-render-differently.md` (§4: the two arms DO paint this pixel, so the 0.57× reading is
  load-bearing); `30-architecture/patterns/a-negative-result-must-name-where-it-did-not-look.md` (§5).

## 1. Shape, not shading: the gate's population is dominated by 1-px boundaries

Computed from the archived pair `docs/gbi-free/ab/png/map-{ref,native}.png` (the iter-72 `mask=all` run,
frame 200, 640x480) with a single 3x3 min-filter:

| threshold | px | % frame | px after 1-px erosion | share that is thin | 8-conn components |
|---|---|---|---|---|---|
| `>10/255` | 6526 | 2.1243 % | 1042 | **84.0 % thin** | 870 |
| `>26/255` (what the tool really gates on — iter 71 §Addendum) | 2883 | 0.9385 % | 583 | **79.8 % thin** | 748 |

So ~0.75 of the 0.94 percentage points is **one-pixel-wide structure** — the classic signature of two
rasterisations that agree on every surface but disagree on *which* fragment wins at a shared boundary
(and on the last-pixel coverage of an alpha-tested cutout). No combiner, texel, or shade model can remove
that class; it needs identical rasterisation, which two independent projections cannot promise at every
edge. **The interior share — the part a shading fix could move — is 583 px = 0.19 % of the frame.**

This is the first time the `map` residual has been split this way. It re-frames the acceptance question:
iter 70/71/72 hunted a *shading* defect that at most owns 20 % of the population, and the three largest
compact components of that 20 % are the ones §3 finally identifies.

## 2. The instrument asymmetry is now closed for this pixel

Both watches were armed at the same pixel on the same binary (`/tmp/turok_ralph/turok`, `GFX=egl`,
`TUROK_WARP=0 TUROK_FAKEINPUT=10`, capture frame 200, `TUROK_MAX_FRAMES=240`), one arm each:

```
TUROK_NATIVE=all  TUROK_NATIVE_WATCH=320,385     -> [watch]      port/src/tgfx_gl.c:1653
TUROK_NATIVE=0    TUROK_GBI_WATCH=320,385        -> [gbiwatch]   port/fast3d/gfx_opengl.cpp:923
```

Reference arm (`TUROK_NATIVE=0`), pixel `(320,385)`:

| flush | tris | covering tri depth (float) | material | leaves |
|---|---|---|---|---|
| #0 | 2 | `z=-1.0` | `cm=001ff1fffef9e4f1` | `(20,24,23)` |
| #1 | 36 | `0.995616555` (`z24=3051346834`) | `prim=000000ff env=ffffff64 tex=fmt 0002 32x32` | **`(106,90,62)`** |
| #2 | 9 | `0.995311439` | `prim=ffffff96` (α 150), 16x16 IA16 | unchanged |

Native arm (`TUROK_NATIVE=all`), same pixel:

| # | draw | depth | material | leaves |
|---|---|---|---|---|
| 0 | `M97` | `1.0` | `cc=13 rm=9 fl=5 tex=47 (64x16)` | `(20,25,23)` |
| 1 | `M152` | `0.995617` | `cc=12 rm=9 fl=5 prim=000000ff **env=ffffffff** tex=8 (32x32)` | **`(62,51,34)`** |
| 2 | `M101` | `0.995311` | `cc=6 rm=8 fl=0xf prim=e3f517ff tex=51 (32x32)` | unchanged |

`M97` ↔ reference flush #0 agree to Δ≤1 (`20,25,23` vs `20,24,23`), and the two middle draws agree on the
**depth to six digits** and on `prim=000000ff`. They disagree on the colour by a near-constant factor:
`106/62 = 1.71`, `90/51 = 1.76`, `62/34 = 1.82` — i.e. reference ≈ 1.76 × native, which is *not* the
`0.466·ref + 23.2` affine iter 71 refuted and not a uniform scalar either, but it is the closest thing to
one measured so far.

## 3. What is left in the suspect set

Every published material field for that draw now agrees between the arms **except two**:

1. **`env` alpha**: reference `0x64` (100), native `0xff` (255). RGB `env` is white in both. An alpha-only
   `env` difference cannot move RGB through the cycle-1 RGB mux, but it *does* move the combiner's output
   alpha, which then feeds the blend — so it is not yet excluded, only bounded (`cc=12`, `rm=9`
   `port/src/tgfx_gl.c:1106-1170` — this render mode keeps blending on).
2. **The combiner decode itself**: the two arms' ids share no key space (native prints Turok's
   `G_CC_*` mode id `cc=12`, `src/PR/tengine/geometry.c:623`; the reference prints the packed word
   `rdp.combine_mode` `port/fast3d/gfx_pc.cpp:512`). Until one is decoded into the other they cannot be
   compared — this is the same blocker iter 71 hit and iter 72 named.

Both remaining suspects are *shade-adjacent but not shade*: the iter-72 refutations (lit flag forced either
way → `mae 11.87 / 1.58`; shade gain `1.15 → 1.01`, `1.28 → 1.09`) stand, because a constant gain on
`v_color` would have produced the 1.76× here and did not.

**Also recorded so it is not re-derived:** iter 69's fog-factor suspicion is *not* revived by this pixel.
The reference's printed `fogByte` range is the min/max over the **last triangle of the batch**, not the
covering one — `gfx_sp_tri1` resets it per triangle (`port/fast3d/gfx_pc.cpp:2064`) and `gfx_sp_tri1`'s
vertex loop accumulates only `v_arr[0..2]` (`:2180-2182`), while the flush publishes whatever the last tri
left. So a `fogByte=23..37` next to a `0.99562` covering depth is an artefact of the probe's granularity,
not a fog inconsistency. (That cost one wrong turn this turn; the granularity is now documented.)

## 4. Next probe (named, not started)

Publish the **shade** (`loaded_vertices[i].color`, the RSP's lit/unlit `SHADE`) at a point *inside* the
covering triangle, on both arms, exactly as the fog probe did (`port/fast3d/gfx_pc.cpp:2181` accumulates
`v_arr[i]->fog`; add `v_arr[i]->color` beside it and print it in the `[gbiwatch]` material line,
`port/fast3d/gfx_opengl.cpp:1010`), and print the native shader's `v_color` for the same draw. If the two
shades are equal, the 1.76× lives in the texel sample or the combiner and the combiner-word decode becomes
mandatory; if they differ, the lighting path is the defect and it is class-scoped to
`fl & TGFX_MF_LIGHTING` draws. One run per arm decides which half of the remaining suspect set survives.

## 5. Where it did not look

- One scene (`map`), one frame (200), one pixel (`320,385`) plus the archived pair for the shape census.
  `w6000` is the second-worst scene (`bad_pct 0.4255 %`) and has **not** been shape-censused — if its
  population is also 80 % thin, the same re-framing applies there and the two scenes should be decided
  together.
- The 3DS arm was not run: `mandarine` is offscreen-only here and every 3DS number is HLE, which cannot
  resolve rasterisation-edge parity anyway.
- The `env`-alpha difference in §3 is *printed*, not explained: no probe yet shows where the native
  material gets `env.a=255` and the reference gets `100` for the same section. That is a two-line
  follow-up (`turok_material_from_section`, `src/PR/tengine/geometry.c`, vs the DL's `gDPSetEnvColor`).
