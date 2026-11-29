# S11 — the automap is a line seam, not a 2D-overlay seam

**Iteration 42 (branch `experimental/gbi-free`).** `map` scene `mae 22.08 → 0.82` with the seam on.

## What the automap actually emits

`CEngineApp__DrawMap` → `DoDrawMap` (`src/PR/tengine/map.c:520`) is *not* part of the 2D sprite
system (S10): it draws with the **`gspL3DEX` line microcode** — `gSPVertex` + `gSPLine3D`, `wd == 0`
at every call site. Four emit sites, in two **matrix scopes**:

| scope | content | emit site |
|---|---|---|
| `mMap` (`gSPMatrix` LOAD, `map.c:975`) | region edges from `Connections[]` (≤512 segments), the player arrow (2 segments), ≤`MAX_VISIBLE_ENEMIES` markers (2 each) | `:838`+`:852`, `:888`+`:891/894`, `:966`+`:969/972` |
| `mIdent` (`map.c:974`, `mfNorth` = ±`SCREEN_WD/2`, `±CH/2`) | the compass: 6 segments over 8 vertices | `:1024`+`:1027..1043` |

DL state: `G_CC_SHADE`, `G_RM_AA_XLU_LINE`, `G_SHADE|G_SHADING_SMOOTH`, texture off, and
`gSPClearGeometryMode(-1)` — so **no `G_ZBUFFER`, no `G_FOG`**. The per-vertex opacity rides
`v.cn[3] = opac * GetApp()->m_MapAlpha` (`map.c:455`, `:848`).

Because the map emits its DL state *directly* (it never calls `CGeometry__SetRenderMode`), the
geometry.c state cache (`current_combine_mode`/`current_render_mode`) says nothing about it — the
material key must be built explicitly. There is also **no enum id for `G_RM_AA_XLU_LINE`**, which
is why the render side is keyed on intent (`TGFX_RM_XLU_SURF_NODEPTH`) rather than on the GBI word.

## The seam

1. `port/include/turok_gfx.h` — `TGFX_PRIM_LINES` **appended** to `TGfxPrim` (existing values
   unchanged for the 3DS record-replay consumer): an EVEN-length list of independent segments.
2. `src/PR/tengine/map.c` — one macro per emit site (`MAP_VTX` / `MAP_LINE` / `MAP_LINE_IDX`), so the
   GBI emit and its native accumulation structurally cannot drift apart: the native arm appends the
   same endpoint pair to `s_mapNativeV[]`, the GBI arm is the untouched `gSPVertex`/`gSPLine3D`, and
   on an N64/`!PLATFORM_PORT` build both macros *are* the plain emits. Two flushes, one per matrix
   scope (`MapNativeFlush`): staged as `TGFX_PRIM_LINES` and replayed at a `gDPNoOpTag` marker, so
   each batch lands at its own DL position with that scope's live MVP — the same transport the S6 sky
   fan and the S8 particles use.
3. `port/src/tgfx_gl.c` — `expand_lines_ndc()` in `tgfx_draw_dyn_mvp`: each segment becomes a quad
   from the two **projected** endpoints, offset perpendicular in *screen-pixel* space by
   `(1.5 + wd/2)/2` N64 px scaled by `height/240`, then submitted in NDC under an identity MVP
   (the same device the CPU near-clip path uses for its clip-space vertices). This is deliberately
   the interpreter's own formula, `gfx_sp_line3d` (`port/fast3d/gfx_pc.cpp:2221-2262`), including its
   triangle order `(0,1,2)+(1,3,2)`, its `w <= 0` rejection, and its `~G_CULL_BOTH` (a segment has no
   facing — culling is disabled for the draw here for the same reason).

Expanding in the backend rather than at the emit site is forced, not stylistic: **the map's MVP is
only live at the marker replay**, so the transform is unavailable while the DL is being built. That
generalises: any primitive whose GBI form is defined in *screen* space after projection (lines,
points, sprites) must be expanded by the consumer, not the producer.

## Measurement

`tools/golden_ab.sh --mask s11 --only map` — same binary, same scene (`TUROK_WARP=0
TUROK_FAKEINPUT=10`, `TUROK_TICK_FPS=0 TUROK_FPS=0`), frame 200:

| mask | `mae` | `diff_pct` | `max_delta` |
|---|---|---|---|
| `s1,s2` (map lines still Fast3D) | **22.08** | 94.17 | 117 |
| `s11` (this seam) | **0.82** | 1.99 | 184 |

`mae` is the gate and it is now inside the imperceptible band the other scenes sit in
(`w0 1.23`, `w2000 1.29`, `w6000 0.67`). `diff_pct`/`max_delta` are diagnostic.

## ★ The residual is outline-shaped, and it is not content

4 267 px differ (2.0 %), max channel delta 184. Their **shape** settles what they are: 68 connected
components, the three largest being `141x197`, `112x197`, `130x88` bboxes with only 1057/886/716
pixels — i.e. **sparse outlines** (the map's region borders and the compass), plus 26 components one
pixel wide and 19 one pixel high. Nothing is a filled blob. That is the signature of the same edge
whose *coverage* the two arms rasterise on opposite sides — the class written up in the vault as
`30-architecture/patterns/an-axis-aligned-test-camera-turns-subpixel-coverage-flips-into-lines.md` ("report a region's bbox
and aspect, not just its pixel count; a run one pixel wide on a screen axis is edge coverage until
proven otherwise"). The map is a **2D ortho** overlay whose lines are largely axis-aligned, which is
exactly the degenerate pose that pattern warns a pixel A/B will over-report.

So: seam verified on the gate metric; the remaining delta is line-coverage at 1-2 px, visible only
as a diff image, not as a wrong map. If a tighter gate is ever wanted, the cheap next levers are
(a) mirroring `clip_rej` (both endpoints off the same screen edge) and (b) snapping the quad corners
to the same subpixel grid the interpreter's rasteriser uses — but they would be chasing a
harness artefact, not a rendering defect.

## ★ Two measurement traps hit on the way (both cost a rebuild)

1. **A `static` seam flag with no initialisation compiles, links, and silently reads `false`.**
   The first build produced `mae 0.0000` — byte-identical arms — because the `s_mapNativeOn = …`
   assignment was lost in an edit that aborted (an all-or-nothing multi-edit whose *second* hunk
   failed to match). The declaration and every *use* had landed, so the build was green and the only
   symptom was "identical to the reference". **Byte-identical A/B is a red flag, never a pass:**
   `TUROK_NATIVE_DYNLOG=1` printing zero dynamic draws is what named it in one command (vault:
   `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`).
2. **`DYNLOG` is capped (40 lines per run).** Its first lines showed `shadeA=0..0` (map closed, early
   frames) and I briefly concluded the map's alpha was zero at capture time — it was a *truncated
   sample*, not the captured frame (vault:
   `30-architecture/patterns/a-capped-diagnostic-print-is-not-the-event-count.md`). Read a capped log's *head* as
   "the first N events", never as "the state at the frame I care about".
