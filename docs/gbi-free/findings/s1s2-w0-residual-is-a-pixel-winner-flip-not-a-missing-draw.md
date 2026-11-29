---
title: "The w0 S1/S2 residual is a per-pixel depth winner flip between the fire-pit well and the cliff wall — not a missing draw"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# The w0 S1/S2 residual is a pixel-winner flip, not a missing draw

## Finding
iter 56's inference ("the reference paints a thin bright structure the native arm does not, i.e. a
missing draw") is **retracted**. Both arms draw every mesh involved; the 132 `>40`-delta pixels are
the places where the **fire-pit well** and the **cliff wall behind it** disagree about which one wins
the depth test. The native arm paints the well; the reference paints the wall.

Attribution is by ablation, not by inference: skipping exactly the well's three meshes on the native
arm makes the native frame equal the reference at those pixels to **1 LSB**:

| pixel | reference | native (full) | native `SKIPMESH=16,17,18` |
|---|---|---|---|
| (159,206) | `[89,95,98]` | `[48,71,40]` | `[89,95,98]` (exact) |
| (146,212) | `[80,82,90]` | `[43,67,39]` | `[80,82,91]` |
| (161,204) | `[67,78,80]` | `[45,69,37]` | `[66,77,80]` |

And the well is **not** absent from the reference: where the wall does not cover it the two arms
agree (`(155,240)` ref `[73,96,50]` vs native `[64,89,42]`, Δ=8 — the well's green on both), which
is the observation that kills the "missing draw" reading.

## Evidence
All measurements on the current binary (`TUROK_OUT=/tmp/turok_ralph/turok`, no sources newer than it),
`TUROK_WIN_W=640 TUROK_WIN_H=480 TUROK_FPS=0 TUROK_TICK_FPS=0 TUROK_WARP=0`, render frame 120 (the w0
golden pose), EGL.

1. **Baseline reproduces iter 56 exactly**: `tools/golden_ab.sh --no-build --mask s1,s2 --only w0
   --keep` → `diff_pct 57.79 / max_delta 87.00 / mae 1.23`. 132 px `>40`; 102 of them inside
   `x[136,184] y[199,269]`.
2. **Who owns the failing pixels on the native arm** — `TUROK_NATIVE_IDBUF=1` (paints each draw with
   its mesh INDEX, `port/src/tgfx_gl.c:1775-1777`: `R = i&0xff`, `G = i>>8`, `B=160`): the failing
   pixels decode to mesh **16** (64 px), **18** (27), **17** (11) — i.e. one small stack of three
   objects, no other draw.
3. **What is behind them** — the same run with `TUROK_NATIVE_SKIPMESH=16,17,18`: the same pixels now
   decode to mesh **15**, the large cliff wall (`cc=12 rm=9 zm=1 tex=1`,
   `aabb=(0,0,-439)..(127,1763,439)`, `ndc x -0.85..-0.49` at the captured frame), and the frame
   matches the reference there (§ table above).
4. **The two surfaces** (`TUROK_NATIVE_BOXLOG=1`, captured frame), both `fl=00000431`, both
   `depth=1,1,1,0` (test / write / compare / src-prim):
   * well: mesh 17 `aabb=(-59,67,-59)..(59,127,59)`, `wmin=740.8`, `zw=0.992097..0.993630`, `fog=53.7..92.9`
   * wall: mesh 15 `wmin=612.7`, tall box to `y=1763`, `zw` up to `1.001293`
   Both write depth, so the winner is the nearer fragment — and the two are near-coplanar in the
   contact region, which is exactly the class small numeric/state differences flip.
5. **Depth state is NOT the difference.** The native path mirrors the interpreter's policy verbatim:
   `port/src/tgfx_gl.c:658-689` (`apply_depth_state`) vs `port/fast3d/gfx_opengl.cpp:795-832`
   (`gfx_opengl_set_depth_mode`) — same ZMODE→func map (INTER=LEQUAL, OPA/XLU=LESS unless
   `depth_source_prim`, DEC=LEQUAL **plus `glPolygonOffset(-2,-2)`**), same `glDepthMask`, and
   `set_depth_range` is never called by `gfx_pc.cpp` so both arms sit at the GL default `[0,1]` on
   the *same* 24-bit depth buffer (one GL context, both arms in one binary). A wholesale depth-func /
   offset / range difference is therefore excluded, and so is "different buffers".
6. **Not a draw-order artifact**: both paths run depth test + depth write for these draws, so the
   submission order is unobservable where they overlap.

## What survives
The residual is confined to the well∩wall contact region (102 of the ~7000 overlap px; the strong
`>40` deltas are scattered singles along the well's silhouette, not a contiguous band). So the two
paths differ in *coverage or interpolated depth by a hair* on these specific fragments. Named next
instrument (all separable, no new theory needed): `TUROK_TEX_CENSUS=1` on the native arm already
prints the well's three textures (`tex=13/14/15`, `w=32 h=64`) with an alpha range — pair it with the
GBI side's `[gbitex]` line (`port/fast3d/gfx_opengl.cpp:747-753`; note the probe prefix is `[gbitex]`,
so a `grep texcen` returns nothing and reads as "the reference has no census" — that was this turn's
one wasted probe) and compare the **alpha** of those three textures, since a well is stone with
alpha-cut gaps and a per-fragment coverage rounding difference produces exactly a scattered single-pixel
pattern of this shape.

## Correction of the record
iter 56 recorded "the native value at every sample sits at its own neighbourhood mean ⇒ native shows
background". Measured again on this binary, the native values there are the *well's* colour, and the
neighbourhood mean was dominated by the well itself, so that statistic could not distinguish
"background" from "the other surface of the same object". **The observation (grey vs green, 2× apart)
stands; the inference (missing draw) is retracted** — the same rule iter 51 applied to iter 50.
The earlier prompt wording "wrong depth for that section, or a morph section staged from a stale
static mesh" is now half-closed: it is a depth-contest *pixel*, not a displaced/stale mesh
(`TUROK_NATIVE_MORPHLOG=1` at warp 0 = 32 morph sections kept on the GBI path, i.e. all morph geometry
still renders through the reference, so a morph section cannot be the owner of a native-only pixel).

## Applies to
P1 world parity, and the general method for the post-`mae`-solved tail: **when a localized `max_delta`
blob survives at `mae ≈ 1`, attribute it with an exact ablation (skip the suspected draw on the native
arm and diff against the reference), not with neighbourhood statistics.** `TUROK_NATIVE_IDBUF` names the
owner, `TUROK_NATIVE_SKIPMESH` turns the name into a proof, and `TUROK_NATIVE_BOXLOG`/`MESHLOG` give the
depth/render state of both sides of the contest. Every one of those probes already existed; the missing
step was the ablation, not another instrument.
