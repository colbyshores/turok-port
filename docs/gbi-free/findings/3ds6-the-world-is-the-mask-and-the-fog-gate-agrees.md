---
title: "3DS-6 — the world IS the mask (arm B has no in-frame reference for it), and the fog-channel gate is proved to agree"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
iteration: 161
confidence: high
project: turok
tags: [gbi-free, 3ds, citro3d, native-draw, parity, 3ds-6, fog, population, arm-identity, metric]
---

# 3DS-6 — the world is the mask, and the fog gate agrees

**Box NOT ticked** (`mae 6.0475 / bad_pct 27.3875 %`, unchanged). Two things closed by measurement and
one structural fact established that changes how every remaining 3DS-6 number must be read.

Iter 160 §7 named a probe: *dump, per texture object, the filter/wrap/maxLevel the Fast3D arm believes it
set beside the value the object actually holds, for the sky's texture* — on the theory that the native and
Fast3D arms share a `C3D_Tex` object. That theory is **dead in code, before spending a boot**: the native
backend owns its own texture array (`s_textures`, `port/src/tgfx_c3d.c:101`, filled by
`c3d_tex_upload` at `:724` (its sampler policy at `:806-812`) and handed out by
`tgfx_c3d_tex_gpu` at `:951`), while the Fast3D arm binds
from its own pool (`sTexPool[...]`, `port/fast3d/gfx_citro3d.cpp:2782`). Two different `C3D_Tex`
allocations cannot leak a param word into each other, and the Fast3D arm re-binds unconditionally on every
draw anyway. The candidate that replaced it — *do the two arms agree on which draws get a per-vertex fog
factor and which get a per-draw one?* — is the audit iter 139 §5 named and no iteration had run.

## 1. The instrument: the second arm's own decision, counted

`natfogc` has always printed the **native planner's** fog-channel population; nothing ever printed what the
Fast3D 3DS backend decided for *its* draws. `gfx_citro3d_fog_population` / `_reset`
([`port/fast3d/gfx_citro3d.cpp:372-384`](../../../port/fast3d/gfx_citro3d.cpp)) count
`perDrawFog` / `perVertexFog` / hardware-FogLut at the one place those cmd fields are set
([`:2364-2372`](../../../port/fast3d/gfx_citro3d.cpp)), and the census prints the pair side by side
([`port/src/tgfx_c3d.c:3725`](../../../port/src/tgfx_c3d.c) for `natfogc`, `:3740` for `natfogref`). Both
are cleared at the same frame boundary ([`port/src/tgfx_c3d.c:2617`](../../../port/src/tgfx_c3d.c)), so the
two lines always describe one frame.

**Neutrality asserted before anything is concluded**: arm B's capture is `cmp`-identical to iter 160's
(`9a9100fa…`, `mae 6.0475`, `bad_pct 27.3875 %`) and arm A's is `cmp`-identical to `iter130_A.ppm`
(`d1faf4ce…`) — after a **full rebuild**, which also re-proves the frame lock across a recompile.

## 2. The structural fact: arm B's world is the mask, so the reference for it does not exist

One boot, `native s1,s2,s3,s4,s5,s7`, `warp 2000`, `capture_frame 300`, `debug 1`:

```
[tgfx3ds] natfogc   f=300 pervertex=32 perdraw=0 off=0 pre=32 fscale=100 of 32 native draws
[tgfx3ds] natfogref f=300 pervertex=0  perdraw=0 hw=2 fogged=2 of 8 fast3d cmds
```

**The native arm draws 32 draws and the Fast3D arm records 8 in the same frame.** The mask covers the
entire world (`natdraw`'s `cc=12`/`cc=13` sections, the `bandd` owner census), so the 8 remaining cmds are
the sky, HUD/2D and the effect passes — content that is Fast3D in **both** arms.

That re-reads two earlier results:

* the interior region's `mae 1.32` / `eq 58.7 %` is not evidence that "the native path is nearly right
  there" — it is content the two arms render with **the same code**. The only region where the arms are
  actually compared on different code is where a native draw is on screen.
* iter 160 §5's lead ("the sky seam is not in the mask, so a `mae 9.04` top band cannot be a native shading
  rule") is **wrong on its premise**. The top band's *sky* is Fast3D in both arms, but the world geometry
  in it is native; a `CLD_SURF` sky composited over a differently-rendered world changes the composite
  without the sky draw differing. The top band is a world difference seen through translucent sky, not
  evidence of a non-native defect.

Corollary for the metric, worth stating because it bounds what any 3DS-6 `mae` can mean: **arm B has no
in-frame reference for the 32 draws that carry the residual.** Every per-draw attribution must come from
the native side alone (`--owner`, `bandd`, `patchc`), and the reference can only ever be the *other build's
pixels*.

## 3. The fog-channel gate is proved to agree — the native set is a superset, and it is empty

The native planner selects the per-draw channel when

```
c3d_sel_rgb_uses_shade_alpha(sel) || (c3d_plan_alpha_consumed(p) && c3d_sel_alpha_uses_shade(sel))
```

([`port/src/tgfx_c3d.c:1619-1622`](../../../port/src/tgfx_c3d.c), with the three predicates at `:1373`,
`:1345` and `:1391`). The arm it is measured against selects the per-draw channel when

```
alphaUsed && alphaUsesShade
```

with `alphaUsed = stUseAlpha || opt_texture_edge || opt_alpha_threshold`
([`port/fast3d/gfx_citro3d.cpp:2219-2226`](../../../port/fast3d/gfx_citro3d.cpp)).

The reference's condition is `alphaUsed && alphaUsesShade`; the native's is that **plus** a disjunct.
So the native's per-draw set is a strict superset of the reference's. The measurement says the native set
is **empty on this frame** (`perdraw=0 of 32`), therefore the reference's set is empty too, therefore both
arms fog every world draw **per-vertex**. No boot on arm A is needed to close this: the superset relation
makes an empty native population a proof for the reference population.

**Retired:** the fog-channel gate as a divergence. Also recorded, so it is not misread later: the Fast3D
arm's two fogged draws land in the **`hw` class** (`hw=2`, the legacy f24 FogLut fallback path,
`port/fast3d/gfx_citro3d.cpp:2684`), i.e. the residual banding class — but those two draws are Fast3D in
both arms, so this is a statement about the reference's own non-world content, not a parity divergence.

## 4. The mip chain improves all four regions by the same 2-3 %, so it is not the edge mechanism

Iter 158 measured the `nativemip` effect size on the whole frame and iter 151 on the weapon rect; neither
scored it on the four-region partition the residual is actually described with. Done offline, on the
pair iter 151 already captured (`iter151_B.ppm` = `nativemip 0`, `iter151_mip1.ppm` = `nativemip 1`, both
against `iter130_A.ppm`), so no boot was spent:

| region (capture px `x0,y0,x1,y1`) | n | `mae` mip0 | `mae` mip1 | Δ |
|---|---|---|---|---|
| stripe `0,40,96,280` (near ground) | 23 040 | 8.06 | **7.79** | −3.4 % |
| interior `96,40,240,280` (sky/horizon) | 34 560 | 1.32 | **1.27** | −3.8 % |
| top band `0,0,240,40` | 9 600 | 9.04 | **8.93** | −1.2 % |
| bottom band `0,280,240,400` | 28 800 | 9.11 | **8.99** | −1.3 % |

Uniform to within the noise of a per-region `mae` ⇒ the chain is a **frame-wide** correction, not a
region-specific mechanism, which is what a retraction of the "minification at the frame edges" reading
needs. It also re-scopes iter 158: the mip family was retired there for the *48-px rect* whose owners are
`mip=0`; here it is retired for the **whole frame**, so it cannot be offered again as an edge explanation.

## 5. What the residual is, restated once more with the population attached

* Everything the two arms render with the **same** code is exact: interior `1.32`, and within it a
  144×160-px block at 83 % bit-identical (iter 151).
* Everything the native path draws is where all of the error is: stripe 8.06 over 24 % of the frame,
  top band 9.04 over 10 %, bottom band 9.11 over 30 %.
* Those three regions' means move by only +0.8…+4.0 luma while their luma `sd` falls 4-14 %
  (10.8→10.1, 13.6→11.7, 16.9→15.2) — a mix-shaped, contrast-losing residual, and the near-ground stripe is
  the largest mean move.
* Every named mechanism for it is now retired with an arm: wrap (130), viewport/scissor (132), cull (133),
  draw owner (134), TEV stage (143), fog channel (139 + here), fog placement (140), fog magnitude (153),
  mip chain (135/144/158 + here), shade lane (152), armour/texedge cutoff (160), light set (156),
  cover set (154/157).

## 6. Rules this iteration re-confirms

* **A hypothesis can die in the code.** iter 160 §5's lead rested on "the arms share a `C3D_Tex`"; two
  separate allocations settle it in one grep, and a boot spent on it would have produced a null result that
  looked like evidence.
* **A superset relation plus an empty population is a proof for the subset.** The fog gate did not need the
  other arm's numbers; it needed the rule's direction and one counted population.
* **Say what population an arm can even compare.** "The interior is nearly exact" was being read as a
  quality statement about the native path; it is a statement that the interior is not native in either arm.
  A parity metric computed over a frame where the two builds render *disjoint sets of draws* has to be
  decomposed by population before any of it is attributed.

## 7. Next unit (named, one boot)

The residual belongs entirely to the 32 native world draws, and the fog is now the one term with a
*contradictory* pair of measurements on those draws: `nativefog 0` improved the weapon band
(10.77 → 9.68, iter 139 §3) while a uniform ×0.85 factor scale made every region **worse** (iter 153 §3,
and stripe 8.06 → 8.16 reproduced here). A stage whose *presence* hurts and whose *magnitude* wants to grow
is not a factor error — it is a stage whose output the chain after it treats differently, i.e. a **stage
position** question. One boot, arm B, `nativefog 0`, scored on the **four named regions** (never run: iter
139 scored the whole frame and the weapon band only): if the stripe's `mae` falls with the stage removed,
the fog stage's *placement* in the chain is the mechanism on the world population and
`nativefogpre` (`port/src/config.c`, the existing lever that moves the stage before the combiner) is the
arm that tests it; if the stripe's `mae` rises, the stage is required and the residual is downstream of it
after all — and then the only un-ablated term left on these draws is the vertex-stage lighting
arithmetic's effect on the *world* materials rather than the four weapon materials.
