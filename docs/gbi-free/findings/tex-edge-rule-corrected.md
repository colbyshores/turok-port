---
title: "TEX_EDGE tests the COMBINER OUTPUT alpha (iter 18's 'raw texel' rule was a misread, and inert)"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, combiner, tex-edge, alpha-test, alpha-compare]
---

# TEX_EDGE tests the COMBINER OUTPUT alpha — and both alpha-coverage rules were inert

## Finding

Two separate things were wrong with the native path's alpha-coverage handling, and one of them
came from a misread of an anchor in a previous iteration.

1. **`CVG_X_ALPHA` / `TEX_EDGE` tests the combiner output, not the raw texel.**
   `docs/gbi-free/findings/tex-edge-rule-and-sky-depth.md` (iter 18) changed the shader from
   `if (c.a > 0.19)` to `if (t0.a > 0.19)`, citing `port/fast3d/gfx_opengl.cpp:524-526`. The
   snippet is real, but `texel` **at that point is the evaluated colour-combiner result**, not
   the sampled texture: `gfx_opengl.cpp:497-520` assigns `texel = <cc formula>` (once per cycle,
   with `WRAP`/`clamp`), the fog mix at `:518-524` then touches only `texel.rgb`, and only then
   does `:524-526` apply `if (texel.a > 0.19) texel.a = 1.0; else discard;`. So Fast3D's rule is
   *combiner alpha*, applied **after** fog. Reverting to `c.a` restores interpreter semantics.

2. **The rule never ran at all.** `u_edge` was uploaded as a constant `0`
   (`port/src/tgfx_gl.c`, `upload_material_uniforms`) — nothing ever set it — so the `u_edge == 1`
   branch was dead code and the TEX_EDGE family instead fell through to
   `else if (u_alphaRef > 0.0 && c.a < u_alphaRef) discard;` with `u_alphaRef = 0.5` from
   `apply_render_state`. That is a *different* rule (a 0.5 threshold on the combiner alpha with no
   `a = 1.0` override), wrong in both directions. This also explains why iter 18 measured
   `mae 11.82 -> 11.72` (noise): the edit could not have changed any pixel.

3. **The second coverage rule was missing entirely.** `MATERIAL_MASK` sections get *both*
   `G_RM_FOG_SHADE_A__G_RM_AA_ZB_TEX_EDGE2` **and** `gDPSetBlendColor(255,255,255,1)` +
   `gDPSetAlphaCompare(G_AC_THRESHOLD)` (`src/PR/tengine/geometry.c:1163-1167`). The alpha-compare
   value is a persistent `other_mode_l` field (`G_MDSFT_ALPHACOMPARE`), i.e. **not** part of the
   render mode the HAL keys on, and Fast3D applies it as
   `if (texel.a < 8.0 / 256.0) discard;` on the combiner output (`gfx_opengl.cpp:541`), in the
   order edge → threshold → output. It now rides `TGfxMaterialKey.flags` as
   `TGFX_MF_ALPHA_MASK` (set from `MATERIAL_MASK` in `turokMaterialFromSection`).

## Evidence

* Plane 1 (what `texel` is): `port/fast3d/gfx_opengl.cpp:497-543` — combiner assignment (`:497-520`),
  fog on rgb only (`:518-524`), TEX_EDGE (`:524-526`), noise, `opt_alpha_threshold` discard (`:541`).
* Plane 1 (where the mode sets it): `src/PR/tengine/u64inc/gbi.h:680-683` —
  `RM_AA_ZB_TEX_EDGE(clk) = AA_EN | Z_CMP | Z_UPD | IM_RD | CVG_DST_CLAMP | CVG_X_ALPHA |
  ALPHA_CVG_SEL | ZMODE_OPA | TEX_EDGE | GBL_c##clk(...)`; Fast3D decodes
  `(other_mode_l & CVG_X_ALPHA) == CVG_X_ALPHA` (`port/fast3d/gfx_pc.cpp:1844`).
* Plane 2 (dead code): `grep u_edge port/src/tgfx_gl.c` — one uniform upload site, value `0`.
* Plane 3 (mask path): `src/PR/tengine/geometry.c:1161-1167` (TEX_EDGE mode + blend colour white/1 +
  `G_AC_THRESHOLD`); `port/fast3d/gfx_pc.cpp:1847` decodes the AC field; `gfx_opengl.cpp:541` the rule.
* Measured: TEX_EDGE draws are **487 of the first 4001** native world draws at warp 0
  (`TUROK_NATIVE_ALPHALOG=1`, new `edge=`/`amask=` columns), so the rule is on a large family
  (sky dome, foliage/alpha cards, masked cutouts) — it was simply not applied.

## Result (measured)

`tools/golden_ab.sh --no-build --mask s1,s2 --only w0,w2000` (640x480, GFX=egl):
w0 `diff_pct 88.0677 -> 88.0850`, `mae 5.67 -> 5.67`, `max_delta 103 -> 103`;
w2000 `diff_pct 96.7731 -> 96.7744`, `mae 4.98 -> 4.98`, `max_delta 58 -> 58`.

**Neutral on these two scenes** — i.e. the fix is semantic, not (yet) a parity win. That is itself
diagnostic information: for this content the combiner alpha of the edge family happens to sit on
the same side of both thresholds, so the residual at w0/w2000 is *not* the coverage rule. (The
w0 residual is the single 86x33 foreground blob at (201,325); w2000's is the sky band.) The change
stays because it removes a wrong 0.5 discard, adds the missing mask rule, and makes the shader an
honest transcription of `gfx_opengl.cpp` for the Phase-5 comparisons.

## Applies to

All Fast3D→native path ports: `CVG_X_ALPHA`/`TEX_EDGE` **and** `G_AC_THRESHOLD` are two independent
`other_mode_l` coverage rules that are *not* expressible in the render-mode id, and both act on the
**combiner output** after the fog mix. Any HAL keyed on a render-mode enum must carry them as
separate flags plus a live uniform (they must be re-uploaded per draw, because a de-duped material
must not inherit the previous draw's coverage rule).

## Implications

* When a native path "keeps cutouts that Fast3D discards" (or vice-versa), check *which* alpha the
  rule tests and whether it is fed at all — an always-zero uniform is invisible in review and in
  measurements that differ by <1%.
* Anchor discipline (vault `30-architecture/patterns/anchor-greps-that-feed-conclusions.md`): a
  citation proves a snippet exists, not what its variable *held*. Read the 20 lines before the
  anchor; here that would have shown `texel` was already the combiner output.
* An "improvement" that moves `mae` by 0.1/255 while the code path it edits is provably
  unreachable is noise — verify reachability (add the state to an existing per-draw log) before
  drawing conclusions from the number.
