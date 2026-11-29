# P1 `map` residual: the TEX_EDGE threshold is NOT the disagreement — the alpha fed to it is

**Iteration 91.** Status: measurement + one env-gated lever landed (default behaviour byte-identical).
The `map` scene is the last A/B failure (mae 0.77 / **0.6781 %** visible coverage vs a 0.5 % gate).

---

## 1. What the two-arm pixel probe says about (183,18)

`TUROK_GBI_WATCH=183,18 TUROK_GBI_WATCH_FRAME=199` and
`TUROK_NATIVE_WATCH=183,18 TUROK_NATIVE_WATCH_FRAME=199`, same scene/env as the gate
(`TUROK_WARP=0 TUROK_FAKEINPUT=10`, 640x480, `TUROK_TICK_FPS=0 TUROK_FPS=0`, capture frame 199).

Reference arm (last covering draw in the frame):

```
[gbiwatch] #1 flush tris=23 ... t8[z=1213.795453886 z24=3184238111
    l=0.1902/0.2363/0.5734 uv=1.519295,-3.253173
    ndc=(-0.4087,1.1402)(-0.4665,0.9033)(-0.4160,0.8589)] depth=0.997987390 -> (102,108,119,255)
[gbiwatch]   mat cc=1000020d0000818a rm=c8112438 geo=00012205 prim=000000ff tex=4028b360 32x32 ...
```

`geo=0x00012205` contains **G_TEXTURE_GEN** and the sample is a fogged grey-blue — a distant
reflection-mapped world surface.

Native arm:

```
[watch] #1 M159 cc=13 rm=6 cyc=1 prim=000000ff env=ffffffff fl=00000431 tex=77(64x64 ...)
[watch]   cover M159 t3 k=clip n=24 z=864.869921972 z24=1625206739 l=0.1225/0.5050/0.3726
          uv=0.882387,0.515587 ndc=(-0.3624,0.9882)(-0.4259,0.8876)(-0.4486,0.9493)
```

`fl=0x431` = `TGFX_MF_FOG | CLAMP_S | CLAMP_T | ALPHA_MASK`, `rm=6` = `TGFX_RM_FOG_SHADE_A_TEX_EDGE`.

**The decisive fact is the ordering, not the colour.** The native cutout fragment is at
z24 = 1625206739, the reference's surviving surface at z24 = 3184238111 — the cutout is *nearer by
0.36 of the whole depth range*. A depth test can never replace a nearer fragment with a farther one,
so if the reference had rasterised that cutout fragment with any surviving alpha it would hold the
cutout colour. It holds the far surface instead ⇒ **the reference DISCARDED the fragment.** That
is the TEX_EDGE / alpha-threshold rule, and it is the one thing the two arms can legitimately
disagree about here (both arms consume the same staged vertices: native `ndc` triangle
(-0.3624,0.9882)(-0.4259,0.8876)(-0.4486,0.9493) brackets the pixel exactly as the reference's
frame does).

Two hypotheses follow, and they need opposite fixes:

1. the **threshold value** differs (reference 0.19, ours something else) — a one-constant bug;
2. the **alpha value** differs (same rule, different `c.a` at the cutout edge) — a texel/mip/filter
   question, i.e. the *same* family iter 88 opened with the texgen uv floor.

## 2. Hypothesis 1 measured and falsified — with a curve, not a point

`TUROK_NATIVE_EDGEREF=<float>` was added (`port/src/tgfx_gl.c`, `native_edge_ref()`) so the
threshold is a uniform instead of the reference's hard-coded `0.19`. Default = 0.19, so the shipped
path is unchanged.

| `TUROK_NATIVE_EDGEREF` | `map` mae | `map` bad_pct | `w0` bad_pct |
|---|---|---|---|
| 0.0   | 1.05 | 1.3867 % | 0.4665 % |
| 0.08  | 0.86 | 0.9303 % | 0.2461 % |
| **0.19 (reference)** | **0.77** | **0.6781 %** | **0.1895 %** |
| 0.5   | 1.27 | 1.4017 % | – |
| 0.9   | 1.68 | 2.7949 % | – |

The curve is monotone away from 0.19 on **both** sides, i.e. the reference's own constant is the
optimum: lowering it keeps extra cutout fragments that the reference discards, raising it discards
foliage the reference keeps. **The rule and its threshold match.** Hypothesis 1 is dead.

Therefore the residual is hypothesis 2: on some cutout edges our `c.a` lands on the other side of
0.19 from the reference's. That is exactly the population iter 73 measured — **80 % of the failing
pixels are one-pixel-wide edges** — and it is consistent with §1: a single edge pixel whose alpha is
just above/below the cutoff, not a whole surface.

## 3. Where that leaves the fix (next probes, in order)

* The alpha at such a fragment is `TEXEL0.a` (these are `cc=13` `G_CC_ROB_LIGHTED_TEXTURE`, whose
  alpha row is `TEXEL0`), so the two arms differ in the **sampled texel**, i.e. mip level, filter
  kernel or the half-texel bias — not in the combiner. Instrument: print `c.a` at the watched pixel
  on both arms (one extra readback of the shader's own value on the native side; the reference needs
  the gbiwatch to also report the fragment alpha).
* A mip difference is testable without new code: the native path binds with the sampler's default
  mip filtering; forcing `GL_NEAREST_MIPMAP_OFF` (a lever that already exists —
  `TUROK_NATIVE_HUDPOINT` covers the 2-D path only) on world draws for one capture would move the
  whole edge population at once, which the gate can see.
* Only if both are excluded does the cutout **geometry** itself (fan boundaries) become the suspect.

## Lessons

1. **A nearer-fragment/farther-fragment pair is a proof of a DISCARD, not of a depth tie.** The
   residual at (183,18) had been read for three iterations as "which surface wins"; the depth
   ordering shows the nearer one never painted, which only an alpha/coverage rule can do.
2. **Turn a suspected constant into a swept lever, not a debated value.** One lever produced a
   5-point curve in five captures and closed the hypothesis outright; arguing about 0.19 vs 0.2
   would have produced another iteration of prose.
3. **A lever whose optimum sits exactly on the reference's constant is a positive result** — it
   says the rule is right and moves the search to the rule's *input*.
