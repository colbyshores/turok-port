---
title: "Reconciling Turok's S1–S4 seams against the vault master pattern (and the frame-level DL census that overturns our prioritisation)"
type: finding
status: active
created: 2026-11-29
updated: 2026-11-29
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free]
---
# Reconciling Turok's S1–S4 seams against the vault master pattern

## Finding

Our S1–S4 were derived independently and match the vault's master pattern on Seams 1 and 2, **diverge
deliberately and defensibly on Seam 3** (we compile from the game's own data rather than teeing the
interpreter), and **have not started Seam 4** (per-material dedup / u16 index batching — we emit one
draw per *section*: 364 staged draws/frame at warp 0). Two corrections come out of the comparison:

1. **The pattern's closing warning is now quantified for Turok, and it re-orders our plan.** With the
   new `TUROK_NATIVE_DLCOUNT` census: `TUROK_NATIVE=0` dispatches **3528 DL commands (7056 words)/frame**
   at warp 0; `TUROK_NATIVE=s1,s2` dispatches **3326 (−5.7 %)**. The native world seam removes only
   **202** commands because Turok's world section sub-DLs are tiny at this scene (`06:23  b1:132
   be:4  bf:8  04:37` = tri/vertex dispatch) while **~2300 of 3528 commands are 2D tex-rect state churn**
   (`e4:348  f5:755  fd:386  f3:368  f2:369  e6:386  e7:394 …`). `TUROK_HUD=0` changes the census by
   **zero commands**, so the tex-rect emitter is *not* `COnScreen__Draw`. Whatever owns those 348
   `G_TEXRECT`s is worth ~11× the DL-walk saving of the world seam, and we have not identified it yet.
2. **Our A/B gate is unreachable, per the vault's own tooling pattern.** `diff_pct ≤ 0.5 %` cannot be met
   because Turok's `AA`/`RA` render modes are coverage-AA + random dither the port does not reproduce
   (iter 17: `mae` 0.046/255 with only ~77 600/307 200 px above a 4 % fuzz). The gate must become
   `mae` + `max_delta` (see [[a-check-whose-threshold-is-orders-of-magnitude-from-its-value-is-unreachable-not-passing]]).

## Evidence

Master pattern: `30-architecture/patterns/gbi-interpreter-native-gpu-migration-seams.md` (Seams 1–4 at
the top; the SCALE updates of 2026-07-16/17 for the STATE blind spots; the 2026-07-31 room order guard;
the 2026-11-10 "NATIVE SUBMISSION IS NOT NATIVE ORDERING" update).

| vault seam | our state | cite |
|---|---|---|
| **Seam 1 — NOOP-marker bridge** | **MATCH.** `CGeometry__DrawSection` stages `(mesh,material)` then emits `gDPNoOpTag(... TGFX_NATIVE_TAG_MASK \| (idx&0xffff))` in place of the section's `gSPDisplayList`; `gfx_pc.cpp case G_NOOP` decodes it and calls `tgfx_native_replay(idx, rsp.MP_matrix)`. Tag `0x7452` is disjoint from real NOOPs (`<0x1000`), the 3DS phase/bottom markers (`0xFACADE`, `0xB077`). | `src/PR/tengine/geometry.c:1284-1291`, `port/include/turok_gfx.h:311`, `port/fast3d/gfx_pc.cpp:3054-3062` |
| **Seam 1 — key by INSTANCE, not by subject** | **MATCH.** Each staged record is appended unconditionally (`s_native_count++`) and the tag carries that instance's index, so a mesh drawn 24×/frame (the foliage family) gets 24 records and 24 distinct markers — no "first marker consumes the check" misread. | `port/src/tgfx_common.c:469-480`; [[a-per-subject-check-consumed-at-its-first-marker-misreads-a-subject-rendered-twice-per-frame]] |
| **Seam 2 — reset AFTER replay** | **MATCH** (iter 11 / PD-revision 2). One rewind, in `tgfx_native_end_frame()` called from `turokGfxEndFrame` after `gfx_end_frame`, i.e. after both stereo eyes on C3D. | `port/src/turok_gfx.c:101`, `port/src/tgfx_common.c:415` |
| **Seam 3 — interpreter-capture TEE** | **DELIBERATE DIVERGENCE, and it is the safer side for DATA.** We never tee: the mesh is decoded from the game's polystream at DL-build time (`tgfx_mesh_create` on the decoded facet stream) and the material from the game's *already-resolved* `current_combine_mode`/`current_render_mode`, i.e. the same integers it hands `gDPSetCombineMode`/`gDPSetRenderMode`. Consequences: (a) we *structurally* avoid the pattern's whole view-dependent-cull-freeze class — the mesh is the complete authored geometry, not a slice captured from one camera; (b) the pattern's "folded TEV constant / chainSel is program-relative" class has no counterpart here because the combiner identity is a numeric mode id resolved per draw by our own preset table, not a per-program folded index; (c) the price is that **any per-draw state we do not mirror is simply absent** — see action B. | `src/PR/tengine/geometry.c:1200-1295`, `port/src/tgfx_common.c:403-480` |
| **Seam 3 (STATE rule 1, 2026-07-16)** | **PARTIAL.** `TGfxMaterialKey` carries `{combine, render, flags}` + `tex` + `tex_scale`, where `flags` already encodes fog / lit-vs-prelit / cull / clamp-mirror / **depth test / depth write**. Not yet carried: `ZMODE` depth bias, alpha-compare threshold/ref, explicit blend factors for the modes that are not SRC_ALPHA/1MA. | `port/include/turok_gfx.h:177-200` |
| **Seam 4 — per-material dedup → u16 index** | **NOT STARTED.** One `TGfxMesh` + one native draw per section = 364 draws/frame at warp 0. Also the source of the pattern's 2026-07-31 room-order warning if we batch naively. | `port/src/tgfx_common.c:469`; [[retained-mesh-batching-destroys-painters-order]] |
| **Vertex-format pre-flight (2026-07-30)** | **PASS on GL, N/A on C3D.** GL native attribute pointers: `a_pos` `GL_SHORT` non-normalized, `a_uv` `GL_SHORT` (shader applies `u_texScale`), `a_color` `GL_UNSIGNED_BYTE` **normalized** with the shader re-expanding ×255 for the signed int8 normal case — i.e. every non-float attribute IS scaled in the shader. The C3D backend is still a 327-line skeleton with **no attribute loaders and no native draw** (`supported()==0`), so the PICA "integer attributes are not normalised" trap is a *future* landmine, not a present bug. | `port/src/tgfx_gl.c:139-172,686-694`; `wc -l port/src/tgfx_c3d.c`; [[pica200-integer-vertex-attributes-are-not-normalised]] |

**The DL census (new instrument, landed this turn).** `port/fast3d/gfx_pc.cpp`: `g_turok_dl_cmds` /
`g_turok_dl_words` / `g_turok_dl_op[256]`, reset in `gfx_start_frame`, incremented per dispatched command,
printed once a second under `TUROK_NATIVE_DLCOUNT=1` (env-gated, costs one increment when off).
Measured at warp 0, `TUROK_TICK_FPS=0 TUROK_FPS=0`, frame 121, 640×480:

```
mask=0        cmds=3528 words=7056 | 01:5 03:6 04:37 06:23 b1:132 be:4 bf:8  b6:23 b7:24 b8:24 b9:25
                                     ba:37 bb:23 bc:20 e4:348 e6:386 e7:394 e8:18 f2:369 f3:368 f5:755
                                     fd:386 fa:35 fb:26 fc:23 ff:2 …
mask=s1,s2    cmds=3326 words=6652 | (06:2 c0:21 instead of 06:23 b1:132 be:4 bf:8) — everything else identical
mask=0, TUROK_HUD=0        cmds=3528 — byte-for-byte the same histogram
mask=s1,s2, TUROK_HUD=0    cmds=3326 — same
```

Reading: (i) the marker seam does suppress the section sub-DL (it is *not* the pattern's "records ride
the walk" hybrid — the section's `G_VTX`/`G_TRI2` never reach the interpreter), (ii) the whole world is
only ~6 % of the frame's dispatch at this scene, (iii) ~65 % of the dispatch is tex-rect texturing state
and it survives `TUROK_HUD=0` (`COnScreen__Draw` is gated at `src/PR/tengine/tengine.c:1709-1717`), so the
emitter is one of the *other* `gSPTextureRectangle` sites — `onscrn.c` (11 sites) or `sun.c` (1):
`grep -rn TextureRectangle src/PR/tengine/*.c` is the whole population outside any 3D path.

## Applies to

Every seam in this branch (S1–S4 design), and to any GBI-removal port that has written a marker seam
before reading the master pattern:

- Seams 1/2: no change required — we already conform, including the instance-keyed marker.
- Seam 3: keep the data-side divergence (it buys the cull-freeze immunity for free), but adopt the
  pattern's **state-side** rule in full: the material key must carry *every* per-draw state vector the
  interpreter applies, and the way to know that set is to snapshot `applyCmdState`'s fields rather than
  to reason about which ones "matter".
- Seam 4: must be built with the room order guard from
  `30-architecture/patterns/retained-mesh-batching-destroys-painters-order.md` — key the exclusion on
  the blend/depth PROPERTY (`!depth_test || !depth_update` **or** alpha-blended-in-the-opaque-pass),
  never on the render-pass name, and decide it at LOAD time.
- The census instrument: worth copying into any port doing this migration, because a per-triangle or
  per-draw native-%-coverage number cannot distinguish "the interpreter still walks every word" from
  "the walk is gone" — and it is the only number that ranks the *next* seam honestly.

## Implications

For us, concretely (next iterations, in descending measured value):

- **A. Identify the 348 `G_TEXRECT`/frame emitter.** It is 2/3 of the frame's DL dispatch, survives
  `TUROK_HUD=0`, and no PROGRESS item owns it (`S10` names `COnScreen__*`; `S12` names the sun/flare).
  Method: add a one-shot per-callsite counter (or bisect by forcing each `COnScreen__Draw*` entry off),
  then extend S10/S12's scope to whatever it is. This is the largest walk win available and it is not
  the world.
- **B. Mirror the residual per-draw state into `TGfxMaterialKey`** (ZMODE/decal bias, alpha-compare
  ref, non-standard blend) before any further substitution work — per the pattern's pre-activation
  checklist, a substituted draw must reproduce the reference's state field-for-field, and today our key
  is a strict subset of `applyCmdState`'s.
- **C. Build Seam 4** (per-material batching, u16 indices) with the order guard; expected to collapse
  364 section draws to a handful of material batches and to be the pre-requisite for a C3D draw that
  is not 364 dispatch calls/frame.
- **D. Retire `diff_pct ≤ 0.5 %` as the parity gate** in `tools/golden_ab.sh` in favour of
  `mae`/`max_delta`, and say so in `AB-REPORT.md` — the current threshold is unreachable by
  construction, so a green tick there would be a lie and a red one carries no information.
