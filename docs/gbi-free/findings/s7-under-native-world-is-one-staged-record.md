---
title: "S7-under-native-world: the tag/stage correspondence is CLEAN; the whole regression is one staged record whose depth visibility flips — plus the slot-vs-handle namespace trap that hid it"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, s7, shadows, marker-protocol, ab-parity, instrument]
---
# The S7 regression under a native world is ONE draw, not an index desync

## Finding

Two results, one build, at warp 8000 / frame 120 / 640x480 / EGL.

**1. The S2 marker protocol is in lock-step, so the previous turn's working hypothesis is refuted.**
`findings/s7-shadow-seam-breaks-under-native-world.md` proposed that "the stage-list index carried by a
tag and the position the record was staged at do not agree once the world's sections are also staging"
(the shadow's tag replaying a SECTION's record). A new instrument measures exactly that claim and finds
**zero violations**: every replay arrives in strict 1..N order, exactly once, for every frame of a
126-frame run, with the same staged count as replayed count. The correspondence is intact in the mask
S7 ships in.

**2. The entire added error is a single staged record, and it is a depth-visibility flip.**
`TUROK_NATIVE_SKIPMESH=224` on the `s1,s2,s7` arm makes the frame **byte-identical** to the `s1,s2`
reference (`compare -metric MAE` = `0 (0)`). So the whole `mae 7.07` / `max_delta 69` regression is
slot 224 = **handle 225**, a 9-triangle world section (`cc=13 rm=10 fl=0x00000007 tex=62 32x32`) that is
**fully fogged** in that scene (`fogA ≈ 254..255`) — which is why the artifact is a flat
`(184,152,96)` wedge, exactly the frame's fog colour. There is nothing wrong with the shadow's own
draw (still 0 px isolated) and nothing wrong with the record order; one section that the reference
depth-rejects/occludes wins the pixel once a native shadow is drawn earlier in the frame.

**3. ★ The instrument-namespace trap that produced the previous note's contradiction.**
`TUROK_NATIVE_ALPHALOG`, `TUROK_NATIVE_IDBUF` and `TUROK_NATIVE_SKIPMESH` all work in the backend's
**slot** index `i = handle - 1` (`port/src/tgfx_gl.c:1522` `int i = (int)m - 1;`,
`mesh_skipped(i)`), while `TUROK_NATIVE_ONLYMESH` goes through `tgfx_native_mesh_selected(TGfxMesh m)`
(`port/src/tgfx_common.c:703`) and therefore compares the **handle**. The two differ by one. The
previous note mixed them ("slot 224 is the shadow", "slot 224 is a 9-tri world section", and a
`SKIPMESH=15` probe that was "invalid" because the shadow's handle is ~224) — all three statements
come from that off-by-one plus the IDBUF header comment, which wrongly says it encodes the mesh
**handle** (`port/src/tgfx_gl.c:1288-1295`) when it encodes the slot. Read every probe number as
`slot = handle - 1` and cross-check with a `ALPHALOG` line from the **same run**, not from memory.

## Evidence

Instrument added this turn: `TUROK_NATIVE_INDEXLOG=1` (`port/src/tgfx_common.c`, a few lines in
`tgfx_native_replay` + the reset in `tgfx_native_end_frame`). It counts replays per frame, flags the
first `idx != position` and prints, for that violation, the mesh of both the expected and the delivered
record. It prints only on a violation.

```
env TUROK_WARP=8000 ... TUROK_NATIVE=s1,s2,s7 TUROK_NATIVE_INDEXLOG=1 -> (no [idxlog] lines at all)
```

w8000, frame 120, `tools/golden_ab.sh`-equivalent env (`TUROK_TICK_FPS=0 TUROK_FPS=0`, `TUROK_WARP=8000`):

| arm | mae | max_delta |
|---|---|---|
| `s1,s2` (reference for this question) | — | — |
| `s1,s2,s7` | **7.07** | 69.4 |
| `s1,s2,s7` + `SKIPMESH=224` | **0.0000** (0 px, pixel-identical) | 0 |

Per-draw census (`TUROK_NATIVE_ALPHALOG=1`) for the offending record, and the two records that bracket
every occurrence of it:

```
mesh=224 tris=9  cc=13 rm=10 fl=00000007 tex=62 32x32 ... opaque=1 fogA=254 fogCol=184,152,96
mesh=14  tris=2  cc=34 rm=23 fl=00000031 tex=4 16x16  ... opaque=0 fogA=0   fogCol=184,152,96   <- the shadow
```

i.e. in the S7 arm the offending section is drawn immediately **before** its owner's shadow, and the
shadow record (`cc=34`) is present and correct. In the GBI arm those shadows never reach
`alphalog_draw` (they are interpreter draws), which is why the two arms' slot tables also drift by the
lazily-created shadow mesh and cannot be compared by slot number across arms.

## Applies to

- The S7 row of `docs/gbi-free/PROGRESS.md` (which must stay out of a "world is native" mask until this
  is fixed) and P1 acceptance.
- The S2 marker protocol: the correspondence claim is now **measured**, not assumed — keep
  `TUROK_NATIVE_INDEXLOG` in the toolbox for any new staging call site (S10's batcher and any future
  seam that stages from a *different* call site than a section tail).
- Vault `30-architecture/patterns/gbi-interpreter-native-gpu-migration-seams.md` (Seam 1: the marker is
  sound; the failure here is *render state*, not the record bookkeeping) and
  `30-architecture/patterns/anchor-greps-that-feed-conclusions.md` (the off-by-one namespace).

## Implications

- **Do not** re-try "re-emit `gSPVertex(shadow_vtxs, 4, 0)` before the tag" as the fix (the previous
  turn already refuted it; this turn's measurement is consistent with that).
- Next instrument: a per-draw *state* dump right before submission in `tgfx_draw_mesh_mvp`
  (draw#, slot, and the values actually pushed — `glDepthMask`, `glDepthFunc`, `GL_BLEND`, `s_opaque`,
  `s_zmode`, `s_depth_test`), diffed between `s1,s2` and `s1,s2,s7` for the occurrence of slot 224 that
  owns the band. Strongest hypothesis: the shadow's translucent draw (`rm=23/24`, blend on, depth write
  off) leaves `glDepthMask`/`glDepthFunc` behind and a following fully-fogged far section then survives a
  depth test the reference rejects; note `apply_depth_state()` (`port/src/tgfx_gl.c`) **returns early
  while `s_depth_test == 0` without restoring either**, so any depth-test-off draw (sky/2D/shadow-adjacent
  passes) leaks the previous draw's mask/func to the next one.
- Practical state: **`s1,s2` is the honest world-parity mask (w8000 `mae 1.14`); S7 stays out of it.**

## 2026-11-30 (same iteration, second pass) — the offending SECTION's draw is identical in both arms, so the leak is on the SHADOW side

Added `TUROK_NATIVE_MESHLOG="<slot,slot>...|-1"` (`port/src/tgfx_gl.c`, `meshlog_draw`, called next to
`alphalog_draw`). It prints, per draw: slot, **content hash**, VBO id, `ni/nv`, `cc/rm/tex`, the
**applied depth state** (`s_depth_test/update/compare/src_prim`, `s_zmode`), the projected AABB and
`zwmax`. Two results:

1. **The offending section's draw is field-for-field identical in both arms.** Keyed by content hash
   (not by slot — see the namespace trap above) the wedge section is
   `hash=5da11f44d3407af6, ni=27, nv=7`; in `s1,s2` it is slot 223 / tex 61, in `s1,s2,s7` slot 224 /
   tex 62, and the two log lines agree on `cc=13 rm=10`, `depth=1,1,1,0 zm=0` (`GL_LESS` + depth write),
   `wmin≈2918`, `zwmax≈0.9999` and the same left-edge AABB sliver — **so the "a leaked depth mask/func
   made this section fail its test in one arm" hypothesis is dead**, and the draw's material/depth/RANGE
   values need no further work.
2. **It also means the wedge cannot be that draw's own coverage**: its AABB is a sliver at
   `ndc x ≈ -0.98` in *both* arms, and a 9-tri far sliver cannot paint 34 k px. Combined with (1), the
   remaining difference between the arms is **the native shadow draw that immediately precedes it**
   (`cc=34 rm=23/24`, 2 tris, `tex=4` 16×16). That is where the next instrument goes: log the shadow's
   own record with `MESHLOG` (slot from `TUROK_NATIVE_SHADOWLOG`) — its VBO id/`nv`, its MP (should be
   `pmShadow`, not the following section's), and the `glDepthMask`/`glDepthFunc`/`GL_BLEND` actually
   left bound after its GL block. Also check `tgfx_draw_dyn_mvp` — it does not publish `u_idc`, so an
   `IDBUF` capture can attribute a *dynamic* draw's pixels to the previous mesh draw, which is the other
   way "slot 224 owns the wedge" could be a measurement artifact.

Reproduce (one binary, EGL 640×480, `TUROK_TICK_FPS=0 TUROK_FPS=0 TUROK_WARP=8000`, capture frame 120):
`TUROK_NATIVE_MESHLOG=-1` on both arms, then `grep 'hash=5da11f44d3407af6'` (:223 vs :224) — and note
the AABB-`ndc` sliver agrees, which is the refutation.
