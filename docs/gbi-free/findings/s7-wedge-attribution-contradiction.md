---
title: "S7-under-native-world: two hypotheses measured dead (near-clip fan, the neighbouring shadow), and the wedge now contradicts its own AABB — slot 224 covers 32k px while logging a 2-px sliver"
type: finding
status: active
created: 2026-11-30
updated: 2026-11-30
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, s7, shadows, ab-parity, instrument, refutation]
---
# The w8000 / S7 wedge: what it is NOT, and the one measurement that now disagrees with itself

## Finding

Five measurements on one binary (EGL 640x480, `TUROK_WARP=8000`, frame 120, `TUROK_FPS=0
TUROK_TICK_FPS=0`, `tools/golden_ab.sh`), all appended to the iter-45/46 picture:

| arm | mae | max_delta |
|---|---|---|
| `s1,s2,s7` (baseline) | **6.99** | 84.0 |
| `s1,s2,s7` + `TUROK_NATIVE_NEARCLIP=0` | **7.99** | 84.0 |
| `s1,s2,s7` + `TUROK_NATIVE_SKIPMESH=14` (the shadow's slot) | **6.99** (bit-identical, 0 px) | 84.0 |
| `s1,s2,s7` + `TUROK_NATIVE_SKIPMESH=224` | **1.14** (PASS) | 28.0 |
| `s1,s2` + `TUROK_NATIVE_SKIPMESH=223` (control: the same section, shifted) | **1.14** | 28.0 |

1. **The near-clip fan is NOT the cause** (iter 25's residual suspect for this band). Disabling it
   makes the frame *worse*, so the clipped submission is strictly better than the raw one here.
2. **The "shadow drawn immediately before the offending section" hypothesis is dead.** Skipping the
   shadow's own slot changes **not one pixel**. The shadow contributes nothing visible in this frame,
   so it cannot be leaking state that flips the section's visibility (the iter-45 note's leading
   hypothesis, `findings/s7-under-native-world-is-one-staged-record.md` §"second pass").
3. **The wedge is exactly 32 718 px of the flat fog colour `(184,152,96)`**, bounding box
   `201x290+121+34` — a hard-edged wedge, not a gradient, i.e. *fully-fogged geometry*, not a blend
   artifact. Its surroundings in the reference are the frame **clear** colour `(112,91,57)`:
   `TUROK_NATIVE_ONLYMESH=<n>` (either 224 or 225, i.e. both the slot and the handle reading) leaves
   `p(200,200) = (112,91,57)` and **0** pixels of `(184,152,96)`. **The reference draws nothing
   there** — so the native path is drawing fogged geometry where the GBI path has none, not shading a
   shared surface differently.
4. **`TUROK_NATIVE_IDBUF=1` says the wedge belongs to slot 224** (`R=224, G=0, B=160` at both
   `(200,200)` and `(250,280)`), and `SKIPMESH=224` removing it agrees.
5. **…but slot 224's own projected AABB is a 2-pixel sliver, in BOTH arms, and its draw is
   field-for-field identical** (`TUROK_NATIVE_MESHLOG="223,224,225"`):

```
mask s1,s2     [mesh] d=232 mesh=223 hash=5da11f44d3407af6 vbo=449 ni=27 nv=7 cc=13 rm=10 tex=61
                    depth=1,1,1,0 zm=0 ndc=(-0.98..-0.98, -0.08..-0.07) wmin=2918.951 zwmax=0.999880
mask s1,s2,s7  [mesh] d=469 mesh=224 hash=5da11f44d3407af6 vbo=451 ni=27 nv=7 cc=13 rm=10 tex=62
                    depth=1,1,1,0 zm=0 ndc=(-0.98..-0.98, -0.08..-0.07) wmin=2918.947 zwmax=0.999880
```

Also: in the `s1,s2` arm the same draw is invisible by both measures (`SKIPMESH=223` leaves `mae`
at 1.14, unchanged), so this is *not* a section that renders fine on one arm and badly on the other —
the same 27 indices project to the same sliver in both arms.

**So the frame now contradicts its own attribution**: a draw whose homogeneous AABB covers ~2 px is
simultaneously (a) the draw ID that owns 32 k wedge pixels and (b) the draw whose removal removes
them. One of the two instrument readings is wrong, and the AABB is the cheaper suspect: `meshlog_draw`
prints the **cached** `s_meshes[i].mn/mx` fields, while the wedge-shaped, hard-edged, straddle-looking
coverage (and the fact that `NEARCLIP=0` *increases* it) is what a mesh whose real vertices span the
eye plane produces. A stale/uninitialised `mn/mx` on a **dedup-reused or re-created slot** would make
the log lie while the VBO is huge.

## Evidence

Commands (one binary `/tmp/turok_ralph/turok`, GFX=egl; captures are deterministic under
`TUROK_TICK_FPS=0 TUROK_FPS=0`):

```
tools/golden_ab.sh --mask s1,s2,s7 --only w8000                       # 6.99 / 84.0
TUROK_NATIVE_NEARCLIP=0 tools/golden_ab.sh --mask s1,s2,s7 --only w8000  # 7.99
TUROK_NATIVE_SKIPMESH=14  ...                                            # 6.99 (identical)
TUROK_NATIVE_SKIPMESH=224 ...                                            # 1.14 PASS
TUROK_NATIVE_SKIPMESH=223 ... --mask s1,s2                               # 1.14 (control)
TUROK_NATIVE_IDBUF=1  ... --mask s1,s2,s7   -> p(200,200)=srgba(224,0,160)
TUROK_NATIVE_ONLYMESH=224|225 ...          -> p(200,200)=srgba(112,91,57), 0 px of (184,152,96)
TUROK_NATIVE_MESHLOG="223,224,225" ...      -> identical AABB in both arms (above)
```

Pixel census: `convert w8000-native.png -alpha off -fill black +opaque 'rgb(184,152,96)' -fill white
-opaque 'rgb(184,152,96)' -format 'count=%[fx:mean*w*h] bbox=%@'` → `count=32718 bbox=201x290+121+34`.

## Applies to

- The S7 row of `docs/gbi-free/PROGRESS.md` and P1 acceptance (`s1,s2` stays the honest world mask).
- Any GBI-removal port that uses a **cached per-mesh AABB** to reason about "what this draw can
  cover". Read it as a *hint*; coverage claims must come from a render pass, not from an AABB.
- The instrument set: `TUROK_NATIVE_SKIPMESH` / `TUROK_NATIVE_IDBUF` agreement is NOT independent
  evidence (both are keyed on the same slot number), and `TUROK_NATIVE_ONLYMESH` compares the
  **handle** while the other two use the **slot** (vault:
  `30-architecture/patterns/anchor-greps-that-feed-conclusions.md`; ours:
  `findings/s7-under-native-world-is-one-staged-record.md` §3).

## Implications

- **Do not** re-try the near-clip fan or "the preceding shadow leaks depth/blend state" — both are
  measured dead above.
- Next instrument (5 lines, `port/src/tgfx_gl.c`): in `meshlog_draw`, **recompute** the AABB from
  `s_meshes[i].verts` at log time (and print the *stored* `mn/mx` beside it). If the recomputed AABB
  is huge while the stored one is a sliver, the bug is a stale `mn/mx` (and then also `near_state`,
  which uses the same cached box, wrongly says `IN` — which would explain why a straddling draw is
  submitted unclipped). If the recomputed AABB is *also* a sliver, then the draw really is tiny and
  the wedge is painted by a later draw that inherits slot 224's `u_idc` — then add a
  `glGetIntegerv(GL_CURRENT_PROGRAM/ELEMENT_ARRAY_BUFFER_BINDING/DEPTH_WRITEMASK)` dump after the
  draw to catch the last writer.
- The reference having the **clear colour** under the wedge is a strong signal in its own right: the
  positive test for "fixed" is not `mae` alone but that the region goes back to `(112,91,57)`.
