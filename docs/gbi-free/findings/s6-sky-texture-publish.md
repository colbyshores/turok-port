---
title: "The S6 native sky was staged without a texture — the texture publish is gated on S2, so a non-S2 arm binds TGFX_NULL"
type: finding
status: active
created: 2026-11-28
updated: 2026-11-28
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# The S6 native sky was staged without a texture — the texture publish is gated on S2

## Finding
`CTextureLoader__LoadTexture` publishes the native PGU texture handle into the global
`g_turok_native_tex`, and the S6 sky consumer (`CScene__DrawSky`) builds its `TGfxMaterial` from that
handle. But the publish sat inside `if (g_turok_native & TGFX_SEAM_S2)` — **only the S2 world seam
armed it**. So the arm iter 36 measured (`--mask s6`, world still on the GBI) staged a sky whose
`mat.tex == TGFX_NULL`:

* the fragment shader substitutes `t0 = vec4(1.0)` when untextured (`port/src/tgfx_gl.c:322`), so
  `G_CC_ROB_PSEUDOCOLOR_SHADEALPHA` (`(ENV-SHADE)*TEXEL0+SHADE`, `a = SHADE.a*TEXEL0.a`,
  `src/PR/tengine/geometry.h:106-108`) collapses to **RGB = ENV** with **alpha = shade.a** — i.e. a
  flat, env-coloured fan carrying the authored `TOP_OPAC(200) → 0` opacity gradient
  (`src/PR/tengine/scene.c` fan verts);
* that is exactly the iter-36 signature: a `-17.7 → 0` gradient across the sky band ("the native sky
  over-paints"), which was attributed to the per-fragment contribution of `cc=32` / `rm=13`.

**The per-fragment attribution was wrong; the observation was not.** The seam was not shading
wrongly — it was drawing an untextured quad, because a *different* seam's flag owned the producer of
its input. Retracting the inference, keeping the measurement (vault:
`30-architecture/patterns/retract-the-inference-not-the-observation.md`).

## Evidence
One instrumented run settled it. New temporary-free census `TUROK_NATIVE_DYNLOG=1`
(`port/src/tgfx_gl.c` `dynlog_draw`, kept) prints, per dynamic draw: material key, the bound
texture's dims + decoded alpha range, the render/depth state actually applied, and the CPU-projected
NDC box + `z/w` range of its vertices.

```
# TUROK_NATIVE=s6        (iter-36 configuration)
[sky]  native fan tris=4 cc=32 rm=13 env=0,0,0
[dyn]  nv=12 tex=0 0x0 texA=-1..-1 shadeA=0..200 cc=32 rm=13 fl=00000000 env=0,0,0,255
       depth=1,0,1,0,2 blend=1 opaque=0 ndc=(-1.05..1.05, 0.49..2269.44) wmin=0.287

# TUROK_NATIVE=s1,s2,s6  (S2 also armed => the publish runs)
[dyn]  nv=12 tex=6 64x64 texA=17..187 shadeA=0..200 cc=32 rm=13 fl=00000000 ...
```

`tex=0` is the whole story: no handle, no texture sample. Note the rest of the draw was already
faithful — `rm=13` → blend on / depth test on / depth mask off, ZMODE `XLU(2)` → `GL_LESS`, exactly
the reference's `RM_ZB_CLD_SURF` (`Z_CMP|IM_RD|CVG_DST_SAVE|FORCE_BL|ZMODE_XLU`,
`lib/ultralib/include/PR/gbi.h:853-855`), and the sky's modelview is the identity so the marker's
live `MP_matrix` is right (the `ndc`/`zw` rows show the fan far outside the frustum, as authored).

Measured at warp 2000 (the only golden scene with a sky), EGL 640x480, frame 120,
`tools/golden_ab.sh --mask s6`, same binary both arms:

| arm | diff_pct | max_delta | mae | sky band (y<240) mae |
|---|---|---|---|---|
| iter 36 (`tex=NULL`) | 24.65 % | 47.59 | 3.71 | 4.86 |
| **this fix** | 23.12 % | **15.11** | **0.77** | 1.55 |

`w0` and `w6000` stay `0.00 / 0.00 / 0.00` (no sky in those levels → the seam is inert, as designed;
the fan is skipped by `REGFLAG_SKY`). The S2 arm is unregressed (`--mask s1,s2 --only w0`:
`mae 4.46 / max_delta 87 / diff_pct 84.59`, identical to the iter-34 baseline).

A reference-side probe (`cn[3] = 0` on the fan, run once and then removed) confirms the reference
sky really does contribute in that band: zeroing it moves the GBI frame by band `mae 2.26`, more
than the 1.55 that remains between the two paths — so the native sky is now closer to the reference
than no sky at all, and what is left is per-fragment detail, not a missing draw.

## Applies to
S6 directly; S8 (particles), S9 (fx) and S10 (HUD) the moment they consume a native texture — they
would have inherited the identical `TGFX_NULL`. Also any GBI-removal port that publishes a
per-frame resource from inside one feature's gate: the defect is that the *consumer set* of a shared
input grows while the *producer's* gate does not.

## Implications
- Landed: `TGFX_SEAM_TEXTURE_USERS` (`port/include/turok_gfx.h`) = `S2|S6|S8|S9|S10`, and
  `CTextureLoader__LoadTexture` now publishes under it (`src/PR/tengine/textload.c`). A new consumer
  adds its bit rather than silently getting `TGFX_NULL`.
- Landed: the consumer refuses to stage an untextured native draw —
  `CScene__DrawSky` clears `skyNative` when `g_turok_native_tex == TGFX_NULL`
  (`src/PR/tengine/scene.c`), so the GBI fan keeps the sky instead of a flat quad. **Every dynamic
  consumer should carry this guard**: `tex == TGFX_NULL` is a legitimate state for an untextured
  material, so it can never be an error worth "just drawing anyway".
- ★ The general rule (vault, the neighbouring case for instrumentation:
  `30-architecture/patterns/a-diagnostics-lifecycle-must-not-depend-on-another-features-gate.md`):
  **a producer's lifecycle must not depend on another feature's consumer gate.** Here the publish
  was data, not a diagnostic, and the "plausible numbers" failure mode was the same — the arm still
  rendered, just wrongly, and the wrongness looked like a combiner bug.
- Open in the S6 box: the residual band `mae 1.55` (per-fragment detail; the coverage-AA modes the
  port cannot reproduce are a candidate, as at iter 17/22); sky scenes beyond w2000 are not in the
  golden set (w3000/w4000/w8000, underwater/ice, the attract stage's scrolling sky); and the row's
  "depth-test off" phrasing is wrong for Turok — the sky is `Z_CMP`-tested against an already-drawn
  world, which is exactly why an untextured fan was so visible.
