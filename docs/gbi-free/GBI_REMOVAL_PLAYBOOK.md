# GBI Removal Playbook — Turok 1 (and forward)

Living document produced by the `experimental/gbi-free` ralph loop. It collects everything
learned while removing the Geometry Branch Interpreter (the Fast3D display-list interpreter)
from Turok's render path, written so the **next** GBI-removal port (Turok 2, or any Iguana-lineage
N64 engine) can reuse it without re-deriving it. Individual deep details live in
`findings/*.md`; this file is the index and the running narrative.

Companion vault location (kept in sync via the obsidian MCP / vault fallback):
`10-projects/turok/findings/`.

## Premise (what "GBI-free" means here)
Turok ships **original Iguana C source**, not a decomp. Geometry is stored as a native
**polystream** (packed 5-bit index triples) + a `Vtx` array; `CGeometry__Decompress`
*synthesizes* a `G_VTX`/`G_TRI` display list at load time, and the Fast3D interpreter walks
it every frame. "GBI-free" = stop synthesizing Gfx and draw the polystream through a small
backend-agnostic HAL (`turok_gfx.h`) on GL (PC) and Citro3D (3DS). See `GBI_FREE_SPEC.md` §0.

## Phase 0 — census & measurement
**P0.1 opcode census — DONE.** `tools/section_census.py` walks the cart tree, RNC-decodes
every geometry block (Python port of `unpack.c`/`huffman.c`, verified byte-exact against the
in-tree C decoder), decodes polystream facets + de-interleaved vertices, and reproduces the
DL that `CGeometry__Decompress` synthesizes. On both `cartdata.dat` and the retail ROM the
section opcode set is **exactly** `G_VTX / G_CULLDL / G_TRI1 / G_TRI2 / G_ENDDL`, **zero
`G_MTX`** (674 geometries, ~3670 sections, ~99k tris; `G_CULLDL` only on the
`nNodes && nVertices>24` bounds path). Two source invariants (`nFacetLoads == tri1+tri2` and
`#LASTINRUN runs == nVertexLoads`) hold on every section, so the tool doubles as the Phase-1
mesh-build parity gate. Key consequence: node matrices live in the model draw (`romstruc.c`),
**not** inside section DLs → S3 is a per-draw model matrix, and S1 only builds vertex+index
buffers. Full detail: [findings/section-polystream-census.md](findings/section-polystream-census.md).

**P0.3 golden captures — DONE.** `tools/golden_capture.sh` builds `GFX=egl` (headless hardware GL,
no X) and writes 9 deterministic reference frames to `docs/gbi-free/golden/` with a `MANIFEST.md`
(per-scene env + capture frame + raw-pixel SHA-256): `w0`, `w0-nohud`, `w2000`, `w6000`, `w8000`,
`pause`, `map`, `sun` (lens flare/glare), `tint` (full-screen tint). **KEY: captures are only
reproducible with `TUROK_TICK_FPS=0 TUROK_FPS=0`.** With a nonzero tick rate the render interpolation
alpha is a real-time function (`turok_render_alpha()`), so the SAME command yields a DIFFERENT frame
every run — verified. With tick=0 the logic steps once per render frame and the frames are
bit-identical. One scene ~5s. Overlay scenes need capture-only QA hooks (documented in the finding).
Full detail: [findings/golden-capture-determinism.md](findings/golden-capture-determinism.md).

**P0.4 vault master-pattern reconciliation + the DISPLAY-LIST-WORDS-PER-FRAME census — DONE.** Every
GBI-removal port reinvents the same four seams; the vault has them written down
(`30-architecture/patterns/gbi-interpreter-native-gpu-migration-seams.md`), so read it BEFORE designing
a marker bridge. Ours conform on Seam 1 (NOOP-marker, and keyed by draw INSTANCE not by subject) and
Seam 2 (frame-local record arrays reset AFTER replay), deliberately diverge on Seam 3 (we compile meshes
from the game's polystream + its already-resolved numeric combine/render mode ids instead of teeing the
interpreter — which structurally immunises us against the pattern's view-dependent-cull-freeze and
folded-constant/chainSel classes, at the price that any per-draw state we do not mirror is simply
absent), and have not started Seam 4 (per-material dedup → u16 indices; today one draw per section).
**The pattern's closing warning — "native submission is not native ordering" — is the important one and
it is now measured here:** new `TUROK_NATIVE_DLCOUNT` prints cmds/words + a per-opcode histogram per
frame, and at warp 0 the GBI path dispatches **3528 commands**, the native world seam only **3326**
(−5.7 %). The section sub-DLs are just 202 of those; ~2300 are 2-D tex-rect state churn
(`e4:348 f5:755 fd:386 f3:368 f2:369 e6:386 e7:394`), and `TUROK_HUD=0` does not remove a single one, so
the tex-rect emitter is NOT `COnScreen__Draw`. **Rank the next seam by this census, not by how much of
the screen looks native.** Also: `diff_pct ≤ 0.5 %` is an unreachable parity gate (AA/RA coverage
dither) — gate on `mae`/`max_delta`. Full detail:
[findings/vault-master-pattern-reconciliation.md](findings/vault-master-pattern-reconciliation.md).
P0.2 (device PROF) is hardware-blocked until Phase 1's `TUROK_NATIVE` stub exists.

**PD reuse table — DONE (spec §7 REFERENCE, the gate that had to precede further code).**
[findings/pd-reuse-table.md](findings/pd-reuse-table.md) tables every relevant `../perfect_dark` component
→ reuse / adapt / skip with `file:line`, diffs PD's `port/include/pdgfx.h` against our `port/include/turok_gfx.h`
and proposes the merged interface, and retro-validates the S1–S4 code written in iters 2–7. **Verdict: our
architecture matches PD's proven shape, and our numeric-mode material (game's own `current_combine_mode`
ids, `_Static_assert`-ed to `geometry.h`) is *better* than PD's folded-program route, which repeatedly
synthesised non-existent combiners (`pdgfx.h:170-187`).** Four revisions are flagged for when the C3D
native draw lands: (1) add `tgfx_mat_invalidate`/`tgfx_note_pipeline_lost` so a Fast3D state program
invalidates the native material shadow (`pdgfx.h:506/515`); (2) rewind the native staging list at
**end**-of-frame, not start (`turok_gfx.c:76,114`) — PD failure-catalogue #7, unsafe under 3DS stereo
replay; (3) add a **native near-clip** (`pdgfx_c3d.cpp:4500/4709/4881`) — Turok is F3DEX *NoN* and the PICA has
no near-clip (GL is safe via hardware clip); (4) free mesh/texture handles on cart-cache eviction (PD
failure #1, our open S1 item). Two transferable lessons carried in: PD's **permanent-oracle rule**
(`SPEC-finish §1.1` — gate Fast3D off, never delete it) and the **GPU-MVP scope correction**
(`../perfect_dark/docs/3ds_native_gfx_spec.md:54-80`: the measured −22% was GPU transforms *bolted onto
the walk*, not native retained-mode GPU T&L — so our spec's PICA-vshader MVP is correct).

## Phase 1 — HAL + world meshes (S1/S2/S4)
**HAL skeleton landed (spec §4 Phase 1 step 1).** `port/include/turok_gfx.h` (spec §3 API +
`TGFX_SEAM_S1..S14` bitmask lever `g_turok_native`), `port/src/tgfx_common.c` (the single
global + `TUROK_NATIVE` parser), `port/src/tgfx_gl.c` (functional PC GL backend) and
`port/src/tgfx_c3d.c` (3DS skeleton). Both backends no-op the frame begin/end hooks so they
composite into the Fast3D-owned frame; each backend file is whole-file platform-guarded so
the shared `port/src/*.c` wildcard compiles exactly one of them. Nothing consumes the HAL
yet (`g_turok_native == 0`), so Fast3D still renders everything and PC+3DS are byte-unaffected.
Two gotchas recorded for the next GBI-removal port: a VAO captures the VBO binding at
`glVertexAttribPointer` time (re-issue attribs per draw), and **this tree's `glad` does not
declare `GL_ALPHA_TEST`/`glAlphaFunc`** — masked-alpha is a shader `discard`. Next: S1.
Full detail: [findings/gbi-free-hal-skeleton.md](findings/gbi-free-hal-skeleton.md).

**S1 (world/model section mesh build) — DONE (PC-verified; 3DS carries it).** Under
`TUROK_NATIVE & TGFX_SEAM_S1`, `CGeometry__Decompress` now also builds one `TGfxMesh` per
section from the decoded polystream (`turokNativeBuildSectionMesh`, `src/PR/tengine/geometry.c`)
and stores the handle in a new `CGameSection::m_tgfxMesh` (`romstruc.h`, `PLATFORM_PORT`-gated so
the N64 struct is byte-identical). The Gfx DL is still built (Phase 5 removes it). **The load-
bearing discovery: a facet's 5-bit vertex fields are RSP vertex-cache SLOTS, not absolute
vertices** — the cache is half-reloaded (`gSPVertex` places each chunk at slot 0 or 16, retaining
the other half), so a later run's facet can reference a vertex loaded in an earlier run. A naive
`field`/`base+field` read corrupts every multi-load section (887/3670 = 24% on retail, all the
big ones). Reproducing the exact load loop with a persistent 32-slot map gives 0 uninit / 0 OOB
over all sections. The existing `section_census.py` opcode census does NOT catch this (its index
check is a tautology). **Verified non-regressive:** `TUROK_NATIVE=s1` vs `=0` produces
**byte-identical** PC golden frames at warps 0/2000/6000/8000 (S1 builds meshes but nothing
draws them until S2), and the 3DS target builds + boots (`ralph_emu_check.sh` BOOT_OK).
Still open: S2 must bind the material and draw the mesh; mesh handles are not yet freed when a
geometry cache entry is evicted (content-hash dedup reuses them); morph sections
(`CGeometry__Morph`) mutate `newVertices` in place, so a morphed mesh's VBO would be stale.
Full detail: [findings/polystream-vertex-cache-slot-map.md](findings/polystream-vertex-cache-slot-map.md).

**S2 (section material) — material half DONE; native draw still open.** `TGfxCombine`/
`TGfxRender` are now the FULL 1:1 enums (35 combine / 27 render) matching the numeric mode ids
in `src/PR/tengine/geometry.h`, asserted equal at compile time in `geometry.c`. This is the key
simplification: Iguana dispatches combine/render through a *fixed numbered* macro set and stores
the chosen id in `current_combine_mode`/`current_render_mode`, so `turokMaterialFromSection()`
copies those ids straight into the HAL key — **no parallel decision tree, no drift**. Flags
(fog/lighting/cull/texgen/clamp/mirror), prim/env and texscale come from `m_dwMatFlags` mirroring
`DrawSection`'s geometry-mode block. Verified with an env-gated census (`TUROK_MAT_CENSUS=1`): all
warps 0/2000/3000/6000/8000 map in-range with **zero UNMAPPED**; default PCs golden captures stay
pixel-identical and 3DS boots. **★ What blocks the native draw is the TRANSFORM, not the material:**
Turok builds the whole frame's DL first and runs Fast3D over it *after*, so `DrawSection` (build
phase) has no live matrix — a native `tgfx_draw_mesh` there draws with a stale/absent MVP. The draw
therefore needs either an interpreter-recorded retained draw (PD/gdx-3ds; small `gfx_pc.cpp`
handoff) or the game-fed `tgfx_*mtx` mirror (the S3/S4 seam). See
[findings/material-mapper-mode-ids.md](findings/material-mapper-mode-ids.md).

**S3/S4 transform seam (design 2b chosen, groundwork landed).** Decision: feed the HAL from the
**game** at the `gSPMatrix` emit sites (no `gfx_pc.cpp` edit), because the HAL's matrix math already
reproduces Fast3D's: `mat_mul(proj, modelview)` with a `GL_FALSE` (column-major) upload is exactly
Fast3D's `MP = modelview·P` + `out[r]=Σ_c MP[c][r]·v[c]` — proven algebraically in
[findings/game-fed-transform-seam.md](findings/game-fed-transform-seam.md). **The N64 `Mtx` decode
in the HAL skeleton was WRONG** (naive `w/65536` over 16 words); an N64 `Mtx` packs the first 8
words as the integer portion and the last 8 as the fraction portion, two 16-bit elements per word —
now decoded character-for-character like `gfx_sp_matrix`. Landed: `tgfx_set_projection_n64mtx()`
(both backends), projection mirror at `camera.c:1128` (`CCamera__DisplayListSetup`, under S4), and
the world-terrain modelview mirror at `romstruc.c:2522` (`CGameStaticInstance__Draw`, under S3).
Verified: PC build green; `TUROK_NATIVE=s3,s4` vs off → identical `w0` golden hash + rc=0; 3DS
BOOT_OK. The transform math is exact, but note the **ordering correction** (see the S2-draw paragraph
below): the frame clear runs inside `gfx_run`, not at `gfx_start_frame`, so a build-phase native draw
would be wiped — the draw requires the marker/replay protocol. Viewport/scissor mirroring is
deliberately deferred to the draw sub-step. Still open: the actor `DoDraw` push/pop/mul half of S3
and P1 parity.

**S2 native DRAW — DONE via the marker/replay protocol (PC renders the world natively).** The one
piece left after the material (iter 4) and texture (iter 6) halves: because the frame clear happens
**inside** `gfx_run` (the first run of a presented frame) and `DrawSection` runs **before** it, a
draw emitted from `DrawSection` is wiped by the clear, and a draw flushed after `gfx_run` lands over
the HUD. The fix lands the draw *inside the interpreter walk*, at the exact DL slot the section's
`gSPDisplayList` occupied: `CGeometry__DrawSection` stages `mesh+material` in a shared array and
emits `gDPNoOpTag((*ppDLP)++, TGFX_NATIVE_TAG_MASK | idx)` instead; `gfx_pc.cpp case G_NOOP` decodes
`(w1 & 0xFFFF0000) == 0x74520000` → `tgfx_native_replay(idx, rsp.MP_matrix)` — the interpreter's
**live** MVP, drawn between the clear and the HUD. This is the same app-marker pattern as the
existing `0xFACADE` (render phase) / `0xB077` (bottom-screen) tags, so touching the shared
`gfx_pc.cpp` is the sanctioned move (an iter-6 finding explicitly directed it), and it is
**tag-gated** (real NOOPs are `< 0x1000`) so the default path is untouched. **3DS stays on Fast3D:**
suppression is gated on a backend capability query `tgfx_native_draw_supported()` (0 on `tgfx_c3d.c`),
not the S2 bit alone. **Verified:** default build and `TUROK_NATIVE=s1` are byte-identical to the
`w0` golden; `TUROK_NATIVE=s1,s2` draws terrain+rocks natively (HUD/weapon still Fast3D) at w0/w6000
rc=0; 3DS BOOT_OK. **What gates P1 now is combiner fidelity**, not the transport: the single generic
`v_color*tex|prim` shader does not realize every combine (lit sections store a normal in `cn` and
shade wrong; only prelit sections approximate), fog is not fed, sky (S6) still pale. A cheap win
found while validating: opaque modes must force CFB alpha 1 (the first cut rendered semi-transparent).
Full detail: [findings/native-draw-seam.md](findings/native-draw-seam.md).

**S4 frame setup — viewport/scissor half (iter 9).** The projection half was mirrored in iter 5;
this lands the clip rect. Two `extern "C"` helpers in `port/fast3d/gfx_pc.cpp`
(`turok_gfx_viewport_rect`/`turok_gfx_scissor_rect`) expose Fast3D's OWN
`gfx_calc_and_set_viewport`/`gfx_dp_set_scissor` math so the HAL carries the exact rect the
interpreter applies — **one implementation, PD-style** (`../perfect_dark/port/fast3d/gfx_pc.cpp:22600`
`gfx_pc_viewport_from_vp`/`gfx_pc_scissor_to_backend`). `camera.c CCamera__DisplayListSetup`
feeds `tgfx_set_viewport`/`tgfx_set_scissor` under S4; they store at build time and the native
draw applies them (`tgfx_gl.c tgfx_draw_mesh_mvp`) — **because the interpreter pushes
viewport/scissor LAZILY at its first drawn triangle, and the world's native markers precede any
Fast3D triangle, a native draw would otherwise inherit the PREVIOUS frame's clip rect** (PD §43.30
`../perfect_dark/docs/gbi_removal/44_kill_the_gbi_log.md:4246`). Verified: default path
byte-identical to golden `w0` (AE=0), `TUROK_NATIVE=s1,s2,s4` renders the world, 3DS BOOT_OK.
Full detail: [findings/s4-viewport-scissor-mirror.md](findings/s4-viewport-scissor-mirror.md).
Still open in S4: `begin_frame`/`clear`/`end_frame` (frame ownership; the clears are DL
fill-rects, so they land with the C3D native frame or Phase 5).
- **Two renderers on one GPU context need an explicit "you touched it, my shadow is stale" handshake
  (PD-revision 1).** The native backend caches the material key and program it last put on the
  shared context and skips redundant binds; the Fast3D interpreter does the same for depth/blend/
  alpha/program/viewport/scissor/textures. When a frame flips between them, whoever programs last
  wins and the other's **cached view is stale** → the next native draw renders with Fast3D's state
  (or vice-versa). Faithful port of PD's `pdgfxMatCacheInvalidate()`/`pdgfxNotePipelineLost()`
  (`../perfect_dark/port/include/pdgfx.h:506/515`; `cmdStateInvalidate()` at
  `gfx_citro3d.cpp:10109`): add unconditional `tgfx_mat_invalidate()`/`tgfx_note_pipeline_lost()`
  on **every** backend, and give the interpreter's shadow a single `valid` flag that forces a full
  re-program (booleans like `alpha_blend`/`modulate` can coincidentally still match, so per-field
  sentinels are not enough). Invalidate **after every native draw** (in the `G_NOOP` marker
  handler) and `note_pipeline_lost()` where the interpreter binds its own program. **★ Do NOT also
  reset the flag at frame start** — the interpreter *deliberately* carries depth/program/alpha
  shadows across frames (only viewport/scissor are reset), and forcing a frame-start re-program
  broke golden parity (0.59 % / 1809 px). The interleave is the only thing that needs to invalidate.
  **★ Harness trap: `tools/golden_capture.sh` compares against the EGL golden, so build `GFX=egl` —
  the `build_port.sh` default is `sdl2`, which differs ~0.6 % purely from the GL path and will
  masquerade as a regression.** See
  [findings/pd-revision-1-shared-state-invalidation.md](findings/pd-revision-1-shared-state-invalidation.md).

- **Rewind frame-scoped native pools at END of frame, never at start (PD-revision 2).** The
  staging list is written by the *build* phase and consumed by the interpreter's replay, and on the
  C3D stereo path that replay happens **once per eye inside `end_frame`**. Rewinding at
  start-of-frame is safe on PC/GL only because GL draws immediately within one `gfx_run`; PD's
  §41.2 / failure-catalogue #7 (`../perfect_dark/port/include/pdgfx.h:630-638`,
  `docs/gbi_removal/SPEC.md:105`) forbids it because the pool can still be referenced by the second
  eye / work behind a SYNCDRAW fence. Renamed `tgfx_native_begin_frame()` → `tgfx_native_end_frame()`
  and moved the rewind into `turokGfxEndFrame()` right after `gfx_end_frame()`. **Proven neutral on
  PC** (`TUROK_NATIVE=0` w0 `compare -metric AE` = 0 px vs golden; 3DS BOOT_OK). The one-line
  contract change is cheap now and becomes load-bearing the moment a record carries GPU-referenced
  state (PD snapshots projection/palette/fog/texgen per record). See
  [findings/pd-revision-2-end-of-frame-rewind.md](findings/pd-revision-2-end-of-frame-rewind.md).
- **iter 12 — "the native frame is one (wrong) colour" is a UNITS or a SHADOW bug, not a transform
  bug.** Three independent defects hid behind the same symptom at w0; each was one line and none was
  fixed by touching the MVP or the clip pipeline. (1) A HAL boundary taking `unsigned char rgba[4]`
  and feeding a `vec4` is a conversion site — `memcpy` compiles, warns nothing, writes 4 bytes into
  `float[4]` (component 0 only, as one IEEE float) and produces a *uniform* garbage colour; the
  fingerprint of a broken colour *vector* is "the entire frame is one colour" (a broken transform
  instead culls everything). (2) When the HAL replaces an interpreter step, port the **whole unit
  chain**: `m_MultU` is the RSP's 16.16 texture scale and `a_uv` is a 10.5-fixed texcoord, so Fast3D
  computes `((s*MultU)>>16)/32/tex_width` (`gfx_pc.cpp:1493` + `:1997-2033`) — carrying `MultU` alone
  gives UV ≈ 1e6, and with wrap that is "one texel everywhere", indistinguishable from a shading bug.
  (3) A per-draw state shadow must cover **everything the call mutates**: deduping on the game's
  material *preset* key `{combine, render, flags}` while also binding the texture/uniforms means the
  first section of a frame wins for every later section that shares the preset (i.e. the whole world
  samples one texture). Perfect Dark is immune because `PdMaterial` owns the texture refs as part of
  material identity (`../perfect_dark/port/include/pdgfx.h:100`); the fix is the same idea — put
  `tex` + texcoord scale in the shadow, and apply tile wrap at bind. **Diagnostics worth keeping in
  the toolbox:** a magenta `fragColor` probe answers "does the native geometry rasterize/cover the
  screen at all?" in one build (here: 100 % of the frame — so per-fragment state, not culling); and
  `diff_pct` vs `mae` carry different information (a bogus *flat* frame scored `diff_pct=91` while the
  correct-ish structured frame scored `99.7` with half the `mae`) — use mae/per-channel mean for
  "getting closer", `diff_pct` only for "is it right yet". Also: re-measure the mask after stripping
  instrumentation, because an instrumented binary's number is not the tree's number.
**PD-revision 3 — native near-clip** ([finding](findings/pd-revision-3-native-near-clip.md)). The
native path needs the interpreter's near-clip because the PICA200 has no depth clamp and clips x/y
BEFORE the eye plane, so a camera-straddling triangle dies whole. Three transferable points: (1) the
plane is **`z + w*(1+1e-4) >= 0`**, the interpreter's own predicate (`gfx_pc.cpp:1679`) — Turok's
clip space is N64/guPerspective (`w = -z_view`, near at `z = +w`) and GL/PICA's volume is *larger*
than Turok's, so only `w <= 0` vertices break; (2) **never substitute a `z = max(z,-w)` clamp** — PD
shipped that and it made hardware worse (`44_kill_the_gbi_log.md` §44.95 row 7 / §44.96): for `w < 0`
it is a large *positive* value, corrupting depth and the clip crossing; the clamp is only safe after a
software clip, which is its precondition; (3) **measure the straddle/behind split before designing the
clip**. `tgfx_clip_near_tri` (shared, `tgfx_common.c`) + `tgfx_mesh_near_state` (per-backend AABB) land
the HAL; the census (`TUROK_NATIVE=s1,s2 TUROK_NATIVE_NEARLOG=1`) reads 1/357 straddling draws at warps
0/2000 but **12/126 straddle + 35/126 fully behind at warp 6000** — so the C3D draw must clip (or fall
back per mesh) and a `BEHIND ⇒ skip` fast path is a free ~28 % draw cut in a big level. Self-test
`TUROK_NATIVE_CLIPTEST=1` (5 cases, PASS) makes the clipper falsifiable with no GPU; the default path
stayed byte-identical (AE 0 px vs golden w0).

**iter 15 — a "giant wedge/shard over the sky" in a native frame is an ALPHA-COVERAGE draw, and the way to prove it is to bisect by DRAW.** The P1 blocker at warp 0 (`diff_pct 99.68`, `mae 24.89`, mask `s1,s2`) had been read as a wrong/degenerate transform. Bisecting the frame by *staged draw record* instead of staring at screenshots took ~9 captures and named a single retained mesh: `TGfxMesh` #185 (50 tris, `combine=4 SELFILLUM_PSEUDO_LIT`, `render=1 FOG_SHADE_A_XLU_SURF`) replayed ~24×/frame with 24 different textures — the foliage/alpha-card family. Skipping that one handle removes the whole artifact. Three transferable points: (1) **a translucent overlay is invisible to `diff_pct`-adjacent maths** — a 50 % pale overlay moved a 320x200 region mean by ~10/255 while dominating the frame, so *never* screen an artifact with a region mean; bisect by draw and montage the result. (2) **build the bisect into the renderer, env-gated**: `TUROK_NATIVE_BOXLOG` (per-draw mesh/material/projected-AABB/min-w line), `TUROK_NATIVE_RANGE=a,b` (replay only records `[a,b)`; staging order is deterministic at `TICK=0` so `log2(364)≈9` captures isolate any record), `TUROK_NATIVE_SKIPMESH="185,195"` (skip by handle — the sharp tool when one mesh is drawn N times under content-hash dedup). (3) **a huge projected AABB is not a bad draw**: `mesh=68` projects to ndc `4.6..104.8` with `wmin=0.762` and is completely innocent (it is off-screen by design); likewise a `wmin<0` vertex is harmless on GL (GL clips at the eye plane) and is only a C3D hazard — that is PD-revision 3's scope, not this one. Full detail: [findings/alpha-card-wedge-and-draw-bisect.md](findings/alpha-card-wedge-and-draw-bisect.md).

**PD-revision 4 — resource ownership across cart-cache eviction** ([finding](findings/pd-revision-4-resource-ownership.md)).
Removing the interpreter puts the LIFETIME of the GPU objects on the port: Fast3D owned nothing, but a
native renderer builds retained VBO/texture objects out of a cart block that the engine re-decompresses at a
new address by design (`cart.c` `Alloc → DiscardCacheEntry → DeleteCacheEntry`), so each one needs an owner
and a release, and on 3DS they are `linearAlloc`/FCRAM rather than merely wasteful. Three transferable points:
(1) the release must run at **end of frame**, after the interpreter replayed this frame's staged native draws
(and both stereo eyes) — PD's `../perfect_dark/port/fast3d/gfx_pc.cpp:8324` "free at frame reset (NEVER
pdgfxMeshFree mid-frame)"; (2) **★ the refcount must be per OWNER, not per create call** — the texture loader
re-selects the current texture every time its bitmap/palette state changes, so `tgfx_tex_create` is called
~24×/frame on dedup hits at warp 0; counting those made the ledger grow 24/frame forever while nothing could
ever reach zero (measured 20160 entries and climbing), and after making re-adoption idempotent per
`(owner, handle)` the ledger is flat at 303 = 205 meshes + 96 textures; (3) a release hook nobody calls is not
a fix — PD's `pdgfxMaterialFree` had **zero** call sites while every recompile leaked (pdgfx.h:487-493), so
hook `CCartCache__DeleteCacheEntry` **and** `CCartCache__Empty` at the same time as the API. The contract is
made falsifiable with no capture: `TUROK_NATIVE_OWNERTEST=1` (5 checks: dedup shares, 1-of-2 release keeps the
object, last release destroys it, 3 re-adopts = 1 ref) plus a periodic `[reslog] ledger/live` line — and note
that a PC run does NOT exercise the release leg (the 32MB pool never evicted in a 900-frame level reload, 0
releases logged), so absence of a log line is not evidence of zero leaks.

_(ralph appends here)_

### S2 native draw — GL state ownership + the per-mesh A/B instrument (iter 16)

**A native draw must hand the GL context back exactly as it found it, not merely "invalidate" the
interpreter's shadows.** Fast3D's GL backend binds its VAO once (`gfx_opengl.cpp:1088`) and uploads
the per-program attribute pointers once (`gfx_opengl.cpp:88`); its draws never re-bind it. The S2
native draw ended with `glBindVertexArray(0)`, so **every later Fast3D draw in the frame rendered
nothing** — invisible while the whole world is native, catastrophic in a mixed frame (one native
section ⇒ a fully black world). Fixed by saving/restoring `GL_VERTEX_ARRAY_BINDING`,
`GL_ARRAY_BUFFER_BINDING` and the scissor box/enable around the draw (`port/src/tgfx_gl.c`).
Whole-frame effect at warp 0: `mae` 0.0976 → **0.0439**; the GBI default path stays byte-identical.

New instruments (env-gated, default off): `TUROK_NATIVE_ALPHALOG` (per-draw texel-alpha range +
prim/env + the applied opacity/alphaRef/fog), `TUROK_FOGLOG` (per-batch interpreter fog-factor
range + fog colour/mul/off, the other side of the same comparison) and `TUROK_NATIVE_ONLYMESH`
(stage native draws for only the listed mesh handles, everything else on `gSPDisplayList`) — a
**per-mesh** native-vs-GBI A/B (warp 0: mesh idx 0 → 36 202 px, 6 → 22 880, 7 → 108 481,
47 → 0). Use it to rank combiner work instead of chasing whole-frame `diff_pct`.

Measured-and-refuted, do not re-chase: the iter-15 "alpha-card wedge" is not the dominant error
(that family's texel alpha decodes correctly at `0..255`; skipping it moves ~790 px), and the fog
colour/factor are already interpreter-exact (`fogMul=25600 fogOff=-25344 fogCol=72,88,120` on both
paths). See [findings/native-gl-state-ownership-and-per-mesh-ab.md](findings/native-gl-state-ownership-and-per-mesh-ab.md)._

### S2 follow-up — the near-clip consumer, and why `diff_pct` is the wrong gate (iter 17)
PD-revision 3's clipper now has a consumer in `port/src/tgfx_gl.c` (`tgfx_draw_mesh_mvp`): `BEHIND` returns
before any GPU work, `STRADDLE` is CPU-clipped per triangle with attribute interpolation and submitted as
clip-space positions with the real `w` under an identity `u_mvp` (the shader's `a_pos` became a `vec4`).
**But the worst single-mesh error at warp 0 is not a near-clip artifact** — mesh idx 7 looks exactly like a
behind-the-eye sweep (full-width AABB at constant `ndc y`, `wmin=-153.8`) and its AE did not move at all
(108 481 → 108 479) because the AABB straddles while no triangle does. Nor is it fog (`NOFOG` inert).
**The measurement lesson is the reusable part:** bare `AE`/`diff_pct` counts 1-LSB differences, and Turok's
render modes are `AA`/`RA` (coverage-AA + random dither) which the port does not reproduce bit-exactly, so
93 % of the frame "differs" while `mae` is 0.046/255. Gate seams on `mae` + `max_delta`, and localize with a
**fuzz-thresholded difference mask** (`compare -fuzz 4% ... | threshold`), which cleanly isolated the one
horizontal band. Full numbers + next lead (the band is a flat eye-level surface drawn with
`G_RM_RA_ZB_OPA_INTER2`, whose N64 blend is `FORCE_BL | (A_IN, 1MA)`, not plain opaque):
[findings/near-clip-consumer-and-ae-vs-mae.md](findings/near-clip-consumer-and-ae-vs-mae.md).

### S2 — the draw-ORDER half of the marker bridge: flush the interpreter's triangle batch first (iter 20)
The marker/replay bridge preserves coarse ordering (the replay happens at the marker's position in the
stream) but **not the fine-grained ordering inside Fast3D's own batching**: `gfx_sp_tri1` queues into
`buf_vbo` and only flushes at `MAX_BUFFERED` (256 tris, `port/fast3d/gfx_pc.cpp:2159`), so up to 255
triangles sit UNDRAWN when the marker is reached. Without `gfx_flush()` before `tgfx_native_replay` the
native section is submitted first and those triangles land after it — the native world is painted in
front of geometry the display list puts behind it. One line (`port/fast3d/gfx_pc.cpp:3121`) moved w0
`mae` 11.82 → 5.67 and w2000 13.35 → 4.98, `max_delta` 194 → 58 at w2000. This is the working case of
`30-architecture/patterns/the-command-stream-is-the-ordering-authority.md` ("the command stream is the
ordering authority") at the *backend* scale, and of
`a-native-object-must-leave-the-state-its-display-list-left.md` (state **and** order). Two transferable
points: (1) **any interpreter that batches has an implicit flush boundary that a native re-entry must
honour — grep the batch size, do not assume per-primitive submission**; (2) after the fix the residual
is *separable*, so measure it by fuzz-thresholded connected components rather than `diff_pct`: at w0 just
1.84 % of pixels exceed a 12 % delta (one 86x33 blob — foreground log/ground quads) and at w2000 0.80 %,
concentrated in the **top 60 rows = the sky band** (8 219 px in `366x63+0+0`, 2 519 in `182x41+458+10`),
which points the next seam at **S6 sky** + the exact per-vertex fog factor, not more S2 work. Mean
luminance agrees to ~1 LSB on both scenes, so nothing is dimmed or missing a layer. Full write-up:
[findings/adversarial-draw-order-inversion.md](findings/adversarial-draw-order-inversion.md).

## Phase 2 — actors & scene passes (S3/S5/S6/S7)
### S2 — the sampler policy is part of the reference image (iter 22)
The A/B residual after the ordering fix is *speckled inside correct geometry* — a fine per-texel
pattern over the left cliff at w0, bounded by polygon edges. That signature is sampler state, not
combiner math (a combiner error flattens a whole draw to the wrong colour; a sampling error is
high-frequency noise inside the right silhouette). `tgfx_tex_create` (`port/src/tgfx_gl.c`) was
uploading level 0 only with `GL_LINEAR` min filtering, while the GBI reference uploads mipmaps and
samples `GL_LINEAR_MIPMAP_LINEAR` under its defaults (`port/fast3d/gfx_opengl.cpp:725`,
`:746-758`, `:64-65`; `gen_mipmaps = rdp.tex_lod` from `gfx_pc.cpp:1264-1290`). Mirroring it
(`glGenerateMipmap` + mipmapped-bilinear min filter, POT-guarded because an incomplete mip chain
samples as black) gave w0 `mae 5.67 → 5.47` / w2000 `mae 4.98 → 4.80` (`max_delta 58 → 55`,
`diff_pct 96.77 → 94.35`). **The small size is the useful result**: it *retires* "the residual is
minification aliasing", so the remaining error is per-material and the next seam must be chosen
from a fresh residual map — and the iter-20 lead is now stale (the w2000 sky band is no longer the
worst region; the scene body at y≈240..480 is). Transferable: (1) treat the interpreter's filter /
LOD / wrap defaults as part of the golden, and write the default values down next to your upload
code because they are bare file-static variables a future interpreter change would move silently;
(2) a texture/LOD change must keep the POT guard, or you trade a filtering diff for a black draw.
Full write-up: [findings/native-texture-lod-parity.md](findings/native-texture-lod-parity.md).

**PD-revision 4 — resource ownership across cart-cache eviction** ([finding](findings/pd-revision-4-resource-ownership.md)).
Removing the interpreter puts the LIFETIME of the GPU objects on the port: Fast3D owned nothing, but a
native renderer builds retained VBO/texture objects out of a cart block that the engine re-decompresses at a
new address by design (`cart.c` `Alloc → DiscardCacheEntry → DeleteCacheEntry`), so each one needs an owner
and a release, and on 3DS they are `linearAlloc`/FCRAM rather than merely wasteful. Three transferable points:
(1) the release must run at **end of frame**, after the interpreter replayed this frame's staged native draws
(and both stereo eyes) — PD's `../perfect_dark/port/fast3d/gfx_pc.cpp:8324` "free at frame reset (NEVER
pdgfxMeshFree mid-frame)"; (2) **★ the refcount must be per OWNER, not per create call** — the texture loader
re-selects the current texture every time its bitmap/palette state changes, so `tgfx_tex_create` is called
~24×/frame on dedup hits at warp 0; counting those made the ledger grow 24/frame forever while nothing could
ever reach zero (measured 20160 entries and climbing), and after making re-adoption idempotent per
`(owner, handle)` the ledger is flat at 303 = 205 meshes + 96 textures; (3) a release hook nobody calls is not
a fix — PD's `pdgfxMaterialFree` had **zero** call sites while every recompile leaked (pdgfx.h:487-493), so
hook `CCartCache__DeleteCacheEntry` **and** `CCartCache__Empty` at the same time as the API. The contract is
made falsifiable with no capture: `TUROK_NATIVE_OWNERTEST=1` (5 checks: dedup shares, 1-of-2 release keeps the
object, last release destroys it, 3 re-adopts = 1 ref) plus a periodic `[reslog] ledger/live` line — and note
that a PC run does NOT exercise the release leg (the 32MB pool never evicted in a 900-frame level reload, 0
releases logged), so absence of a log line is not evidence of zero leaks.

_(ralph appends here)_

### S3/S5 — the marker protocol already carries node transforms AND draw order (iter 38)

`GBI_FREE_SPEC.md` lists S3 (node transforms) and S5 (scene orchestration) as separate seams. They are
**already satisfied by S2**, and the HAL matrix mirror the spec asks for would be dead code. Three facts,
all checkable:

1. **One draw entry for every geometry class.** `CGeometry__DrawSection` (the S2 staging site) is called
   only from `CGeometry__DrawPart` (`src/PR/tengine/geometry.c:845`), and `DrawPart` is what world statics
   (`romstruc.c:2539`), actors **per skeleton node** (`romstruc.c:10467`) and simple instances
   (`romstruc.c:1749`/`:1754`) all call. So S2 is not world-only.
2. **The node matrix is already in the MVP the replay receives.** The NOOP marker replaces the section's
   `gSPDisplayList` *in place* (`geometry.c:1353` vs the tag at `:1345`), i.e. inside the caller's
   `G_MTX_MODELVIEW|G_MTX_MUL|G_MTX_PUSH` … `gSPPopMatrix` scope (`romstruc.c:10435-10497`) and inside the
   caller's sort order; the `G_NOOP` handler replays with the interpreter's **live** `rsp.MP_matrix`
   (`port/fast3d/gfx_pc.cpp:3188`), and `MP_matrix` is recomputed **eagerly at every G_MTX** (push/mul
   `gfx_pc.cpp:1417`, pop `:1450`). This is the opposite of viewport/scissor, which the interpreter
   materialises LAZILY at its first triangle — that asymmetry is exactly why S4 *did* need a mirror seam
   (iter 9) and S3 does not.
3. **Order is preserved by construction, but only because of one flush.** The `gfx_flush()` before each
   replay (iter 20) is load-bearing: Fast3D batches up to 256 triangles, so without it the native draw is
   submitted *before* triangles the DL puts behind it (measured `mae` 5x worse). Keep that flush with the
   marker protocol wherever it is ported.

**Measured (`TUROK_NATIVE_STAGELOG=1`, `geometry.c:629`, mask `s1,s2`, frame 60+):** warp 0 = 231 world +
**96 actor** + 15 simple staged/frame; warp 2000 = 171 + **174** + 18; warp 6000 = 54 + **51** + 21. Actor
geometry is 16–48 % of every level's native draws, and the 363/126 totals independently reproduce iter 15's
"364 staged draws/frame" and iter 13's near-clip "35 of 126 behind". **Reusable rules:** (1) when a seam's
transport is "replay the draw at its exact stream position", every per-draw *state* the interpreter derives
from stream position (transforms, ordering, and anything else recomputed eagerly at its command) comes along
for free — enumerate what the interpreter computes eagerly vs lazily before designing a mirror; (2) the
tripwire is any seam that DEFERS draws (batching, sorting, stereo second eye) — that is the moment the
matrix mirror becomes real work; (3) an inert mirror is a trap: `tgfx_load_n64mtx(&m_mOrientation)` at
`romstruc.c:2535` feeds a stack no backend reads, so it looks like S3 is "done" in a way no test can confirm.
Full write-up: [findings/s3-s5-subsumed-by-marker-protocol.md](findings/s3-s5-subsumed-by-marker-protocol.md).

### ★ iter 51 — a screen-filling sky hides its own parity failure; split a golden scene's QA levers
The P1 box carried "the last scene above the gate is `sun` (S12)" for six iterations. Re-measuring the
`sun` golden scene on the current tree gave `mae 4.00` (not 35.39 — that number predated the half-texel UV
fix, the S6 texture publish and the S7 VBO fix), and splitting the scene's two QA levers showed the
attribution was simply wrong: `TUROK_QA_SUN=1` at pitch 0 is **at parity (`mae 1.21`)** while
`TUROK_QA_PITCH=1.0` with no sun carries the whole 4.00. A mask bisect (`s1` 0 → `s1,s2` 0.47 → `+s3` 0.47
→ `+s5` 0.47 → **`+s6` 4.00** → `+s7` 4.00) pins it to S6: the native sky fan, at the one camera angle no
existing golden scene samples (looking up; `TUROK_QA_PITCH=0.5` costs only 0.80, which is why w2000's sky
looked finished at `mae 0.77`). The signed error is a smooth vertical gradient across the two stacked sky
levels (`TOP_OPAC 200`/`BOTTOM_OPAC 127`), horizontally centred and exactly zero below the horizon — a
per-vertex colour/alpha story, not coverage or fetch noise. Two harness rules: (1) a golden scene that
bundles two QA levers (`SUN` + `PITCH`) cannot attribute a failure — split it before believing either;
(2) an arm that mixes seams (`--mask s6` with the world still on the GBI, `mae 7.25`, worse than the full
native mask) is not a parity arm at all when the seam's draw is `Z_CMP`-tested against the other arm's
world — the same "a seam measured alone is not a seam measured in the mask" rule as iter 44's S7.
Full write-up: [findings/p1-tail-is-sky-at-high-pitch-not-s12.md](findings/p1-tail-is-sky-at-high-pitch-not-s12.md).

## Phase 3 — dynamic geometry (S8/S9)
**PD-revision 4 — resource ownership across cart-cache eviction** ([finding](findings/pd-revision-4-resource-ownership.md)).
Removing the interpreter puts the LIFETIME of the GPU objects on the port: Fast3D owned nothing, but a
native renderer builds retained VBO/texture objects out of a cart block that the engine re-decompresses at a
new address by design (`cart.c` `Alloc → DiscardCacheEntry → DeleteCacheEntry`), so each one needs an owner
and a release, and on 3DS they are `linearAlloc`/FCRAM rather than merely wasteful. Three transferable points:
(1) the release must run at **end of frame**, after the interpreter replayed this frame's staged native draws
(and both stereo eyes) — PD's `../perfect_dark/port/fast3d/gfx_pc.cpp:8324` "free at frame reset (NEVER
pdgfxMeshFree mid-frame)"; (2) **★ the refcount must be per OWNER, not per create call** — the texture loader
re-selects the current texture every time its bitmap/palette state changes, so `tgfx_tex_create` is called
~24×/frame on dedup hits at warp 0; counting those made the ledger grow 24/frame forever while nothing could
ever reach zero (measured 20160 entries and climbing), and after making re-adoption idempotent per
`(owner, handle)` the ledger is flat at 303 = 205 meshes + 96 textures; (3) a release hook nobody calls is not
a fix — PD's `pdgfxMaterialFree` had **zero** call sites while every recompile leaked (pdgfx.h:487-493), so
hook `CCartCache__DeleteCacheEntry` **and** `CCartCache__Empty` at the same time as the API. The contract is
made falsifiable with no capture: `TUROK_NATIVE_OWNERTEST=1` (5 checks: dedup shares, 1-of-2 release keeps the
object, last release destroys it, 3 re-adopts = 1 ref) plus a periodic `[reslog] ledger/live` line — and note
that a PC run does NOT exercise the release leg (the 32MB pool never evicted in a 900-frame level reload, 0
releases logged), so absence of a log line is not evidence of zero leaks.

_(ralph appends here)_

## Phase 4 — 2D & map (S10/S11/S14)
**PD-revision 4 — resource ownership across cart-cache eviction** ([finding](findings/pd-revision-4-resource-ownership.md)).
Removing the interpreter puts the LIFETIME of the GPU objects on the port: Fast3D owned nothing, but a
native renderer builds retained VBO/texture objects out of a cart block that the engine re-decompresses at a
new address by design (`cart.c` `Alloc → DiscardCacheEntry → DeleteCacheEntry`), so each one needs an owner
and a release, and on 3DS they are `linearAlloc`/FCRAM rather than merely wasteful. Three transferable points:
(1) the release must run at **end of frame**, after the interpreter replayed this frame's staged native draws
(and both stereo eyes) — PD's `../perfect_dark/port/fast3d/gfx_pc.cpp:8324` "free at frame reset (NEVER
pdgfxMeshFree mid-frame)"; (2) **★ the refcount must be per OWNER, not per create call** — the texture loader
re-selects the current texture every time its bitmap/palette state changes, so `tgfx_tex_create` is called
~24×/frame on dedup hits at warp 0; counting those made the ledger grow 24/frame forever while nothing could
ever reach zero (measured 20160 entries and climbing), and after making re-adoption idempotent per
`(owner, handle)` the ledger is flat at 303 = 205 meshes + 96 textures; (3) a release hook nobody calls is not
a fix — PD's `pdgfxMaterialFree` had **zero** call sites while every recompile leaked (pdgfx.h:487-493), so
hook `CCartCache__DeleteCacheEntry` **and** `CCartCache__Empty` at the same time as the API. The contract is
made falsifiable with no capture: `TUROK_NATIVE_OWNERTEST=1` (5 checks: dedup shares, 1-of-2 release keeps the
object, last release destroys it, 3 re-adopts = 1 ref) plus a periodic `[reslog] ledger/live` line — and note
that a PC run does NOT exercise the release leg (the 32MB pool never evicted in a 900-frame level reload, 0
releases logged), so absence of a log line is not evidence of zero leaks.

_(ralph appends here)_

## Phase 5 / 5b — effects, Fast3D removal, offline bake (S12/S13)
**PD-revision 4 — resource ownership across cart-cache eviction** ([finding](findings/pd-revision-4-resource-ownership.md)).
Removing the interpreter puts the LIFETIME of the GPU objects on the port: Fast3D owned nothing, but a
native renderer builds retained VBO/texture objects out of a cart block that the engine re-decompresses at a
new address by design (`cart.c` `Alloc → DiscardCacheEntry → DeleteCacheEntry`), so each one needs an owner
and a release, and on 3DS they are `linearAlloc`/FCRAM rather than merely wasteful. Three transferable points:
(1) the release must run at **end of frame**, after the interpreter replayed this frame's staged native draws
(and both stereo eyes) — PD's `../perfect_dark/port/fast3d/gfx_pc.cpp:8324` "free at frame reset (NEVER
pdgfxMeshFree mid-frame)"; (2) **★ the refcount must be per OWNER, not per create call** — the texture loader
re-selects the current texture every time its bitmap/palette state changes, so `tgfx_tex_create` is called
~24×/frame on dedup hits at warp 0; counting those made the ledger grow 24/frame forever while nothing could
ever reach zero (measured 20160 entries and climbing), and after making re-adoption idempotent per
`(owner, handle)` the ledger is flat at 303 = 205 meshes + 96 textures; (3) a release hook nobody calls is not
a fix — PD's `pdgfxMaterialFree` had **zero** call sites while every recompile leaked (pdgfx.h:487-493), so
hook `CCartCache__DeleteCacheEntry` **and** `CCartCache__Empty` at the same time as the API. The contract is
made falsifiable with no capture: `TUROK_NATIVE_OWNERTEST=1` (5 checks: dedup shares, 1-of-2 release keeps the
object, last release destroys it, 3 re-adopts = 1 ref) plus a periodic `[reslog] ledger/live` line — and note
that a PC run does NOT exercise the release leg (the 32MB pool never evicted in a 900-frame level reload, 0
releases logged), so absence of a log line is not evidence of zero leaks.

_(ralph appends here)_

## Phase 6 — perf
**PD-revision 4 — resource ownership across cart-cache eviction** ([finding](findings/pd-revision-4-resource-ownership.md)).
Removing the interpreter puts the LIFETIME of the GPU objects on the port: Fast3D owned nothing, but a
native renderer builds retained VBO/texture objects out of a cart block that the engine re-decompresses at a
new address by design (`cart.c` `Alloc → DiscardCacheEntry → DeleteCacheEntry`), so each one needs an owner
and a release, and on 3DS they are `linearAlloc`/FCRAM rather than merely wasteful. Three transferable points:
(1) the release must run at **end of frame**, after the interpreter replayed this frame's staged native draws
(and both stereo eyes) — PD's `../perfect_dark/port/fast3d/gfx_pc.cpp:8324` "free at frame reset (NEVER
pdgfxMeshFree mid-frame)"; (2) **★ the refcount must be per OWNER, not per create call** — the texture loader
re-selects the current texture every time its bitmap/palette state changes, so `tgfx_tex_create` is called
~24×/frame on dedup hits at warp 0; counting those made the ledger grow 24/frame forever while nothing could
ever reach zero (measured 20160 entries and climbing), and after making re-adoption idempotent per
`(owner, handle)` the ledger is flat at 303 = 205 meshes + 96 textures; (3) a release hook nobody calls is not
a fix — PD's `pdgfxMaterialFree` had **zero** call sites while every recompile leaked (pdgfx.h:487-493), so
hook `CCartCache__DeleteCacheEntry` **and** `CCartCache__Empty` at the same time as the API. The contract is
made falsifiable with no capture: `TUROK_NATIVE_OWNERTEST=1` (5 checks: dedup shares, 1-of-2 release keeps the
object, last release destroys it, 3 re-adopts = 1 ref) plus a periodic `[reslog] ledger/live` line — and note
that a PC run does NOT exercise the release leg (the 32MB pool never evicted in a 900-frame level reload, 0
releases logged), so absence of a log line is not evidence of zero leaks.

_(ralph appends here)_

**S1–S11 together (iter 51) — `mae` is solved; the gate has to move to localized clusters.** With every
implemented seam armed on one binary, all ten golden scenes are at `mae <= 2.86` (six at `<= 1.74`) and the
only failures are `max_delta` on a handful of pixels: `>64` deltas cover at most 1.34% of a frame, `>32` at
most 2.31%. The productive next step is therefore **cluster attribution** — `scipy.ndimage.label` on
`max_channel(|ref-native|) > 40`, then the blob's bounding box + mean colour in each arm — which separates
"one draw is wrong" from "the shading model is wrong" in a way no diffuse metric can. Run it, then confirm
ownership with a one-seam arm (`--mask s6`, `--mask s11`, …); a seam that is not armed logging `mae 0.00` is
the vacuity control. This iteration's owners: S1/S2 = a single 132-px object blob whose *screen position is
identical* in both arms and only its colour differs (a lit section resolving to its prelit/env colour, not a
transform bug); S6 = the sky band of the `sun` scene, where three UV/transform hypotheses were measured
negative (no shift, no scale, means within 0.94 LSB) leaving fan overdraw/shading; S11 = one dropped
`[200,200,0]` line pixel owning `max_delta 184` on the whole `map` scene. Two traps this settles: (a) a scene
named after an unimplemented seam measures *something else* — the `sun` scene cannot be measuring S12, whose
readback is still stubbed to the far value (`src/PR/tengine/sun.c:150-160`), and the attribution proves it
(`--mask s6` alone reproduces the residual, `--mask s11` is 0.00); (b) leftover per-frame debug prints
(`sun.c:61`, `sun.c:129`) ride the hot path and belong on the Phase-6 strip list.
See [findings/all-seam-parity-baseline-and-residual-localisation.md](findings/all-seam-parity-baseline-and-residual-localisation.md).

## Cross-cutting lessons
- **Determinism before parity.** A renderer-parity diff is meaningless if the reference frame is
  nondeterministic. On a port that interpolates at render rate from a real-time clock, disable
  interpolation for capture (`TICK_FPS=0`) or the diff is dominated by sub-frame camera motion, not
  the code under test. See [findings/golden-capture-determinism.md](findings/golden-capture-determinism.md).
- **"Sun never renders" on this port = the scheduler thread never runs.** `CSunFrameData__RDPComplete`
  (normally called from the N64 `__scHandleRDP`) must be replicated in the port's `scSendCommand` on the
  finished last task, or `sun.m_Visible` stays FALSE forever and the disc/flare/glare never draw.
- **Match the interpreter's matrix math exactly, and own its quirks.** A native transform path only
  renders a parity frame if its MVP is *bit-for-bit* the interpreter's. Two traps: (1) the HAL's
  `mat_mul(proj, modelview)` + `GL_FALSE` upload equals Fast3D's `MP = modelview·P` + row-major
  vertex read — but only because of the specific multiply order and upload transpose; a different
  composition silently transposes the scene. (2) The N64 `Mtx` is **not** 16 contiguous s15.16
  words: it packs the first 8 words as the integer portion and the last 8 as the fraction, two
  elements per word. Decode it exactly like `gfx_sp_matrix`, or every vertex is garbage. See
  [findings/game-fed-transform-seam.md](findings/game-fed-transform-seam.md).
- **When the game builds the DL before the interpreter runs it, feed the native HAL from the
  game, not the interpreter.** Reading live matrix state inside the interpreter (gdx-3ds/PD style)
  needs a handoff in a shared, off-limits file; mirroring the game's own `gSPMatrix` emits into the
  HAL stack (the spec's model) keeps every edit in `port/` + game source, and is exact because the
  emit-site values are the same numbers the interpreter consumes. Revisit the interpreter-internal
  route only when a pass genuinely needs state that never appears in the DL.
- **KNOW WHEN THE FRAME IS CLEARED BEFORE YOU PLACE A NATIVE DRAW.** On this port the frame's
  colour+depth clear is **not** at frame-open: `gfx_start_frame` only sets a pending flag, and the
  actual `glClear` runs inside the first `gfx_run` of a presented frame. The game builds the whole
  DL (`BuildDispList` → `CGeometry__DrawSection`) *before* that `gfx_run`, so a native draw emitted
  from a build-phase seam is **wiped by the clear**. Drawing after `gfx_run` composites over the HUD
  (same DL, text last). The safe pattern is an **interpreter-side retained draw replayed between the
  clear and the HUD** (marker protocol — `G_NOOP`/`gDPNoOpTag`, precedent at `gfx_pc.cpp:2942/2952`);
  the alternative (move the clear to frame-open) only works if you also suppress the interpreter's
  world DL. This is the same class as PD/gdx-3ds: the draw *ordering* is owned by the interpreter,
  so the draw must be injected *through* it, not around it. See
  [findings/native-texture-seam.md](findings/native-texture-seam.md).
- **Mirror the interpreter's texel decode byte-for-byte, in one place.** A native texture upload that
  disagrees with `gfx_pc.cpp` by a nibble order, a palette byte-swap (`gfx_dp_load_tlut` stores
  `PD_BE16(src)`), or the `SCALE_5_8` rounding renders subtly-wrong colours that are hard to spot.
  Decode at the *same gate* the interpreter uses (the engine's `loadBitmap||loadPalette` cache gate),
  content-hash the **decoded** bytes (stable across cart-cache relocation), and A/B a golden frame
  (`TUROK_NATIVE=sN` vs `=0`) to prove it inert until the draw lands. Note the five retail formats
  (CI8/CI4/CI4-IA/32RGBA/MM16RGBA) are each exercised by different scenes — a clean CI4-only census
  does not verify the others.
_(ralph appends here)

## Harness / tooling notes (reusable for any GBI-removal ralph run)
- **Agent runner:** the loop drives `pi-host` (full-egress launcher) rather than `pi`
  (`pi` runs sandboxed as `piagent` with no egress except the LiteLLM proxy, so it cannot
  reach the obsidian MCP or write the vault). See `docs/gbi-free/RALPH.md`.
- **Model:** `litellm/deepseek-v4.1-flash-th`, auto-falls back to `litellm/deepseek-v4.1-flash`.
- **Knowledge base:** the obsidian MCP (`write_note`) writes to the *same* vault that lives on
  disk at `/mnt/nas/Vaults/port-docs`, so the MCP path and the on-disk fallback are the same
  destination reached two ways — the fallback is coherent, not a second vault.
- **Build gate:** `tools/build_port.sh` compiles every TU fresh to a local dir (NFS timestamps
  defeat `make`); it is fast enough to run as a per-iteration self-heal gate.
- **Prior art to mine (adapt, don't copy):** `../gdx-3ds` (F-Zero X 3DS) already removed its
  Fast3D interpreter and ships a hybrid native PICA200 renderer — see
  `../gdx-3ds/docs/NATIVE-RENDERER.md`, the interp seam in `port/3ds/gfx/gdx3ds_interp_seam.h`,
  the combiner→TexEnv mapper `port/3ds/gfx/n64/gdx_cc.cpp` + `docs/research/combiner-census.md`,
  the VBO/retained-list bake (`gdx3ds_mesh.cpp`/`gdx3ds_vbopack.h`/`gdx3ds_track_retained.h`),
  the dual-render verify harness `gdx3ds_verify.h`, and the per-feature runtime levers
  `gdx3ds_native_cfg.h` (≈ our `TUROK_NATIVE` mask). Caveat: gdx-3ds is a decomp on F3DEX2 +
  libultraship; Turok is original source on F3DEX 1.x NoN + Banjo Fast3D — architecture and
  methodology transfer, exact microcode/combiner semantics do not. Also `../perfect_dark`
  (spec §7) and TurokEX/KPFGen (spec §0/§5).

### TEX_EDGE / alpha-compare: two coverage rules on the COMBINER OUTPUT, and both were inert (iter 18, corrected iter 21)

**★ CORRECTED (iter 21) — this section previously claimed the opposite.** `CVG_X_ALPHA`
(Turok's `*_TEX_EDGE` render modes) does **not** test the raw sampled texel. In Fast3D the fragment
shader assigns `texel = <evaluated colour combiner>` (`port/fast3d/gfx_opengl.cpp:497-520`), then
mixes fog into `texel.rgb` only, and only *then* applies
`if (texel.a > 0.19) texel.a = 1.0; else discard;` (`:524-526`). The rule therefore acts on the
**combiner output alpha**. `G_AC_THRESHOLD` (the `MATERIAL_MASK` path's second, independent
`other_mode_l` field, `src/PR/tengine/geometry.c:1163-1167`) is applied the same way as
`if (texel.a < 8.0/256.0) discard;` (`:541`), after the edge rule. **Both were missing from the
native path:** `u_edge` was uploaded as a constant 0 (dead branch) and the edge family was instead
discarded on `c.a < 0.5` from `apply_render_state`; the threshold had no representation at all.
Now: `s_tex_edge` from the render mode + `TGFX_MF_ALPHA_MASK` from `MATERIAL_MASK`, both uploaded
per draw in `upload_material_uniforms` (a de-duped material must not inherit the previous draw's
coverage rule). Measured neutral at w0/w2000 (`mae 5.67/4.98` either way) — 487 of 4001 world draws
at warp 0 are TEX_EDGE, but for this content the combiner alpha sits on the same side of both
thresholds, so **the residual there is not the coverage rule**; keep the change for fidelity.
See [findings/tex-edge-rule-corrected.md](findings/tex-edge-rule-corrected.md).

Two process notes carried forward from this iteration:

1. **Eliminate the state-leak family before chasing state.** `TUROK_GLDBG=1` dumps the viewport,
   scissor box/enable, blend/depth/depth-mask, program and VAO at each `gfx_dp_fill_rectangle`.
   One run showed the native draw leaves the context untouched, which killed the scissor hypothesis
   that the RANGE bisect had appeared to support.
2. **`TUROK_NATIVE_RANGE=a,b` is not a per-draw isolator.** Staging replaces *every* section's
   `gSPDisplayList` with a marker, so out-of-range sections are not drawn at all (they do not "stay
   on the GBI path"). `RANGE` therefore only distinguishes "world missing" from "world black";
   `ONLYMESH`/`SKIPMESH` are the correct isolation tools.

### S4 — frame setup: the clear is an INTENT, executed only by the frame owner (iter 19)

Turok emits its clears as RDP fill rects from `CEngineApp__ClearBuffers` *during the build
phase*, and the port opens the frame at the previous present — so a `tgfx_begin_frame()` clear
cannot know this frame's fog colour. Landed instead: `tgfx_set_frame_clear()` records
{fill5551, depth, letterbox band} at the build site (`tengine.c`, `TGFX_SEAM_S4`), one shared
band decomposition (`tgfx_frame_clear_bands`, with `TUROK_NATIVE_FRAMETEST=1` proving coverage /
ordering / colours without a GPU), and a per-backend executor that is inert until
`tgfx_frame_owned()` flips (Fast3D owns the clear today → `TUROK_NATIVE=0` and `=s4` are both
`AE=0` vs the golden). Executors must be real clear ops, never full-screen quads (PICA has no
mid-frame clear, so a quad inherits alpha test/TEV/cull —
`30-architecture/patterns/quad-emulated-clear-inherits-the-raster-pipeline.md`). Details:
[findings/s4-frame-clear-intent.md](findings/s4-frame-clear-intent.md).

### Reading the residual: block maps, scene-env parity, and what a skip-probe can prove (iter 23)

**Do not pick the next seam from the whole-frame `mae`.** Render the *signed* difference
(`ref - native`) and read it as a block map: at w0 the remaining S2 error is two populations with
opposite character — a broad patch ~30 levels *brighter and bluer* (toward the fog colour) with no
edge structure (a state/alpha defect), and the left cliff where the means agree to 0.5 LSB but the
native `sd` is 26.9 vs the reference's 23.3 (a texture-detail/minification defect). w2000's worst
band is the same y≈320-400 strip. Averaging those into one `mae` is how two iterations ended up
aimed at the fog and at the wide untextured `cc=19` lit-solid family — both **refuted by
measurement**: `fog 0` on *both* arms raised the region `mae` (9.98 → 10.73) and left the native
still `+6.2` brighter; and `SKIPMESH` on the four biggest staged draws (meshes 9/1/2/8) moved the
whole-frame `mae` by ≤0.02 with the hot region unchanged at 9.9821, so they never covered it.

Two harness rules that generalize to any GBI-removal ralph:

1. **A per-draw probe must reproduce the A/B scene's env exactly** (`w0` = `TUROK_WARP=0
   TUROK_MAX_FRAMES=200 TUROK_CAPTURE_FRAME=120`). A probe run missing `TUROK_WARP` boots the
   attract path — a different scene, ~21 staged draws instead of the level's set — and reports
   `mae ≈ 53` against the stored golden, which is indistinguishable from "the world stopped
   drawing". Assert the probe reproduces the baseline scalar before trusting anything derived
   from it, and treat the scene table in `tools/golden_capture.sh` as the one source of env truth
   (grab it with the same `sed` extraction `tools/golden_ab.sh` uses rather than retyping it).
2. **A skip-probe can only prove COVERAGE.** Deleting a draw always leaves a hole, so "mae got
   worse" is the expected result for any draw with area and says nothing about its correctness
   (mesh 7 is the example: skip ⇒ 5.20 → 13.61). An isolator must *substitute* the other path,
   and its "select nothing" case must be verified to equal the pure-GBI frame at `mae = 0`; that
   self-check is what tells you the fall-through actually works.

Also noted: `TUROK_NATIVE_BOXLOG`'s NDC rect is not yet usable as a *screen* rect — its `y` never
goes negative over a frame the world fills, and mesh 7's logged box (13% x 18% of the frame)
cannot explain the `mae` swing its removal causes. Emit clip-space `w` and the pixel rect, or fix
the mapping, before attributing a screen region to a mesh. Details:
[findings/residual-localization-per-draw-probes.md](findings/residual-localization-per-draw-probes.md).

### Attribute pixels to draws, and never measure a factor from the colour

The single most useful pair of instruments on this project is **a draw-ID buffer** and **a paired
factor map**, and both exist to kill a class of wrong conclusion: *inferring a per-pixel quantity
from the final colour*. On w0 the "fog factor is ~2.7x too large on the mid-distance ground" was
derived by dividing observed colour deltas by a base colour — it read as a solid, repeatable
measurement and it was wrong. Painting the fog factor itself, on each side of the seam, from the
same live MVP, printed the truth in one capture: the ground plane that owns 75 % of the band is at
**4.8/255**, the interpreter is at **0.0**, and the 21 % band average comes from **~22 % of the band
held by five small far draws at fog 171-245 that the reference does not show there at all**. The
"fog error" was far geometry surviving a depth test.

Rules that fall out of it:

1. **A colour delta is a product of many terms; measure the term.** Bake a debug output into both
   shader paths (this project: `TUROK_GBI_FOGVIS` / `TUROK_TGFX_FOGVIS`, and `TUROK_NATIVE_IDBUF`
   for ownership) and diff *those* images. Two env-gated lines in each fragment shader bought back
   an iteration that a colour-ratio estimate had already spent.
2. **Attribute before you fix.** The draw-ID buffer is the non-destructive isolator a skip-probe
   cannot be: it forces depth-write and disables blending, so one capture says who owns every pixel,
   and the printed mesh index matches `BOXLOG`'s `mesh=`, resolving straight to `cc/rm/fl/tex`.
3. **Beware a "fix" that only makes the symptom's *signature* go away.** `NOFOG` collapsed the blue
   tint — because it un-fogged the intruding far draws, not because the ground was over-fogged — and
   it tripled whole-frame error (`mae 5.20 → 13.84`). A local improvement with a global regression is
   the signature of removing a symptom rather than a cause.
4. **A gate that measures inert is still a result.** `tgfx_set_geom_fog()` (publish the interpreter's
   live `G_FOG` bit at the marker, require it for native fog) changed no pixel on w0/w2000, which
   *refutes* "we fog draws the interpreter does not" for the world pass and localises the item to
   depth + texture detail. Land it anyway: it is the interpreter's own rule, and the 2D/UI passes do
   clear `G_FOG` (`scene.c:3982`, `fx.c:1296`, `pause.c:1628`).
5. **Check the handle/index convention before an "inert" verdict.** `TUROK_NATIVE_ONLYMESH` compares
   the mesh *handle* while `BOXLOG` prints the array *index* (= handle−1), so `ONLYMESH=7` isolates
   `mesh=6`. A probe that silently selects the wrong draw reports "no effect" and looks like a
   refutation. This cost an iteration.

Details: [findings/draw-id-attribution-and-fog-factor-maps.md](findings/draw-id-attribution-and-fog-factor-maps.md).

### ★ A clipped polygon must be FANNED into a triangle list (and the count invariant is the cheap test)

The near-clip consumer appended the Sutherland-Hodgman **polygon** straight into the vertex buffer
it submits as `GL_TRIANGLES`. For a straddling triangle the clip returns a 3- or 4-vertex polygon;
4 verts in a triangle list means **one** triangle is drawn (68.5 % of the quad's area lost — the
hole a camera hugging a surface shows the world through) **and** the leftover 4th vertex is
consumed as the first vertex of the *next* triangle, so every following triangle in that mesh is
assembled from the wrong vertices. The mesh corrupts from its first straddling triangle onward,
including geometry nowhere near the eye plane. Fix: a shared `tgfx_clip_fan_indices(np, idx[6])`
in `tgfx_common.c` returning always a multiple of three (`0,1,2` / `0,1,2 + 0,2,3`), used by the
backend that emits the draw, so the future C3D consumer cannot re-derive it. Measured effect of
that one fix on the A/B (`s1,s2` vs `0`, EGL 640×480): **w6000 `mae 32.30 → 4.01`**, w0 `5.47 →
4.81`, w2000 `4.80 → 3.63` — w6000 is the only scene with many straddling draws, and it went from
the worst scene by 6× to parity with the rest. Assert the *count* invariant (`emitted % 3 == 0`)
alongside the geometric one; a degenerate quad can pass an area test while still misaligning the
buffer. And remember the second trap found here: the first version of the self-test used `fabsf`
in a TU without `<math.h>` — implicitly declared as `int f()`, so it returned garbage and
*manufactured* a confident wrong measurement (`np=3` for a case that clips to a quad). Details:
[findings/near-clip-quad-fan-triangle-list-alignment.md](findings/near-clip-quad-fan-triangle-list-alignment.md).

### ★ Measure depth before you blame it: a host-side depth readback, and the "obvious" depth bug that wasn't (iter 26)

Two iterations (23, 24) reasoned about the w0 residual through *colour* and concluded the native path let
far geometry bleed through the near ground — plausible, because the fog-factor pairing and the draw-ID
attribution both pointed at far draws. Building the depth oracle took ~one iteration and **refuted it
outright**: over the whole ground band the two arms' depth buffers are identical to `max |Δd| = 0.000000`.

How to build it (cheap, arm-agnostic, non-perturbing — prefer this over a shader depth-visualisation):

* `glReadPixels(GL_DEPTH_COMPONENT, GL_FLOAT)` of the **same FBO the colour capture reads** (EGL path:
  `port/fast3d/gfx_egl.cpp gfx_egl_save_depth`), written as `"TDPT"` + `int32 w,h` + `float32[h*w]`
  rows bottom-up. Both arms render into that one FBO, so one reader is like-for-like by construction.
* Compare in **world units** ("the native ground is 40 units further"), not raw window depth: for this
  port `z = near/(1-d)`, `near = 4`. `tools/depth_diff.py` prints coverage split (`only A` / `only B` —
  a *coverage* bug and a *wrong-depth* bug are different failures), block maps of `mean |Δz|`, and PPM
  distance maps.
* **★ Sample at the right point in the frame.** Turok clears the z-buffer mid-frame just before the
  first-person weapon (`gfx_pc.cpp:2882`), so an end-of-frame readback contains **2.8 % of the pixels**.
  Hook the dump at a depth-only clear (`clear_depth && !clear_color`) and dump on *every* one — the frame
  opens with a depth-only clear at the head of each later display list (`gfx_pc.cpp:3699`), so "first"
  is empty and "last" is the world. (That the file ends up as world depth is itself proof the port's
  weapon z-clear really runs on PC.)
* Gate on a real threshold ladder, not one number: 23.9 % of pixels differ by >1 ULP of a 24-bit depth
  buffer at distance (harmless far-plane quantisation), 1.12 % by >1e-4, 0.09 % by >1e-3. Only the last
  two classes are findings.

Result to carry forward: the residual on identically-owned pixels is **shading** (TRILERP/`MM16RGBA`
detail + the fog fold), and **100 % of the remaining depth disagreement is confined to the sky band**
(`x128..476 y0..278`) — i.e. the next seam is S6, not more S2 depth work. Generalisable: when a
GBI-removal residual *could* be visibility, spend one iteration on a depth oracle before any reasoning
about which draw owns what; and never trust a "first clear of the frame" hook on an engine that clears
depth more than once per frame.

Finding: [findings/depth-buffer-ab-instrument-and-ground-depth-refutation.md](findings/depth-buffer-ab-instrument-and-ground-depth-refutation.md)

### ★ Localise the residual to ONE staged record — and don't reason about the near-clip, measure it (iter 27)

Two levers already existed for per-draw isolation and they are **not** interchangeable, which is the
whole lesson. `TUROK_NATIVE_RANGE=a,b` replays only staging records `[a,b)` — but the marker *replaces*
the section's `gSPDisplayList`, so a record outside the range is not drawn **at all**, making `RANGE`
**destructive**: `RANGE=0,8` reads `mae` 26 and looks like "these 8 draws are terrible" when it is
really "355 sections are missing". `TUROK_NATIVE_ONLYMESH="h,…"` draws the named meshes natively and
leaves everything else on the GBI path — **non-destructive**, so it answers "is this draw wrong?".
Bisect *by position* with `RANGE`, bisect *by identity* with `ONLYMESH`, and never read one as the other.

Applied at w0 that pair is decisive: the residual band is staged **record #8 = mesh 7** (18 tris,
`cc=12 rm=9 fl=0x5`, `wmin=-153.8`, the near-straddling ground plane). `RANGE=0,8` alone reproduces the
band; `RANGE=0,7` does not; and `ONLYMESH=7` is *pixel-perfect* — because Fast3D's later geometry then
covers it. So the mesh does not "shade wrong"; the native *composition* of it leaves fogged far-surface
pixels uncovered. `TUROK_TGFX_FOGVIS` quantifies it: fog **0.35 over the band natively vs 0.00 on the
GBI path**.

Then the refutation. The obvious inference is "the CPU near-clip is cutting a triangle GL would have
clamped, so on desktop GL — where `gfx_opengl.cpp:1130` enables `GL_DEPTH_CLAMP` — delete the cut and
the two arms become identical". **Measured, it is the opposite**: clip OFF gives w0 4.516→4.529,
w2000 3.662→3.990, **w6000 4.043→12.289**. The cut's value is the `BEHIND ⇒ skip` leg: under
`GL_DEPTH_CLAMP` a behind-the-eye triangle is *not* clipped, it is rasterised with a garbage projection
at a clamped (near) depth and therefore paints over everything — so dropping those draws matches the
reference far better than faithfully drawing them does. The cut stays ON, now behind a documented
one-word lever (`TUROK_NATIVE_NEARCLIP=0`, `port/src/tgfx_gl.c near_clip_enabled()`) so the experiment
is repeatable without an edit. Generalisable: "the other path has a hardware feature that makes this
step unnecessary" is a *hypothesis about depth semantics*, and depth semantics are exactly the thing
that does not behave the way the API name suggests — A/B it in the straddling-heavy scene, not in the
one you are debugging.

Finding: [findings/residual-localized-to-one-staged-record.md](findings/residual-localized-to-one-staged-record.md)

### ★ TEXGEN (reflection map): publish the interpreter's transformed lookat axes, don't re-derive them

`MATERIAL_REFLECT_MAP` sections set `TGFX_MF_TEXGEN` but had no native texcoord generator, so they sampled their
stored texcoords while the GBI path recomputes s,t from the vertex normal and the camera-derived lookat axes
(`gfx_pc.cpp:1558-1602`). The fix is 4 lines of shader plus one publish: `tgfx_native_set_lookat` hands the native
vertex stage `rsp.current_lookat_coeffs` at the same NOOP marker that already publishes the light coefficients, and
the shader reproduces `uv = (clamp(dot(n,L)/127,-1,1)+1)*0.25*tex_scale` (the material's `tex_scale` already bakes
the reflect-map `1<<(6+widthShift)` override from `geometry.c:646-651`). Two traps are worth carrying to any port:
(1) because a native marker *replaces* the section's vertex load, lazily-computed coefficients must be forced at
the marker (`lights_changed`) or the first frame uses never-computed axes; (2) **a faithful seam can be measured
inert** — this one is `mae`-neutral at w0/w2000/w6000 (4.81 / 3.63 / 4.01, unchanged) even though the family exists
(150–372 draws/frame, flags `0x0000000f`), because those surfaces own no visible pixels in those scenes. Record
which scene *would* falsify it (here: the Acclaim-logo stage, whose lookat the game rotates specifically to animate
the reflection map, `camera.c:983-988`) instead of calling it proven. Details:
[findings/texgen-reflection-map-seam.md](findings/texgen-reflection-map-seam.md).

### S2 / Phase 1 (iter 29) — the second fog rule, and why TEXEL1 is a dead end

Fog is gated **twice**: `G_FOG` decides a fog *factor* exists, `other_mode_l` decides it is *mixed in*
(`gfx_pc.cpp:1845`). Turok `G_RM_PASS__…` draws are unfogged by the interpreter, so the native path now
consumes a `tgfx_set_draw_fog()`, mirroring the interpreter expression at the marker (measured neutral,
kept because it is the faithful rule). Separately: Fast3D's TEXEL1 tile offset collapses to tile 0 for
`TEXTURE_EFFECT_NONE` (`gfx_pc.cpp:1666`), so `G_CC_TRILERP` is *already* plain `TEXEL0` in the reference —
building a native mip-1 sampler would move away from the oracle. Details:
[findings/blend-derived-fog-gate-and-trilerp-collapse.md](../findings/blend-derived-fog-gate-and-trilerp-collapse.md).

### ★ S2 — per-draw COLOURS are display-list side effects too: capture them at the emit site (iter 41)

The S2 material builder was built on the (correct) rule "never re-derive the combine/render choice —
copy the numeric mode id the game already decided". That rule does NOT extend to **colours**: on the
`fx_mode` path `CGeometry__DrawSection` *overrides the prim/env it emits* (env = `fx_color[0..3]` for
every fx branch; prim ALPHA = `fx_color[4]` for `FXMODE_TOCOLORANDTRANSPARENT`; env alpha =
`fx_color[3]` in the pseudocolor branch) while `turokMaterialFromSection` published the cart's
`m_Color`/`m_BlackColor`. Result: an enemy melting / freezing / regenerating / glaring rendered its
combine correctly but mixed toward the **wrong constant**, i.e. the effect vanished on the native
path and only there. Fixed by capturing the emitted prim/env into two file-scope byte arrays at the
emit sites (`src/PR/tengine/geometry.c:48-95`, wrappers `turokEmitPrimColor`/`turokEmitEnvColor`,
per-section reset seeded from the cart colours so a non-emitting branch keeps the old behaviour).
**Transferable: a colour the interpreter receives as a COMMAND (prim/env/fog/blend/fill) is not a
function of the material id — publish it from the emit site, exactly as this port already publishes
depth/ZMODE from the interpreter (iter 31).** Measuring it needed a new instrument because a live
fx scene cannot be scripted headlessly (zero fx sections in 200-frame runs at warps
0/2000/3000/6000/8000): `TUROK_FXFORCE=<FXMODE_*>` forces one fx mode on every section **in both
arms** (it changes the scene, never one renderer — the same discipline as a golden scene's env), and
`TUROK_NATIVE_FXOLD=1` restores the pre-fix derivation so the fix is falsified inside ONE binary.
`--mask s1,s2` at w0/frame 120 (`mae` 8-bit, native vs GBI ref): TOTRANSPARENT 3.78→**1.73**,
TOCOLOR 17.52→**0.10**, FROMCOLOR_TOTRANSPARENT 54.92→**1.67**, TOCOLORANDTRANSPARENT 25.52→**0.88**,
GLARE 18.37→**0.58** — every fx mode now sits at the non-fx world baseline (iter 39's `mae 1.23`),
and the default `TUROK_NATIVE=0` path stays `AE = 0` against the golden `w0`. Full write-up:
[findings/s2-fx-mode-prim-env-publication.md](findings/s2-fx-mode-prim-env-publication.md).

### Combiner fidelity — the CYCLE TYPE gate (iter 30)
`g_turok_cc_selectors` is a **2-cycle** table (16 selectors/row) but the draw decides how many cycles the
RDP runs: Fast3D generates the cycle-2 combiner only for 2-cycle draws (`gfx_opengl.cpp:504`) and Turok's
world display list is `G_CYC_1CYCLE` (`dlists.c:42`). A native evaluator that always runs both cycles is
wrong for every mode whose cycle 2 is not `G_CC_PASS2` (identity) — mode 12 `TRILERP__MODULATERGB2` is
`TEXEL0*SHADE`. Now published per draw (`tgfx_set_cycle_2cyc`, `u_2cyc`) from the interpreter's own
expression. Measured inert on w0/w2000/w6000 (`mae 4.81/3.63/4.01`), so the remaining residual is not this;
finding: [findings/cycle-type-cycle2-combiner-gate.md](findings/cycle-type-cycle2-combiner-gate.md).

### Depth state is the interpreter's, not the render-mode id's (iter 31)

The native S2 draw inferred depth from the render-mode id and never programmed a depth *function*, so it
inherited whatever Fast3D left bound. Fast3D never derives depth from the render id at all: `G_ZBUFFER`
(geometry_mode), `Z_UPD`/`Z_CMP`/`Z_PS_PRIM` (other_mode_l) and `ZMODE` (which selects GL_LEQUAL vs
GL_LESS, plus DEC's polygon offset — `gfx_opengl.cpp:796-817`) are STATE, and two of them cannot be
expressed by a render id. Factor the interpreter's expression into ONE helper used by both its own
`set_depth_mode` site and the native marker, and apply the result **per draw** (a material bind de-dups
on the key, so a bind-time apply leaves a de-duped draw with the previous draw's func). Measured at warp 0
(`--mask s1,s2`, EGL, frame 120): `mae 4.81 → 4.46`, `max_delta 103 → 87`; w2000 unchanged. Full note:
[findings/native-depth-state-seam.md](findings/native-depth-state-seam.md).

### ★ Compare the uploaded BITMAPS before comparing filters (iter 32)

Two turns of notes attributed warp 0's residual to a texture-detail/LOD defect. A 20-line checksum census
refutes the whole family in one run: `TUROK_GBI_TEXCEN=1` (`[gbitex] w= h= sum=`,
`port/fast3d/gfx_opengl.cpp:747-751`) vs `TUROK_TEX_CENSUS=1` (`[texcensus] … sum=`,
`port/src/tgfx_gl.c:706-712`) shows **0 cases of the same checksum at different dimensions** — both paths
upload the same world bitmaps at the same sizes (ref-only entries are the non-POT 2D/HUD tiles the native
path does not draw yet). So the residual is **not** content, **not** mip LOD and **not** anisotropy
(`current_anisotropy_level` defaults to 0 → 1.0 = disabled, and the reference only sets the sampler param
when it generated mips, `port/fast3d/gfx_opengl.cpp:780-783`). What is left is *number format*: the
interpreter truncates UV to 1/32 texel (`port/fast3d/gfx_pc.cpp:1520-1521`), accumulates lighting in `int`
with per-light truncation (`:1546-1557`), and stores the per-vertex fog factor in a `uint8_t` (`:87`,
`:1643-1653`, re-expanded at `:2097`) — the native path keeps all three in float. The measured signature
matches that exactly: zero-mean, content-correlated speckle with the native frame 6-10 % higher in local
`sd`, which blurring cannot remove (7.49 vs 8.00) and a global 1-px shift only shaves 15 % (9.05 → 6.85).
Next honest step if it is worth chasing: one "per-vertex quantity parity" change (quantize all three), A/B
it; if `mae` does not move, the rest is the AA/RA coverage floor. Full note:
[findings/texture-set-parity-and-residual-quantization.md](findings/texture-set-parity-and-residual-quantization.md).

### ★ Quantization is not the residual, and a CPU-side interpreter guard does not transfer to a shader (iter 33)

The interpreter quantizes every per-vertex quantity — shade accumulated in an `int` with a truncation
*past each light* (`gfx_pc.cpp:1541-1554`), the fog factor stored in a `uint8_t` (`:1645-1653`), the UV
truncated to integer texel units before the `/32/width` normalisation (`:1524-1525`). All three are now
implementable behind one lever (`TUROK_NATIVE_QUANT`, `port/src/tgfx_gl.c`) and all three are **measurably
slightly worse than the float path** (w0 4.46→4.53, w2000 3.63→3.69, w6000 3.65→3.70 `mae`), which closes
the "number format" line: what is left on w0/w2000 is the AA/RA coverage floor. Two transferable lessons
came out of building the experiment. (1) **Never copy a CPU-side interpreter guard into a GPU shader**:
`winv = 1/w; if (winv < 0) winv = INT16_MAX;` is correct for a CPU pass that shades *every* vertex it is
handed, but a shader only shades fragments that survive the GPU clipper — copying it took w2000 from
`mae 3.63` to **8.61** (reverting the form restored 3.63 exactly, same tree, same frame). Copy the formula,
not the guard. (2) **A per-draw state de-dup is only safe if every uniform the bind sets is also re-asserted
per draw**: the CPU near-clip path overrides `u_texScale` to `(1,1)` (its uv are pre-normalised), and a
following draw whose material key matched de-duped inside `tgfx_bind_material` and never re-ran
`set_frame_uniforms`, inheriting that override — a raw-texcoord scale on a whole mesh. Fixing it (re-assert
per draw) is `mae 4.01 → 3.65` at warp 6000. Finding:
[findings/per-vertex-quantization-parity-refuted.md](findings/per-vertex-quantization-parity-refuted.md).

### iter 34 — "morph sections stale" (S1/S2): a morph node is not a static mesh, and the gate is `nParts >= 3`

The combiner box listed "morph sections stale" as an open fidelity gap; it is really an **S1 capability**
bug, and a stronger one than "stale". `CGeometry__Morph` (`src/PR/tengine/geometry.c:2220`) blends a node's
frame parts (`2 .. nParts-1`) into the *destination* part `isParts[even_odd]` **in place**, and its callers
submit exactly that destination part (`src/PR/tengine/romstruc.c:1746-1749`, `:10042` — warp portals and
`AI_IsMorph` props). So a VBO baked once at decompress is stale **and** belongs to a different part than the
one being morphed. `nParts >= 3` is the structural marker (it is `CGeometry__Morph`'s own gate), so those
sections now keep their `gSPDisplayList` (`geometry.c:2113-2136`, `turokNativeMorphSectionSkipped()`), which
is the same by-capability native-vs-GBI decision PD makes at the emit site (§43.26). Census: 32+ sections at
warp 0 (`TUROK_NATIVE_MORPHLOG=1`). A/B is **parity-neutral** (w0 `mae 4.46`, w6000 `3.65` — unchanged; no
morph geometry is on screen in those scenes), so this is a correctness fix awaiting a portal capture, not a
parity win. ★ Transferable: **any load-time mesh bake is invalid for a section with an in-place vertex
writer** — find the writer and gate by its own predicate, instead of hoping the snapshot is fresh. Finding:
[findings/morph-sections-are-not-static-meshes.md](findings/morph-sections-are-not-static-meshes.md).

### S6 / S8 — dynamic (per-frame) geometry: stage COPIES, replay at the marker
`CScene__DrawSky` (`src/PR/tengine/scene.c:3895`) rebuilds its fan every frame from the frustum
corners and emits `gSPVertex(3)`+`gSP1Triangle` per side (`scene.c:4246`), so its vertices are
scratch owned by the build pass and cannot ride S1's content-hashed static mesh. The seam added
`tgfx_native_stage_dyn()` / `tgfx_draw_dyn_mvp()` (header + `port/src/tgfx_common.c` transport +
`port/src/tgfx_gl.c` consumer + `port/src/tgfx_c3d.c` stub): copy the float vertices into a
per-frame pool, stage `{material, prim, slice}`, emit the SAME `gDPNoOpTag` marker where the
`gSPVertex`/`gSP1Triangle` pair would have gone, and let the interpreter replay it with its live
MP. The pool rewinds in `tgfx_native_end_frame()` with the static list (PD failure-catalogue #7).
★ Never call the immediate `tgfx_dyn_draw()` from a mid-DL build site — it submits before the
interpreter's clear and before any MVP (the adversarial ordering inversion, 5x `mae`).
Inert until the scene.c sky consumption lands. See
[findings/dynamic-staged-draw-transport.md](findings/dynamic-staged-draw-transport.md).

### Iter 36 — the sky fan rides the dynamic marker transport (S6 consumer landed)

`CScene__DrawSky` (`src/PR/tengine/scene.c`) now stages ONE `tgfx_native_stage_dyn` for its whole
per-frame fan instead of emitting `gSPVertex`/`gSP1Triangle` per side, with the NOOP marker in the
fan's DL position (the `else` keeps the Gfx emit; a failed stage falls back to the fan). The material
copies `current_combine_mode`/`current_render_mode` and reuses the texture handle the texture seam
already published, and the UV multiplier is the sky's own `gSPTexture` argument (`(1<<widthShift)*384`),
so nothing is re-decided. Verified scoping: w0/w6000 are byte-identical (`mae 0.00`, no sky in those
levels) and w2000's difference is confined to the sky band with `y>=240` byte-identical — but the
native sky OVER-paints (band `mae 4.86`, signed R difference `-17.7` at the top row grading to 0,
while skipping the draw reproduces the reference at `mae 0.49`). Next: the per-fragment contribution
(`G_CC_ROB_PSEUDOCOLOR_SHADEALPHA` = `(ENV-SHADE)*TEXEL0+SHADE`, CI4_IA palette alpha, `rm=13`'s
coverage rule, depth), not the transform. Full numbers + candidates:
[findings/dynamic-staged-draw-transport.md](findings/dynamic-staged-draw-transport.md).

### Iter 37 — the iter-36 "the native sky over-paints" lead was a MISSING TEXTURE, not the combiner

The S6 consumer builds its material from the handle `CTextureLoader__LoadTexture` publishes into
`g_turok_native_tex` — and that publish sat inside `if (g_turok_native & TGFX_SEAM_S2)`. So the arm
iter 36 measured (`--mask s6`, world still on the GBI) staged the fan with `mat.tex == TGFX_NULL`;
the shader substitutes `t0 = vec4(1.0)` when untextured (`port/src/tgfx_gl.c:322`), which collapses
`G_CC_ROB_PSEUDOCOLOR_SHADEALPHA` to `RGB = ENV` with `alpha = shade.a` — i.e. one flat env-coloured
fan carrying the authored `TOP_OPAC(200) → 0` gradient. That IS the measured `-17.7 → 0` band
gradient. **The seam was not shading wrongly; it was drawing an untextured quad, because a different
seam's flag owned the producer of its input.** One run of the new per-draw census
`TUROK_NATIVE_DYNLOG=1` printed `tex=0 0x0` and settled it.

Landed: `TGFX_SEAM_TEXTURE_USERS` (= `S2|S6|S8|S9|S10`) is now the publish gate
(`port/include/turok_gfx.h`, `src/PR/tengine/textload.c`), so a new texture consumer adds its bit
instead of silently inheriting `TGFX_NULL`; and the consumer refuses to stage an untextured native
draw (`CScene__DrawSky` clears `skyNative` on `TGFX_NULL` → the GBI fan keeps the sky). Measured
(`--mask s6`, EGL 640x480, frame 120, same binary): w2000 `mae 3.71 → 0.77`, `max_delta 47.59 →
15.11`; w0/w6000 stay `0.00` (no sky → inert); the S2 arm is unregressed (`mae 4.46 / 87`).
**Reusable rules:** (1) a producer's lifecycle must not depend on another feature's consumer gate —
when a shared per-frame input gains consumers, the gate must be the union of the consumers, not one
of them; (2) a dynamic consumer must treat `tex == TGFX_NULL` as "do not draw natively" (an
untextured N64 draw plus a `TEXEL0` combiner is a flat colour, never a subtle difference); (3) `t0 =
vec4(1.0)` makes a missing texture look like a *combiner* defect, so a uniform/gradient error over a
whole surface is evidence for a missing input, not for the combiner. Also noted: the S6 row's
"depth-test off" phrasing is wrong for Turok — the sky is `Z_CMP`-tested against an already-drawn
world, which is why an untextured fan was so visible. Full write-up:
[findings/s6-sky-texture-publish.md](findings/s6-sky-texture-publish.md).

**S2/S6 — the half-texel UV centre offset (iter 39).** The largest single fidelity defect in the native
world was one missing `+0.5`: Fast3D adds a half-texel centring offset to every non-rect, non-POINT-filtered
draw's texcoord before dividing by the texture size (`port/fast3d/gfx_pc.cpp:2072-2079`), because an N64
fixed-point texcoord addresses a texel CORNER while GL/PICA bilinear sampling is defined at texel CENTRES.
The native shader had no bias, so every native draw sampled half a texel off — which in aggregate metrics
looks exactly like an AA/dither floor (and had been read as one for sixteen iterations). Landing
`u_uvBias = (0.5/w, 0.5/h)` from the *bound texture's* size cut the world A/B `mae` 3.6x (w0 4.46 → 1.23,
w2000 3.63 → 1.29, w6000 3.65 → 0.67); the remaining >2 scenes are the still-unmigrated automap (S11) and
lens flare (S12). **Rule for the next port: before declaring an irreducible coverage floor, check the
coordinate conventions the reference applies in UV space** (centre offset, `uls/ult` tile origin, mip-tile
selection) — and re-assert such per-draw uniforms on every draw, since a de-duped material bind can leave
the previous draw's value bound. S6 detail: [findings/half-texel-uv-centre-offset.md](findings/half-texel-uv-centre-offset.md);
sky [findings/s6-sky-texture-publish.md](findings/s6-sky-texture-publish.md).

**S7 — the constant-draw seam, and "fog eats the shadow" (iter 40).** `CGeometry__DrawShadow` turned out to
be the cheapest seam in the table: its quad, its texture, its combine/render ids are all compile-time
constants, and the one per-instance variable — the shadow matrix — the marker protocol already carries (the
interpreter's live `MP` after the `gSPMatrix LOAD`). No dynamic transport was needed; one content-hashed
static VBO + one RGBA32 texture, built lazily. The only source change is that `shadow_dl` /
`decal_shadow_dl` are now composed as `<state half>` + `<geometry half>` (`shadow_state_dl` +
`shadow_geom_dl`), so the native path can emit the state (leaving the interpreter in exactly the state the
GBI path leaves it) and drop a marker in place of the `gsSPVertex`+`gsSP2Triangles` leaf — one source of
truth, GBI order preserved. **Two generalisable lessons:**
1. **Verify the format the HAL *samples*, not just the size it uploads.** Turok's shadow texture is `I8`; the
   HAL's `TGFX_TF_I8` is `GL_R8`, which samples as `(r,0,0,1)` — so an intensity *alpha* texture gets alpha
   1 everywhere. Decode to RGBA32 with `dest[0..3] = intensity`, exactly what Fast3D's `import_texture_i8`
   does, and the combiner behaves.
2. **A "differs on N pixels, all ≤8 LSB, 0 % elsewhere" result is not yet parity — attribute it before
   banking it.** Stage/skip ONE mesh (`TUROK_NATIVE_ONLYMESH` / `SKIPMESH`) so the whole-frame number becomes
   that mesh's footprint, then flip one material term at a time in a single build. Here that turned an
   apparent contradiction (33 px vs 588 px) into the real explanation: the blob's rgb is **black** and its
   render mode folds fog into the colour, so `mix(black, fogColour, f)` makes the shadow equal the fogged
   backdrop wherever `f` is large — the shadow is nearly invisible on *both* paths, and only the sub-LSB
   rounding differs. Dropping `TGFX_MF_FOG` makes it pop (max_delta 25 vs 1) but then it no longer matches
   the interpreter (11.5k px), so the faithful choice is to keep the fog and record the art question. **A
   fence-post around "should this effect be visible at all?" is not a seam-parity question — keep the flag
   the DL sets, and file the look as its own scene.**
Detail, incl. the 4-variant diagnostic table and the exact numbers:
[findings/s7-shadow-decal-seam.md](findings/s7-shadow-decal-seam.md).

### Iter 42 — S8 particles are the SAME shape as the sky fan; the transport was already general
`CParticle__Draw` (`src/PR/tengine/particle.c`) needed **no new transport**: a particle is a constant
4-vertex quad (`particle_vtxs`, `:574`/`:876`) under a per-particle `gSPMatrix(LOAD)` (`:2926`), so it
stages through `tgfx_native_stage_dyn()` and replays at the S2 marker exactly like the S6 sky fan. The
material comes from the engine's own state (`current_combine_mode`/`current_render_mode`, prim
`m_WhiteColor`+computed alpha, env `m_BlackColor` for CI4_IA, `MIRROR_S|MIRROR_T`, tex_scale from
`multU/multV`). Two traps worth carrying forward: (1) `crossfade` renders **ONE particle as TWO draws per
frame** with two textures/alphas (`:2693`, loop `:2966-3041`) — an instrument keyed per particle *id*
would drop one (vault `.../a-per-subject-check-consumed-at-its-first-marker-misreads-a-subject-rendered-twice-per-frame.md`);
(2) emit six explicit verts, not a 4-vertex strip, so `gSP2Triangles(0,1,2, 2,3,0)`'s winding survives.
**★ The A/B is byte-identical (`mae 0.000` at w0/w2000/w6000) and that is NOT evidence the seam is
right:** `TUROK_NATIVE_DYNLOG=1` shows those quads at `zw = 0.99989..0.99990`, i.e. within 1e-4 of the
far plane, where `ZMODE_INTER` (`LEQUAL`) rejects them in BOTH arms — the golden scenes' particles own no
pixels. A seam whose subject is invisible cannot be falsified by a pixel diff; demand a scene where the
subject owns a known pixel before calling it verified (same trap as the near-clip's first pass and the
S7 shadow's "nearly invisible under fog" note). See
[findings/s8-particle-dynamic-draw-seam.md](findings/s8-particle-dynamic-draw-seam.md).

### Iter 43 — S11 the automap is a LINE seam; expand where the MVP is live
`DoDrawMap` (`map.c`) is `gspL3DEX` (`gSPVertex`+`gSPLine3D`, `wd==0`), not the 2D sprite system — so
S11 came before S10. It needed **no new transport**: the segments stage through
`tgfx_native_stage_dyn()` under a new appended `TGFX_PRIM_LINES` and replay at the marker like the S6
sky fan. Three things carry forward:
1. **Expand screen-space primitives in the CONSUMER.** A `gSPLine3D` is defined *after* projection, so
   its quad cannot be built while the DL is being emitted (the map's MVP is only live at the marker
   replay). `expand_lines_ndc()` in `tgfx_draw_dyn_mvp` mirrors the interpreter's own `gfx_sp_line3d`
   formula exactly — endpoints projected, `w<=0` rejected, perpendicular offset in screen-pixel space by
   `(1.5+wd/2)/2 * height/240`, submitted in NDC under an **identity** MVP, culling disabled (a segment
   has no facing). Same reasoning applies to points and sprite prims.
2. **The map has TWO matrix scopes** (`mMap` for regions/player/enemies, `mIdent` for the compass) →
   **flush once per scope**, immediately before the scope-changing `gSPMatrix`, or the first batch
   replays under the compass matrix. Any engine that switches modelview mid-DL has this shape.
3. **One macro per emit site** (`MAP_VTX`/`MAP_LINE`) so the GBI emit and the native accumulation
   cannot drift, and the N64/`!PLATFORM_PORT` build expands to the plain emits.
Result: `map` `mae 22.08 → 0.82` with `--mask s11`; the 2 % residual is outline-shaped (largest
components are 141x197 boxes holding ~1000 px = sparse map outlines), i.e. per-pixel line-coverage
flips between two transform paths on a 2D axis-aligned view — the vault's
`an-axis-aligned-test-camera-turns-subpixel-coverage-flips-into-lines.md` class, a harness artefact
not a defect. Two traps: an **uninitialised `static` seam flag** builds green and yields a
byte-identical A/B (byte-identical is a red flag, never a pass — `TUROK_NATIVE_DYNLOG` showing zero
draws named it), and `DYNLOG` is capped at 40 lines so its head is "the first events", never the state
at the captured frame. Detail: [findings/s11-automap-line-seam.md](findings/s11-automap-line-seam.md).

### Iter 43 — S9 swooshes: the first seam whose GBI draw carries N matrices (ledger row 43; the
preceding heading is off by one — it is ledger row 42)
`CFxSystem__DrawSwoosh` (`fx.c:1028`) is the whole FX content — the S9 row's "water" has no renderer of its
own (water is translucent level geometry, i.e. S2/S8), so the row is this function. It rode the S2 dynamic
marker like S8, but with one genuinely new structure: **each rung of the ribbon is loaded under its OWN edge
matrix** (`gSPMatrix(&pEdge2->m_mMatrix, G_MTX_LOAD)` inside the per-edge loop, `fx.c:1081`) and
`gfx_sp_vertex` (`port/fast3d/gfx_pc.cpp:1487-1502`) bakes whichever matrix was current into the vertex cache
*at load time*. So "one draw, one MVP" — true for S2 sections and S6's sky fan — is false here.
Three things carry forward:
1. **Resolve N-matrices-per-draw by moving WHERE the matrix is applied, not the transport.** Apply each
   rung's matrix on the CPU in world space (`CMtxF__FromMtx` + `CMtxF__VectorMult`, the same `Mtx` the DL
   would have loaded) and submit the ribbon under `mtx_identity` as the modelview. The marker's live
   `MP = MV * P` then equals the projection alone = world-in / clip-out — the same device the S6 sky fan
   already relies on, so marker replay and the S3/S5 ordering free ride are unchanged. Any seam built from
   independently transformed pieces (ribbons, trails, per-segment decals) has this shape.
2. **A dynamic seam has NO draw-ID coverage, so "byte-identical A/B" is vacuous until you prove ownership.**
   `TUROK_NATIVE_IDBUF` paints a fixed colour per *mesh* id, and staged dynamic draws never enter
   `draw_mesh_mvp` (`tgfx_dyn_draw`, `port/src/tgfx_gl.c:1825`) — so there is nothing to attribute. Added
   `TUROK_NATIVE_FXTINT=1`, which flattens the staged verts to magenta (the combiner is `G_CC_SHADE`, i.e.
   the vertex colour *is* the output colour). That probe is what located the frame where the boss-hand ribbon
   actually owns pixels: **0.22 % of the frame at warp 6000 frame 190, 0 px from ~205** — the swing ends, so
   the obvious capture frames are all empty and every earlier A/B would have "passed" against a seam that
   drew nothing. Generalizes to S8's still-open ownership item and to S12/S13.
3. **Give the seam a golden/AB scene that owns pixels.** `tools/golden_capture.sh` gained
   `fx6000|190|210|TUROK_WARP=6000`; `golden_ab.sh` reads that table, so the coverage is automatic and the
   `w0`/`w2000` arms stay `AE 0` (no golden scene stages a swoosh at all). Measured there: **`AE 1` px,
   `max_delta 0.95`, `mae ≈ 0.00`** — one AA edge pixel. The `w0` default-path capture is still the exact
   golden signature `e187e8a2…`, i.e. the GBI path is untouched.
Also: copy the reference triangulation **verbatim** (`(i, N+i, N+i+1)` and `(i, N+i+1, i+1)` per side, plus
the `SWOOSH_CLOSE_EDGES` pair) — winding is load-bearing, the same lesson as the iter-25 fan and iter-42
quad. Still open on the row: batching (one staged record per ribbon) and the 3DS consumer, which stays gated
on `tgfx_native_draw_supported()` (`tgfx_c3d.c` reports 0, so the GBI loop runs there unchanged).
Detail: [findings/s9-fx-swoosh-native-seam.md](findings/s9-fx-swoosh-native-seam.md).

### ★ iter 44 — a seam measured ALONE is not a seam measured IN THE MASK (S7 breaks under a native world)

S7 (shadows) had a clean acceptance row: `--mask s7` alone vs `TUROK_NATIVE=0` = 33 px at 640×480, 0 px at
w6000. Measured in the mask it will actually ship in — `--mask s1,s2,s7` — warp 8000 goes from `mae 1.14` to
**`6.99`** (`max_delta` 84) while `--mask s7` alone is still **byte-identical**. Three transferable points:

1. **A single-seam arm is a *different experiment* from the shipping mask, and it is the weaker one.** With the
   world on the GBI path there is exactly one staging call site per frame region; once S2 stages ~500 section
   records per frame, an S7 tag whose index was computed at a *different call site* (`CGeometry__DrawShadow`
   stages before the caller emits) can point at a section record instead. The failure mode only exists in the
   combination — which is the combination that ships. **Rule: every seam's acceptance arm is `s1,s2,<seam>`,
   never `<seam>` alone;** keep the alone arm only as a regression tripwire for "this seam broke itself".
2. **Attribute the pixel to a RECORD, not to a seam.** `TUROK_NATIVE_IDBUF` gave mesh slot 224, and
   `TUROK_NATIVE_ALPHALOG` (per-draw: `cc/rm/flags/tex/texA/prim/env/fogCol`) identified slot 224 as a 9-tri
   *world section* — not the 2-tri, `cc=34`, 16×16-tex shadow. That single comparison converted "shadows are
   wrong" into "the shadow's tag replayed a section", which is a completely different bug with a completely
   different fix. A pixel diff alone can never do that.
3. **Do not let a debug handle outlive the run that printed it.** A `TUROK_NATIVE_SKIPMESH=15` probe appeared
   to prove the shadow draw was innocent; mesh handles are **creation-order dependent** and the shadow mesh is
   created lazily on the first shadow frame (after the resident world meshes), so its handle is ~224 at frame
   120 and 15 only in an earlier, less-populated frame. Read the handle from `TUROK_NATIVE_SHADOWLOG=1` **in
   the same run and frame** as the probe you are interpreting.
4. Also refuted by measurement (rather than argument): "dropping the shadow `gSPVertex` desyncs the
   interpreter vertex cache". Re-emitting it before the tag left `mae` at 6.99 — a one-line, one-build test
   that would otherwise have been a plausible-looking commit. Detail:
   [findings/s7-shadow-seam-breaks-under-native-world.md](findings/s7-shadow-seam-breaks-under-native-world.md).
5. **Measure the protocol before blaming the protocol (iter 45).** The stage-index/tag-position
   "desync" that the note above proposed as the working hypothesis is **false**: `TUROK_NATIVE_INDEXLOG=1`
   (new, `port/src/tgfx_common.c`) reports `idx == position` for every replay of every frame. The whole
   regression is **one staged record**: `TUROK_NATIVE_SKIPMESH=224` on `s1,s2,s7` makes the arm
   pixel-identical to `s1,s2`, i.e. slot 224 = a 9-tri, fully-fogged (`fogA≈255`) world section whose depth
   visibility flips once a native shadow is drawn earlier in the frame.
6. **The two probe namespaces are off by one — this is what made the previous note self-contradictory.**
   `TUROK_NATIVE_ALPHALOG`, `TUROK_NATIVE_IDBUF` and `TUROK_NATIVE_SKIPMESH` index the backend's **slot**
   (`i = handle-1`, `port/src/tgfx_gl.c:1522`); `TUROK_NATIVE_ONLYMESH` compares the **handle**
   (`port/src/tgfx_common.c:703`). Never compare slot numbers across arms either — allocating the lazy shadow
   mesh shifts every later slot. Detail:
   [findings/s7-under-native-world-is-one-staged-record.md](findings/s7-under-native-world-is-one-staged-record.md).
   Next: per-draw applied-state dump (`glDepthMask`/`glDepthFunc`/`GL_BLEND`/`s_opaque`/`s_zmode`) across the
   two arms for the slot-224 occurrence that owns the band; `apply_depth_state()` in `port/src/tgfx_gl.c`
   early-returns while `s_depth_test == 0` **without restoring** mask/func, a live leak candidate.

**Gate note (P1 acceptance):** the world mask now reads w0 1.23 / w0-nohud 1.27 / w2000 1.65 / w6000 0.67 /
tint 0.46 / fx6000 0.51 — all imperceptible — with `w8000` 7.28 the only failure. Keep `mae <= 2` as the gate;
`max_delta` is 87..138 even on passing scenes (isolated AA edge pixels), so a small `max_delta` threshold is
unreachable for the same structural reason `diff_pct` is.

### S7 (shadows) — under a native world the regression is one draw, and probe handles are arm-local
Two instruments and one trap, all from iter 45. `TUROK_NATIVE_INDEXLOG=1`
(`port/src/tgfx_common.c`) validates the Seam-1 invariant directly — every replay must arrive `idx == n`
in strict 1..N order, once per frame, `replayed == staged` — and it is **silent** for both arms, so the
"the shadow's tag replayed a section's record" theory was wrong. `TUROK_NATIVE_MESHLOG="<slots>|-1"`
(`port/src/tgfx_gl.c`) prints per draw the slot, **content hash**, VBO id, `ni/nv`, `cc/rm/tex`, the
**applied depth state**, projected AABB and `zwmax`; it shows (a) enabling a seam that creates a mesh
lazily **shifts the whole mesh/texture slot table**, so `SKIPMESH`/`IDBUF`/`ALPHALOG` slot numbers are
only valid inside the arm they were read from — key by content hash instead — and (b) the offending
section's draw is field-for-field identical in both arms (same material, same depth state, same sliver
AABB), which kills the "leaked depth mask made that section fail its test" hypothesis and puts the blame
on the shadow record that precedes it. Lesson: when two arms disagree on a *draw that logs identically*,
stop instrumenting that draw and instrument its **neighbour** — and never compare handles/slots across
arms. Notes: `findings/s7-under-native-world-is-one-staged-record.md`,
`findings/s7-shadow-seam-breaks-under-native-world.md`.

### S7, iter 49 — two hypotheses measured dead; the AABB is now the suspect
`TUROK_NATIVE_NEARCLIP=0` makes the w8000/S7 frame **worse** (mae 6.99 → 7.99), so the CPU near-clip fan is
not the cause of the band; and `TUROK_NATIVE_SKIPMESH=14` (the shadow's own slot) changes **not one pixel**, so
"the shadow drawn just before the offending section leaks depth/blend state" (iter 45's leading hypothesis) is
dead. What survives: the wedge is 32 718 px of the flat fog colour `(184,152,96)` over a region where the
reference has the frame **clear** colour — the native path draws *fogged geometry the GBI path does not draw*.
Yet the draw that owns those pixels (slot 224 per both `IDBUF` and `SKIPMESH`) logs a **2-px sliver** AABB. The
AABB is a cached `mn/mx`, and a stale box also makes `near_state` say `IN` (skipping the clip) — so the next
instrument recomputes the box from the vertex buffer at log time. Note the two probe namespaces again:
`ONLYMESH` compares the handle, `SKIPMESH`/`IDBUF`/`MESHLOG` the slot (off by one). Detail:
[findings/s7-wedge-attribution-contradiction.md](findings/s7-wedge-attribution-contradiction.md).

### S7, iter 50 — SOLVED: the mesh CREATE path was leaking the GL buffer binding into Fast3D
The wedge was never a shading or transform bug: `tgfx_mesh_create` bound the new VBO to `GL_ARRAY_BUFFER`
and did not restore the previous binding, and **Fast3D uploads its vertex stream on whatever buffer is
currently bound** (`port/fast3d/gfx_opengl.cpp:897`; it binds `opengl_vbo` once at `:1119-1120` and never
rebinds). Any mesh created mid-frame (the cart cache streams during play) therefore had its static VBO
**overwritten with Fast3D's float vertices**, so that section rasterised foreign geometry — a screen-filling
fog-coloured wedge — while every CPU-side reading (AABB, projected vertices, indices) agreed with the
reference. Fix = save/restore `GL_VERTEX_ARRAY_BINDING` + `GL_ARRAY_BUFFER_BINDING` around the create (and
bind this module's own VAO for the IBO half, since the element binding is VAO state). Measured on the same
binary: `--mask s1,s2,s7 w8000` **6.99 → 1.14**, `--mask s1,s2,s3,s5,s6,s7 w8000` **7.28 → 1.50 (PASS)**.
The instrument that proved it (and is worth keeping): `meshlog_draw` now reads the slot's VBO back with
`glGetBufferSubData` and `memcmp`s it against the CPU copy, prints `GL_BUFFER_SIZE` beside the size we
allocated, and checks every index against `nv`; a **size mismatch** (`168` vs `112` = `4·buf_vbo_len`, and
`c=0000803f` = 1.0f) is the fingerprint of a foreign upload. Pre-fix 356/41 547 draws mismatched on 3 slots;
post-fix 0/41 547. Two dead hypotheses confirm the shape of the trap: `NEARCLIP=0` made it *worse*, and
skipping the shadow's own slot changed nothing, because the bug was never in the draw. **Rule: on a
mixed-mode GBI+native renderer, a CREATE path mutates the same shared context state as a draw — hand the
context back on every path that binds, and debug with buffer readback, not with the mesh description.**
Detail: [findings/s7-wedge-is-a-foreign-vbo-upload.md](findings/s7-wedge-is-a-foreign-vbo-upload.md).

### S6, iter 52 — the pitch-1.0 sky residual: five suspects measured, four dead
The P1 tail (the `sun` scene's `TUROK_QA_PITCH=1.0` half, owned entirely by S6: mask `s1,s2,s3,s5` = mae
0.47, `+s6` = 4.00) was attacked with the iter-51 note's named instrument plus three falsifying runs.
**Closed:** the native texture decode is byte-identical to the interpreter's upload — `TUROK_GBI_TEXCEN=1`
(Fast3D's `upload_texture`, `port/fast3d/gfx_opengl.cpp:747-751`) and `TUROK_TEX_CENSUS=1`
(`tgfx_tex_create`, `port/src/tgfx_gl.c:752-757`) print the same checksum at the same dims (`w=64 h=64`
→ `2b298d94 / 76552613 / f7b96e88 / fec3ab0e`), so `textload.c:187-345`'s re-implementation of
`gfx_pc.cpp:1106-1125` is exact. **Dead:** the missing per-draw `TEXTFILT` bit (a new env probe
`TUROK_NATIVE_MAGFILTER=1` forces NEAREST — i.e. what a `G_TF_POINT` draw does — and the scene gets
*worse*, 4.00 → 5.72); a UV shift/scale (best 2-D shift `(0,0)`, a gradient-fit model explains ~0 % of the
variance); and **alpha** (at warp 0 the sky is `cc=33` `G_CC_MODULATERGB` — the `CI4_RGBA` branch — with an
opaque texture and white shade, so `TEXEL0.a` is 255 and the authored `TOP_OPAC/BOTTOM_OPAC` ramp the fan
writes into `cn[3]` is *ignored by the combine*; the earlier S6 note analysed the sky as `cc=32`/`CI4_IA`
with `a = SHADE.a*TEXEL0.a`, which is level-dependent, not universal). What is left is a **low-frequency
field** (8×8 block means carry 5.7 of the 6.45 mae) over a fan whose pixels are decided purely by
submission order + the depth test (`ZMODE_XLU`, no depth write), so the next instrument is the fan's 8
staged triangles vs the reference's `gSPVertex`/`gSP1Triangle` calls — not its shading. Detail:
[findings/s6-sky-residual-is-not-texture-filter-uv-or-shade.md](findings/s6-sky-residual-is-not-texture-filter-uv-or-shade.md).
**Reusable:** on a mixed GBI+native renderer, "the two arms disagree on a textured draw" has a cheap
one-run discriminator ladder — identical checksum at identical dims (texture), nearest-vs-bilinear probe
(filter), best-shift + gradient fit (resampling), then the combine id + what it actually reads (shade
rgb/alpha vs texel alpha). Each rung is minutes, and each dead end is worth writing down: four of them cost
less than one wrong implementation.

### iter 53 — the sky residual's SHAPE names its cause class (S6)

Judge a fan/backdrop draw by the *shape* of its pixel difference, not only its magnitude. The
pitch-1.0 sky residual (`mae 4.00`) is **zero at the fan's shared centre vertex** (`vC[0]`, the one
vertex all 8 fan triangles share) and grows with distance and `1/w` from it, decaying to 0.65 LSB at
the horizon; per-row best-shift searches return `dy = 0` everywhere, which closes the last
"wrong u/v slope" variant after texture/filter/UV-bias/UV-shift were already measured closed. A
draw-order or depth-boundary explanation is *excluded by that shape* (both sky levels are
depth-test/no-write, so their overlap order is unobservable) — so the remainder is a per-vertex
attribute the two arms carry differently (`cn[3]` = the authored `TOP_OPAC`/`BOTTOM_OPAC` ramp, or a
shade-alpha leak into RGB). Finding:
[`findings/s6-sky-residual-shape-is-depth-proportional-radial.md`](findings/s6-sky-residual-shape-is-depth-proportional-radial.md);
vault pattern applied: `30-architecture/patterns/retract-the-inference-not-the-observation.md`.

### iter 54 — the sky residual is NOT fog (and a stale default misled the lever) (S6)

Before building the per-vertex dump iter 53 asked for, follow the *shape* it described to its most
literal candidate: "radial about the shared centre vertex, scaled by `1/w`, zero at the centre" is
exactly the signature of a **per-vertex distance-fog factor**, and on this fan Turok's fog really does
ramp (`zw = 0.991987..0.996879`, so `fog = 25600·zw − 25344` spans 51→176). It is a trap: **neither arm
fogs the sky**. The native material is `fl = 00000000` (`src/PR/tengine/scene.c:4386`, with `G_FOG`
cleared at `:4004`) so `u_useFog = 0` (`port/src/tgfx_gl.c:1224`), and `TUROK_GBI_FOGVIS=1` shows the
reference sky as *content* (channels unequal ⇒ no fog factor) while `TUROK_TGFX_FOGVIS=1` shows a clean
grey factor natively. Removing fog natively costs mae 4.00 → 14.65 (it is the *ground* that is correctly
fogged), and `TUROK_TGFX_FOGSCALE` is a **step, not a gradient** (any mul below ~0.96 zeroes fog to the
same 14.65; 1.05 saturates to 24.38) because Turok's `fog_off` is large and negative — Turok's fog is
effectively binary, so there is no "slightly wrong fog" regime to tune into. **Rule: a `1/w`-shaped
residual on a distant backdrop is *not* evidence of fog — check `u_useFog`/`opt_fog`/`MF_FOG` and A/B the
term before touching the fog math.** Second result: `TUROK_NATIVE_QUANT=7` (UV quantization ON) costs
4.00 → 7.65, so our quantized UV path is *not* the function Fast3D applies (it omits the tile
`shifts`/`uls` terms at `port/fast3d/gfx_pc.cpp:2044-2066`), and the shader comment claiming "Default 7 =
the faithful path" was stale — the compiled default is 0 (corrected). Detail:
[`findings/s6-sky-residual-is-not-fog.md`](findings/s6-sky-residual-is-not-fog.md).

### iter 55 — S6 CLOSED: the sky residual was the RDP tile SHIFT (a 2x UV error)

Following iter 54's own lead ("our quantized UV path omits the tile `shifts`/`uls` terms") to the
arithmetic instead of building another shading dump: `port/fast3d/gfx_pc.cpp:2046-2062` applies the
**tile descriptor's 4-bit `shift`** to the texel coordinate, and `shifts > 10` is a *left* shift
(negative shift in two's complement). Turok's sky is the **only** draw in the game that uploads with a
non-zero shift — `Shift = 15` at `src/PR/tengine/scene.c:3973-3976`; `geometry.c:1094` and
`particle.c:2769/2955` all pass `G_TX_NOLOD` (0) — so the reference **doubles** the sky's UVs and the
native fan was sampling the bitmap at half the texel rate. Same screen position, different texels =
the pitch-1.0 residual, and the reason it looked like a smooth field (it is content-mismatch between a
pattern and itself at 2x, which is *identical* at the fan's centre vertex where `tc ≈ 0`, exactly the
iter-53 shape).

Found with a new env-gated census at the UV path (`TUROK_GBI_UVLOG=1`, prints tile `shifts/uls`,
`sc`, filter/persp flags, texture dims and the final uv — kept, it costs nothing when unset). Fix: name
the shift (`skyTileShift = 15`, also passed to `CTextureLoader__LoadTexture` so there is one source of
truth) and multiply the sky material's `tex_scale_s/t` **and** `tex_q_s/t` by its factor — texel-space
fields only, so the plain and quantized UV paths and both backends (`tgfx_gl`/`tgfx_c3d`) pick it up
with no struct/HAL change and no bias error.

Result: `sun` (pitch 1.0) **mae 4.00 → 0.52**; every other scene improved or held (`w2000` 1.65→0.97,
`w8000` 1.50→1.15, `map` 1.74→0.92, `w0` 1.23, `w6000` 0.67, `pause` 0.84, `tint` 0.45).
**`mae <= 1.15` across all ten golden scenes.** Remaining `max_delta` (93-138) is a separate
small-blob class, not the sky. LESSON (generalises to every Fast3D→native port): the tile descriptor's
`shifts/shiftt` + `uls/ult` are UV post-processing that a port which reads only `gSPTexture`'s
multiplier and the texture size will silently drop — and the failure is invisible to geometry probes
(nothing moves) and to shading probes (it is texture *content*). Localise it by mapping the *signed*
difference in blocks: patchy sign flips mean content, a smooth field means shading. Detail:
[`findings/s6-sky-residual-is-the-tile-shift.md`](findings/s6-sky-residual-is-the-tile-shift.md).

**iter 56 — attributing the last `w0` blob: it is a MISSING draw, and the method that says so.**
`w0`'s residual (`mae 1.23`, `max_delta 87`, 132 px in 91 clusters) had been narrated as "an object
whose colour source differs" (grey ref vs green native). Measuring each failing pixel against **its
own 3x3 neighbourhood on both arms** retracts that inference: the reference is ~2x brighter than its
neighbourhood (object), the native pixel sits *at* its neighbourhood mean (background). Grey is the
object, green is the ground behind it — one arm drops a thin bright structure near the fire-pit spawn.
Three explanations were then excluded by reading rather than by guess: the native GL shader's
texture-edge (`c.a > 0.19`) and alpha-mask (`< 8/256`) rules are identical to the interpreter's
(`port/src/tgfx_gl.c:358-359` vs `port/fast3d/gfx_opengl.cpp:538`, `gfx_pc.cpp:1862/1887`); a *failed*
stage cannot remove a draw because `CGeometry__DrawSection` falls back to `gSPDisplayList` when
`tgfx_native_stage` returns 0 (`src/PR/tengine/geometry.c:1493-1507`); and `--mask s1` alone is `0.00`
because S2 is the staging gate, so the s1/s2 split is vacuous and cannot localise further.
Survivors: wrong depth for that section, or a **morph section staged from a stale static mesh**
(`TUROK_NATIVE_MORPHLOG=1` at warp 0 is the cheapest probe). LESSON (generalises to any Fast3D→native
parity chase): once `mae` is ~1 LSB, attribute a localized `max_delta` blob against each pixel's
**neighbourhood on both arms** before drafting a shading/combine theory — "equals its own
neighbourhood on one arm" means a missing draw, and shading theories about it are wasted turns.
Detail: [`findings/s1s2-w0-residual-is-a-missing-bright-draw-not-shading.md`](findings/s1s2-w0-residual-is-a-missing-bright-draw-not-shading.md).

**iter 57 — an ablation beats a statistic, and the statistic had already picked the wrong theory.** The
w0 `max_delta` blob is *not* a missing draw: it is the **fire-pit well (mesh indices 16/17/18) and the cliff
wall behind it (mesh 15) disagreeing per-pixel about who wins the depth test**, with the reference showing the
wall in the contact region and the native arm showing the well. Three probes, two of them pre-existing, settled
it in one pass: `TUROK_NATIVE_IDBUF=1` **names** the owner of the failing pixels, `TUROK_NATIVE_SKIPMESH=16,17,18`
**proves** the name (native then equals the reference at those pixels to 1 LSB — `[89,95,98]` vs `[89,95,98]`),
and the same pixels re-decode to the wall, whose grey is what the reference was showing all along. The
neighbourhood-mean statistic iter 56 leaned on could not tell "background" from "the other surface of the same
object", which is why it produced a shading/missing-geometry theory instead of a depth-contest one: **when a
blob survives at `mae ≈ 1`, replace it with an exact ablation and diffs, and only then name a cause.** Two
further reading-level exclusions fell out for free: the *depth state* cannot be the difference (the native
`apply_depth_state` mirrors `gfx_opengl_set_depth_mode` verbatim, `ZMODE_DEC` polygon offset included, and
`set_depth_range` is never called, so both arms rasterise into one 24-bit buffer in one context), and a *stale
morph section* cannot own a native-only pixel (`MORPHLOG` at warp 0 = 32 morph sections, all still on the GBI
path). Generalisable residue: residuals at `mae ≈ 1` are pixel-winner/coverage contests at near-coplanar
contacts, not missing geometry — and the cheapest instrument for the texture-alpha half of that is the *existing*
`TUROK_TEX_CENSUS` / `[gbitex]` pair (read the probe prefix from the source; `grep texcen` silently returns
nothing and looks like "the reference has no census").
Detail: [`findings/s1s2-w0-residual-is-a-pixel-winner-flip-not-a-missing-draw.md`](findings/s1s2-w0-residual-is-a-pixel-winner-flip-not-a-missing-draw.md).

### P1 residual (iter 58) — world texture parity CONFIRMED; the w0 blob is an interpolated-depth class
The iter-57 instrument was run: both texture probes (`TUROK_TEX_CENSUS` native, `TUROK_GBI_TEXCEN`
reference) checksum the **resolved RGBA8** texels, so a checksum match proves alpha parity, not just
colour parity. Result at warp 0: **9 of 9 `32x64` world uploads byte-identical across the arms**, 0
mismatches — the fire-pit well's three textures included. That closes the coverage/alpha theory.
With depth *state* already excluded (both arms share one 24-bit buffer, same ZMODE→func map incl.
`ZMODE_DEC`'s `glPolygonOffset(-2,-2)`), the residual on the well∩wall contact patch can only be the
**interpolated clip-space z** from two independently-sourced transform paths (`zw ≈ 0.992..0.994`,
a near-coplanar pair where a few float ULPs flip the winner) — the 1-LSB agreement after
`TUROK_NATIVE_SKIPMESH=16,17,18` is the ablation proof. Irreducible unless native z is quantized to
the interpreter's representation.
**Transferable lesson:** when an A/B residual on a *world* seam survives a texture census, the two
checksums are only comparable if both hash the same *resolved* buffer — check that first, then stop
testing texture and test the depth *interpolation*, not the depth *state*.
Side observation (new, unexplained, and a Phase-4 concern rather than a Phase-1 one): the reference
arm holds 8 upload records the native arm never creates, all non-POT `32x42` plus a
`32x22/32x20/16x20/32x11/16x11` family — the HUD `C16BitGraphic` overlays. Not attributed yet.
Finding: [findings/s1s2-w0-residual-is-a-pixel-winner-flip-not-a-missing-draw.md](findings/s1s2-w0-residual-is-a-pixel-winner-flip-not-a-missing-draw.md)

### Phase 4 / S10 (HUD, 2D) — seam design (iter 59)

The HUD draws with `gSPTextureRectangle`, i.e. **screen-space vertices with no matrix in the DL**
(`gfx_pc.cpp:2788-2817`), so a native 2D draw must (a) ride the SAME `gDPNoOpTag` marker transport
as S2/S6/S8/S11 — a direct HAL call from the DL *build* phase paints the HUD before the world — and
(b) be replayed with an **identity MVP**. A new append-only prim kind `TGFX_PRIM_QUADS_NDC`
(4 NDC verts = one strip quad, no cull, depth/blend from the `TGFX_RM_*_2D` render id) landed in
`port/include/turok_gfx.h` + `port/src/tgfx_gl.c` for exactly that; the C3D dyn path is still a stub
so the kind is inert there. The other half is a reduction: the HUD's `G_CC_16RGBA_4A` +
`gDPSetEnvColor(255,255,255,opacity)` combine (`onscrn.c:2982-2997`, `geometry.h:97-99`) is
RGB = image tile and A = 4bpp opacity tile × `opacity/255`, so it can be **precombined on the CPU**
into one `TGFX_TF_RGBA32` texture and drawn with the existing single-texture
`TGFX_RM_PASS_XLU_SURF_2D` preset — no second texture unit, no new combiner preset, no shader change.
See [findings/s10-hud-2d-seam-design.md](findings/s10-hud-2d-seam-design.md).

### ★ iter 60 — Phase-1 acceptance re-measured: 9/10 scenes PASS, `map` is S11 and it is MISSING SEGMENTS

Ran the full-mask A/B on the current tree with the re-calibrated gate (`mae<=2.0` + visible-coverage
`bad_pct<=0.5%` at >10/255): w0 1.23/0.190%, w0-nohud 1.27/0.190, w2000 0.97/0.005, w6000 0.67/0.423,
w8000 1.15/0.001, pause 0.84/0.008, sun 0.52/0.043, tint 0.45/0.004, fx6000 0.51/0.283 — all PASS;
`map` 1.74/2.404% is the only FAIL, and `--mask s11 --only map` (0.82/1.427) puts it on S11.

The decode rule that saved a turn: **when one arm shows the EXACT authored vertex colour, constant over
a long run of pixels, and the other shows the background with no tint, the defect is primitive
PRESENCE, not shading** — so probe the batch cap and every silent `continue` in the expansion before
touching combiner/blend/alpha. Here the reference pixels are literally `REG_MAPCOLOR_ORANGE (119,59,0)`
/ GREEN `(0,178,0)` / BLUE `(0,0,150)` (`src/PR/tengine/map.c:404-448`) and the native arm shows the
underlying content. Both candidate drop sites drop SILENTLY: the staged cap
`s_mapNativeN >= MAP_NATIVE_MAX_VTX` (`map.c:470`, sized in corners at `:63` while the batch grows
2 verts per segment) and `expand_lines_ndc`'s `continue`s (`port/src/tgfx_gl.c:1955/1961`).
Finding: [findings/s11-map-residual-is-missing-segments.md](findings/s11-map-residual-is-missing-segments.md)

### ★★ iter 61 — RETRACTED: S11 is at parity; the `map` residual is S1/S2 world SHADING

The previous iteration's S11 attribution was **falsified by measurement**, and the cost of getting
this wrong was a whole probe aimed at code that never drops anything. The additive bisect on ONE
binary (640x480 EGL, `TUROK_WARP=0 TUROK_FAKEINPUT=10`, frame 200) is:
`s1` 0.00 → **`s1,s2` 0.92 / 0.9775 %** → s3, s5, s6, s7, s8+s9, s11 each leave it *exactly* there →
`all` identical. **`TUROK_NATIVE=s11` alone is pixel-identical to the reference (`MAE 0 (0)`)** — the
map seam reproduces `gspL3DEX` lines exactly. `TUROK_NATIVE_DYNLOG=1` confirms the staged batch is
nv=162 (81 segments) + nv=12 (6), nowhere near `MAP_NATIVE_MAX_VTX`=1096, and both arms emit one
2-vert pair per `MAP_LINE` by construction, so count parity is structural.

What the 6533 differing px (2.1 %) actually are: natives are *darker* on 5019 of them, mean reference
(69.8, 79.1, 65.3) vs native (54.4, 66.4, 48.7) — same hue, ~15-20 LSB down. `TUROK_NATIVE_IDBUF=1`
puts it on a handful of instanced world draws whose **whole footprint** is off (draw 101: 1447/1696 of
its own pixels; 159: 964/3803; 126: 812/2348; 151: 511/1280; 160: 404/1334) and `MESHLOG` shows mesh
101 is `cc=6` = **`G_CC_SHADE`** (untextured, shade-only) — i.e. a per-draw lighting evaluation, not a
silhouette or a missing primitive. Next: `TUROK_NATIVE_ONLYMESH=101` (parity-isolate it: still dark ⇒
the per-vertex shade/light transform; matches ⇒ a depth-winner/covering flip), then `SKIPMESH=101`.

**★★ TWO REUSABLE RULES.** (1) **A single-seam `--mask <sN>` ablation measures a frame state that
`<sN>`+the seams below it never produce with the rest native; only an ADDITIVE bisect from `s1`
(`s1`, `s1,s2`, `s1,s2,s3`, …) attributes a multi-seam residual.** This is the *second* time in this
project a lone-seam reading named the wrong owner (cf. S7 in
`findings/s7-shadow-seam-breaks-under-native-world.md`); the tell is that the lone-seam number
*improves* as you add seams it cannot possibly touch. (2) **Direction is the discriminator between the
two residual classes:** a *missing draw* leaves the underlying surface visible at a different hue
(ref grey vs native green in w0), while a *shading* defect shifts the SAME hue uniformly in one
direction across a draw's whole footprint. Compute the mean of the differing pixels and the
brighter/darker split before reading pixel colours — it costs one script and it separates the classes
that a screenshot cannot.
Finding: [findings/s11-map-residual-is-s1s2-world-shading.md](findings/s11-map-residual-is-s1s2-world-shading.md)

**★ THE PIXEL-WATCH PROBE, and the class it exists to catch (iter 63).** When a residual's covering draw
is at **parity alone but wrong in company** (`ONLYMESH=<handle>` byte-identical to the reference, `all`
wrong), the defect is in *ordering or image-space winning*, not in shading — and the three handle/box
instruments cannot see it: `IDBUF` forces depth-writes on and blending off (shows who *covers*, not who
*won*), `SKIPMESH`/`ONLYMESH` move both arms of a tie together, `MESHLOG`/`BOXLOG` bound what a draw
*can* cover but not why it lost. The instrument that answers it is `TUROK_NATIVE_WATCH="x,y"`
(+ `_WATCH_FRAME`, `_WATCH_SIZE`; `port/src/tgfx_gl.c`, frame ordinal from `tgfx_native_frame_no()` in
`port/src/tgfx_common.c`): after **every** draw of one frame, read one pixel's colour **and depth** and
log the draw that changed either, with its `cc`/`rm`/flags/`tex` (dims + content hash resolved at *replay*
time), `tex_scale`, mesh UV span and the texture-scale sanity number. Two measured payoffs: (1) it
falsified a "per-draw lighting" attribution in one run (`ONLYMESH=101` is `mae 0.00`; `cc=6` is
`G_CC_ROB_SELFILLUM_TEXTURE__G_CC_PASS2`, `geometry.h:160`, not `G_CC_SHADE`); (2) it showed the `map`
residual's dark band is a **dynamic** draw (`cc=33 rm=13 tex=21`, 64x64) authoring the reference pixel at
*exactly* the same depth (`0.995425`) as the world's second pass — it wins in the interpreter and loses
natively, because the interpreter projects on the CPU (`port/fast3d/gfx_pc.cpp:1494-1497`, a fixed
`ob·MP[:,c]` float expression) while the native path hands GL the MVP and lets GL evaluate the same
product with its own rounding. **Two draws at the same printed depth are a tie; a tie between a
CPU-projected and a GL-projected path is decided by ULPs, and no combiner/blend/LOD work can move it.**
The convergent fix is to project in C with the interpreter's exact expression and submit pre-projected
`(x,y,z,w)` with an identity MVP (bit-identical depth, and the C3D backend already works that way).
Finding: [findings/p1-map-residual-is-a-depth-tie-not-a-shade-defect.md](findings/p1-map-residual-is-a-depth-tie-not-a-shade-defect.md)

### iter 64 — the pre-projection landed, and the "ULP tie" it was built to remove was refuted

The pre-projected clip-space submission from the previous entry now exists (`build_projected`,
`port/src/tgfx_gl.c`; default ON, `TUROK_NATIVE_PREPROJ=0` to A/B) and halved the `map` residual
(mae 1.74 → 0.92, bad_pct 2.404% → 0.978%) while leaving w0 / w0-nohud / pause pixel-identical.
Two same-step consequences: the draw must clear `u_texgen` when the uv travels in the attribute (the
shader's TEXGEN branch ignores the attribute and would re-derive uv against a forced
`u_texScale = 1` — it silently reverted a textured material's shading), and the uv synthesis itself
now exists on the CPU (`clipv_uv`, shared with the near-clip path, which had the same latent hole).

**The measurement that matters is a negative one.** With the watch instrument extended to print the
**raw 24-bit depth code** and the **applied depth state**, the two draws of the "tie" turn out to be
*exactly* equal in the depth buffer (same 24-bit code), both pre-projected, each with the depth state
the interpreter published (mesh `ZMODE_INTER` → `LEQUAL`, dynamic `ZMODE_OPA` → `LESS`). Bit-identical
clip floats changed nothing there, so the ULP explanation is dead for that pixel: the tie is a real
equality resolved by the depth *function*, and the reference must therefore differ in **coverage**, not
depth — the interpreter also x-adjusts every vertex by `gfx_adjust_x_for_aspect_ratio`
(`gfx_pc.cpp:1460`) and the native path never has, which is an ULP on x and decides pixels that sit on
a shared triangle edge.

**Rules to carry forward:** (1) never call a depth difference from a `%.6f` print — print the buffer's
raw code and the applied `glDepthFunc` next to it, because `LESS` vs `LEQUAL` at an exact tie explains
the whole thing; (2) when the native path starts computing something on the CPU, audit every *uniform
that encodes the old division of labour* (including branch selectors like `u_texgen`), not just the
values it now bypasses; (3) a landed fix that refutes its own motivating hypothesis is still worth
keeping when it is measurably neutral-or-better and is where the architecture has to go anyway — but
write the refutation down, or the next iteration re-derives it.
Finding: [findings/p1-depth-parity-preprojection.md](findings/p1-depth-parity-preprojection.md)

### iter 65 — the interpreter's X aspect adjust, mirrored and measured inert (`p1-aspect-x-parity.md`)

Iter 64's named next probe was landed: Fast3D x-adjusts every transformed vertex
(`gfx_pc.cpp:1458-1461`) and the native CPU pre-projection did not, so the theory was an ULP on x flipping
the fill rule for a shared-edge pixel. `tgfx_native_set_aspect()` now publishes
`aspect_ofs`/`aspect_scale`/`gfx_current_dimensions.aspect_ratio`/`fbActive` at the native marker (the
same channel as `MP_matrix`, lookat and depth) and `aspect_adjust_x()` applies it in **all three** CPU
projection sites — `build_projected`, the dynamic projection, and `build_clipped` (before `clipv_tri`, so
the near plane is tested against the same x the reference stored).

**Measured: `map` mae 0.92 / bad_pct 0.9775% / max_delta 102 — identical to iter 64 to every printed
digit**, and `w0` 1.23 / 0.1898% / 87 unchanged. At a 4:3 output the factors are `(0, a, a)` for the same
float `a`, so the expression is `x*a/a` and `fl(fl(x*a)/a) == x` for every vertex here. The two paths
already agreed on x bit-for-bit: **the shared-edge coverage theory is refuted**, and the `map` residual is
now known to be *neither* depth computation, *nor* depth function, *nor* x coverage.

**Rules to carry forward:** (1) land publish-and-apply parity state even when it measures zero — it is the
architecture the PICA path needs and it closed a latent divergence inside `build_clipped` — but report it
as a negative result, never as a fix; (2) a predicted 1-ULP difference needs a measurement that can see 1
ULP (a raw bit compare), not an inference from "float maths is inexact" — this one was exactly zero;
(3) **when successive single-sided probes each refute their own hypothesis (iters 63/64/65), the harness
is the problem: instrument the other arm.** Every watch in the tree fires inside the native draw
(`pixwatch_draw` in `tgfx_draw_mesh_mvp`/`tgfx_draw_dyn_mvp`); nothing reports what Fast3D did to the
watched pixel, so "the reference's pixel is D-1's colour" is inferred from the PNG rather than observed.
Build the GBI-arm pixel watch in `gfx_sp_tri1` (draw ordinal + covering triangle + interpolated z/w)
before the next hypothesis.
Finding: [findings/p1-aspect-x-parity.md](findings/p1-aspect-x-parity.md)

### iter 67 — the two-sided watch now reports the owner's MATERIAL, and it names a different texture

Iter 66 built the GBI-arm pixel watch (`gfx_opengl_gbiwatch`, `port/fast3d/gfx_opengl.cpp:933`) so the
reference's answer to "which draw painted this pixel, at what depth" would be an observation instead of an
inference. It closed the depth half of the asymmetry and left the material half open: the watch could name
the covering triangle but not what it was drawn with, so "the owner paints `112,96,68` vs `62,52,36`" could
only be compared as three numbers.

This iteration publishes the flush's material identity at the one call site every Fast3D arm passes through
(`gfx_rapi->draw_triangles`, `port/fast3d/gfx_pc.cpp:517`; publish block at `:489`, globals at `:330`): the
combiner's `shader_id0`, raw `rdp.combine_mode`, `rdp.other_mode_l`, `rsp.geometry_mode`, `rdp.prim_color`,
`rdp.env_color`, and the drawn tile's source bytes/dims/fmt — ten stores per flush on the normal path, with
the tile content hash computed only inside the armed probe. The result localises the `map` residual (`mae
0.92`, `bad_pct 0.9775%`, the last visible-coverage failure) to **one draw's material** rather than "world
shading": at `(320,300)`/frame 200 the first two paints agree in colour in both arms (`74,90,123`, then
`39,41,39`), the third paint writes the **same depth** (`z24 4275317502`) in both, and its **texture
differs** — the reference binds a 16x16 IA16 tile (`fmt=0401`, hash `28d0168b`, `prim=ffffff96`) while the
native mesh `101` binds a 32x32 tile (hash `f071b3a8f0682d74`, `q=0.03125`). A *different texel* also
explains the non-uniform channel ratio iter 66 could not attribute.

**Rules to carry forward:** (1) when two arms disagree at one pixel, publish the **material** at the flush,
not only the geometry — depth parity had been established four times and the missing half was "what was this
triangle drawn with"; (2) **do not assume the two arms' field names mean the same thing** — the native `fl=`
is `mat->key.flags` while the reference's `geo=` is a GBI geometry mode, and `cc`/`rm` are preset ids on one
side and `shader_id0`/`other_mode_l` on the other; label provenance in the print and state in the finding
which fields are actually comparable (`prim`/`env`/texture identity here); (3) **a probe that is not
frame-gated cannot be aligned with a frame-gated one** — `MESHLOG`'s draw ordinal is cumulative across the
run, which is why it could not answer the one question it was reached for.
Finding: [findings/p1-third-paint-binds-a-different-texture.md](findings/p1-third-paint-binds-a-different-texture.md)

**Iter 68 — "missing material" vs "covering a different pixel" (findings/p1-shadow-already-covers-the-third-paint.md).**
Retracted iter 67's texture-binding reading with a *frame-gated census of every native draw* (`MESHLOG=-1` +
the new `TUROK_NATIVE_MESHLOG_FRAME`): the reference's third-paint material (`prim=ffffff96` α=150, 16×16 IA16)
**is** in the native frame — 16 copies of it, all `mesh=36` = the S7 blob shadow — and none of them covers the
watched pixel, whose native owner is an opaque S2 world mesh (`prim`α=255). The two arms land different draws on
a pixel chosen *because it differs*; that is a **coverage** disagreement, not a material one. To compare state you
must pick a pixel **both** arms paint with the same material: at `(320,399)` both arms stack three α-150 shadow
quads at the same depth (S7 coverage parity confirmed) and the native shadow darkens ~15 LSB less (effective first
blend `0.679` vs `0.473` against a nominal `0.412`) — the native shadow's source rgb is brighter than black, i.e.
a **fog-term** difference on the S7 material, the seam's known open art question. Rules: (1) "missing from the
frame" and "present but covering a different pixel" are different bugs — only an all-draws census separates them;
(2) a blend factor is not the framebuffer alpha channel (read the colour delta of the first blend in the stack);
(3) frame-gate every probe you intend to align with another probe (a cumulative draw ordinal cannot be aligned).

**Iter 69 — a "ratio lever" that is really a step: Turok's fog factor is a cancellation
(findings/p1-fog-factor-is-a-cancellation-not-a-gradient.md).** Validating the lever iter 68 §5 named
(`TUROK_TGFX_FOGSCALE`, documented as "measure the RATIO between the native and the GBI fog factor") produced a
non-result that turned out to be the finding: **every** scale ≤ 0.99 renders a frame pixel-identical to
`TUROK_TGFX_NOFOG=1` (`mae 17.2093 / bad_pct 42.58 %` vs 0.9255 / 0.9775 % at 1.0), and the `FOGVIS` factor
image shows the collapse is linear-then-clamped (mean fog `0.3197 → 0.3190 → 0.2486 → 0.0308` for
`1.0 → 0.99999 → 0.999 → 0.99`), i.e. **1 % of the multiplier is 29 % of the fog range**. A one-line print of the
uploaded uniforms gave the reason: at warp 0 `rsp.fog_mul = 16000`, `rsp.fog_offset = -15744` (from
`gSPFogPosition(m_FogStart, 1000)`), so `fg = clamp(z/w*16000 − 15744, 0, 255)` — a difference of two ~1.6e4 terms
whose entire 0-255 ramp lives inside `z/w ∈ [0.98400, 0.99994]`. Consequences recorded: **retract** every
fog-*ratio* reading taken from this lever (the iter-54 sweep's `0.80/0.90/0.95 → 14.65` vs `1.05/1.10/1.20 → 24.38`
is the same two-state signature, not five ratios), and **remove "the native fog factor is wrong" from the `map`
residual's suspect list** — the expression is symmetric (reference: `gfx_pc.cpp:1687`, same `int16` words, same
float math), so fog is a ~63x *amplifier* of any `z/w` disagreement and the two arms agree exactly where `z/w` was
measured (iter 63's `z24 4275317502` tie). Rules: (1) before believing a diagnostic sweep, check it is monotone —
two distinct settings that produce a byte-identical image is one `compare` away and marks the lever as a switch;
(2) print the live uniform values before theorising about a shader's sensitivity; (3) an amplifier that makes a
lever useless is still the most sensitive available *cross-check* — use it as evidence, not as a knob.

**Iter 70 — instrument the INPUT, and stop using a pixel as a draw identifier
(findings/p1-fog-term-matches-and-the-prop-parity-pixel-is-retracted.md).** Iter 69 named "print the fog colour /
source colour and the reference's per-vertex fog byte" as the next probe; built (the flush publish now carries
`rdp.fog_color`, `rsp.fog_mul/offset`, `G_FOG` and the min..max per-vertex fog byte; the native watch prints its fog
uniforms), it refuted the iter-68 inference in one capture: on `map` @ `(320,399)`/frame 200 both arms agree on
**every** fog field (colour `(72,88,120)`, `fogMul=25600`, `fogOff=-25344`, flag on) and on the factor (`16/255`;
reference bytes `11..22`, native `0.990627·25600 − 25344 = 16.0`), so the α-150 divergence is not the fog term. Two
by-products worth carrying forward: (1) **a per-region constant is not a per-scene constant** — `G_MW_FOG` words come
from `gSPFogPosition(m_FogStart, 1000)` per region, so iter 69's `(16000, −15744)` at one draw is `(25600, −25344)` at
another (ramp windows 1.6 % vs 1.0 % of `z/w`); print them at the draw under investigation. (2) **a pixel is only a
probe if both arms paint the SAME DRAW on it** — the material rows proved the two arms paint different α-150 draws
there (reference `prim=e3f517ff` on a 32×32 tile, native `M36 prim=ffffff96` on the 16×16 `shadow02`), retracting
iter 68's coverage-parity reading and its "~15 LSB less darkening" number. On a frame where the native path
**re-stages** draws (S7 shadow records, S10 2D, S11 lines) the native mesh boundaries do not align with the
interpreter's flush boundaries, so per-pixel material comparison silently compares different draws; the affordable
honest probe is a whole-frame **draw-identity census diff** (bucket every draw on both arms by
`(combiner class, render mode, prim, env, texture hash)` + projected AABB, diff the populations), which turns
"a pixel got a different draw" into "N draws exist in one arm and not the other".

**Iter 71 — fit a model to the residual, then join it to a tag
(findings/p1-map-residual-is-lit-cutout-foliage-not-an-affine-shift.md).** Eight iterations had each probed one
`map` pixel and each ended in a coverage disagreement. Two one-shot measurements replaced that loop. (1) **Fit a
model to the residual pixels** before probing a third: `native = a·ref + b` on the 6529 `bad` px gives
`a=0.466, b=23.2`, **rms 16.3** against a mean |Δ| of ~15 — a model whose own residual equals the effect it
explains is not a fit, so "one scale error" is dead in one line, and the 1666-component distribution (935
single-pixel) says the same spatially. (2) **Join the residual to an axis already printed**: the native census
(`TUROK_NATIVE_MESHLOG=-1` → per-draw `cc`/`rm`/`tex`/AABB) plus a smallest-containing-box join turned "1 % of the
frame" into "**51 % of the interior share is `cc=13 rm=6`** = `TGFX_CC_LIGHTED_TEXTURE_NONE` +
`TGFX_RM_FOG_SHADE_A_TEX_EDGE`, the lit alpha-tested world cutout (foliage/vines/fences)" — zero new code. Then it
refuted the sampler theory with one run: `TUROK_NATIVE_MAGFILTER=nearest` makes the error **2.7× worse**
(mae 0.925 → 2.652), so bilinear is the correct policy and the documented `TEXTFILT` OPEN is not this residual.
Two by-products: **an owner map written through the shader is not an owner map** — `TUROK_NATIVE_IDBUF`'s ids go
through the fog mix, so 89 % of the frame lost its label and the surviving "owners" were handles that do not exist;
and **class attribution must be tested with a class-keyed lever** — `SKIPMESH`/`ONLYMESH` are handle-based and
handles are not comparable across arms (§45), so the next instrument is `TUROK_NATIVE_SKIPCLASS="cc=13,rm=6"` with a
flush-time equivalent on the reference arm. Rules: (1) fit the residual to the simplest model *before* the third
pixel — an rms as large as the effect is the cheapest possible refutation; (2) a residual is unstructured only until
joined to a tag you already print (vault `30-architecture/patterns/a-residual-is-unstructured-only-until-joined-to-
a-tag.md`), and the caveat that constrains it — the draw owning a pixel is not the draw making the difference
(`the-draw-that-owns-the-differing-pixels-is-not-the-draw-that-makes-the-difference.md`) — bounds the conclusion to
the class, not the draw; (3) a diagnostic that paints its code through the shader must write it after all colour
math, or a colour stage (fog here) rewrites the label.

**Iter 71 addendum — the gate's `bad_pct` is 2.5× looser than its own comment.** `tools/golden_ab.sh:187` computes
`bad_pct` with `compare -metric AE -fuzz "$FUZZ%"`, and on a Q16 ImageMagick a *percentage* fuzz is a fraction of the
quantum range: `-fuzz 10%` ≈ 25.5/255, not the 10/255 the comment and the `--fuzz` help text promise. Measured on
`map` frame 200: the tool reports 3002 px (0.9775 %) while `>10/255` is 6529 px (2.13 %) and `>26/255` is 2886 px
(0.9395 %). Same population, two thresholds. Do NOT silently "fix" the fuzz to match the comment mid-investigation —
that moves `map` further from passing (2.13 % vs the 0.5 % threshold) and it is a threshold decision for the
acceptance box. The durable rule is the vault's: a metric whose documented definition and actual computation differ
will be reasoned about using the *documentation* — always recompute the number you are gating on, once, from the
raw images, and record which threshold the reported value really used.

**Iter 73 addendum — erode the difference mask BEFORE instrumenting anything.** One line of post-processing
(`bad & shifted-up & shifted-down & …` on the two captured PNGs) split the `map` residual into **80 % one-pixel-wide
structure** (1-px boundaries: shared-edge winner flips + alpha-test cutout coverage) and **20 % interior** (583 px =
0.19 % of the frame) — for free, on already-archived captures, before writing a single probe. Three iterations had
been hunting a *shading* model for a population that shading can only ever own 20 % of. Rule: when an A/B residual
resists three hypotheses, spend one minute measuring its **shape** (erode / label / component-size histogram) before
building the fourth instrument; a population that evaporates under a 3x3 min-filter is asking for rasterisation
parity, not a combiner fix, and the acceptance metric has to be told which of the two it is gating on. Second rule
from the same turn: **a per-draw probe's printed range is only as fine as its own accumulation window** — the
reference's `fogByte=min..max` is reset per *triangle* at `port/fast3d/gfx_pc.cpp:2064` and accumulated over
`v_arr[0..2]` (`:2180-2182`), so reading it as "the batch's fog range" fabricates a contradiction with the covering
triangle's depth (it did, for one turn). Print the *window* a diagnostic range covers, or it will be read as the
wider one.

**Iter 74 addendum — a probe that publishes interpreter state at FLUSH time is reading the NEXT batch.**
`gfx_sp_tri1` resolves the new combiner first (`gfx_lookup_or_create_color_combiner`, `gfx_pc.cpp:1967` — this
moves `prev_combiner`) and only then calls `gfx_flush()` for the previous batch (`:2047`), so a material publish
placed in the flush reports the coming material against the outgoing triangles. Turok changes combiner at almost
every section boundary, so the defect fired constantly: the row that iterations 67/68 read as "the arms land
different draws" in fact named a different draw. Take any per-batch publish at the **batch's first triangle**
(`buf_vbo_num_tris == 0`), never at the flush, and make the probe print the granularity it attributes at.
Corollary that cost a turn of theory: a combine change does **not** necessarily end a batch — `gfx_sp_tri1` flushes
on `prg != rendering_state.shader_program` (`:2047`), not on a key change, so two table rows that compile to the
same program (e.g. differing only in alpha selectors, which are cleared when `!use_alpha`, `:1963`) share one batch.
A batch-level attribution is therefore *partial by construction*; when a decode does not land on a table row, check
for a multi-key batch before suspecting the decoder (the decoder was verified field-for-field against libultra's
`GCCc0w0/GCCc0w1/GCCc1w0/GCCc1w1` pack, `lib/ultralib/include/PR/gbi.h:3045-3059`, and is correct).
Second rule, cheap to apply: when two arms must be compared field-for-field, **publish the same field on both arms
in the same turn** (`cyc=` here). It immediately refuted the strongest surviving hypothesis for `map`'s colour ratio
("1-cycle vs 2-cycle double-modulation") — both arms print `cyc=1`, so the ratio cannot be a cycle mismatch, and
that theory is now dead by measurement rather than by argument.
Third rule, and the cheapest of the three: **a parity gate whose subject owns no pixels is vacuous, so give every
seam a scene where its subject is provably on screen** (vault:
`30-architecture/patterns/build-invariant-guards-must-be-proven-non-vacuous.md`). S8's acceptance had been "measured"
at `mae 0.00` on `w0`/`w2000`/`w6000` — not because the seam matched but because every staged particle sat at
`zw = 0.99989` against the far plane and lost the depth test in both arms. Adding one scene
(`particles|200|240|TUROK_WARP=0 TUROK_FAKEINPUT=5`, `tools/golden_capture.sh`) put particles at `zw ≈ 0.95` in
frustum and produced a real number immediately: `mae 1.48` (inside gate), `bad_pct 0.5804 %` (outside). The
diagnosis then took one command, not a theory: mask the >10/255 differences and run `-connected-components 8` — 58 %
of the failing population was **five ~20x31 blobs evenly spaced (65.7 px) on the vertical centre line**, and the
producer is named in the source as a seven-ghost chain (`lens[]`, `src/PR/tengine/onscrn.c:1311`). When a residual
is a small number of *symmetric, evenly-spaced* shapes, run connected components before forming any hypothesis: the
geometry of the failure often names the emitter outright.
Also: check which arm is MISSING something before asking why it differs — here the native pixel at every blob centre
was one constant value equal to the pixel just above the blob, i.e. the draw was absent, not recoloured. Compare a
pixel *between* the blobs to prove it.

### Rule: before you "fix" a seam's state, get a positive control for that seam

Iteration 76 concluded that the S8 particle billboards were being depth-*compared* where the reference runs them
`GL_ALWAYS`, and named the fix ("snapshot a per-record depth state"). Iteration 77 refuted it with arithmetic on the
reference's own logged word — `0xc8112478 & 0x10 = 0x10` (`Z_CMP`) and `& 0x20 = 0x20` (`Z_UPD`), `lib/ultralib/include/PR/gbi.h:655`, so the
covering batch runs `GL_LEQUAL` **and** writes depth — and with one pre-existing ablation that needs no code:
`TUROK_NATIVE_ONLYMESH=101` drops every staged *mesh* while leaving the `gDPNoOpTag` dynamic transport intact, so the
billboards were shown painting the reference's **exact** pixel (`(93,77,45)`) once the world was out of the way, versus
`(61,49,28)` in the full frame. The seam was never broken: the sprite ties the depth of an S2 world mesh to the last
bit (`z24` equal on both), and the tie resolves against it (`ZMODE_XLU` → `GL_LESS`, `glf=0x201`).

Three transferable points:
1. **A "the seam drops its draws" diagnosis is only half a diagnosis.** Establish that the seam *can* paint — one
   ablation that removes the suspected occluder, or an isolated-draw arm — before changing how it paints. A seam that
   renders the oracle colour perfectly in isolation is a *victim* of an upstream difference, and "fixing" its state
   makes the real defect harder to see.
2. **Decode the reference's own published word, don't restate it.** Every depth term in the retracted table was one
   `&`-and-shift away from the number the probe printed; a single arithmetic check on `0x2478` would have caught it.
   When a mechanism reduces to bit tests on a logged value, do the bit tests.
3. **A mask that changes the gate by nothing is a result, not a shrug.** `--mask s1,s2` on `particles` measured
   `mae 1.48 / bad_pct 0.5788 %` against `--mask all`'s `1.48 / 0.5804 %`: the seam is contributing zero pixels
   because every draw it submits is occluded. That number is what distinguishes "the seam is fine" from "the seam is
   invisible", and it is why the residual was re-attributed to S2 (one mesh's depth/order at one pixel).

### Rule: a derived artifact must not be truncated by a partial run

Iteration 78 found `docs/gbi-free/golden/` missing `fx6000.png` — the only golden where S9's FX ribbon lands on
pixels — while `SCENES` in `tools/golden_capture.sh:94-106` had listed it for turns: `tools/golden_capture.sh` wiped
`MANIFEST.md` at the top of every run (`: > "$MAN"`) but emitted rows only for the scenes it captured, so any
`--only <scene>` invocation silently collapsed the manifest to one row (the file on disk was a single-scene row).
The gate that depends on these frames (`tools/golden_ab.sh`) never noticed because it reads `SCENES`, not the
manifest — so the loss was invisible for as long as nobody compared the two. Two transferable points: (1) when a
tool regenerates an index for a *subset* selection it runs, snapshot the previous index and merge, never truncate
(`tools/golden_capture.sh:78-81` + `:146-152`); (2) the absence of a scene's file is not self-announcing — a
per-scene signature is only meaningful next to a manifest that lists every scene, so a "complete" capture set should
be checked as `rows == len(SCENES)`.

### Rule: a handle-ablation probe is only valid within ONE handle-allocation order

Iteration 79 ran the `particles` scene's pixel watch in three configurations and found that iter 77's
"positive control" — `TUROK_NATIVE_ONLYMESH=101` makes the billboards paint the reference's exact pixel
`(93,77,45)` — proves nothing about mesh `101`. `mesh_skipped()` (`port/src/tgfx_common.c:704-720`) is
consulted at **stage** time, so skipping meshes renumbers every surviving handle; the full frame's `M101`
is simply not the mesh that survives as `101` under the ablation, and arming the watch in that arm shows
the painter is a *dynamic* `D-1` draw, not `M101` at all. The number was real, the attribution was not.
This is the same handle-creation-order hazard written down in `s7-shadow-seam-breaks-under-native-world.md`
§45 — but iter 77 used an ablation *across* two handle-allocation orders to draw a positive conclusion,
which is the one thing that hazard forbids. Two transferable points: (1) `SKIPMESH`/`ONLYMESH` report a
*set* of draws, and a handle number is only meaningful in the run that produced it — to attribute a pixel,
use the watch, which prints the draw that actually changed it, not the ablation, which prints nothing;
(2) a "positive control" that reproduces the reference value must also name the draw that produced it, or
it is indistinguishable from a control that merely removed an occluder and let correct code show through.

### Rule: when the delta is uniform across channels, compute the sum before naming a cause

`(61,49,28) + (32,28,17) = (93,77,45)` exactly. Iter 77 computed this and stopped at "additive over a
world surface"; this turn took the next step — a *uniform additive* term is neither fog (`fogCol=(72,88,120)`
would move the channels unevenly, toward blue) nor a shade gain (which scales, not adds), so it can only be
a **separate additive pass**. That turned a one-pixel mystery into a named defect class (a two-pass
material's second pass is not emitted), which is a thing that can be found by counting draws instead of by
staring at a pixel. The arithmetic test on a per-channel delta is cheap and it eliminates whole families of
hypotheses; do it before writing the mechanism down.

### Phase 4 / S10 — the native 2-D quads land, and a seam bit is not a seam arm (iter 80)

S10's first consumer slice is in (`COnScreen__Draw16BitGraphic` + `…ScaledGraphic` stage a
`TGFX_PRIM_QUADS_NDC` quad instead of `gSPTextureRectangle`), and it produced two generalizable rules plus
one arithmetic trap. **The trap:** the N64 texrect vertex is a U10.2 pixel divided by **half** the screen —
`x / (4 * HALF_SCREEN_WIDTH) - 1` with `HALF_SCREEN_WIDTH = SCREEN_WIDTH / 2` = 160, `HALF_SCREEN_HEIGHT` =
120 (`port/fast3d/gfx_pc.cpp:53-54`, `:2801-2806`). Writing the obvious `/320` and `/240` halves every 2-D
rect's offset from the centre; the HUD still draws, just pulled toward the middle, so it survives a
"something rendered" check. It was caught only because the staged-rect probe printed `py = 248` mapping to
`ndc −0.033`, and 248 cannot be 3 % below the centre of a 240-line screen. **Print the rect, not the
existence of a draw.** Related: a texrect must take **no half-texel bias** — the interpreter's `u += 0.5f`
sits inside `if (!is_rect)` (`gfx_pc.cpp:2135-2145`), so the `TGFX_PRIM_QUADS_NDC` branch now zeroes
`u_uvBias` exactly as the lines branch does.

**The rule:** *a seam bit is not a seam arm.* `--mask s10` was measured at `w0 mae 0.61` / `pause mae 3.77`
**before any HUD geometry existed in the arm** — the probe printed zero `[hud]` lines while the A/B still
differed, because `textload.c:407` gates the native texture decode on
`g_turok_native & TGFX_SEAM_TEXTURE_USERS` = `S2|S6|S8|S9|S10` (`port/include/turok_gfx.h:57`). Enabling one
member of that set switches on the *whole texture path*. This is the S7/iter-44 lesson ("a seam measured
alone is not a seam measured in the mask") arriving through a different door: not an ablated renumbering, but
a **multi-bit consumer** that a single-bit mask silently satisfies. Before trusting a single-seam arm, grep
the mask constants for `&` — any `SEAM_A|SEAM_B|…` consumer makes every member's "own" arm a contaminated one,
and the usable measurement is `<all-but-one>` vs `<all>`. Consequence here: the S10 residual is not yet
attributable, and the next instrument is `--mask s2,s6,s8,s9` vs `--mask all` so the only delta is the HUD
quads. The named suspect after that is sampler filter (`G_TF_POINT` in the game's 2-D path vs
`GL_LINEAR_MIPMAP_LINEAR` in `tgfx_tex_create`, `port/src/tgfx_gl.c:885`), which is largest on exactly the
high-contrast font strokes that dominate the `pause` scene.

### Phase 4 / S10 — an aliased combiner macro made the HUD opaque, and the queued filter theory died on
### the scale (iter 81)

The iter-80 slice staged real quads and still looked wrong, and the reason was **one enum value, not one
geometry bug**: `on16_stage` published `TGFX_CC_MODULATERGB`, whose name promises "modulate RGB" but whose
definition is `G_CC_MODULATERGB` → **`G_CC_MODULATEI`** (`lib/ultralib/include/PR/gbi.h:480-485`), so the
alpha row was `0,0,0,SHADE` and every 2-D block came out **fully opaque** (A = SHADE.a = 1.0 on the
white-shaded 2-D verts). The game's combiner for that path is `G_CC_16RGBA_4A`:
`TEXEL1.a * ENV.a`. Generalizable: **never infer a combiner's ALPHA row from its name.** `G_CC_MODULATERGB` /
`MODULATEIA` / `MODULATEI` / `MODULATERGBA` are four names over two rows, and the RGB half is identical in
all of them — the whole distinguishing information lives in the alpha operand. Grep the macro body
(`lib/ultralib/include/PR/gbi.h`) whenever a native draw comes out opaque-but-otherwise-correct; "correct
colours, wrong coverage" is the signature. The fix landed as **an appended port-only id** (`35
TGFX_CC_MODULATERGBA`) with a matching `_Static_assert` and table row, not a reorder — the 1:1
`geometry.h` ↔ `turok_gfx.h` pairing is load-bearing for every already-landed row.

Two verifications worth repeating, because they are cheap and each closes a theory class:

* **Count replays against staged entries.** A one-line `[quad] replay …` probe showed `13 staged → 13
  replays, all cc=35, rm=25`. That single measurement retires "drawing twice", "the new id never reaches
  the backend", and "the marker replays on both passes" at once, for one rebuild.
* **A per-block census beats a frame MAE.** The frame number mixes geometry coverage with value error; the
  per-rect table (`px>10` and mean Δ for each staged rect) immediately said *uniform per-block value error,
  shapes 1:1* — i.e. sampling/compositing, not placement. (Placement had already been retired by a ±3 px
  shift search that bottomed out at `dx=dy=0`.)

**The refuted theory, and why the refutation had to be a measurement.** Iter 80 queued "sampler filter:
`G_TF_POINT` on the 2-D path vs `GL_LINEAR_MIPMAP_LINEAR` in the backend" as the leading suspect — a
plausible, well-sourced story (`gfx_pc.cpp:2033` really does pick the filter per draw, and the HUD really
does emit `G_TF_POINT`). Building the lever and *measuring* it showed the opposite: nearest sampling made
the staged blocks **worse** (`43.5 → 57.5` mean Δ, `pause` gate `4.92 % → 5.54 %`). Two bits of discipline
follow. First, **land the lever even when the theory dies**: the per-material `TGFX_MF_TEX_POINT` flag +
the DL latch (`Init16BitDraw` = POINT, `InitFontDraw` = BILERP) + a `TUROK_NATIVE_HUDPOINT` A/B is exactly
what the un-migrated glyph path will need, and it cost one build. Second, **a plausible mechanism is not a
measurement** — and the earlier in this same iteration, the analysis was briefly done against a *stale*
`--keep` PNG set, which produced a beautiful "0 px differ inside the rects" that was pure artifact. **Keep
the pair you analyse, and check its timestamp against the binary you just built.**

* **A lever that changes nothing is worth more than a lever that helps a little — believe it.** Iter 82
  added a `TGFX_MF_UV_NOBIAS` material flag and a `TUROK_NATIVE_HUDNOBIAS` A/B for the texrect
  corner→centre bias (the reference really does skip `u += 0.5f` for `is_rect`, `gfx_pc.cpp:2131-2145`).
  Both arms produced **byte-identical PNGs**. The reason was one function away: the
  `TGFX_PRIM_QUADS_NDC` branch of `tgfx_draw_dyn_mvp` already forces `u_uvBias = 0`
  (`tgfx_gl.c:2417`). **Before adding a state lever for a 2-D path, read the prim-kind branch that owns
  it** — the NDC/rect/line branches each re-assert the uniforms they own precisely *because* the shared
  bind path cannot know the prim kind, so a "missing" state is usually already pinned there. Reverting the
  flag cost nothing and kept the tree honest.
* **At 1:1 or exact 2:1 magnification, nearest and bilinear are the SAME filter — do not A/B a sampler on
  a pixel-aligned quad.** `s_on16_tex_point = 1` vs `0` gave `mae=2.50 bad_pct=5.1338` both. Sampling
  theory explains why: corner-exact UVs put every fragment centre on a texel centre, so bilinear's weights
  are `1,0`. Two consequences: (a) a "sampler" residual on such a draw is arithmetically impossible, so
  stop looking there; (b) a *previously reported* filter difference (`43.5 → 57.5` mean Δ, iter 81) must
  therefore have been an artifact — and it was (stale capture set). **A metric that moves when the
  mechanism cannot is an instrument defect, not a finding.** Treat any delta smaller than what the
  mechanism can physically produce as noise, and re-derive the number before publishing it.
* **A 2×-magnified block that is flat in pairs in the reference and flat in NO pairs in the native localizes
  the bug without another A/B run.** Reference row: `(57,57,65)(57,57,65)(57,57,41)(57,57,41)`; native:
  `(57,57,113)(59,59,136)(58,58,144)(67,66,121)`. A correct sampler *cannot* vary per output pixel while
  magnifying a flat 2-texel run — so the defect is upstream of the sampler (the precombined texel data or
  the UV span), and a 6-pixel dump said so more cheaply than any census. **When a texture path is
  suspected, look for the structural signature of magnification (pairs/flats) before computing statistics:
  the presence or absence of the pattern is a binary test, an MAE is not.**

* **★ CORRECTION to the "nearest and bilinear are the same filter at 2:1" entry above — the arithmetic is
  right and the PREMISE was wrong (iter 83).** The argument assumed corner-exact UVs put every fragment
  centre on a texel centre. They do not: a 32-texel block stretched over 64 output pixels samples at
  `u*32 = i/2 + 0.25`, so GL_LINEAR's weights are `0.75/0.25`, not `1,0` — and the two arms therefore
  differ over **6.20 % of the frame** (`mae 1.11`), measured twice per arm on a byte-deterministic harness.
  The published "identical (`mae 2.50 / bad_pct 5.1338`)" was a **collapsed arm**, not a physical result:
  before concluding a lever is inert, prove the arms differ *somewhere* (a `md5sum` of the two PNGs is one
  command). Retraction recorded in `findings/s10-the-sampler-is-live-*.md` §1.
  What survives from that entry is the *use* of the structural test, now with a sharper reading: with
  nearest ON, the native pairs and its **R and G** channels match the reference to the LSB
  (`ref (41,41,49)(41,41,49) … (57,57,65)(57,57,65)` vs `native nearest (41,41,156)(41,41,156) … (57,57,165)(57,57,165)`)
  while **only blue** is wrong, by ~90 and non-monotonically. That single dump simultaneously (a) clears
  the rect, the UV span and the texel index, (b) clears the RGBA16 unpack (the precombine at
  `onscrn.c:3097-3105` and Fast3D's `import_texture_rgba16`, `gfx_pc.cpp:984-992`, are the same
  arithmetic), and (c) points at the two inputs that are blue-only: the low source byte
  (`img[k*2+1]` bits 5..1) and the folded alpha. **A per-channel match is a stronger result than any
  whole-frame metric: three of four channels agreeing to the LSB localizes the fault to the fourth, and
  the whole-frame MAE never would have.**

* **★ A PER-CHANNEL RESIDUAL IS ARITHMETIC, NOT A SAMPLER — decode the reference pixel back to the source
  word and run the candidate expressions on it (iter 84).** iter 83 had localized the HUD residual to the raw
  numbers `ref (41,41,49) … (57,57,65)` vs `native nearest (41,41,156) … (57,57,165)`: R and G exact, blue
  wrong and non-monotonic. Because a reference pixel IS the 8-bit expansion of a 5-bit triple, the source
  `16-bit` word is reconstructible (`word = (r5<<11)|(g5<<6)|(b5<<1)|a`) — and running the precombine's own
  expression on those three reconstructed words reproduced the native arm's blue **exactly** (`156/24/165`)
  while `(lo>>1)&0x1f` reproduced the reference (`49/57/66`). The bug was a one-bit shift (`>>2` vs `>>1`) in
  the 5/5/5/1 decode: the low byte's bits 7..6 are G's low two bits, so blue starts at bit 5, and `>>2` both
  halved every blue step and injected G's bit 0 into blue's bit 4 (hence non-monotonic, not an offset).
  **Before building an instrument for a colour residual, try to falsify your own decoder arithmetic against
  the reference numbers you already have** — five minutes of closed-form beats a probe, and it also tells you
  *why* the error has the shape it does. The queued probe (dump the staging buffer) would have printed the
  stored bytes agreeing with the stored arithmetic and left the real question unasked.
* **A filter/quality A/B run over a broken channel measures "which filter hides the defect", not the filter.**
  The same lever (point vs bilinear on 2x-magnified HUD blocks) read `2.47 vs 2.50 mae` — a wash, "worse on
  the block band" — while blue was wrong, and then read **0.88/0.0127 % vs 1.48/0.5615 %** once blue was
  right. A point filter renders a per-texel content error faithfully (that is what the 2x pairs are for) and
  bilinear blurs it, so a broken channel systematically *favours* the blurring filter. **Retract any filter
  comparison made while another channel of the same path is known-bad**, and when a lever's whole effect is
  small, ask first whether a known-bad input could be dominating it.
* **A boolean env lever written `default || override` is not a lever.** `mat.key.flags = (s_on16_tex_point ||
  on16_force_point())` can only ever *force the flag on*; after the default flipped to 1 the bilinear arm
  became unreachable and the A/B would have collapsed silently — the same failure mode iter 82 published as a
  result. Make diagnostic overrides **tri-state** (`1`/`0`/`-1 = no override`) and apply them as
  `pt = override < 0 ? latch : override`, so both arms stay selectable regardless of the default.
* **Latch DL state at the site that EMITS it, not only at the site that contradicts it.** The staged 16-bit
  block path read a filter latch that only `COnScreen__InitFontDraw` ever wrote (setting 0 for
  `G_TF_BILERP`), so `COnScreen__Init16BitDraw`'s own `gDPSetTextureFilter(G_TF_POINT)` was never reflected:
  the block's filter was whatever the last *text* draw left behind, and a hardcoded static default was the
  only thing deciding it. When a migrated 2-D path inherits a global that some sibling emitter writes, mirror
  **every** emitter that touches the corresponding DL state — otherwise "the default" is load-bearing state.
* **Fixing a wrong citation: re-resolve every `file:line` in the note in the same pass.** The iter-83 review
  caught one nonexistent path; checking the neighbours turned up two more inaccuracies in the same paragraph
  (the per-draw filter read is applied at `gfx_pc.cpp:2033-2039`, not at the probe helper `:2906`; the
  `G_TF_POINT` emit is `onscrn.c:3229`, not `:3218`, in both the note *and* the source comment). A wrong
  citation is a wrong claim about where code lives, and errors cluster: they come from writing from memory
  once the line numbers have drifted (`50-tooling/anchor-greps-that-feed-conclusions.md`).
* **★ A long LAUNCH_FAIL streak on the emulator gate can be the HARNESS's own leaked X servers, not the
  game.** `tools/ralph_emu_check.sh` picks a private Xvfb display from a fixed 320-339 range; every run
  that dies mid-flight leaves BOTH the server and `/tmp/.X11-unix/X<n>`, so after ~20 runs the whole range
  reads as "owned" and the picker returns `no free Xvfb display` → `LAUNCH_FAIL`. That verdict is
  indistinguishable from a real launch failure in the log, and it silently degraded the gate for a dozen
  iterations. Fixed by scanning 340-400 first and reclaiming a socket whose server is gone
  (`! pgrep -f "Xvfb :$n "`), then `rm` socket + lock. **When a verification harness starts failing
  identically every turn, read the harness — a verify step that cannot pass is worse than no verify step**
  (vault: `50-tooling/a-check-whose-threshold-is-orders-of-magnitude-from-its-value-is-unreachable-not-passing.md`).
  Same turn, the gate came back `BOOT_OK` ("reached game loop") on the modified tree.

## Iter 85 — a material "match" must be decoded, not read off a log label

* **The reference's watch line's `cc=` is Fast3D's `shader_id0`, not a `G_SETCOMBINE` word.** Reading the
  emitter (`gfx_pc.cpp:371-396`) settles it: `cc`/`cm`/`rm` are `shader_id0` / `rdp.combine_mode` /
  `rdp.other_mode_l`. Only the latter two are GBI quantities; decoding the first against `gbi.h` tokens
  produces nonsense (and nearly sent this iteration chasing a phantom combiner mismatch). **Before comparing
  an arm's logged material to a GBI word, read the emitter to learn what the field actually is.**
* **Decode the render-mode and combine words — they are 4 lines of arithmetic and they close a whole family.**
  `rdp.combine_mode` unpacks with `gfx_pc.cpp:2719`/`2722-2728` into four selectors; `other_mode_l` is the
  64-bit `G_RM_*` composition's `(cycle1<<16)|cycle2`. On this iteration that turned "probably the same
  material" into `G_CC_ROB_SELFILLUM_TEXTURE + G_CC_PASS2` and `G_RM_FOG_SHADE_A|G_RM_AA_ZB_OPA_INTER2`,
  bit-exact on both arms — which immediately killed the "missing additive pass" theory *for that pixel*
  (the covering pass writes depth; additive modes do not).
* **Two arms reporting the same texture *format/size* is not the same texture.** The cheap proof is a
  checksum census on both sides with the same recurrence: `[texcensus] … sum=12c097f2` (native,
  `TUROK_TEX_CENSUS`) present in `[gbitex] w=32 h=32 sum=12c097f2` (reference, `TUROK_GBI_TEXCEN`) proved the
  CI4→RGBA32 decode identical without writing an instrument. Reuse the existing census pair before building
  a texture differ.
* **A lever that changes nothing is a measurement, not a dud.** `TUROK_NATIVE_MINFILTER_OFF=1` producing
  *byte-identical* gate numbers (0.90 / 0.9756) proves the minified path is never exercised in that scene —
  which is the only reason all the mip/LOD hypotheses could be retired in one run. Record the negative result;
  it is what stops the next session re-testing mips.
* **A log cap is a false negative waiting to happen.** `[gbiuv]` prints at most 4000 vertices for the whole
  run (`gfx_pc.cpp:2155`), so a frame-200 dump silently does not exist; the per-vertex UV comparison this
  iteration needed could not be made because of it. When a probe's output "looks wrong/empty", check its cap
  before the code it instruments.
* **A residual that is a UNIFORM same-hue luminance ratio is a different texel neighbourhood, and nothing
  else.** Measured at the worst `map` pixel: reference (116,100,74) vs native (63,54,39) = 0.543/0.540/0.527.
  No combiner, fog, depth or render-mode disagreement can scale all three channels by one constant and keep
  the hue — fog mixes toward a fixed colour (it would go bluer here), a combiner changes per-channel weights,
  a depth/order bug changes *which* draw wins. A radially-falloff texture sampled in a different region does
  exactly this, and it is why a large UV error can hide inside a 0.9-mae gate. When a pixel delta is a
  constant ratio, stop decoding combiner words and go straight to the texcoord/fetch path.
* **Twin the instrument, not the theory.** The reference arm could name a batch's combiner, prim, env, texture
  identity, fog and depth but not the texcoords it submitted, so "the residual is the sampled texel" had no
  reference-side number for four iterations. Adding the batch UV span to the existing `[gbiwatch] mat` line
  (`gfx_pc.cpp:354`/`:2082-2084`/`:2184-2192`, printed `gfx_opengl.cpp:1046-1059`) made the mismatch measurable
  in one run. Rule: for every field the native watch prints, the reference watch must print the *same field in
  the same units* — a one-arm instrument silently converts a measurement into an inference.
* **Check that both arms' spans are computed over the same population before calling them comparable — then
  believe the result even when it is impossible.** The native `uv=` span looked like a whole-mesh envelope
  (which would have made the comparison meaningless); `tgfx_gl.c:1733-1743` shows it walks the drawn index
  list, so reference `s ∈ [0.802,0.960]` vs native `s ∈ [-0.50,0.31]` is a real, disjoint measurement for the
  same 9 triangles. Verify the population, then do not soften an implausible number into "the spans differ a
  bit".
* **Scope a refutation to its combiner.** `TUROK_NATIVE_LITOVERRIDE` was byte-identical for `cc=6`
  (`G_CC_ROB_SELFILLUM_TEXTURE`, RGB = `TEXEL0` alone) while the same unexplained constant ratio holds for
  `cc=13` (`TEXEL0*SHADE`) — two combiners, one symptom, and only the second one *can* be shade. A
  constant-ratio reading generalised across combiners is how the wrong term gets fixed twice.

## Iter 87 — a probe's *population* is part of the measurement, and check the units before the theory

Two lessons, both about instruments rather than seams, and both cheap to apply to any port with a
two-arm A/B probe.

* **★ An accumulator reset inside the per-triangle function but read by the once-per-batch probe reports
  the LAST TRIANGLE, not the batch.** The `[gbiwatch]` fog/uv spans were reset at the top of `gfx_sp_tri1`
  (per triangle) while the probe that prints them runs from `draw_triangles` (per batch). Every row
  claimed "the batch's span" and delivered three vertices. It survived five iterations because a 3-vertex
  span is a *plausible-looking* number: nothing errors, nothing is obviously wrong, and a comparison
  against another arm's whole-mesh span then reads as a dramatic finding. Fix = reset where the batch
  *starts* (`gfx_pc.cpp:397` `gb_material_snapshot`, called when `buf_vbo_num_tris == 0`). Rule: for every
  accumulator, name the function that resets it and the function that reads it; if they are not called at
  the same granularity, the number is wrong. Before believing a "the two arms are disjoint" result, print
  the *population size* next to the value (the give-away here was `n=3` beside `tris=9`).
* **Convert the two arms' encodings to one unit before forming a hypothesis.** `gSPTexture`'s scale is a
  uint16 whose integer part lands in `w1` (`lib/ultralib/include/PR/gbi.h:2758-2766`, F3DEX 1.x), while
  `geometry.c:826-831` stores the same
  quantity divided by 65536. Printed side by side (`sc=2048,2048` vs `q=0.03125,0.03125`) the match is
  immediate and the whole "the staged tex_scale is missing a factor" family closes in one line; computed
  on paper it invited a hunt for a factor of 65536. Rule: every numeric A/B field gets printed in the SAME
  unit on both arms, and the print names the unit.
* **A refutation is a deliverable.** This iteration shipped no seam change: it closed the highest-value
  hypothesis iter 86 named (`sc.s` for the owning batch is 2048 ⇒ the S2 tex_scale staging is correct ⇒
  no single UV-scale fix explains `map`+`particles`+`w6000`) and corrected an instrument that had been
  silently mis-scoped for five iterations. Both prevent the next iteration from spending its budget on a
  dead end; that is a better unit of work than a speculative "fix" that would have had to be reverted.

## Iter 89 — a combiner's ENVIRONMENT operand is pipeline state; latch it at the *writer*, not at one caller

The `sun` scene had been filed against S6/S12 (sky, lens flare) for eight iterations while failing at
`bad_pct 2.3968 %`. An additive mask bisect from `s1` — eight arms, two captures each, same binary —
attributed **0.04 mae to S6 and 0.86 mae to S10**: the residual was the lens-flare ghost chain, i.e. seven
`COnScreen__Draw16BitScaledGraphic` calls, i.e. ordinary S10 staging. Nothing to do with the sky.

The defect: `G_CC_16RGBA_4A` is `(a-b)*c+d` with `c = ENVIRONMENT` on **both** rows
(`RGB = TEXEL0*ENV`, `A = TEXEL1.a*ENV.a`, `geometry.h:97-99`). The native path collapsed the two
textures into one precombined RGBA32 texel (right) but folded in only ENV.a, read from a latch written by
exactly one caller (`COnScreen__Init16BitDraw`). Three other callers re-set ENV per draw — the flare ghosts
(tinted, `alpha=24`), the weapon-select icons (pulsing grey), the fonts (text colour + opacity) — and all of
them were staged against a stale 255 alpha with no tint. Measured: native `(146,150,161)` where the
reference had `(82,97,113)` — "much too opaque, and grey instead of red/green/blue/magenta".

**Rules, both general.**

* **When collapsing an `(a-b)*c+d` combiner into a precombined texel, enumerate every input of BOTH rows
  and, per input, ask "who writes this, and is my latch on the writer or on one caller?"** A latch on one
  caller is a constant only by coincidence — the other callers are free to change it between draws, and
  the native arm will silently render their draws with the first caller's value. This project had already
  learned the lesson twice for `G_TF_POINT`/`G_TF_BILERP` and once for `Init16BitDraw`'s opacity, and
  still missed the general case. The fix is small (a 4-byte latch + bake it into the texel + put it in the
  content hash); the search cost was the expensive part, and it was paid by the *bisect*, not by reading
  pixels.
* **The scene's name is not the seam.** Bisect first: `--mask s1`, `s1,s2`, … is one line per arm, it never
  needs new code, and it is the only attribution in this project that has never lied. Filing a residual
  under the seam its scene is *named* after is how a 0.04-mae contribution gets eight iterations of
  attention while a 0.86-mae one sits untouched.

**Cheap correctness check on the fix itself:** state the identity case and confirm it arithmetically before
measuring. Here ENV = `255,255,255,opacity` for every plain HUD block, and `x*255/255 == x`, so every
texel byte is unchanged — which is why `w0`/`w2000`/`w8000` came back bit-identical while `pause` *improved*
(the font tint had been silently assumed white). A generalization that has a provable no-op case is much
safer to roll across every consumer than one tuned per-draw.

**Consequence for the plan:** `COnScreen__DrawSun` and `COnScreen__DrawLensFlare` are now at parity as S10
consumers. S12 (Phase 5) shrinks to the one thing the spec asks of it — replacing the `CSun__ReadZDepth`
framebuffer read. Do not re-implement the flare in S12.

## Iter 90 — a `TGFX_MF_*` flag with a writer and no reader; and grid the diff before hunting a pixel

`map` had been failing at `bad_pct 0.6784 %` for two iterations after iter 88 closed its texgen-uv
class, with one named next probe ("probe the decoded texel at the worst pixel"). That probe was worth
1/2085 of the failure. The two things that actually paid, in the order they were done:

1. **Census the failing population first.** A 40x40 grid of the diff put 1035 of the 2085 pixels in one
   band (the top of the frame) and three minor clusters elsewhere. That immediately re-aimed the work
   from a pixel at the texel-decode layer to a *region*.
2. **Attribute by mask ablation before looking at anything.** Seven ablations, one 4 s capture each,
   same binary: removing S6, S3, S5, S7…S13 changed the frame by **zero pixels**; removing S1 *or* S2
   made it **bit-identical to the reference**. So the scene's entire residual is the native world path
   and the sky band had nothing to do with the sky (`sun`, iter 89, was the same lesson in the other
   direction). This is now the third scene where "the seam the scene is named after" was the wrong
   answer.

The defect the hunt then turned up was mechanical, not subtle: `TGFX_MF_CULL_BACK` is written by the
mesh builder (`geometry.c:850-852`, from `MATERIAL_TWO_SIDED`) and **read nowhere** — the native GL and
Citro3D backends both drew every single-sided surface double-sided, while the reference culls per
triangle (`gfx_pc.cpp:1911-1945`). Measured effect of wiring it up: `w6000` 0.4043 %→**0.2887 %**,
`fx6000` 0.2845 %→**0.1891 %** (both already passing, now further inside the gate); `map` unchanged.

**Rules.**

* **Audit a flag set by its READERS, not its writers.** `TGFX_MF_*` is the whole contract between the
  game and the native path; `for f in TGFX_MF_*; do grep -rn $f port/src; done` and check every hit
  appears on a consumer side is a five-minute audit. One member had been dead since S2 landed — a
  double-sided world is not obviously wrong in a screenshot, which is why it survived.
* **Any GL state a native draw borrows goes in the same save/restore block as the VAO and scissor.**
  Fast3D culls by *not submitting* and never enables `GL_CULL_FACE`; leaving ours enabled after a native
  draw would silently drop the interpreter's back faces. The winding was then *measured* (GL_CCW:
  mae 0.77; GL_CW: mae 28.3, 68 % of the frame wrong), because the y-flip in clip→window makes the sign
  a coin toss you must not guess.
* **The gate's printed threshold is not necessarily the applied one.** `AB-REPORT.md` says
  "`bad_pct (>10/255)`" while `golden_ab.sh` passes `-fuzz 10%`, i.e. 10 % of the quantum range =
  `25.5/255`. Same threshold the verdict uses, so no result is invalidated — but a report that prints a
  number it is not checking is the exact defect the tool's own header warns about. Fix when next there.

## 34. A nearer fragment that never painted proves a DISCARD, not a depth tie (iter 91)

When two renderers disagree about a pixel and one of them shows a NEARER surface, the farther one
cannot have won by depth: the nearer fragment must have been **discarded** (alpha test / coverage /
clip). Say that explicitly before opening another depth/ordering investigation — for three iterations
the `map` residual here was read as "which surface wins", when the two arms' reported `z24` values
(`1625206739` native vs `3184238111` reference) already proved a discard.

And when a suspected constant is in play, **sweep it instead of arguing it**. Making the reference's
TEX_EDGE cutoff a uniform (`TUROK_NATIVE_EDGEREF`) cost ~15 lines and yielded a five-point curve in
five captures; the minimum landed exactly on the reference's own `0.19`, which is a *positive* result:
it certifies the rule and moves the search to the rule's input (the sampled alpha — mip/filter/bias).
A lever whose optimum is the reference's value is how you retire a hypothesis properly.

Instrument note for the pixel watches: the frame you name is `TUROK_CAPTURE_FRAME`'s value, and any
frame past the capture never runs (the capture path exits), so a watch armed at `capture+1` logs
nothing at all — silence there is the harness, not the pixel.

### A lever must be attached where the state is OWNED, not where the state is CREATED

Three iterations in a row (the HUD point sampler, iter 90's `TGFX_MF_CULL_BACK`, and this one) ended in
"the lever changed nothing ⇒ hypothesis refuted" when the truth was "the lever changed nothing ⇒ the lever
is not wired". The `map` case is the cleanest specimen: `TUROK_NATIVE_MAGFILTER` wrote
`glTexParameteri` at *texture create* time, but `tgfx_bind_material` re-derives **both** filters from the
material key on **every draw**, so the create-time write was dead before the texture's first use — four
lever arms came back byte-identical (`diff_pct` equal to 4 decimals) while a control lever read in the
shader uniform path moved the scene in one run.

Two habits follow, and both are cheap:

1. **Warn when armed, and warn from the site that applies it.** Every diagnostic lever here now prints one
   line on stderr as it takes effect. A lever that is set but silent in the log is indistinguishable from a
   hypothesis that is wrong, and the log line costs one `fprintf`.
2. **Before believing a null result, run a positive control** — a lever of the same kind (draw-time
   uniform vs create-time GL state) that is known to move the pixel. If the control moves and the
   candidate does not, the candidate is a wiring bug, not a refuted hypothesis. This is the same rule the
   playbook already states for seam arms ("a byte-identical pair falsifies nothing unless the arms render
   differently"), applied one level down: to the *instrument* rather than the feature.

And the payoff is worth recording too: with the lever live, the very first measurement
(minification point, no mip) put the last failing scene **under** the gate — the hypothesis had been right
the whole time, and two prior iterations had recorded it as refuted.

### A probe scene must first be shown to REACH the state it names

P2's acceptance wants `fx_mode` (glare / to-color / to-transparent) verified on an "enemy-death capture", so the
cheapest scripted death — `TUROK_KILLALL` setting `m_Health = 0` — looked like the whole job. It is not, and the
turn that found out is worth more than the box would have been:

* the death genuinely draws (the S9 census climbs to 28 swooshes / 984 verts per frame, all native under
  `TUROK_NATIVE=all`), yet **kill-vs-no-kill frames are byte-identical** — `compare -metric MAE` = `0 (0)` — because
  the subject sits outside the player's *real* cull frustum (`TUROK_QA_YAW` moves only the render camera, after the
  frustum exists), and
* the `fx_mode` census (`geometry.c:756`) reports **zero sections at nine warps**: a health→0 death enters none of
  the effects (melt comes only from freeze-explosion, `AI_TYPE2_INSTANTDEATH`, or fire), and no spawn view frames a
  portal device.

So before an arm-difference test, spend one run on a **state census** that proves the state you named is reached:
a counter at the seam, printing when it fires. "The feature ran" and "the feature put a pixel on screen" and "the
feature put a *distinctly different* pixel on screen than the fallback" are three separate claims, and the A/B only
measures the third. A scene whose arms are identical is worse than no scene, because it converts an untested seam
into what looks like a passing one — the same failure as an unreachable threshold, one level up.

Corollary for effects specifically: effects are state-gated, so a probe needs a *cause* (a specific weapon's death,
a specific device in view), not just a trigger. If the cause cannot be scripted, say so and keep the substitute
instrument rather than manufacturing a scene.

### A seam can be complete and still win nothing: fills are the same code in both arms

`COnScreen__DrawBox` was never a "missing native path" that showed up as a residual — it was
invisible to the instrument, and a `G_FILLRECT` is the clean example of why. The interpreter
renders fills with its own shared `gfx_draw_rectangle` (`port/fast3d/gfx_pc.cpp:3175-3186`), so a
fill that no native path handles is still drawn *identically* in both arms; the scene's `mae`
covers it perfectly and credits Fast3D for the pixels. A whole category of DL opcodes behaves this
way (`G_FILLRECT`, `G_TEXRECT` with a pre-loaded block, `G_SETOTHERMODE`-only spans), and each one
converts an unmigrated seam into what reads as a passing one.

The cheap way to catch them is a **census at the seam, not a residual**: put the same
`TUROK_NATIVE_HUDLOG` probe on every stager and count its lines for one frame. A seam with a probe
that prints zero lines is unmigrated in the strongest sense — nothing tells you until the fallback
is deleted, at which point the draw is simply gone. That is the concrete reason the P5 build is a
gate and not a cleanup: P5 is where every one of these invisible gaps becomes a hole.

And when the probe is added, it immediately pays for itself, because the honest list of "what is
staged" is usually smaller than the parity table implies. Here a single `[hud] box` count turned
"the pause menu passes at 0.74" into "the menu *box* passes at 0.74; its **text** is still GBI",
i.e. three named draw sites (large font `onscrn.c:2793`, small font `:2829`, health bar `:2509`)
that the next turn must own. A parity number is a claim about the pixels the *seam* produced —
scope it with a count, or it silently claims the whole frame.

## iter 95 — a surviving seam can pass the gate and still be the wrong thing to enable

`COnScreen__DrawFontTexture`/`DrawSmallFontTexture` were the last 2-D consumers drawn by the interpreter
in *both* A/B arms, so every "text is at parity" claim for `pause`/`w0` was vacuous. Migrating them (one
`TGFX_TF_RGBA32` precombine of the I4×I4 `G_CC_MULTIBIT_ALPHA` pair, staged over the existing
`TGFX_PRIM_QUADS_NDC` transport with `TGFX_CC_MODULATERGBA`) produced `pause` mae 0.93 / bad_pct 0.2428 % /
max_delta 111 — versus 0.73 / 0.0000 % / 18 with the glyphs left on GBI.

It PASSES the gate (0.2428 % ≤ 0.5 %). It is still a regression: P1 acceptance was closed at bad_pct
0.0000 % on every scene. So the seam landed **behind `TUROK_NATIVE_FONT=1`, default off**, and the finding
records the numbers rather than the argument.

**Rule:** "passes the gate" and "is better than the thing it replaces" are different claims. A seam that is
*already* at parity with the GBI cannot be improved by migration, only matched or worsened — so the only
useful question for such a seam is the A/A control (same binary, one lever, everything else native). Run it
before flipping any default, and never let a passing number hide a residual the milestone had eliminated.

Also this turn: `on16_stage_uv` had dropped `mat.tex_q_s/tex_q_t = 0`. `mat` is an uninitialised stack
struct and `upload_uv_uniforms` reads those fields unconditionally (`port/src/tgfx_gl.c:1349`), so the
`TGFX_PRIM_QUADS_NDC` branch "not needing" them did not make leaving them unset safe. A new consumer that
stops using a material field is not licence to stop initialising it.

## iter 96 — "the fold is wrong" and "the fold cannot be right" are different verdicts

The opt-in staged-glyph seam from iter 95 (mae 0.93 / bad_pct 0.2428 % vs 0.73 / 0.0000 % on `pause`) had
three named candidate causes. Two died by measurement, and the survivor is structural:

- **Placement — killed.** The texrect DL is 10.2 pixels; every emitter in `onscrn.c` snaps its rect with
  `(int)(pos * 4)` before the RDP sees it, so the stager (raw float) *could* have been up to a quarter pixel
  off. Added `on16_stage_texrect()` doing the same snap: **the metrics did not move by a single recorded
  digit** (0.93 / 0.2428 % / 111.38), so the quad was already on the reference's rect. Keep the snap anyway —
  faithful by construction beats faithful by luck — but it is not the residual.
- **Colour math — killed.** `nibble * 17` *is* `nibble / 15`, and the lerp is bit-exact against
  `(ENV - PRIM) * TEXEL1 + PRIM`; the frame scan shows bright glyph pixels agreeing to 0.3 LSB, so no
  constant is wrong.
- **The precombine as a filter — this is it.** The reference samples two tiles *separately* with bilinear and
  multiplies (`bilinear(ramp) · bilinear(cov)`); one precombined texture can only give
  `bilinear(ramp · cov)`. Equal at a texel centre, divergent at the fractional pen positions text actually
  uses — a few LSB through a glyph body and a large delta where a coverage step meets the fraction. The
  signature proves it: the thresholded difference is **five 20x32 glyph *outlines*** with clean interiors.

**Rule:** before writing another "fix the fold" patch, ask whether the representation can express the
reference at all. An I4×I4 two-tile combine folds into one texture only by deleting one of the two
interpolations, so the only exact route is a two-texture-unit preset in both backends — and until that
exists, the seam's default stays where the GBI is, not where the gate is.

**Process rule (cost a baseline this turn):** a shared build directory can hold a *previous commit's*
binary, and `golden_ab.sh --no-build` will happily A/B it. The first comparison of this turn reported
mae 0.96 / bad 0.2777 % / max_delta 79 — a better-looking baseline that no longer existed — and rebuilding
reproduced the recorded 0.93 / 0.2428 % / 111.38 exactly. Re-establish the baseline by building before
comparing, even when the tree is clean.

## iter 97 — "not provable headlessly" is a claim about a route, not about the seam

Iter 94 closed P2's `fx_mode` half as *unprovable*: the live path genuinely never enters an fx state
(`TUROK_NATIVE_FXLOG` reports 0 sections at warps 0…8000, and `TUROK_KILLALL`'s death lands on zero
pixels). Both observations are true and both are about **live game state**. But the lever that removes
the need for live state — `TUROK_FXFORCE` — had been in the tree since iter 41 and was never wired into
the *oracle*. Adding three rows to `tools/golden_capture.sh`
(`fxtotrans`/`fxtocolor`/`fxglare` = `TUROK_FXFORCE=1/3/7`) turned an "unprovable" box into
measurements in ~3 minutes:

| scene | mae | bad_pct (>25/255) | verdict |
|---|---|---|---|
| `fxtocolor` | 0.91 | **0.0000 %** | PASS |
| `fxglare` | 0.32 | **0.0000 %** | PASS |
| `fxtotrans` | 1.31 | 1.0667 % | FAIL |

**Rule 1 — an unprovable acceptance is usually a missing *scene*, not a missing instrument.** Ask "does a
lever already exist that makes the scene?" before recording a blocker; a lever is only worth what its
golden row is worth, and an env-gated override that no scene table mentions has measured nothing.

**Rule 2 — a force that writes the shared game state before the DL build changes the SCENE, not one
renderer.** That is why the two exact modes are *evidence* and not a tautology: the same forced combiner
went to both arms, and the native material path still had to reproduce prim/env, the FX combine variant
and the XLU render mode from it. (The alternative — forcing the *material* — would have compared the
native path with itself.)

**Rule 3 — a forced state can be more extreme than any real one, and that matters for how a failure is
read.** `FXMODE_TOTRANSPARENT` sets `A = TEXEL0.a·ENV.a` *and* selects `XLU_SURF_ZUPD`
(`geometry.c:1388`) — alpha blending with **depth update on**. Forcing it on every section turns the level
into several hundred stacked depth-writing translucent layers. A real `fx_mode` belongs to one object, so
the 1.0667 % residual may be an artifact of the artificial scene rather than a defect a real enemy
dissolve would hit. Say that in the finding instead of quietly ticking the box; the honest statement is
"2 of the 3 named modes are pixel-exact, the third differs in a state the game never enters".

**Diagnostic note:** the levers that moved the `map` residual are *inert* here (`TUROK_NATIVE_EDGEREF`
byte-identical at 0.0 and 0.5) because this material has no edge bit (`fl=0x1431`). A null result from a
lever whose precondition is absent is not a falsification — check the precondition (`u_edge == 0`) before
counting it as one, or the next iteration will "retest" a knob that cannot move.

## Iter 98 — choose a seam's oracle by ABLATION; a probe's line cap decides which frames it can talk about

`particles` has been S8's oracle since iter 75 on the strength of one sentence ("particles at `zw ≈ 0.95` in
frustum"). It is not one, and the check that settles it costs **no code**: mask tokens are OR-only, so
"everything except this seam" is spelled out —

```bash
NOS8=s1,s2,s3,s4,s5,s6,s7,s9,s10,s11,s12,s13,s14
TUROK_NATIVE=all            ... -> a.png
TUROK_NATIVE=$NOS8          ... -> b.png      # the seam's draws go back to the GBI path
compare -metric AE a.png b.png null:          # 0 px  => this scene cannot falsify the seam
```

`particles`: **0 differing px**. Warp 6000 frame 64: **73 px, all inside one 25x15 billboard**. That single
number is the ownership test the full A/B cannot give you (in a full A/B the residual is dominated by whatever
population is largest, which is how an M101 torch-mesh fix got credited to S8 for twenty iterations).

**Rule 1 — run the ablation before spending a turn on a seam's residual.** It has no new code, no new lever
and no build; a 0 result means "not falsifiable here" (never "correct"), and a non-zero result *localises the
residual to the seam's own pixels* — the opposite of the usual situation where you must first prove the
population belongs to the seam you are investigating.

**Rule 2 — `zw`, an on-screen bbox, or a pixel watch row is NOT ownership.** Three separate near-misses this
iteration: a billboard at warp 3000 measured **3e-4 in front** of a translucent world surface and still changed
no pixel (an alpha-0 texel is indistinguishable from a depth rejection by pixel watch); the `[watch]`/`[gbiwatch]`
rows for `cc=29` print the *pixel's* depth readback, not the draw's own; and the pixel the scene *did* move was
owned by a mesh (`M101`, `prim=e3f517ff`, additive) whose covering triangle and `z24` were byte-identical in
both arms. Compare **depth at the pixel** against **the draw's own projected depth**, and prefer the ablation.

**Rule 3 — a probe with a fixed per-run line cap answers questions about the first N draws of the process,
not about the frame you name.** `TUROK_NATIVE_DYNLOG` stopped at 41 lines, i.e. frames 0–3; the census that
"proved" the oracle was decidable in fact said nothing about frame 200. Fix these by **gating on the frame
number** (`TUROK_NATIVE_DYNFRAME=<n>` / `<n>-` for a sweep, `f=` in the line so a sweep is attributable), not
by raising the cap — this is the iter-87 family (population ≠ measurement), and it will recur in every new probe.

**Rule 4 — a scene can be *both* passing and silent.** `particles` still reports `mae 1.13 / bad_pct 0.0000 %`,
and `pflame` — the scene that actually exercises S8 — reports `mae 0.05 / bad_pct 0.0010 %`. A seam that owns
0.0010 % of the frame will never be *gated* by `bad_pct ≤ 0.5 %`; the gate tells you the frame matches, the
ablation tells you whether the seam was in it. Use both, and keep the second number with the first.

**Rule 5 — instrument "who COVERED the pixel", not only "who PAINTED it".** The pixel watch (`pixwatch_draw`)
fires when the watched colour/depth *changes*, so it structurally cannot see a draw whose correct behaviour is
to change nothing. That is not a corner case on this renderer: an `XLU_SURF_ZUPD` fragment with alpha ≈ 0
leaves the colour of an already-fog-coloured pixel alone and still writes depth, i.e. it *is* the layer that
decides what everything behind it can draw. `fxtotrans` needed both arms of that question — the painter trace
showed the native arm painting from mesh `M18` at view-z `819.14`, and the cover-all arm
(`TUROK_NATIVE_WATCH_ALL=1`, one `pixwatch_cover` per mesh drawn on the watch frame) showed the reference's own
owner, `M17 t5` at view-z `816.65`, submitted and covering and leaving **no trace at all**. "Submitted,
covering, traceless" is a *discard*, and there are only two discard rules; naming that gap turned a two-iteration
"blend stack under saturated translucency" story into a single boolean.

**Rule 6 — an OTHERMODE word is state; a section flag is not.** A material-key flag must mirror the
`gDPSet*` the display list actually emits, not the game-side condition that usually emits it. `MATERIAL_MASK`
(SECTION flag) and `gDPSetAlphaCompare(G_AC_THRESHOLD)` (OTHERMODE word) coincide on every section while
`fx_mode == FXMODE_NONE`, and diverge exactly when the object-effect path skips the masked branch — so the flag
version passed every scene in the suite and failed only the one that forces an `fx_mode`. Track the emission
(two assignments at the two `gDPSetAlphaCompare` sites, sticky like the real word, because the threshold emit
sits inside a `SetRenderMode` cache-hit `if`), and the divergence disappears without touching normal play.

## Iter 100 — an instrument that only sees one transport cannot close the residual it found (S8/pflame)

`pflame` is at `mae 0.05` / `bad_pct 0.0010 %` — 40x inside the mae gate — yet 22 pixels differ by more than
7/255 inside the billboard, and the earlier note had left two named candidate mechanisms for them. Probing the
worst pixel from both sides in the same binary killed both in one run: the reference's owner draw and the
native owner draw report an identical combine id, an identical render id, identical `prim` and `env`, the same
32x32 `fmt=0200` texture, and the same `sc=8192,8192` texcoord scale. That is the cheap verdict a two-sided
probe buys — and note *which* half it killed: the ENV operand was the code-plausible hypothesis (the staging in
`particle.c` special-cases `TEXTURE_FORMAT_CI4_IA` and only that format emits `gDPSetEnvColor`), and the bytes
said the two arms agree, so the hypothesis was falsified without a build.

What the probe also exposed is the limit of the probe. The native seam stages **one dyn draw per particle**
(`particle.c:3026`, 34 draws for this one torch frame) where the interpreter flushes the batch as one 68-tri
draw, and every S8 pixel is therefore owned by a `D-1` row — and the pixel watch prints `cover` / `uvfetch`
for mesh (`M<n>`) draws only. A dyn row prints `uv=0.00..0.00` because the probe reads the mesh stage arrays.
So the one mechanism left standing (the mirror wrap) is **unmeasurable with the current instrument**, and the
honest status of the residual is "tooling", not "shading".

**Rule — before naming a residual's cause, check that the probe can speak about the draw that owns the pixel.**
The watch here was built for the world/HUD mesh path and silently reports nothing meaningful for the seam's
own dyn transport, which is the transport every particle, billboard and eventually every staged draw uses. A
`0.00..0.00` UV range in a probe line is a *tell* for "wrong array", not a measurement of the UVs. Extend the
probe to dyn draws before spending another iteration narrowing an S8 pixel.

**Rule — a per-object staging seam changes COMPOSITING, not just submission count.** Splitting a batch whose
`PRIM` varies per element into N sequential alpha-blended draws is not the same composite as one batch with N
triangles: the accumulated blend at overlaps is what the residual shows (ref brighter at six of seven sampled
pixels). That is a property of the seam worth stating out loud, because the same split is also the reason the
closing lever is a *perf* one — batch consecutive particles that share a `prim` — and it is why this class of
residual should not be chased with per-pixel shading work.

**Transferable to 3DS — the PICA workaround travels with the render mode.** Blend and depth ride
`key.render` (`tgfx_gl.c:1464` → `apply_render_state`), not the material flags
(`turok_gfx.h:197-233` documents `TGFX_MF_DEPTH_TEST`/`_WRITE` as reserved and unconsumed). Since the
hardware quirk fixed in `gfx_citro3d.cpp` is about *redundant* `C3D_AlphaBlend`/`C3D_DepthTest` writes rather
than their values, a native 3DS backend that issues the same state per draw inherits the bug: `tgfx_bind_material`
must carry the state dedup **and** the zero-coverage `GREATER 0` alpha test on non-modulate alpha-blended
draws, exactly as the interpreter backend now does. Record the workaround next to the `TODO(S3DS)` stub
(`tgfx_c3d.c:332`) or it will be rediscovered on hardware as "the torch flame goes opaque again".

## Rule: when the reference batches, the reference may be the arm that is wrong

A mask-A/mask-B pixel difference is evidence that the *pair* renders differently — never that the native
arm is the wrong one. Fast3D accumulates triangles in `buf_vbo` and reads `rdp.prim_color` / `rdp.env_color`
**at flush time** (`port/fast3d/gfx_pc.cpp:420`, packer at `:2150-2266` carries no PRIM/ENV), and its flush
triggers (`:1966-1988`, `:2025-2036`) do not include PRIM/ENV, so any run of same-combiner draws keeps only
the **last** PRIM/ENV. The Turok particles are exactly that: 34 alpha-blended sprites per flush, and the
`pflame` residual (`mae 0.05`, 73 px, `max_delta ~42`) is that collapse, measured both ways —
`gbiwatch`'s `#2 flush tris=68 … prim=eff7e88c` (one material line for 34 sprites) versus the native
`[dyn] f=64` lines carrying a distinct `env=` per sprite. The N64 RDP latches state per triangle, so the
per-draw native arm is the faithful one.

Operationally, before chasing such a residual: (1) run the seam ablation (`all` vs `all-minus-<seam>`) to
prove the seam owns the pixels; (2) read the reference's own material line for the owning flush and compare
it to the native staged key — if the reference reports ONE prim/env for many sprites, the residual is a
reference artifact and the honest action is to record a divergence, not to reproduce it; (3) if it is worth
removing at all, remove it as a **perf** change (batch the draws), and state the fidelity trade explicitly,
because a batched draw in a HAL with per-draw PRIM/ENV will reintroduce the collapse by construction.

## Rule: build the "exact" arm before believing a mechanism — an exact route that changes nothing refutes it

Iter 96 explained the staged-glyph residual (`pause` 0.93 vs the GBI texrect's 0.73) as the arithmetic of
a single-texture precombine: the RDP samples TILE0 and TILE1 **separately** with bilinear and the combiner
multiplies the results, so `bilinear(ramp) * bilinear(cov)` cannot equal `bilinear(ramp * cov)`, and
therefore "no precombine of an I4 x I4 pair can be pixel-exact". That reads as a proof, and it was wrong.

The two-texture-unit route was then built (`TGFX_MF_TEX1` + `TGfxMaterial.tex1` + a real `TEXEL1` sample on
GL unit 1, `TUROK_NATIVE_FONT=2`) and measured **against the precombine in the same binary**: the two frames
are the same image — 0 pixels differ by more than 10/255, mean 0.07 LSB per channel. So the two expressions
are numerically indistinguishable at the font's sampling positions, and the fold was never the residual.

Operational rules:
1. When an investigation ends in "this route cannot be exact, so the route is the cause", treat that as a
   hypothesis and *build the exact route* if it is cheap. A failure to improve is the strongest possible
   evidence that the mechanism is not the cause, and it costs one A/B rather than another round of guesses.
2. Always keep the incumbent implementation as an A/A control arm behind an env lever (`=1` precombine,
   `=2` two-tile, `=0` GBI draw). Comparing the two candidate fixes **to each other** is what localized this
   in one run; comparing each to the reference alone could not distinguish "both wrong the same way" from
   "one is a bit better".
3. A residual whose pixels are only a handful of *bright* reference values rendered ~2/3 darker is not a
   filter difference (a filter difference spreads over the whole edge) — read the sign of the error before
   naming a mechanism.

## Rule: a staged 2-D quad must carry the DL's wrap mode — the uv was never the problem

The iter-103 residual was closed in iter 104 by one line, and it was not in the font: the staged 2-D
material set **no wrap flags**, and `apply_wrap` maps "no flag" to `GL_REPEAT`
(`port/src/tgfx_gl.c:1459-1462`), while every onscreen block the game draws is loaded
`G_TX_CLAMP, G_TX_CLAMP` (`src/PR/tengine/onscrn.c:2944-2948` for the small-font glyph,
`src/PR/tengine/onscrn.c:2808-2810` for the large-font one). A quad whose uv spans exactly `0..1`
under a `REPEAT` binding wraps in its two half-texel edge bands, so its first and last pixel columns
blend the *opposite* edge of the glyph into themselves; the interpreter's clamped texrect copy does
not. Setting `TGFX_MF_CLAMP_S | TGFX_MF_CLAMP_T` on the staged key took `pause` from
0.96 / 0.2777 % to **0.73 / 0.0000 %** — identical to the reference arm — and improved every other
2-D scene with it (`w0` 1.23 → 0.91, `map` 0.82 → 0.32, `sun` → 0.32 / 0.0000 %).

Operational rules:
1. **A two-arm agreement localizes the fault to what the arms share.** Both staged glyph arms (precombine
   and two-tile) were 0.07 LSB apart while both sat 0.2 `mae` behind the reference, because both stage
   through the same function. When you see that pattern, enumerate everything the shared transport sets —
   *including sampler state it never sets at all* — before re-examining the shader.
2. **A binding default nobody assigned is a variable nobody counted.** The uv was the obvious suspect and
   was already correct (the interpreter's `+0.5` texel correction is inside `if (!is_rect)`,
   `port/fast3d/gfx_pc.cpp:2186`, so a texrect samples the texel corner exactly like the staged quad).
   The wrap was invisible because it was *absent* from the material struct rather than wrong in it.
   Audit `key.flags` bit by bit against the DL state for any newly staged draw class — a flag with no
   setter is a default, and the default is `GL_REPEAT` for wrap while it is "off" for everything else.
3. **A per-tile wrap asymmetry is real but sub-pixel at 1:1.** The ramp tile is loaded `G_TX_WRAP`
   (`src/PR/tengine/onscrn.c:2711-2715`) and the staged two-unit path gives it unit 0's CLAMP, yet the
   two-unit arm is now the closest of the three (0.73, equal to the reference). Do not "fix" a divergence
   the measurement cannot see; keep it named for when a scaled glyph makes the band visible.
4. **Coverage is measurable, so measure it rather than asserting it.** With the font defaulted on, the
   reference-arm texrect census reports `total=0` at the captured frame of both `pause` (was 348, all
   `cyc=1 lin=1 fmt=I siz=4b wh=16x8`) and `w0`. That single number is what says S10's consumer list is
   fully native — one census covers onscrn.c, gfx16bit.c, `CPause__*` and options.c because they all draw
   through the same `COnScreen__*` entry points.

## Rule: a faked scheduler seam is *present* AND *notify* — count both before calling it done

The port's `scSendCommand` has now been wrong three separate times in three different ways, once per
message the N64 scheduler sends: it presented after every gfx task instead of only `OS_SC_LAST_TASK`
(flicker), it sent the `DONE` after every task instead of only `LAST_TASK` (double `UpdateGAME`, a
leaking `nDisplayLists`), and it **never sent `OS_SC_RETRACE_MSG` at all** — the retrace handler had run
**once per process** (1 in 1700 frames) because the branch that posts it (`__scHandleRetrace`,
`src/PR/tengine/sched.c:482`) lives in the scheduler thread the port bypasses. A present-only port looks
fine (the screen isn't black), so the loss is invisible until a *state machine* depends on the missing
message: here the retrace handler owns `m_ModeTime += frame_increment`
(`src/PR/tengine/tengine.c:3848`) and every mode's one-shot setup, so `CPause__Construct` never ran for
`MODE_TITLE` (`tengine.c:4058-4062`) — the title logo drew, the menu did not, and the attract demo was
unreachable because mode time never advanced. Fix: post the retrace to every scheduler client on each
presented `OS_SC_LAST_TASK`, and keep its world-update leg gated on `nDisplayLists` (refilled only in
`MODE_WAITFORDISPLAY`, `tengine.c:4549`) so the `DONE` leg stays the steady driver — verified by
16/16 golden scenes still PASSing (`title` `mae 0.27`).

Operational rules:
1. **Enumerate the scheduler messages from the recovered scheduler TU, not from the game's symptom.** The
   contract is "on each vblank notify every client with the retrace; on task completion notify the
   client's own message" — implement both, then gate each on the same flags hardware gates them on.
2. **Count deliveries at the entry of the branch before trusting its body.** One counter
   (`[RETRACELOG] n=0` at frame 1700) localized this instantly; reading the branch's code could not.
3. **A diagnostic that lives inside the suspect branch inherits its liveness.** `TUROK_MODELOG` sits in
   the retrace handler, so its silence for `MODE_TITLE` was read as "the mode is never entered" when the
   truth was "the handler never runs" (`vault: 30-architecture/patterns/a-call-site-existing-is-not-a-call-being-emitted.md`).
   Put the probe one level *above* what you are testing.
4. **A front-end scene needs a content probe, not just an A/B.** The first `title` scene PASSed
   (`mae 0.51`) while rendering no menu at all — its crop was byte-identical to the intro frame. The gate
   is now font-colour pixels in the menu rect (`0 → 287`).

## Rule: prove the lever is live before you trust an exact match

The Phase-4 text-parity claim rested on `TUROK_NATIVE_FONT=0` vs `=2` producing **identical**
frames at `pause`, which was read as "the staged glyph is byte-identical to the GBI draw it
replaces". On a fresh build the same comparison still gives `AE 0` — because the lever now changes
**nothing** at all in that scene: the reference-arm census (`TUROK_GBI_TEXRECT=90`) shows `pause`
frame 90 emits **9 rects, all `fmt=0 siz=2` RGBA16 blocks, no `fmt=4 siz=4b` font tile**. The menu
text is not drawn at that frame any more, so the two arms were the same arm. `AE 0` from a dead
lever is indistinguishable from perfect parity, and it is the *likelier* of the two.

Operational rules:
1. **Assert `AE > 0` between the extremes of the lever before using `AE` to claim parity.** One
   line, and it converts "identical" from evidence into a precondition. Same family as
   `vault: 30-architecture/patterns/a-diagnostic-flag-that-quietly-does-nothing.md`.
2. **A lever's liveness is scene-specific and can rot.** A frame index is not a contract: the
   retrace-timing fix (S14) moved `pause`'s menu text off frame 90. Re-census (count the reference
   draws the lever is supposed to remove) every time the scene's frame is reused.
3. **Bisect a scene residual by SEAM MASK, not by scene.** `--mask s1,s2` gave 0.0000 % on both
   failing scenes and `--mask s10` reproduced the whole `bad_pct`, which is what says "the world is
   at parity and the 2-D seam owns this" in two runs instead of an afternoon of guessing.
4. **The number has a shape; read it.** `mae 0.19` with `bad_pct 0.36 %` and `max_delta 189` is a
   few high-contrast pixels scattered frame-wide (an edge/rounding defect in one consumer), not a
   surface tint (which would raise `mae` and move every pixel). Report the shape with the number.
5. **Regenerate the report or mark it stale.** `docs/gbi-free/ab/AB-REPORT.md` is a build artifact;
   the loop quoted a 06:46 build's `0.0000 %` rows for three commits while HEAD measured
   `0.3633 %`/`0.5596 %`. A gate whose evidence is an old build is not a gate.

## Rule: a seam MASK names the layer; only a per-CONSUMER arm names the draw

`--mask s10` said "the whole residual is the 2-D seam" and stopped there, which left three candidate
draws (block fills, glyphs, solid boxes) and an iteration spent on the wrong one. `TUROK_NATIVE_BLOCK=0`
— one env var that leaves *only* the `C16BitGraphic` blocks on the GBI draw — took `pause` from
`0.3633 %` to **`0.0000 %`** and `map` from `0.5596 %` to **`0.0000 %`** with nothing else changed, and
`max_delta` 189/179 → 18/17.68. The residual had exactly one owner all along.

Operational rules:
1. **Give every consumer of a seam its own arm.** A mask bit that fronts three draws is a
   layer-attribution instrument, not a defect-attribution one. The cost is one `getenv` per consumer and
   it converts "somewhere in S10" into "this call family" in a single A/B pair.
2. **A single-consumer arm that removes the residual also pins the regression window** — because the
   remaining arm's numbers are the *old build's* numbers when the untouched consumers were already
   correct. Here the `BLOCK=0` rows reproduced `AB-REPORT.md`'s `0.0000 %` exactly, which is the
   strongest available statement that the code that regressed is inside the consumer that was removed.
3. **Census the draw before theorising about its pixels.** `TUROK_GBI_TEXRECT` reports the *source tile*
   size next to the destination rect (`wh=`), which is what proved these are **1:1** copies — retiring
   the magnification, mip and filter hypotheses in one line of output. A residual on a 1:1 point-sampled
   copy can only be content or blend state.
4. **A shift test is two runs and kills the placement hypothesis.** Rolling one arm by ±1 px *raised*
   the visible difference from 1116 px to 6724-7285 px: the quad is where the rect is.
5. **When the engine hands you the mode, do not re-derive it.** The box stager copies
   `current_combine_mode`/`current_render_mode`; the block stager hardcodes a `_PASS2` (two-cycle) pair
   while the reference draws these blocks **`cyc=1`**. Same rule as S2/S12 — one decision tree.

## Rule: a GPU readback seam becomes a GAME-SPACE question, not a smaller readback

S12's job was one number: how much of the sun is visible. The N64 got it by redirecting the RDP colour
image at an off-screen buffer and copying an 8×1 z-block back (`src/PR/tengine/sun.c:307`, consumed in
`sun.c:33` via `sched.c:644`). Fast3D ignores that redirect, so the port hard-coded every sample to the
far value — **the sun was never occluded** — and the seam looked "done" because the flare drew.

On a tile GPU the readback is the one operation to avoid (a single-pixel depth read is a mid-frame
sync), so the replacement is the question the readback was answering, asked in game space: *is level
geometry between the eye and that point?* Answered by marching the region ground planes
(`Sun__SampleBlocked`, `Sun__RayClear`, `Sun__NativeOpacity` in `src/PR/tengine/sun.c`).

Two traps, both paid for here:

1. **The obvious query is the expensive one.** "Nearest region to this sample" is
   `CScene__NearestRegion` (`src/PR/tengine/scene.c:4552`), an O(nRegions) scan that is *already* a
   documented 3DS slow-motion source when run per frame (`CLAUDE.md` §10, key-pickup entry). The
   region decode already populates `CGameRegion::m_pNeighbors[]` (`romstruc.c:283`), so a neighbour hop
   gives the same answer in O(1) and costs the same on a 153-region level and a 5786-region one.
2. **A replacement usually reproduces the band-aid's answer on the captured scene.** At warp 0 the
   native ray says opacity `1.00`, exactly what the hard-coded `0xffff` said, and the A/B is
   `mae 0.00 / bad_pct 0.0000 %` — a *perfect* parity number that a dead code path would also have
   produced. Parity cannot distinguish "implemented" from "still stubbed". So the seam ships with a
   ray whose answer is known a priori: `TUROK_NATIVE_SUNTEST=1` casts straight down, which **must**
   hit the ground the player is standing on, and prints `down=clear -> FAIL` if the machinery is inert.
   The positive control, not the screenshot, is the evidence.
3. **State the failure direction.** The march models ground surfaces (an overhang with ground below it
   is missed) and stops at 4096 units (`SUN_RAY_MAX_DIST`). Both degrade to "not occluded", i.e. to the
   old behaviour — so a missed occluder can only ever reproduce the previous build, never invent a
   black sun.

## Rule: size a seam by its CALL GRAPH, not by its checklist name

S13 was written down as "screen effects (`CEngineApp__RenderTint`, blur/scope RT paths):
`tgfx_fullscreen_tint`, `tgfx_rt_*`". Measured, it was **one fill**. `CEngineApp__RenderTint`
(`src/PR/tengine/tengine.c:2007`) is a single `gDPScisFillRectangle(0,0,SCREEN_WD,SCREEN_HT)` of the
PRIM colour under `G_RM_CLD_SURF` + `G_CC_PRIMITIVE`; the warp fade, the colour flash, the sun glare
and the QA hook all funnel through it. And `tgfx_rt_create` / `tgfx_rt_bind` / `tgfx_rt_texture` have
**zero callers** in `src/PR/tengine/` — Turok has no render-to-texture path at all, on N64 or here.
Three quarters of the checklist item was phantom API.

So the first move on any seam is a consumer census:

```
grep -rn "tgfx_rt_" src/PR/tengine/     # who calls it?  (nobody)
grep -rn "CEngineApp__RenderTint" src/  # who funnels through it?  (four effects, one function)
```

A HAL symbol with no call site is not debt and not a TODO — it is a *skeleton that must stay empty*
until a consumer exists, and building it now would be inventing one. Say so in the finding so the
next reader does not "finish" it for the checkbox.

Two properties of the tint that generalize:

1. **It needed no new transport.** `TGFX_PRIM_QUADS_NDC` (S10), `TGFX_CC_PRIMITIVE`,
   `TGFX_RM_PASS_CLD_SURF_2D` and the NOOP marker seam already existed; the whole seam is ~25 lines
   in `port/src/tgfx_common.c` plus 8 at the call site. **Before designing a transport, check whether
   an existing `prim`/`combine`/`render` triple already expresses the draw** — every effect in this
   game has been expressible so far (sky fan, particles, swoosh, HUD quads, map lines, tint).
2. **A fullscreen effect must NOT be pillarboxed.** Every other 2-D native draw goes through
   `tgfx_hud_ndc`, which applies the widescreen pillarbox so it lands where its `gSPTextureRectangle`
   twin does. The reference *broadens a full-screen fill to the whole output*
   (`gfx_dp_fill_rectangle`), so the native tint spans NDC `-1..1` instead. Getting this backwards
   leaves un-tinted bars on a widescreen frame — invisible in a 320×240 capture set, obvious on a
   monitor. When a seam is "full screen", ask which of the two the reference actually covers.
3. **Stage it, never draw it immediately.** `CEngineApp__RenderTint` runs in the DL BUILD phase, so an
   immediate draw would paint under the world it is meant to fade. The pre-existing
   `tgfx_fullscreen_tint()` in `tgfx_gl.c` (immediate) is exactly the wrong instrument and stays
   unused — the same ordering argument that `tgfx_native_stage` exists for.

**Verification note.** `--mask s13 --only tint` is `mae 0.00 / max_delta 0.00 / diff_pct 0.0000 %`
— byte-identical, the first seam in this phase to close *exactly*. That number is only evidence once
a path witness shows the native record is what drew: `TUROK_NATIVE_DYNLOG=1` prints `cc=25 rm=26
nv=4` (`TGFX_CC_PRIMITIVE` / `TGFX_RM_PASS_CLD_SURF_2D` — the pair's only consumer in the tree).
Full `--mask all` re-run after the change: 16/16 PASS, worst `mae` 1.14, `bad_pct ≤ 0.0010 %`.

## Iter 109 — `#ifdef PLATFORM_PORT` is not "PC" in this tree; and a lever the target cannot set is not a lever

Two cheap checks that would have reframed 3DS-0 before a line of backend code was written.

1. **Read the build's `-D` set, not the macro's name.** 3DS-0 asserted the S2 marker/replay seam was
   "compiled only for PC (`#ifdef PLATFORM_PORT`)". `Makefile.3ds:62` defines
   `-DPLATFORM_PORT=1 -DPLATFORM_3DS=1`: `PLATFORM_PORT` means *any host*, and this tree's PC-only form is
   `#if defined(PLATFORM_PORT) && !defined(PLATFORM_3DS)`. The seam, the `tgfx_native_replay` externs and
   both `case G_NOOP` marker blocks were already in the 3DS binary. A "why doesn't X work on target Y"
   question should start with `grep -n PLATFORM Makefile.<target>` — the macro name is a hypothesis, the
   `-D` line is the fact.

2. **Separate the control plane from the data plane.** The native path was dead on 3DS for a reason that
   had nothing to do with rendering: the migration mask's only transport was `getenv("TUROK_NATIVE")`, and
   a 3DS has no environment variables — the exact class already paid for twice in this project
   (`getenv("TUROK_ROM")` made *all* 3DS audio load NULL banks; CLAUDE.md §10). A lever whose only input is
   unreachable on a platform is indistinguishable from an unimplemented feature, and it silently converts
   "not wired" into "doesn't work there". So: **every runtime lever that the host drives through the
   environment needs a cfg-file twin before the target matters** — and the precedence must be *env first*,
   or a hand-edited cfg silently defeats the A/B driver that swaps arms by launch (here
   `tools/golden_ab.sh`).

3. **Reachability ≠ capability, and they belong in different places.** Capability stays a backend query
   (`tgfx_native_draw_supported()`), consulted by every seam as `mask & SEAM_x && supported()`. Keeping the
   seam bit out of the capability decision is what let the mask be armed on hardware *this turn* with zero
   rendering risk: with the C3D draw still a stub the query is 0, so every seam keeps its `gSPDisplayList`
   and the world is drawn by Fast3D exactly as before. If suppression were gated on the seam bit alone, an
   armed mask on a draw-less backend would erase the world — the failure mode is total and obvious, which
   is precisely why the guard exists, and why "open the gate" and "implement the backend" are separable
   tasks rather than one.

4. **Instrument the seam that already runs, instead of asserting the seam that doesn't.** Before 3DS-3 there
   is exactly one native-side thing that executes on ARM: S1's retained mesh build, which happens at
   cart-decompress time (`geometry.c:2551`) and is gated on the mask only. Logging its first `nv`/`ni` and
   allocated linear bytes turns "the native path is reachable on 3DS" into two boot.log lines that fail
   loudly if either the cfg transport or the seam regresses. And because that build `linearAlloc`s with no
   consumer yet, the instrument is also the first half of the 3DS-3 budget measurement — the linear heap is
   the tightest FCRAM slice, so arming `native all` on a device before the draw exists is a documented
   footgun, not a neutral experiment.

## Iter 110 — a GLSL-shaped shader does not port; the PICA's *operand encoding* is the first wall

`tgfx_native.v.pica` is the PICA200 twin of the PC leg's single GL vertex stage. It assembled only after four
rules replaced GL intuition. Three of them are already vault patterns; the first is the one that costs the
most time and had no note:

1. **A `.fvec` (uniform) or `.constf` (constant) is encodable ONLY in the source1 slot.** Source2 must be a
   temp register or an attribute. So `dp3 r5.x, r3, lights[1]` is illegal and `dp3 r5.x, lights[1], r3` is the
   form (dp3 is symmetric — free); `add r9.x, r9.x, uvx[0].z` must be `add r9.x, uvx[0].z, r9.x`. This is why
   every `max`/`min` in `pdgfx.v.pica` already carries the constant first — it is encoding, not style. `mad`
   is avoided too (src3 has its own limits), so PD's two-step `mul`+`add` is kept. ★ The failure is
   *misleading*: picasso reports `invalid source2 register: tgv` and the eye reads "tgv doesn't exist" when it
   exists and is `mvp[0]`-class. Read every 3-operand line as
   `op dst, uniform_or_const_or_temp, temp_or_attr`.
2. **Never read an output register as a source** — picasso encodes out-reads at source1 ids `0x00..0x0F`, the
   *attribute* id space (PD measured a `mov outtc1, outtc0` sampling the stored normal = black). Accumulate the
   clip position in a temp and copy to `outpos` once.
3. **A u8 vertex attribute arrives 0..255**, no normalised-integer format
   (`pica200-integer-vertex-attributes-are-not-normalised`). `mul outclr, inv255, incn` is load-bearing; an
   int8 normal in the same slot needs `cn - 256*(cn>=128)` (`slt`→`mul -256`→`add`), not `cn*255-128`.
4. **The TEV gets exactly ONE interpolated per-vertex value**, so the fog factor rides the shade alpha — legal
   only where the draw's alpha doesn't depend on the shade; shade-alpha materials need a per-draw TEV constant.

**Two process results worth more than the shader.** First, the 3DS-1 box said "one program per material"; that
is a GL-ism. `ifu` is a *uniform*-conditional branch resolved once per draw, the vshader has ~96 instruction
slots and a small program cache, and Turok changes material per geometry section — so one program with four
`ifu` gates beats N programs on both cache and switches, and it matches both references (PD's shader and the
PC leg's single program). Deviating from a checklist item is fine when the item encodes another platform's
cost model; **say so in the note and in the box.** Second, **init belongs at boot, not at first use**: the
HAL init was lazy, and with `native 0` (the 3DS default) *nothing* touched the HAL, so an assembly failure or
a `-1` uniform stayed invisible until someone armed the seam *and* loaded a level. `tgfx_init()` is now eager
from `turokGfxInit`, which turns "the native renderer initialised" into two boot.log lines — and its
render-neutrality was *measured* (`w0` vs golden, MAE 0.035/255), not argued.

**And the instrument must print the numbers, not just "ok".** The log line reports the resolved uniform
bases (`mvp=0 uvx=4 tgv=8 lights=10 fogv=19`) and the raw boolean ids (`0x68..0x6b`). Both are
load-bearing facts for the next two seams: the bases are the declaration-order allocation 3DS-2/3DS-3 will
write to, and a bool id outside `0x68..0x77` means `C3D_BoolUnifSet` (which subtracts `0x68` itself) silently
writes nothing — the check that must fail is the one on the *raw* id, not a `< 16` guess.

**A shader-less target turns "port the combiner" into "measure the budget first" (iter 112).** Moving
Turok's combiner fidelity from a GL fragment shader to the PICA's six fixed-function TEV stages (3DS-2)
looked like it had to wait for a draw to be verifiable — the material path cannot be seen until the
vertex path exists. It did not: split the seam into PLAN (a plain struct built from the material key)
and APPLY (the `C3D_*` register writes). The planner is pure, so a boot-time self-test can walk every
combine the game can produce, on device, with no GPU touched, and print the budget as numbers. Ours
came back `maxstages=2 over_budget=0 const_collide=14 need_literal=51` over 36 combines × 2 cycle
types, which answered three design questions before a single pixel: the worst combiner needs 2 of 6
stages (so the 4 remaining are free for the appended fog stage — no `fogclamp`-style fallback will be
needed); 14 of 72 combinations name two per-draw constants in one cycle, which PICA's one-constant-
per-stage cannot express and which is therefore a *predicted* parity residual instead of a mystery;
and 51 need a literal `0`/`1`, which argues for the white-texture-on-unit-2 trick over spending the
scarce constant register. Two rules generalize. First: when a target has no programmable shader, the
scarcity is the whole design, so count it (stages, constant registers, texture units) up front and let
the counts pick the implementation. Second: mirror the reference implementation's *structure* rather
than re-deriving it — Fast3D's own 3DS route already had `buildTevChain`, so writing the native builder
to the same one-stage-per-cycle shape means a divergence between the two arms on the same console is a
bug in one of them, not two designs to reconcile. And take the inputs you actually have: the depth
test/write/compare in this engine have no material-key source at all (`TGFX_MF_DEPTH_*` has no setter
anywhere), so building the depth path on those reserved bits would have produced a seam that silently
never turns on — read the interpreter's published state instead.

**A "derive the hardware LUT" item can be the wrong item, and the tree may already say so.** The fog
box said to derive the PICA `C3D_FogLut` from the N64 `fm`/`fo`. But `docs/3DS_FOG_INVESTIGATION.md`
had already measured why this port's Fast3D route abandoned the FogLut (its index is the f24 `1/w`,
which bands at distance and drops on far geometry) and fogs in the TEV instead
(`port/fast3d/gfx_citro3d.cpp`, the `perVertexFog`/`perDrawFog` split). A native path that "derived the
LUT" would have re-introduced a defect the sibling route paid a whole session to remove — so read the
item against the measurements before implementing it, and when they conflict, implement the
measurement. What the native fog actually needs is small: record the colour, the RAW `fm`/`fo` and the
interpreter's two live fog bits (they were `(void)` stubs, `port/src/tgfx_c3d.c:312`), then append one
TEV `INTERPOLATE` stage whose factor is `clamp(zw*fm+fo,0,255)/255` computed in f32
(`port/src/tgfx_c3d.c:690`). The interesting part is *which channel* carries that factor, and on PICA
it is a two-case decision, not a free choice: the only per-vertex channel is `GPU_PRIMARY_COLOR` (the
shade) and all three texture units are taken by this game, so a material whose output alpha already
uses the shade must take the factor from a CONSTANT instead — i.e. per-DRAW draw, flat — or it loses its
alpha. Test that condition, don't guess it: scan the ALPHA pipe for `G_ACMUX_SHADE`
(`port/src/tgfx_c3d.c:675`). Measured on device: `fogged=72 maxstages=3 over_budget=0 perdraw=16
pervertex=56`, i.e. the flat-fog compromise touches 22 % of fogged draws and the worst fogged combiner
still uses only 3 of 6 stages. Two generalizable points: (1) every "derive the fixed-function LUT" task
on this class of port deserves a re-read of the sibling measurement first; (2) when a per-vertex
varying is scarce, the honest design is "one channel, plus a per-draw fallback for exactly the
materials that consume that channel" — and the size of that fallback class is a number you can print
before the first pixel.

**A "draws nothing" probe is often a units question, and a "where does it land" derivation is only half done at
clip space (iter 115).** 3DS-3a's native draw rasterized when issued after the bottom-screen pass and measured
zero fragments when issued inside the frame, and the surviving hypothesis was citro3d's global
`AttrInfo`/`BufInfo` swap. Removing that hypothesis from the design (queue the draw as a `DrawCmd` so the replay
pass issues it in stream order, and write the vertices into the backend's own streaming VBO so the single global
attribute state is reused) did not, by itself, produce pixels. The actual cause was one number: the probe's
`z_obj = -1000` with `w = 1`. With an identity `mp`, the composed mvp is a rotation plus the N64→PICA depth
remap, so **the clip volume expressed in the units the vertex shader receives is `|x|,|y| ≤ w` and
`z_obj ∈ [-w, +w]`** — the x/y overshoot is absorbed by the guard band (that is exactly how a two-triangle
full-screen band works), but a z overshoot deletes the primitive before any TEV stage runs, so the failure looks
identical to "the program/state/binding is wrong". When a native probe draws nothing, print the *clip-space*
position it produces and compare it to `[-w, w]`, not the CPU-authored geometry. Second half of the same lesson:
the placement derivation stopped at GL clip space (+y is up, so `x_obj ∈ [-1,0]` must be the top half) and never
applied the panel rotation the viewport remap performs — it appeared on the LEFT. Measure the mapping with a
shape that can express it: a **quadrant, not a half-screen band**, pins both axes and both signs in one run
(`display_x = 0.5 − 0.5·out.y`, `display_y = 0.5 − 0.5·out.x` here), and a half band is symmetric about one of
them. Third, a small one that will bite soon: this backend installs its program ONCE per frame
(`setupPipeline`), not per draw, so any draw that binds a different program must bind the old one back or the
rest of the stream silently runs the wrong vertex stage — harmless while the foreign draw is last, load-bearing
the moment it interleaves.

**A texture upload has two halves and only one of them is answerable without a GPU (iter 116).** The Fast3D→PICA
port needs a *new* uploader for the native path, and "does it land right" decomposes into (a) is the CPU-side
rearrangement correct — tile bijection, channel order, pad band — and (b) does PICA interpret that arrangement the
way the code assumes. (a) is a boot-time round-trip self-test: untile(tile(x)) == x proves the permutation is a
bijection, a deliberately chosen texel (`R=1,G=2,B=3,A=4`) proves the channel order, and a non-power-of-two source
proves the pad band is the *replicated edge* rather than zeros. (b) can only be answered by a rendered sample, and
the test image matters: **a 2×2 quadrant image, not a checker** — a wrong tile order scrambles any image, but a
checker scrambles into something that still reads as a checker, which is a visual near-miss that invites a false
pass, while a quadrant image scrambles into 8×8 noise inside each quarter. Pick the four colours so that any
rotation of the channels lands on a colour that is visibly not one of the four (and note that `white` is the one
rotation-invariant choice, i.e. the quadrant that proves nothing). Neither instrument alone is evidence: a CPU
round-trip passes for the identity permutation, which is wrong on hardware.

**★ And a failure message that names a cause is a hypothesis, not an observation.** The first cut padded texture
dimensions to a multiple of 8 and logged `C3D_TexInit FAILED (linear heap)` when a 16×24 upload failed — a message
written by the same author as the bug, and wrong. **PICA's texture size register is log2, so dimensions must be
powers of two**; 16×24 is not one. What settled it was not more instrumentation but a second data point in the same
log: an 8×8 allocation succeeded immediately before it, on a heap with 39 MB free, 1.5 KB earlier. When an
allocation "fails out of memory" in a context where a *smaller* allocation just succeeded, the message is the thing
to doubt first. The corollary for a port: the Fast3D route had already solved this exact problem (its `nextPOT`
before `C3D_TexInit`); when writing the native twin of an existing uploader, read the constants the working one
applies, not just its call sequence.

**Two ordering/ownership rules that a native texture path inherits from the draw path.** A `C3D_TexBind` issued at
*record* time executes before the recorded command stream replays and is undone by it — so a record/replay backend
must carry the texture handle in the queued command and bind at replay, exactly like the draw itself. And the
`C3D_Tex*` allocation belongs to citro3d: release it with `C3D_TexDelete` and never with the allocator call the
original code used (`linearFree` on `tex.data` after `C3D_TexDelete`, or instead of it, is a double free — the
symmetrical-looking change is the wrong one). Also: gate the upload on a seam that actually *consumes* a texture
handle, not on "the create function was called" — on a cartridge-streaming port the loader decodes every world
texture regardless of backend, so an ungated native uploader spends the device's linear heap on handles nothing
samples.

## Iter 118 — a heap that takes no lock needs the lock at the ALLOCATOR, and a stress arm is the only evidence a lock works

The 3DS linear (GPU/FCRAM) heap — `linearAlloc` / `linearMemAlign` / `linearFree`, and every `C3D_Tex*`
allocation built on them — keeps its free list in a red-black tree and **takes no lock of any kind**. This port
had the concurrency before it had the lock: the vendored Fast3D facade-bake worker
(`port/fast3d/gfx_citro3d.cpp:1216-1220`) frees a job's source block and re-`C3D_TexInit`s a pool slot while the
main thread builds and frees native meshes and uploads its own textures. That is the same shape as the sibling
port's crash dump (`dfsr=5`, PC in `rbtree_rotate <- linearFree`), inherited along with the worker.

**Fix it where the property belongs.** Add a lock for the one call site you know about and the next caller
bypasses it. So the lock is taken at **link time** — `-Wl,--wrap=linearAlloc,--wrap=linearMemAlign,--wrap=linearFree`
(`Makefile.3ds:111`) — which redirects references from *every* input object, including `libcitro3d.a`. Verify it
rather than assume it: `arm-none-eabi-objdump -d build_3ds/turok.elf --disassemble=C3D_TexInitWithParams` grepped
for `bl` resolves to `__wrap_linearAlloc` ×2 + `__wrap_linearFree`, i.e. **library internals the port never edits
are covered**, and `--disassemble=__wrap_linearAlloc` shows it calling the real `linearAlloc` plus the recursive
lock (not itself). That one disassembly pair is the whole proof the wrap took; without it "we wrapped the symbol"
is a claim about the Makefile, not about the binary.

**No init step, on purpose.** `_LOCK_RECURSIVE_T`'s initializer is all-zero (`sys/lock.h`), so a static lock is
live the moment the image loads — including for an allocation before `main`. An init function is precisely what
went wrong in the sibling port's *second* instance (the lock was only initialised inside renderer init, so
everything allocating earlier used an uninitialised lock). Prefer the form that has no ordering to get wrong.

**A lock nobody has watched fail is a hope, so ship the falsification arm with it.** `turok.cfg linstress <s>` runs
two threads (main + one side thread on a second core) churning two live 256 B–16 KB blocks each, tagging first and
last word and verifying before the free, while `turok.cfg linlock 0` turns the wrappers into pure pass-throughs.
Same build, same churn, only the lock differs: **lock → CLEAN** (37 k ops on each core, free space restored to the
byte), **no lock → CRASH in under a second**, `unmapped Read32 @ 0` resolving to `get_parent` in libctru's
`rbtree_internal.h` — the free-list tree — with free space already 6 MB low one second in. Note the two arms were
run in that order; the failing arm is the one that validates the passing arm, and a CLEAN arm alone proves only
that the test did not manage to collide.

**And two accounting traps the passing arm fell into first.** Its first run reported `CORRUPT` while every churn
line reported `corrupt=0` — the churn was clean and the *measurement* was wrong twice over. (1) **The first
`linearSpaceFree()` of the process returns 0**: libctru's allocator reports nothing until a real allocation has
initialised it, so a baseline taken at `main` reads `0 B` and every later sample looks like a 49 MB leak — force
one `linearAlloc(64)`/`linearFree` first. (2) **`threadCreate` puts the new thread's stack on the linear heap**: a
baseline taken before the side thread exists is ~16 KB short of a sample taken after `threadFree`, a "leak" that is
the harness's own thread — take the baseline after creation and the final sample after `threadJoin` but before
`threadFree`. Both are the same lesson the texture path taught one iteration earlier: when an instrument reports
impossible numbers, doubt the instrument before the code it measures. (Also: read a worker's counter *inside* its
loop, or the progress line prints `side=0` all run and the final total looks like "no contention" — a silent
NO-CONTENTION verdict, which is the exact failure mode "absence must not read as zero" warns about.)

## Iter 119 — a citation is only a citation if the reader can open it

Iteration 118's note was rejected by the review gate on three mechanical grounds, all of the same kind: it pointed
at places a reader cannot reach. It named `sys/lock.h` through the env var `$DEVKITARM` (a variable that only
exists inside a build shell) instead of the path this machine actually has
(`/opt/devkitpro/devkitARM/arm-none-eabi/include/sys/lock.h`) — and the two facts being asserted live at lines 7
and 20 of that file, not in the 13-23 range the note gave; it cited libctru's red-black-tree helper
(`libctru/source/util/rbtree/rbtree_internal.h`, line 51) although that source tree is **not** extracted anywhere
here, so nothing can be opened at that line; and it referenced the vault pattern and Perfect Dark's §44.88 by slug
with no path at all.

**The rule.** A `path:line` citation is a promise that the reader can run `sed -n` on it. Three cases, three forms:

1. **A file on this machine** → cite its real absolute (or repo-relative) path. Don't cite it through `$VAR`,
   `~`, or a toolchain-relative name the reader has to reconstruct; a path that needs a build shell to resolve is
   a path the reviewer correctly calls unresolvable.
2. **A path that only exists inside a binary's DWARF** (a prebuilt library whose source is not on the box) → the
   *evidence is the symbol*, not the file. Cite the resolvable artifact (`arm-none-eabi-addr2line -e
   build_3ds/turok.elf <pc>` → `get_parent`) and say plainly that the upstream source path came from the
   symbolizer and cannot be opened here. Do not dress it up as a `file:line` citation; that is the one form that
   silently lies.
3. **A note/pattern/finding in the shared vault or a sibling repo** → give the vault-relative path with the
   extension (`30-architecture/patterns/<slug>.md`, `../perfect_dark/docs/gbi_removal/44_kill_the_gbi_log.md`),
   not the slug alone. A slug is a name; the path is what makes the comparison checkable.

**And re-derive the numbers when you relocate a citation.** The bad citation also had the wrong lines in it: the
all-zero `_LOCK_RECURSIVE_T` facts are at 7 and 20, not in the 13-23 range the probe first guessed. Moving a
citation is cheap; carrying a wrong line number into a resolvable path is worse than the unresolvable original,
because now it looks checked. Read the file, then write the range.

**Bookkeeping debt found while fixing it:** 3DS-5(b) had been reported as done in the ledger while `PROGRESS.md`
still carried only the 3DS-5a child and the 5b link dangling off 5a's detail line. A completed sub-step with no
box of its own is exactly the state where the next iteration re-derives work already paid for — the finding was
correct, the ledger was correct, the progress tree was not. Write the child bullet in the same turn as the
finding.

## Iter 120 — a rule only silicon can falsify still has an assertable half

3DS-5's third sub-step is "the emulator is not a hardware oracle", a sentence that is true and, on its own,
useless: it licenses either shipping blind or refusing to write the renderer. The usable form is a question asked
of every hardware-only rule — **is there a CPU-reachable state that is false exactly when the rule is missing?**
Twice out of twice, here, yes.

**The rule that had gone missing without anyone noticing.** Turok's native planner set its alpha test only for
`TGFX_MF_ALPHA_MASK` draws and the TEX_EDGE cutout modes. Every XLU/CLD/PCL material — flames, spider webs, smoke,
the HUD's overlays — therefore planned `C3D_AlphaTest(false, …)`. On real PICA the `SRC_ALPHA`/`1-SRC_ALPHA` blend
intermittently renders alpha==0 fragments **opaque**; that is the hardware-confirmed torch-flame "yellow square"
(commit `4510566`, `port/fast3d/gfx_citro3d.cpp:2616-2633`), and its fix — discard zero-coverage with a `GREATER 0`
alpha test — lived only in the *other* arm. This is what a second renderer costs: a bug fixed once in one code path
is absent from the path written afterwards, and no PC test can see it because PC GL honours alpha 0 too. Carry the
rule across as a field on the plan (`C3dMatPlan.zero_cov`, `port/src/tgfx_c3d.c:1149`) and the assertable half is
the whole sweep: 1 440 blended (render-mode × combine × cycle) plans, and **zero** may lack it.

**The exclusion that does not transfer, stated where it bites.** The Fast3D arm exempts modulate draws
(`!cmd->modulate`) because a destination-multiply blend spends alpha as a factor, not as coverage — discarding there
would delete a real multiply. The native planner has no such draw *today* for a reason worth writing down rather
than inheriting as folklore: it hardwires `SRC_ALPHA`/`1-SRC_ALPHA` for every blended material
(`port/src/tgfx_c3d.c:1134`), so there is no multiply blend for the discard to break, and `G_MODULATE_EXT` is not in
the material key at all (`gfx_pc.cpp:1981` reads it from the geometry mode). The note goes on the field, on the rule
and in the register, because the next reader's likely move is to copy `!modulate` and then hunt for the flag.

**Measure the dedup, don't re-assert why it is there.** The same quirk has a second face: *re-issuing identical
register state* is what provokes it, which is why `c3d_mat_apply` shadows the last applied state. A shadow is worth
nothing if it misses a field, and the emulator cannot say either way — so the selftest applies one plan twice and
requires **zero** writes the second time. Two counters exist only to make that number observable
(`port/src/tgfx_c3d.c:1170`); `dedup_rewrites=0` is the witness that the shadow covers the TEV chain *and* the five
state blocks. Boot line: `blended=1440 discard=1224 cutout=216 NO_DISCARD=0 dedup_rewrites=0 -> PASS`.

**Everything without such a half becomes a register row, not a shrug.** `docs/gbi-free/HW_ORACLE.md` lists each
hardware-vs-emulator rule classed **E** (arithmetic — the emulator is a valid oracle), **A** (converted into a boot
assertion) or **H** (device-gated), with its code citation and an explicit status. Two rows are **open by
construction** and say so: H3, the mid-frame z-clear that keeps the first-person weapon on top on a part with no
depth clamp (the Fast3D arm re-issues it at `port/fast3d/gfx_pc.cpp:3117`; the native path has no equivalent), and
H4, no anisotropic filtering (3DS-4 shipped level 0 only). The payoff is that 3DS-6 stops being "compare some
captures" and becomes an ordered question list: transparent surfaces in motion, then a dense scene over minutes
(the Lost City flicker-then-freeze shape), then walls and the viewmodel, then mip distortion.

**Generalize:** when a claim can only be settled by hardware, do not convert it into prose and do not convert it
into silence. Convert as much of it as possible into a boot-time invariant over CPU-reachable state — a field on the
plan, a write count on the apply path — and register the remainder with the device test that would settle it. The
class matters as much as the claim: "the emulator agreed" and "the silicon agreed" are different evidence, and a
green suite that conflates them is how the sibling port shipped four hardware bugs.

### Iter 124 — a capability query that spans two different backends is not one bit

`tgfx_native_draw_supported()` was a single global answer, and on GL it was honestly `1` because one GL
transport serves every native seam. Citro3D has **one transport per family** — mesh (`tgfx_draw_mesh_mvp`),
dynamic (`tgfx_draw_dyn_mvp`), 2-D (`tgfx_2d_quad`/`_fill`), lines (`tgfx_draw_lines`) — and only the mesh
one existed. A single bit therefore could not be set without *deleting* the four features whose transports
were still stubs, so it stayed 0 and the whole 3DS deliverable stayed unreachable in principle.

Three rules came out of it:

1. **Ask the question the caller actually has.** A backend-capability query named after one path
   ("can you draw a staged world draw") must not be the gate for the sky, the particles and the HUD. If a
   backend has more than one transport, the query is per seam and each consumer names its own.
2. **A per-path query makes the fail-safe state free.** The unsupported answer routes the caller back into
   its Fast3D `gSPDisplayList`, so "we haven't ported that transport" costs nothing to ship — the device
   runs a *mixed* frame (native world, Fast3D sky/HUD) instead of not running at all. That mix is also what
   makes 3DS-6 measurable: the residual is attributable to one seam because the rest of the frame is
   unchanged.
3. **Bisect an attribution with the mask, and include the null arm.** Adding S1+S2 moved the frame by
   15.7 mae; `s2` alone moved it by 1.0, i.e. nothing, because the mesh build is gated on S1. Without the
   null arm that would have been an unexplained contradiction ("I enabled the world seam and nothing
   happened"); with it, it is a fact about where meshes are created.

**And a harness lesson that would have burned the whole measurement:** two Fast3D runs of the *same*
scene differed by **mae 2.72 / bad 3.97 %** — the device screenshot is taken at wall-clock time, not at a
frame index. That is 8× the 0.5 % `bad_pct` gate. **Before measuring a parity residual on a console
emulator, prove the capture is frame-locked by comparing two identical arms**; otherwise every number
after it is noise with a mechanism story attached.

### Iter 125 — a console parity harness must capture at a frame index, not at wall-clock time

The 3DS arm comparison had a 2.72 mae / 3.97 % bad_pct difference between two **Fast3D** runs of the same
scene. That is not a renderer result; it is the emulator screenshot being taken whenever the host happened
to look. Move the capture into the guest and key it to the same real render-frame counter the PC leg uses
(`turok.cfg capture_frame <n>` → `turokGfxEndFrame` → `plat3dsCaptureTopFB`;
`port/src/turok_gfx.c:130-151`, `port/src/sys_3ds.c:197-241`). Then the A/A and B/B arms are bit-identical
(mae 0.0000, bad_pct 0.0000 %, max_delta 0) and the remaining A/B difference — mae 13.7138, bad_pct
51.0906 % at warp 2000, frame 300 — is a real, repeatable residual.

Two implementation rules made that measurement trustworthy:

1. **Publish the image atomically.** The guest writes `frame_capture.ppm.tmp`, closes it, then renames it.
   The first version wrote the final path in place and the harness copied 278,528 of 288,015 bytes; a
   half-written file is indistinguishable from a real frame to a `-s`/exists test.
2. **Make absence a distinct verdict.** `--capture-out` deletes the old file, waits for the guest output,
   and returns `CAPTURE_FAIL (7)` if it never appears. "No frame" must not be silently read as "two frames
   compared equal".

**Generalize:** before any console parity number is admissible, include a same-arm A/A run. If it is not
zero (or below the gate), the harness is measuring its own timing, not the renderer. A frame-locked capture
is cheap once it lives in the guest; the screenshot path is the thing that lies.

### Iter 126 — a GPU-space remap that the interpreter does on the CPU is not applied to a shader-side MVP

`gfx_pc` converts every Fast3D vertex's clip z to PICA's `[-w, 0]` volume on the CPU for `PLATFORM_3DS`
(`z = (z_orig - w)/2`, `port/fast3d/gfx_pc.cpp:2138`), so `buildTransform`'s row 2 is a pass-through
(`port/fast3d/gfx_citro3d.cpp:2501`). A native draw is not in that path: the queued cmd carries raw mesh
vertices plus `mp`, the vertex shader applies `mp` itself (`port/fast3d/shaders/tgfx_native.v.pica:97`), and
its `c.z` is plain GL range. Passed through a pass-through transform, `z/w ∈ [-1,+1]` and the PICA clips at
`[-w, 0]` — at near 4 / far 1024 that is everything beyond ~8 world units.

**So: an interpreter that remaps a coordinate range on the CPU must also remap it in the transform it hands
a shader-side path.** And remap on the **input** side of the transform, not the output: the stereo shear
lives in `tf.r[1].z` and multiplies `c.z` (`port/fast3d/gfx_citro3d.cpp:2499`), so a post-multiply remap
shears by the wrong depth and desyncs the eyes. Folding `g[2] = 0.5*(g[2]-g[3])` before the compose is both
correct and free (still one `dp4` per row).

Anything else derived from that range moves with it: fog is `clamp(zw*fm + fo, 0, 255)/255` over the
reference's `[-1,+1]` `zw`, so once the shader sees `[-1,0]` the uniforms become `(2*fm, fm+fo)` and the
per-draw factor reduction converts back before scoring the reference expression. When you change a
coordinate convention, grep for every consumer of that coordinate in the same commit.

**When a whole class of geometry disappears, count the clip predicates instead of reasoning about them.**
The census (`port/src/tgfx_c3d.c:1957`) composes the same matrix the shader executes and reports `w<=0`,
`|x/w|>1`, `|y/w|>1`, and `z/w` outside `[-1,0]` — including the *raw*, pre-fix z so both regimes separate in
one run. Measured at warp 2000: `zFar` 98.7 % → 18.0 % (the remap was real and load-bearing), `w<=0` 1.3 %,
37 of 60 staged draws with a vertex in the panel (the transform is sane). That is a two-way split of the
whole search space for one boot, and it is what moved this from "parity is bad" to "the state is wrong".
Build the census before the next theory.

## 3DS-6 — a state shadow must describe the SILICON, never the pass (iter 127)

`gfx_citro3d` shadows whether the PICA fixed-function fog unit is armed (`sCurFogOn`), and `replayRange`
opened by setting it to `false` — "force the first fogged draw of this pass to rebind". That is a claim about
hardware that nothing had made true: the fog unit is global GPU state, it survives the end of a range *and*
the end of a frame, and the fragment unit applies it to whatever draws next, including a **native** draw that
does its fog in a TEV stage and therefore disowns it. Turok's frame opens with the native world, so the
world's first draw of every frame ran with the FogLut armed by the *previous* frame's last Fast3D draw while
the shadow said "off" — and the disown, gated on that shadow, never fired. (The 3DS-3c finding had already
measured the same fingerprint on a probe: a REPLACE(prim 64,128,255) quad rendering as the level's own
(80,80,64) fog colour.)

**Fix and rule:** at every range start, *disarm for real* (`C3D_FogGasMode(GPU_NO_FOG, …)`) instead of
declaring the hardware off; a Fast3D fogged draw re-arms it lazily. One register write per range (2-3 per
frame) buys a shadow that cannot drift. Generalise: any shadow of *global* GPU state that crosses pass/frame
boundaries must be re-derived from an action you actually performed, never reset to a convenient default —
and put the value in the trace line (`fogwas=<0|1>`) so the next reader can check the claim in a boot log.

**And then measure the fix instead of believing it.** Here the shadow really was lying (`fogwas=1` on the
frame's first native draw) and fixing it moved **zero pixels**: `iter127_B` vs the pre-fix `iter126_B2` is
`max delta 0`. A confirmed mechanism is not a confirmed *cause*. That negative is the useful result: it
removes fog from the invisible-world search with evidence, alongside transform (census), cull and depth-test
(the TEMP arms). What remains is the pair the probes have not yet exercised together — a **real section mesh
with a real `MP_matrix`**: the existing `nativedrawprobe 3` material probe renders the whole panel
pixel-exactly, but with a quad and an identity `mp`, so it proves the plan and the queue and says nothing
about the vertices a section actually submits. Before the next theory, count staged native draws against the
Fast3D arm's draw count for one frame: a staged section suppresses its Fast3D emit, so a section that never
gets a mesh vanishes silently.

## 3DS-6 — swap ONE thing and reuse the real data, or you are attributing nothing (iter 128)

The previous unit could not tell "the material plan erases the world" from "the vertices never reached
the GPU", because every existing probe replaced *both* sides: `nativedrawprobe 3` renders the plan path
pixel-exactly, but with a synthetic quad and an identity `mp`. A probe that replaces the data it is
supposed to exonerate answers no question about it.

**Rule: to attribute a draw-executes-but-emits-nothing result, re-submit the REAL data with exactly one
thing swapped.** `nativedrawprobe 5` (`gfx_citro3d_native_requeue_world`) appends one extra `DrawCmd`
per world native draw, copy-pointing at that draw's own `sVbo` span and reusing its own `mp`, `vboOffset`
and viewport, changing only the material to a flat `REPLACE` + depth-off. Everything except the plan is
the world's own, so the coverage number *is* the attribution: **80.3 % flat green vs Fast3D's 80.9 % world
coverage** ⇒ geometry, composed `mvp`, viewport, buffer and stream order are all healthy, and the plan is
the surface.

**And measure the population, not a sample of one.** The first cut of the same probe requeued only the
frame's FIRST world draw and covered **0.06 %** (a 59-px sliver). One section of a level can legitimately
be that small, so that number reads exactly like "the geometry is broken" while the geometry was fine.
When a diagnostic's answer is a coverage fraction, requeue every instance and report the fraction — a
sample of one is a coin flip wearing a measurement's clothes.

**Also:** a diagnostic must be able to say what the thing it blames *resolved to*. The new per-draw plan
read-out (`[tgfx3ds] natdraw mat=… cc=… nst=… unsup=… oob=… blend=… dep=… cull=… at=… zc=… fog=… tex=…`)
turned "the plan might be unsupported" into a fact (`cc=12 nst=3 unsup=0 oob=0 … tex=1`) in a boot log,
and moved the search from "is it the plan?" to "which part of the plan programs it?". And when an
experiment leaves a TEMP in the shipped planner (`depth_test = 0`, `cull = GPU_CULL_NONE`), restore it
before quoting a parity number — a residual measured through a disabled test is not the shipping residual.

## 3DS-6 — a requeued probe at the end of the stream answers a different question

The instrument that attributed the native world (re-submit the world's own draw with one thing swapped)
is appended to the **end** of the frame's command list. That is what makes it cheap, and it also silently
changes the state the draw sees: by the end of the frame the target's depth buffer has been written by all
of the arm's *other* content, so a probe that leaves the depth test enabled loses to geometry the real draw
never had to pass.

Measured, in this order: mode 6 (world plan, flat `REPLACE(red)` TEV) painted **0.00 %**; mode 7 (+cull
relaxed) **0.00 %**; mode 8 (+depth relaxed) **80.32 %** blue. Read naively that says "the depth test
rejects the world" — and it is wrong, because the same arm with the depth test *on* and no probe renders
exactly the failure it always did, and an earlier iteration had already measured the same arm with depth
*off*.

**Rule: a probe appended to the end of the stream can only answer questions that are independent of what
the stream has already written.** When the state under test interacts with the target (depth, stencil,
blend-over), the probe has to be asked *where the real draw happens*: mode 9 armed a cfg lever that makes
the replay flatten the TEV of the **world's own** `NATF_WORLD` draws — same stream position, same plan, same
uniforms, same texture bind — and one boot returned the answer the three end-of-frame probes could not:
**79.13 % of the panel pure red**. Everything but the TEV chain is healthy in stream order.

**Corollary that keeps paying:** make every diagnostic say it fired. Each of these modes writes one boot-log
line, so "0.00 % of the probe colour" can never be confused with "the probe was never replayed" — the same
class of error as reading an absent instrument as a zero measurement.

## 3DS-6 — the eraser was the write MASK and an inverted compare, not the TEV chain (iter 128)

The section above ends "everything but the TEV chain is healthy in stream order". **That is withdrawn.** With
the fixed-function state repaired, the *same* TEV chain paints the level: the world's own plan, unfogged,
unflattened, on the panel (unique colours 483 → 4390, `mae 0.0006` between the failing arm and a probe that
only changed the state). Mode 9 relaxed **two** variables (cull *and* depth) and everything else was
inference; the eraser was in the state it left alone.

Two one-token defects in `c3d_mat_apply`, each independently fatal:

1. **`GPU_WRITEMASK` is a bitfield over the buffers a fragment may write** —
   `GPU_WRITE_COLOR = 0x0F`, `GPU_WRITE_DEPTH = 0x10`, `GPU_WRITE_ALL = 0x1F`
   (`/opt/devkitpro/libctru/include/3ds/gpu/enums.h:227-231`). The plan passed `depth_write ?
   GPU_WRITE_DEPTH : GPU_WRITE_COLOR`, reading the name as a boolean. So every depth-writing material masked
   the **colour** off: the world was transformed, clipped, depth-tested and TEV-evaluated on silicon and then
   dropped at the framebuffer merge — invisible, yet still occluding. Fast3D has the right rule twelve lines
   away (`depthMask ? GPU_WRITE_ALL : GPU_WRITE_COLOR`, `gfx_citro3d.cpp:2614`).
2. **The compare was inverted for this port's depth space.** `GEQUAL` against a target cleared to
   `0xFFFFFFFF` = far (`gfx_citro3d.cpp:3667`) with `window = z_ndc + 1` (`gfx_citro3d.cpp:2626`) keeps a
   fragment only when it is *behind* what is already there, i.e. never for a first cover. The port's own rule
   is the Fast3D backend's `!compare ? ALWAYS : (decal||inter||src_prim) ? LEQUAL : LESS`
   (`gfx_citro3d.cpp:2606-2616`). Proven in isolation: with the mask fixed and the compare put back to
   `GEQUAL`, the arm is flat again (485 colours, std 5).

**Rule: a wrong terse enum name at a state-mapping seam can hide an entire subsystem, and the comment that
justifies it is not evidence.** The `GEQUAL` line carried the comment "default GEQUAL, as the Fast3D path
seeds" — `GEQUAL` appears nowhere in the Fast3D 3DS backend. When a one-line change explains an entire
"nothing renders" class, open the API's own header and the sibling path's line, not the call site's prose.

**Rule: a probe earns its keep by the alternative it rules out, and it must be able to fail visibly.** Mode 11
was written to test the compare (flat red TEV, cull off, depth test ON / compare `ALWAYS`) and instead
reproduced defect 1 — the frame it produced matched the failing shipped arm to `mae 0.0006` while the probe
had made rejection impossible. Two independently built paths, one deliberate and one accidental, agreeing on
a frame is stronger evidence than any single green probe. Every mode also logs one line, so "the probe colour
is absent" can never be read as "the probe never ran".

**Rule: the native arm must not program state it has not measured against the fallback.** Cull was the one
variable set from a PC-measured material bit with no 3DS evidence; it is now `GPU_CULL_NONE`, matching every
other draw path in this port (Fast3D culls on the CPU in clip space, `gfx_pc.cpp:1911-1944`, and leaves
`C3D_CullFace(GPU_CULL_NONE)`, `gfx_citro3d.cpp:3321`). Its independent necessity is **unmeasured** and that
is written down as the next probe, because a deviation that works by accident is a deviation that will be
re-broken.

## 3DS-6 — the second tile you never bound is not "no second tile" (iter 129)

A Fast3D→PICA plan maps combiner *selectors* to texture units. `TEXEL1 → GPU_TEXTURE1` looks like a faithful
one-to-one mapping and is a trap: the interpreter's semantics for a one-tile material are **"tile 1 is tile
0"**, not "unit 1 holds whatever it holds". Turok's dominant world combiner is `G_CC_TRILERP`,
`(TEXEL1−TEXEL0)*LOD_FRACTION + TEXEL0`, which *must* collapse to `TEXEL0` when there is one tile — and the GL
arm in the same repo already says so (`tgfx_gl.c:492`:
`vec4 t1 = (u_useTex1 == 1) ? texture(u_tex1, v_uv) : t0;`). The TEV plan bound unit 0 only, so unit 1 sampled
an unprogrammed unit: one constant per draw. The signature, and the reason this was invisible for three
iterations, is that it produces **flat** surfaces — a column census of a 240×400 panel went from 283 distinct
rows in the reference to 46, and a neighbouring column to 14. "One value per draw" is a signature of an
unbound resource, not a shade.

**Rule: when a backend maps a selector, port the *reference implementation's* predicate, not the selector's
name.** `TGFX_MF_TEX1` is the predicate; anywhere a plan or shader collapses `t1 → t0`, that material flag is
the thing to read. The same shape recurs for clamp/mirror (`TGFX_MF_CLAMP_S/T`, `MIRROR_S/T` — the native
upload currently sets `REPEAT` for every texture and consumes none of them, which is the next named divergence).

**Rule: for a per-vertex effect, ask *is it consumed*, not *does it read the pipe*.** Fog in the TEV has two
realizations — ride `PRIMARY.a` per vertex, or carry one constant per draw. The safe-predicate is
`rgbPipeReadsShadeAlpha || (alphaConsumed && alphaPipeReadsShade)` with `alphaConsumed = blend || at_ref`. The
missing conjunct sent an opaque terrain draw (`blend=0 at=0/0`) to the per-draw constant, so a distance
gradient became one flat tint over the whole level. A channel that is *free* and a channel that is *unused* are
different questions; only the second one licenses overwriting it.

**Rule: report the iteration where the metric got WORSE — it is usually the decisive one.** Fog alone took the
device arm from `mae 19.89 / bad_pct 31.58 %` to `29.36 / 50.44 %`; adding the `TEXEL1` collapse took it to
`6.05 / 3.66 %`. The intermediate regression was not noise: the old flat 0.25× tint had been *hiding* the draw
corruption behind it, and a loop that reverts a fidelity fix because the number moved the wrong way deletes the
evidence that locates the real defect. State both numbers, and say which one improved for the wrong reason.

**Rule: describe a residual by its shape before naming a cause.** The post-fix residual is structured (interior
0–3, three bands at 10–20), so two plausible causes were killed by measurement rather than argument: a global
sub-pixel shift (mae minimises at displacement (0,0) for both scenes) and edge-only sampling (bad pixels are
only ~1.8×/1.6× enriched on high-gradient reference pixels). A diffuse residual means shading state; a
*localized* one means a transform or a single draw; a *border-shaped* one means viewport/scissor.

**Rule: when a shared resource carries per-draw state, "fix it at create time" is not a fix — and proving a
corrected rule is *inert* is a result, not a failure.** The 3DS native texture wrap lives on the `C3D_Tex`
object, which this backend shares by content hash and stamps once as `REPEAT`; the crate-time lever is
overwritten by whichever draw ran first (the fourth instance of that class in this port: HUD point sampler,
`CULL_BACK`, world sampler, now wrap). The rule now resolves wrap at plan time and re-asserts it before every
bind. What closed the question was not the A/B (`mae` identical — the arm was byte-identical to the previous
iteration's) but the *tally*: `nonrepeat=1 of 60` draws per frame, i.e. the rule fires on exactly one clamped
material, and in-range UVs make `REPEAT` and `CLAMP_TO_EDGE` the same function. Report the tally with the
metric, or a green "I implemented it" hides that the lever was never exercised. Two corollaries: a per-draw
lever on a shared object needs no dedup shadow (key it or just re-write it — it is a word), and when a
correction moves no pixel, say which candidate it *removed* so the next iteration's search space shrinks.

**Rule: before you go looking for the draw that owns a band, count the draws that reach it — and check whether
the "exact" region is exact *per pixel*.** A cell-mean grid said the interior of the frame was 0–3 and one edge
band carried 10–20, so three iterations were pointed at "name the owning draw, fix its plan". The tally killed
that in one boot: 26–45 of the frame's 60 native draws reach the band, across both combiners in the frame
(`cc=12` and `cc=13`) and both blend and alpha-test states — no owner, no material signature, nothing a plan can
fix. The instrument is the census that already existed (`c3d_census_draw` projects every vertex with the compose
the shader runs), extended to return the draw's NDC bbox and a band flag; it costs one `debug 1` line per report
window and it is behaviour-neutral (the capture with it armed is `cmp`-identical). Two corollaries worth more
than the band itself. (1) **A cell mean is not an image.** Where the cell means agreed to 0.2 luma the arms were
per-pixel correlated at only 0.37–0.48 with equal standard deviations and equal means — a sampling/precision
difference that averages out over a cell. Wrong surfaces and wrong formulas move the moments; sampling noise
does not. (2) **The band has the opposite signature** — correlation 0.73–0.84 with *half* the local gradient
energy (7.5 → 3.2): same structure, blurred and lifted ~11 %. Blur-plus-lift localized to the nearest
(maximally magnified) ground is a magnification-regime question, not a shading question, and it names the next
lever (the unconsumed `TGFX_MF_NO_MIP` min-filter flag) instead of the next guess. Report the **band-restricted
mae beside the total** (10.86 in / 5.31 out / 23.9 % of the error in 13.3 % of the area) so a sampling fix and a
precision fix are distinguishable the moment either lands.

**Rule: a lever with no population cannot be a cause — and "the correction moved nothing" has two very
different meanings, which a count separates.** The handed-over hypothesis was "*the one unmodelled sampling
lever is the min filter: `TGFX_MF_NO_MIP` is published by the world builder and never consumed by the 3DS
arm*". Before writing the assert, count who asks: resolve the bit into the section plan next to the wrap
(`replay must not read live material state`) and tally it per report window — `natmipc … mip=24 of 60` …
`mip=1 of 60`, mean ≈ 13, ≈ 22 % of the frame's draws, all one surface class (`cc=12 flags=0x5`, the world's
`MM16RGBA` sections). Then check the same file for the previous lever: `wrapc … nonrepeat=0 of 60` — iter 130's
wrap rule was *correct and load-bearing in principle and had essentially no pixels to act on*, which is the
population explanation for its inert A/B, not a defect in it. Two corollaries. (1) **Recording is a legitimate,
shippable step and it must be labelled as such**: this backend allocates single-level textures
(`C3D_TexInit`), so *both* arms already sample level 0 and obeying the bit is a `C3D_TexSetFilterMipmap` write
against an object with no level 1 — the flag is now resolved into the plan and counted, and the capture is
`cmp`-identical to the previous iteration's, which is how the neutrality is asserted. (2) **Decompose the
metric along the axis the fix would move.** Re-measured on the same capture: whole frame `mae 6.0475`, bottom
32 rows `10.4885`, interior rows `5.6613`. A mip fix that lands must drop the *interior* and leave the band
alone (the band is maximally magnified ground, where the mip selector does not engage in either arm), so the
prediction `interior 5.66 → ↓, band 10.49 → unchanged` is what turns the next A/B into evidence rather than a
number that moved. Write the prediction down before the change; a residual with two signatures needs two
verdicts.

**Rule: build the lever to the population you counted, gate it, and score it per region — a prediction written
before the change is what makes the number evidence.** Iter 135 counted the mip population (1–24 of 60 world
draws/frame, one class) and wrote the prediction down: *the interior mae drops, the band does not move*. Iter
136 built exactly that chain — `C3D_TexInitMipmap` + a box-filter of level 0 (Fast3D's own build, reused rather
than reinvented) + the flag consumed per draw as the texture's LOD **ceiling** (`tex.maxLevel = plan.mip ?
maxlevel : 0`, asserted *before* `C3D_TexBind` and *per draw*, because the `C3D_Tex` is shared by content hash —
the iter-130 wrap rule applied to the LOD range). Measured on the device, same binary, one cfg line apart:
`mae 6.0475 → 5.9146` (`bad_pct` 27.39 → 26.52 %), and the decomposition split exactly as predicted — interior
`5.6613 → 5.5237` (**−2.4 %**), band `10.4885 → 10.4092` (−0.8 %), i.e. the interior moves ~3× as much and the
band keeps its magnification-regime signature untouched. Three transferable parts. **(1) Cost first, in the unit
the platform actually spends.** A chain is ~33 % more of *whatever* the texture already costs; here the whole
scene's 36 chains took the 3DS **linear heap from 39723 KB to 39212 KB — 0.5 MB**, which is what makes a knob
the right ship state instead of a default. Print the platform's budget counter beside the population
(`natmipc … chains=… linFreeKB=…`) in the same line that prints the population, so cost and coverage can never
drift apart in the report. **(2) A default-off arm is a measurement, not a feature.** `nativemip 0` is
`cmp`-identical to the previous iteration's capture (neutrality) and `nativemip 1` differs (attribution); the
recording-only build was `cmp`-identical to its own arm (instrument neutrality, asserted twice). An emulator is
not a hardware oracle, so the *shipped* default stays the old path until the arm is A/B'd on silicon — the
toggle is the deliverable. **(3) A partial win is a classification, not a failure.** −2.2 % mae with the
predicted 3:1 region split says the mip selector explains *part* of the interior's per-pixel decorrelation and
none of the band's; the band is now exonerated from the entire sampling class (wrap, cull, viewport, plan, mip)
and the next hypothesis there is the magnification path itself (half-texel bias in padded UV space), with the
band-restricted mae as its ready-made verdict metric.

## 3DS-6 — describe the residual with mean/sd/exact-fraction, not a line fit (iter 137)

The near band's residual is **the same image plus an additive lift**: contrast unchanged (luma sd 14.5 → 14.4)
while the mean rises +6.1/+4.5/+6.2 (R/G/B), 20 % of pixels bit-identical with the rest lifted +1..+14. A
least-squares fit over that region reports `nat = 0.743*ref + 15.88`, and over the interior (68–71 %
bit-identical, range ≈ ±7 levels) it reports *either* `0.976*ref + 1.76` or `0.89*ref + 8` depending on which
pixels you feed it. Both decompositions are ill-conditioned and reading one as "the native is 11 % fogged"
would be inventing a measurement. **Report mean, sd and exact-equality fraction per region; treat a slope as
meaningful only when the region's value range is wide compared with the residual sd.** The three numbers also
discriminate classes cheaply: a resampling/geometry difference moves sd, a shift/blur moves neither mean nor
sd coherently across channels, and an additive term leaves sd alone while moving all three channel means by
similar amounts. Corollary for shared helpers: an AABB stored "for the near-plane straddle test" was dead for
three iterations because the C3D arm never called `tgfx_mesh_near_state()` while the GL arm did — **the helper
existing is not evidence that it is consumed**, so grep the consumer side whenever a sibling backend adopts it.

## 3DS-6 — a number you cannot re-derive from the tree is a memory, not a measurement (iter 138)

Corrects the section above ("describe the residual with mean/sd/exact-fraction", iter 137) and supersedes its
exact-equality figures. Same rule, one step harder: **the decomposition has to be a command in the repo, not a
prose rect plus hand-written PIL.** Iter 137's table was produced by one-liners that did not survive, so when
iter 138 re-derived it from the same artifacts (`/tmp/iter130_A.ppm` vs `/tmp/iter130_B.ppm`):

* every **mean RGB** reproduced to the printed digit, and the whole-frame `mae 6.0475` reproduced — the
  artifacts were the right ones and the conclusion ("same image plus a DC lift") stands;
* the **exact-equality column did not** — 18.0 % / **0.1 %** / 63.6 % measured against 20 % / 20 % / 68–71 %
  reported. A 20 % → 0.1 % gap is not a boundary off-by-one; the reported figure came from an undisclosed
  looser rule (a tolerance, or luma-only). **Retract the inference, keep the means.**
* "contrast unchanged" held for one band (`0,0,48,120`: 13.1 → 12.9) and **not** the other
  (`0,340,48,400`: 7.7 → 6.7, −13 %). A region property is a property of *that rect*, so name the rect.

The reusable shape, now shipped as `tools/ppm_ab.py --region X0,Y0,X1,Y1` (half-open, repeatable; per-region
mean RGB, luma sd, exact-equal %, in-region `mae`):

* **Put the region in the switch, not the prose.** Two readers must be able to type the same command and get the
  same table; otherwise the number is folklore.
* **Re-derive your own last iteration's numbers before extending them.** Cheap (one command), and it caught both
  a wrong column and an over-general claim inside a finding that had already been published to the vault.
* **DC vs zero-mean is the discriminator worth having.** Measured on one frame: whole frame lifted only
  **+1.2/+1.0/+1.4** while `x<48` carried **+6.3/+4.5/+6.1`, and the interior's means were identical to 0.1 with
  `mae` 4.28 across `96,0,224,400`. So the band's residual is a **one-signed DC term** and the interior's is
  **zero-mean** (symmetric: edges/rounding). Two mechanisms. Fit them together and the fit reports neither —
  which is the same ill-conditioning the iter-137 section warned about, arrived at from the opposite direction.

Related: [findings/3ds6-the-residual-is-a-coherent-lift-and-the-near-leg-is-now-consumed.md](../findings/3ds6-the-residual-is-a-coherent-lift-and-the-near-leg-is-now-consumed.md)
§5–§6 (the reproduction command, the corrected table, and the DC/zero-mean split).

## 3DS-6 — condition the residual on the reference's own value; a contrast loss reads as a DC lift inside one flat rect (iter 139)

Retires the *second* half of iter 137/138. Both kept the word **"additive"**: "the same image plus an additive
lift, contrast unchanged". The means were right; the inference was not. Run the residual table conditioned on
the **reference's own luma** (shipped as `tools/ppm_ab.py --by-luma`, per 25-level bucket: `n`, both arms' mean,
signed `B-A`, residual sd) on the same two artifacts and the residual is a **slope through zero**:

| A luma | n | resid `B-A` |
|---|---|---|
| 0–24 | 642 | +5.70 |
| 25–49 | 19 752 | +8.18 |
| 50–74 | 56 539 | +0.64 |
| 75–99 | 18 468 | −3.77 |
| 100–124 | 491 | −24.89 |
| 125+ | 108 | −44.19 |

* **An additive term cannot do that.** A per-draw or per-pass additive constant is luma-blind: the same `+k` in
  every bucket, never a sign change. A **mix toward a constant** `C` (`(1-f)·A + f·C`) is a decreasing residual
  that crosses zero at `A = C` and is **exactly zero where the pixel already sits at `C`** — so it is invisible
  on flat content. Measured concordantly: whole-frame luma sd **14.63 → 12.94 (−11.6 %)**, bottom-40-row band
  −13.3 %, rest of frame −3.9 %, and a flat sky patch `111,112,240,256` that is **89.7 % bit-identical at
  `mae 0.15`** (residual `+0.03 ± 0.72`). The residual's magnitude tracks the reference's **local contrast**, not
  its coverage, depth or region — so it is a filtering/blend-law class, never geometry.
* **"sd unchanged" was a property of one rect, and the rect was flat.** The iter-137 band's own sd moved 14.5 →
  14.4 because that band is mostly a flat gradient; a percentage contrast loss on flat content is a DC shift.
  Same lesson iter 138 drew for `eq %`, one statistic further along: **check that the region can express the
  quantity before reading its statistic.**
* **Then the band got a name.** The frame's 599 px above luma 100 split into a bottom-left cell pair that is
  **bit-identical** (the 2-D HUD, seam S10 — not native) and bottom-right + right-edge cells that are **23–32 %
  darker** (3-D, native). Two populations in the same band, only one native ⇒ the mass is the **viewmodel pass**,
  which is also the one pass Turok draws after the mid-frame depth clear. A residual that is 0 % on the HUD and
  −30 % on the model next to it is not a fog factor.
* **Grep the publisher before writing the fix.** The blend law looked wrong (both native arms assign
  `SRC_ALPHA/ONE_MINUS_SRC_ALPHA` once, outside the `switch (render_mode)`, and `G_MODULATE_EXT` is not in the
  material key) — but `grep -rn G_MODULATE_EXT src/PR/tengine` finds **no publisher**, only the reader at
  `port/fast3d/gfx_pc.cpp:1981`, so `use_modulate` is permanently false and alpha-over is correct for every
  blended mode Turok emits. **A flag with no publisher is a dead branch, not a bug**; the same grep also refuted
  the per-vertex lighting (the PICA block is term-for-term `gfx_sp_vertex`). Two candidates retired for the price
  of one file read is the cheapest form of this rule.

Survivors, and they are decidable by one census line rather than another frame statistic: the viewmodel's
combiner **constant fold** (`const_collide` resolves **first-wins** at `port/src/tgfx_c3d.c:1228-1231`, while the
reference takes **vertex 0's** constant by `SHADER_INPUT` at `port/fast3d/gfx_citro3d.cpp:2272-2286` — where the
two disagree, the arms mix toward different colours), and a second unrepeated pass over the same surface.

**Iter 139 — ablate the mechanism, and count its population before decomposing it.** The band residual above
was characterised as "a mix toward a constant at a per-draw fraction"; a per-draw fog factor *is* that
operator, so the fog stage was made switchable (`turok.cfg nativefog`, `port/src/tgfx_c3d.c:2292`) and ablated
on device. Two results, one of which cost one line: **the per-draw fog channel is never used** —
`[tgfx3ds] natfogc … perdraw=0 of 60 native draws` (`port/src/tgfx_c3d.c:2306`, `:2642`), which retires the
per-draw-average reading of the residual for this scene; and deleting the stage **improves the band** (mae
10.77 → 9.68, luma sd 14.70 → 16.07 against the reference's 16.96) while **more than doubling the frame's**
error (6.05 → 14.19). That asymmetry is the lesson: **an ablation whose total and whose region disagree is two
mechanisms, and only the region's number is interpretable.** Conditioned on the reference's own luma, the fog's
contribution is +6.6 luma at the band's 25–49 bucket and exactly **0.00** at 75+ — so the fog only touches the
band's *dark* half, and the bright cells the previous iteration named are not fogged at all.
* **Check "the matrix was remapped under this expression" at the UNIFORM UPLOAD, not in the shader.** The
  vertex shader indexes fog with `z/w` taken from a clip position whose z the CPU already remapped
  (`port/src/tgfx_c3d.c:2032`), i.e. `(z/w−1)/2` — it reads like a systematic over-fog and it is not:
  `fogv = (2·fm, fm+fo)` at `port/src/tgfx_c3d.c:2098` restores exactly `fm·z/w + fo`, and the C-side per-draw
  path had the same compensation written down at `port/src/tgfx_c3d.c:2229`. Un-remapping in the shader would
  have **double-corrected**. (Also: picasso cannot take a `constf` as `add`'s source2, so the naive in-shader
  `+1` does not assemble — a compiler is a cheaper reviewer than a device boot.)
* **Never name a new file-scope `static` after an existing one.** The counter was first called `s_fog_off`,
  which is already the interpreter's raw fog offset (`port/src/tgfx_c3d.c:398`). Two uninitialised `static int`
  declarations of one name are a **tentative definition**: C shares one object, silently. The symptom was a
  census printing `off=-15743` *and* a per-frame reset zeroing live fog state. Renamed `s_nfog_*`.
* **Name what a mix goes toward before naming its fraction.** The next two levers are the frozen fog COLOUR per
  band draw (`plan.fog_rgba` vs the reference's `stFogColor`, `port/fast3d/gfx_citro3d.cpp:2272-2300`) and the
  fog GATE (`c3d_mat_wants_fog`, `port/src/tgfx_c3d.c:1788`, answers with two recorded bits where the reference
  gates on the interpreter's live `G_FOG` plus the combiner's `opt_fog`) — a native draw that gets a stage the
  reference does not is over-application with a perfectly correct factor.

* **A residual that changes sign is a MIX; the crossing point names the constant.** 3DS-6's viewmodel band read
  as "23-32 % darker" for two iterations. Conditioned on the reference's own luma *inside the cell* the residual
  is monotone and crosses zero (+13.6 at ref luma 45, −21.9 at 80, −48.3 at 120, −67.3 at 145) and the arms are
  **bit-agreeing at the crossing point** — the signature of `B = A + f·(C − A)`, not of any scale. Two points give
  `C = 57.6`, `f = 0.77`; the cells' ceilings (124-125 native vs 146-157 reference) confirm it independently.
  Fit two points, never a line: over a 24×24 cell the same data yields slopes from −1.4 to +0.35 (the
  ill-conditioning `tools/ppm_ab.py` already documents).
* **When the constant equals another part's value in the same units, you have the owner.** `C ≈ 58` and the draw's
  AMBIENT colour is 58 = 0.227·255, and `1 − f = 0.23` — one hypothesis ("this draw's shade is ambient-only")
  produces both the intercept and the slope. So the census to write is not about the shading *formula* (checked
  term-for-term two iterations running, faithful) but about its *input*: mean computed shade vs mean ambient-only
  shade vs mean best `n·l` per lit draw (`c3d_census_shade`, `port/src/tgfx_c3d.c`). A formula you cannot fault
  usually means an input you have not counted.
* **Exhaustive shift beats any argument about geometry.** Before believing a shading difference, score A against B
  sampled at `(x+dx, y+dy)` for `dx,dy ∈ [−4,4]`; if the identity shift is the minimum the geometric family
  (offset, stitch, viewport) is dead and the rest of the boot belongs to shading. One script, entire class removed.

* **A region label is not a draw — name the rect's OWNERS before fitting a mechanism to it.** "The viewmodel
  band" survived four 3DS-6 iterations as the name of a screen corner. One rect census (`vm = 4–6 of 60` draws,
  five materials, bbox printed in capture px) showed the region is covered by **near-field world sections**, none
  of them a weapon and the dominant ones **unlit** — so the hypothesis the label had been collecting evidence for
  (a viewmodel shade defect) had no draw to live in, and the one it did have computed `shade = 1.97 × ambient`,
  the opposite of what the fit implied. Give the census a rect predicate and print (i) the population it matched,
  (ii) each owner's material/combiner, (iii) the owner's *own* value of the quantity in question, not the frame
  mean — a mean over a frame says "somewhere", which is exactly the thing you cannot act on.
* **Derive the NDC→pixel map, then check it against two independent facts in the artifacts.** The census had to
  live in the same pixel space as the A/B metric, so the map was written down (`buildTransform`'s rotation +
  `applyViewport`'s axis swap) and then validated: the near-ground residual band is at `capture_x < 34` and the
  conditioned cells at `capture_y > 288` — facts already measured, in the same units, from the same PPMs. Print
  the measured bbox on the owner line so a flipped map reads as an empty population instead of a quiet one.
* **A fit constant that is also an operator's coefficient points at an input, not a formula.** `B = 0.23·A +
  0.77·C` reproduces `(TEXEL1−TEXEL0)·LOD + TEXEL0` with `LOD = 0.77` — and the backend maps `C3D_S_TEX1 →
  GPU_TEXTURE1` when a material declares a second tile while its only bind is `C3D_TexBind(0, …)`. Do the algebra
  first: it costs nothing and it can name the missing input before the next boot is spent on an instrument.
* **When a flag can answer a hypothesis, read the flag before fitting the arithmetic.** Iter 142's surviving
  hypothesis was "the mix's coefficient is a *second texture unit* this backend never binds". One `grep` of the
  census field it had already added (`flags=`, printed by the same line, from the same boot) settled it: bit 13
  (`TGFX_MF_TEX1`) is **clear on all five owning materials**, so `TEXEL1 → GPU_TEXTURE0` and the stage evaluates
  `mix(t0, t0, c) = t0` **for any coefficient** — the hole is real in code but *unreachable* on the shipped path.
  Two lessons: (i) an instrument that prints *identity* fields (flags, handles) turns a next-iteration boot into
  a grep — add them when you add the counter, not after; (ii) an algebra fit can be exactly right and still point
  at a term that is inert, so check reachability (is the flag ever set? does the backend ever bind that unit?)
  before designing a fix around it.
* **A stage-ablation lever settles "which stage is wrong" in one boot per stage — and "all worse" is a real
  answer.** `nativestagepass n` rewrites stage n−1 to `REPLACE(PREVIOUS)` on a *copy* of the stage (the plan and
  every census stay untouched, so the lever cannot perturb another arm; the default arm must be `cmp`-identical
  to the previous capture). Neutralising cycle 0 / cycle 1 / the fog stage on the same frame gave `mae`
  6.05 → 19.76 / 7.33 / 14.19: **no stage's removal improves parity**, which retires the whole "one stage adds a
  wrong term" family (a bad term, removed, would *reduce* the error) and reframes the residual as a deficit
  distributed across the chain.
* **Score the band's standard deviation next to its mean — a mean that agrees can hide a contrast deficit.**
  The band's means matched the reference to ±0.2 luma while `sd` was **15.4 vs 17.1** (90 % of the reference's
  contrast). Every mean-fitted mechanism of the preceding iterations (a per-draw intercept, a fog factor, a mix
  constant) described the *cells* and moved no *band*, exactly as a mean-blind metric would predict. Any residual
  whose mean is already right and whose sd is low is a **filter/sampling** question, not a shading one — and that
  is the column to add to every future 3DS parity table.

* **A lever's POPULATION can be the answer, and it is cheaper than the lever's pixels.** `nativemip 1` built 36
  real mip chains (`chains=0 → 36`, 3 KB of linear) and moved `mae` by 0.13 because the *sampling* population at
  the measured frame was **one draw of sixty** (`mip=1 of 60`, versus 24 at another frame). So "the chain is not
  the band's owner" was decided by a census line that already existed, not by the picture. When a lever comes back
  flat, read its population counter before concluding "the mechanism is wrong" — and when you build a lever, print
  the population it reached *at the frame you measure*, because a per-frame population is not a per-level one.
* **A contrast deficit is not a filter difference until it is GRADIENT-shaped.** `--by-grad` conditions the
  residual on the reference's own local gradient: a filter/sampling difference can only lose energy where
  high-frequency content exists, so `sdB/sdA` must FALL as the gradient rises; a uniform compression of the AC
  component leaves it flat. 3DS-6's band measured 0.80/0.90/0.89/0.88/0.93/0.86 across a 40× gradient span — no
  trend — which retired the whole sampling family (mip, filters, texel-centre quantisation) without a boot. Check
  the *shape* of a contrast deficit against the gradient before designing a fix for it.
* **Score the exhaustive shift before any geometric argument, and take the minimum as the answer.** `--shift R`
  puts `mae` for every integer offset in `[-R,R]` on one line; the identity being the global minimum (3DS-6:
  8.168 / 21.660 / 3.178 at three regions, all with gain 0.000) proves the residual is a per-pixel VALUE
  difference. It is ten lines of Python over two PPMs and it ends the viewport/stitch/subpixel family outright —
  the same test the playbook already prescribes, now resident in `tools/ppm_ab.py` so it survives the iteration.
* **Localise before theorising: a frame mean is an average of regions that disagree with each other.** The same
  capture gave `sd` equal in the interior (10.7 vs 10.7, 37 % bit-identical) and 15 % short in a 1760-px corner
  (33.6 vs 28.5) while the corner's *means* agreed to 0.1-0.5 per channel. Any statement of the form "the TEV
  chain compresses contrast" is therefore false as a frame-wide claim and true as a near-field-draw claim; the
  region table is what separates them. And when a region's means agree while its `sd` does not, the residual is a
  redistribution (amplitude), not a darker object — a first reading of the luma histogram alone said "an object
  35 luma darker" and the region statistic refuted it in one line.

## 3DS-6 — a BBOX is not a coverage test; name a depth winner with barycentrics, not a rectangle (iter 145)

**Rule.** When a residual is localised to a rect and the question is "which draw owns those pixels", a bounding
box cannot answer it: five materials' boxes covering a rect is the *normal* state of a scene, so a box-set is a
list of candidates, never a winner. The decisive test costs nothing extra if the census already walks the
vertex stream: project each triangle's corners with the same compose the shader runs, take barycentrics of the
rect's centre, and keep the covering triangle with the minimum `z_ndc` (which the hardware interpolates linearly
in window space). 3DS-6 iter 145 did this and the answer inverted the working hypothesis: the lit materials
whose boxes covered the patch (`mat 34/35`, `shade≈0.48`) had **no triangle** over its centre, and the owners
were a pair of **unlit** draws that only share a bbox with them.

**Rule.** Report the *covering set with its z*, not just the winner. 3DS-6's two owners (`mat 10`/`mat 11`)
turned out to be the same geometry staged twice — identical px/NDC bbox, vertex count, texture handle and flags —
with an **exact** z tie (`-0.00324` to five decimals). That single fact changes the reading of a "value"
residual: a tie makes the winner draw ORDER, so the residual could be a tie-break divergence. It was not (both
arms are `GPU_LESS` for opaque: `tgfx_c3d.c:1519`, `gfx_citro3d.cpp:2610-2618`), but only because the compare was
checked rather than assumed. Print `e[0..n]`, and print the compare, before believing a per-draw story.

**Rule.** Match the residual's FORM to the mechanism's algebra, and prefer the mechanism whose form needs no free
parameter. `mix(texel, C, f)` predicts `sd × (1−f)` with the mean moved by `f·(C − mean)`; 3DS-6's band measured
`sd` ratios `0.900` and `0.848` with the means agreeing to 0.1-0.5 per channel — so `f ≈ 0.10-0.15` and the mix
colour must be within a few luma of the surface's own mean. Six mean-fitted hypotheses had already been retired
by the same statistic; this one is the first whose *predicted shape* is the measured shape. And the amplification
factor was already written down in the tree (`tgfx_gl.c:1606-1613`: Turok's fog is `25600·(z/w − 0.99)`, so a
1e-3 disagreement in `z/w` is a 10 % fog difference) — **grep the tree for the number your residual implies before
designing an experiment for it.**

**Rule.** A census that gates on `lit` cannot see an unlit draw. `natshade` scores lit draws only, so the band's
unlit owners had their shade (a *colour*, not a normal) and their fog factor completely unmeasured across six
iterations of census work. When a probe family keeps coming back flat, check whether its population excludes the
thing you are hunting.

## 3DS-6 — a per-draw residual needs a per-draw table, or you will spend one boot per hypothesis (iter 146)

Six iterations of 3DS-6 each named ONE rect's owning draw by hand and then spent a boot on that draw's
suspected mechanism. The instruments were good; the *experiment shape* was wrong. When a frame contains draws
that agree to `mae 0.00` **and** draws at `mae 12.44`, a single number for "the residual" cannot be attributed
by refining one draw at a time — the map is the missing object.

**What was built.** `c3d_census_owner` rasterises the depth winner into a 24x40 probe lattice (every 10 px) with
the same barycentric + z test the patch census already used, writes the material index to
`sdmc:/3ds/turok/ownermap.pgm` (with the material table `ownmat <id> cc= fl= nst= fog= tex=` logged beside it),
and `tools/ppm_ab.py --owner MAP.pgm --owner-log boot.log` scores a window at each probe. Cost: `debug 1` only,
one SD write per 60 frames, not one boot per question.

**What it bought in one run.** `mae 0.00/0.11/0.15` on mats 4/2/5 (pixel identity — so the seam's compose, depth
range, viewport, stage chain and bind are all exonerated on the draws that reach them), and 14 draws ranked
`0.00 … 12.44`. Then the two attributions that six boots had failed to make, both **negative**:

- **The combiner is not the variable.** `cc=12` with identical `flags=00000005` spans `sdB/sdA` 0.52 (mat 17) to
  1.08 (mat 9); `cc=13` spans 0.78 to 1.00. A TEV-stage mechanism cannot produce that spread, so the stage chain
  is out for these draws — by the same table that ranked them.
- **The deficit is detail ENERGY on textured draws only.** Pooled high-pass `sd` ratios: 0.42/0.48/0.53 for
  mats 17/15/6, ~0.7-0.8 for 10/29/22/8, and exactly 1.00 for the **flat** ones (`sdA 0.4 … 1.3`) — draws with no
  detail to lose. Identity on flat draws plus a proportional loss on textured ones is the signature of *sampling*,
  not of any value the seam computes.

**Rule.** Before spending a boot on a mechanism, check that the mechanism can vary across the frame. A table of
per-draw residuals is cheap enough to build that it should exist *before* the first hypothesis, not after the
sixth.

**Trap the table sets.** The lattice records the depth winner among *native* draws, not what is visible. Where a
Fast3D-drawn surface (`s6`, native in neither arm) covers a native draw, the probe's pixels are identical in both
arms and the ratio reads exactly 1.00. Read energy ratios only in bands both arms actually render — an exact 1.00
over a whole band is evidence of coverage, not of agreement.

**And the cheap negative**: the arms' samplers differ structurally (`natmipc mip=24 of 60 native draws chains=0`),
so mips look like the answer — the existing `nativemip 1` lever (no rebuild) moves the frame from `mae 6.0475` to
`5.9146` and leaves every per-material ratio where it was. **A lever that exists is not a lever that matters:
flip it before writing a mechanism, and report the delta either way.**

## 3DS-6 — a texel footprint of ≤1 per pixel retires the whole filter/mip family (iter 147)

**Rule.** When a residual reads as "textured draws lose detail", the first number to obtain is the surface's
**texel-per-pixel footprint**, not a mip or filter setting. `tpp = (uv range across the triangle × texture
size) / (its span in capture pixels)` — one division per covering triangle, computed from data a census
already has. A footprint ≤1 means MAGNIFICATION: all four bilinear taps come from level 0, so no mip level is
selectable and no filter choice can change the sampled value. The entire sampling-quality family is then
retired without an experiment, and any mip lever that was tried and found inert was inert by construction
(3DS-6 iter 146's `nativemip 1`: 6.0475 → 5.9146 with every per-material ratio unchanged).

**Rule.** Print the transform's five lanes together, in the units the shader uses, and check them against each
other before checking them against anything else. 3DS-6 iter 147: `scale/q = 1/(32·width)` and
`bias = 0.5/padded_size` are two identities that make a whole lane set self-verifying from the log alone, and
`dim == padded` / `us == vs == 1` is what proves the pad-correction term is not in play for that scene. A
transform is either internally consistent (⇒ look elsewhere) or it is not (⇒ one of five numbers is the bug).
Without both columns printed you cannot tell which of those two worlds you are in.

**Rule.** Record the sampled COORDINATE, not just the texel index, and read it modulo 1. Turok's tile tc are
signed, so a correct wrapped sample reads as a negative `stp` (iter 147: `-0.0439,-0.8148` on a REPEAT plan).
An offset that looks like an error is the normal case; the thing worth hunting is the same coordinate
producing a different texel in the two arms, which is a wrap-mode divergence and is invisible in every other
column.

**Rule.** When two draws print identical lanes, identical z and identical material state, the tie is not the
residual — say so with the measurement (iter 145 said it with the compare bit; iter 147 said it with the full
transform). Re-deriving the same absence from a new measurement is not waste: it is what makes the next
hypothesis's population known-empty instead of assumed-empty.

## An instrument that reports "every N calls" while other lines reset per frame has no frame

The 3DS-6 census ran once per 60 *draw calls* and cleared `s_cen`/`s_shd` only inside the print, while its
neighbouring lines (`wrapc`/`natnear`/`natmipc`/`natfogc`) reset per *frame* — so one printed block mixed two
accumulation windows, and the block's index (`f=`) was the print counter, not the render frame. Consequence,
measured: with `capture_frame 300` the last block before the fix said `f=2160`, so **no census line ever
described the frame the PPM was taken from**, and a `cov=0` at the rect was a different frame's absence.

**Rule.** A census that will be compared against a captured image must be (a) accumulated over exactly the
region the image is (one frame), (b) indexed by the same frame counter the capture is keyed to, and (c)
printed at the *boundary* of that region, not from the middle of it. If a diagnostic needs a cheaper cadence,
make the cadence an *edit* of the selector (`want = locked ? rf == capture_frame : 1`), never a second
accumulation window inside the same block. Expose the render-frame counter to the instrument
(`turokGfxRenderFrame()`) instead of having the instrument count its own calls — a call counter cannot be
matched to an artifact.

**Corollary on per-draw predictions.** A `pred` column derived from the *shade-colour* lane is only the
material's arithmetic when the lane holds a colour. On a `lit=1` draw the same lane holds a signed normal, so
the arithmetic is meaningless there — gate such a column on `lit==0` in the code, or the log will read as
evidence (iter 148 did exactly that).

## Run an A/B instrument twice before you attribute anything with its ranking

The 3DS-6 per-draw residual table (`tools/ppm_ab.py --owner`) attributes a pixel residual to the *draw* that
owns each lattice probe. Its numbers are only usable for attribution if the two arms are the same scene — and
the usual way to "know" that is to assume it. The cheaper, honest way: run the same pair twice, with one lever
moved in between, and check that the rows the lever *cannot* reach come back identical. In iter 151 two boots at
`warp 2000`, `capture_frame 300` returned `mat 29 = 25.59`, `mat 30 = 20.99`, `mat 31 = 15.48`, `mat 4 = 11.80`
in both runs, while every `cc=12 mip=1` row moved under `nativemip 1` and every `cc=13 mip=0` row did not.

**Rule.** Before quoting a per-draw ranking, run the pair a second time with a lever aimed at one known class and
read two things: the untouched rows must be identical (the instrument is deterministic) and the targeted rows
must move (the lever fires). Both facts come from the same boot you were going to spend anyway.

**Corollary — scope your retirements, then re-check them at the next scale.** Three earlier iterations retired
"the mip chain is not the owner" on a rect whose covering draws are `cc=13, mip=0`; the frame-level table shows
the chain *does* move the `cc=12` class (frame `mae 6.05 → 5.91`). Both statements are true. A retirement is a
statement about the population it was measured on, so when the population changes (a rect → a frame, one
material class → all of them) the old retirement says nothing until it is re-run.

## Read an ablation in both directions, and keep its reach check in the table

An ablation lever answers "is this term the residual's owner?" only if you read *how* the image moves, not just
*that* it moved. Forcing the native PICA vertex shader's shade to a constant (iter 152, `turok.cfg nativeshade`)
made the frame worse (`mae 6.05 → 7.56`) — which alone reads as "the shade is fine, stop looking". The
informative part was the shape: in the near band the reference's sd ratio went from `0.85` to `1.18`, i.e. the
ablated arm *overshoots* the reference's contrast while the mean rose only ×1.156. A lane that is flat or missing
cannot do that; a lane whose value is already close to the reference's and which is doing real per-vertex work
does. So the term is retired as the owner by a measurement that would otherwise have been filed as a failure.

**Rule.** For any multiplicative term, run the ablation and report three numbers against the reference: `mae`,
the mean scale, and the sd scale. `mae` worse + sd ratio crossing 1.0 ⇒ the term is live and roughly right
(retire it as the owner). `mae` better ⇒ it was the owner. `mae` slightly worse at an unchanged sd ratio ⇒ the
term contributes a *mean* only (a constant mis-scale, not a contrast problem).

**Corollary — a per-draw "reach" column is worth more than a probe count.** The same boot's owner table
partitioned the frame for free: rows the lever moved (`mat 29: 25.59 → 35.78`, `mat 6: 6.33 → 11.50`) are
residuals the shade lane could explain, and rows it could not touch (`mat 30: 20.99 → 20.07` on **one** probe,
`mat 10: 10.53 → 10.65` on 98) are residuals that provably live *downstream* of the ablated term. The biggest
single residual in the frame sat in the second group — so the probe count that says "this row is weak evidence"
and the invariance that says "this row is decisive about reach" are different questions, and both belong in the
log line.

**Corollary — spend one capture proving the OFF arm.** Same boot, `nativeshade 0` versus the pre-change capture:
`mae 0.0000`, `max_delta 0`, `identical yes`. An `ifu`-gated shader branch whose uniform is false costs exactly
zero pixels, *and* the frame-locked capture reproduces bit-for-bit across a rebuild — two facts that make every
later A/B on this harness quotable, for a capture that costs one boot.

## Scale the mix's only free scalar, and read the residual as a curve in the reference's own luma (iter 153)

A residual that is *monotone in the reference's own luma* — brighter where the reference is dark, darker where it
is bright, correct in the mid field — is the fingerprint of a **mix toward a constant**, not of one wrong stage.
`tools/ppm_ab.py --by-luma` prints exactly that table, and it is the cheapest way to tell the two mechanisms
apart: `mae` alone cannot.

**Rule.** Once the luma curve says "a mix", stop ablating the *structure* (channel, placement, stage index — the
3DS-6 fog family had all three retired across iters 139/140/143) and **scale the mix's only free scalar**. On this
port the fog factor folds into one two-component uniform (`fogv = (2·fm, fm+fo)`, `port/src/tgfx_c3d.c:2280`), so
multiplying both components by `s` scales the whole factor with **no shader change and no change to the clamp** —
a knob that costs a config key, two multiplies and one `%d` on the census line, and whose OFF value (`100`) is an
exact IEEE identity.

**Two results per boot, if you pick the arm right.** `nativefogscale 85` moved the frame (`mae 6.05 → 6.96`) and
the mid field (`+0.64 → −0.79` in the 50-74 bucket), i.e. the shipped magnitude was if anything *under*-applied —
so "too much fog" is dead. But the same table showed the near band **bit-identical** (mean/sd/eq/`mae` all
unchanged to the printed precision) and the bright buckets moving by 0.19 and 0.00 luma across a 15 % change of the
factor. For `mix(texel, fog, f)` a `0.15·f` change moves a pixel by `0.15·f·(fog − texel)`; a 21.66-luma residual
that moves 0.00 bounds `f ≲ 1/50` at those pixels. **The biggest residual in the frame is now provably
downstream of the term three iterations were arguing about** — and the argument ended with a *bound*, not another
hypothesis.

**Corollary — print the knob's value on the census line it drives.** `natfogc … fscale=100 of 32 native draws`
makes "the arm was inert" distinguishable from "the arm was never taken", for one `%d`.

**Corollary — correct a phrasing when the mechanism is refined.** "Those cells carry no fog stage" (iter 140)
became "they carry the stage with a factor of ~0" (`ownmat` prints `nst=3 fog=1` on all 32 rows). Same conclusion,
but the corrected form is what tells the next iteration to stop looking at the stage's *existence* and start
looking at what is left when `f ≈ 0`: `texel × shade × constant`, whose only un-measured member is the
vertex-stage lighting arithmetic.

## Rule: an instrument column can be the false lead — print the field you actually bind

`ownmat` printed `mat.tex1` (the SECOND tile) under the label `tex=`. Every one-tile material has `tex1 = 0`, so
the `cc=13` residual outliers — the entire 3DS-6 viewmodel band — all read `tex=0` and looked like an *unbound
texture*, a hypothesis that survived two iterations of reasoning. Corrected to print the field the staging code
actually binds (`mat.tex`, `port/src/tgfx_c3d.c:2620-2651`), the same materials read `tex=31/32/33`: fully
textured, the "unbound unit 0" lead dead on arrival. **Print the field the draw path consumes, not its sibling**,
and when a diagnostic value looks impossible (a lit-textured combiner with no texture), suspect the column before
the renderer.

**Rule: sort the per-material table and read the FAMILY at the top, not the region.** Once `ppm_ab.py --owner`
ranks materials by residual, the top of the list is a *classifier*, not a location: here the four largest residuals
were exactly the four `cc=13` materials (`G_CC_ROB_LIGHTED_TEXTURE → G_CC_FXMODE_NONE`, two combiner cycles + fog,
`NO_MIP`), while the `cc=12` world sat at ≤ 10 and mostly ≤ 2 — so the residual is a **combiner family plus its
per-draw data**, not a spatial band and not an overdraw order. Two structural retirements fell out of one boot:
(a) record the second-nearest cover per lattice cell (`ownloser.pgm`, `ppm_ab.py --owner-loser`) and split each
material's cells into `same` (no other material behind) vs `over` — the residual was **equal or stronger with no
second cover** (mat 30, the 20-level-dark cell, is a single surface), refuting "a different set of covering draws";
(b) a per-cell material bitmask makes "a different set of draws here" a number instead of a guess. And when an
owner material's plan prints `nst=3`, decode it against the selector table before calling it an oddity — for
`cc=13` that is 2 real combiner cycles + the fog stage, correct by construction.

**Rule: a freeze that ablates to ZERO is still worth landing — but report the population, and re-read a
sign argument when the probes grow.** The light set is genuinely modelview-dependent: `calculate_normal_dir`
(`port/fast3d/gfx_pc.cpp:1435`) rotates `light->dir` by the *current* modelview and recomputes lazily at the next
lit vertex whenever a `G_MTX` sets `lights_changed` (`:1531` → `:1646`). So a record/**replay** backend reading the
live globals at replay time shades every draw with the *last* marker's coeffs, while the inline GL leg uses its
own. That is a real seam to freeze at record time (`C3dLitSet` in `port/src/tgfx_c3d.c`) — and the instrument
proved it moved **nothing** on the scene at hand: `natlitc … litdraws=4 frozen_ne_live=0 of 32` (all four lit
draws share the viewmodel's one modelview, so frozen == live) and a byte-identical capture. Land it, cite the zero,
and move on. The companion lesson is about evidence scale: an earlier iteration promoted a whole hypothesis
family from two outlier **signed** residuals measured over **1 and 6** probes; at 375 probes the same material
(the frame's *largest* `mae`, 25.59) has a **mean-exact** residual (−1.2,−0.7,−1.0). A mean-preserving residual
is different physics from a photometric offset — and only the per-material per-channel column at scale
(`ppm_ab.py --owner-rgb`) separates them. Also close the registration escape hatch cheaply: shifting the arm by
±1/±2 px raised the residual everywhere (15.67→15.9–17.8 in the band, 3.36→3.56–3.73 in the world), so no
sub-pixel shift explains a 4.7× band ratio.

**Rule: in an aliasing port, absence of a texture *handle* is not absence of a texture.** N64/Fast3D `TEXEL0`
always samples whatever is **currently bound** (`rdp.texture_image` persists across draws), so a draw that
re-issues no `G_SETTIMG` samples the previous texture. A native plan keyed on "did *this* draw set a texture"
(`mat.tex1 == 0` → `tex_en=0` → `REPLACE(PRIMARY)`) is therefore a different predicate from "does this material's
combiner read TEXEL0", and reading it as a fallback turns a textured overdraw into a flat-shaded one — which
looks exactly like a mean-preserving, decorrelated residual in the band that draw covers. The census showing the
same four materials **twice**, once with `t1=15242328` and once with `t1=0`, is where to look next: log the draw
index (not only the material index) plus `(call#, rf, sNatDrawCount, s_nat_mat_count)` so "two draws" and "two
report passes" are distinguishable in one boot.

**Rule: a per-draw diagnostic line with no frame column belongs to no frame, and a cap that outlives the frame
prints a list that outlives the scene.** The 3DS-6 `vmd` block looked like a doubled draw list for two iterations
because its cap was a function-local `static int` that nothing reset: the eight lines were the *first* eight
qualifying draws of the whole process, and with no `f=`/`d=` columns there was no way to tell that from "one
frame drew everything twice". Making the caps share the frame boundary with every other census counter and
printing the draw *ordinal* plus the render frame cost two format specifiers and settled it in one boot
(`census f=300 call=1 staged=32 mats=32` + four `vmd` rows at `d=29..32`). Corollary: read the *unit index*
before reading a texture column — `mat.tex1` is the SECOND sampler (`TGFX_NULL` when unused,
`port/include/turok_gfx.h:256-260`), so `t1=0` on a single-texture material is its correct state and says nothing
about whether `TEXEL0` samples; an "absence" column must name which binding it is absent from.

**Rule: rank a residual table by POPULATION, then find the mechanism for the biggest population.** The three
viewmodel parts carry the frame's largest `mae` (25.6 / 21.0 / 15.5) and about 22 lattice cells between them; the
world materials own ~8,000 sub-probes at `mae 6.3–10.5`. Weighted by probes, the metric is the world class — and
its signature is not a colour error at all: means are `|d| ≤ 2.1` while `sdB/sdA` is 0.62/0.85/0.65, i.e. the
native arm has *lost detail*. The census number that names the mechanism was already being printed:
`natmipc f=300 mip=24 of 32 native draws chains=0` — 24 draws ask for a mip chain and none exists, so the native
arm samples level 0 with `GPU_LINEAR` on minified surfaces while the reference samples a generated chain. A
detail-proportional, mean-preserving contrast loss with a "zero chains" counter next to it is a mechanism, not a
hypothesis; the row order of a table sorted by `mae` is what had been hiding it.

**★ SUPERSEDED (iter 158) — the paragraph above ranked by population and stopped one number short: POPULATION
IS NOT EFFECT SIZE.** Its observation stands (`mip=24 of 32 … chains=0` at `f=300`) and its method — weight by
probes, not by row order — is still right, but its conclusion (mips are the mechanism) is retracted by two
measurements: (a) iter 147 had already measured those same draws at `tpp = 0.85, 0.21` texel per capture pixel,
i.e. **magnifying**, where no chain can change anything (`port/src/tgfx_c3d.c:552-556`); a material's `NO_MIP`
bit is what the draw *accepts*, not what it *minifies*. (b) The `nativemip 1` lever moves 19.38 % of the frame
(18 606 px, 12 152 better / 5 706 worse) yet only 0.69 luma per changed channel-sample and `mae 6.0475 → 5.9146`
with the band's `sd` unchanged — a big population with a sub-quantisation effect. **So: after ranking by
population, divide the metric delta by the samples the candidate mechanism can move.** `Δmae / (changed samples)`
is the number that ranks leads; a fifth of the frame moving by less than one 8-bit step is not a mechanism. Two
more rules landed with it (findings/3ds6-arm-names-were-not-arms-the-mip-chain-moves-19-percent-by-0-7-luma-and-the-band-is-a-highlight-deficit.md):
**a capture's FILENAME is not its arm** — six `/tmp` files from iters 145-157 are byte-identical to the native
capture because "A/B" meant lever-off/lever-on inside the native path there, so the arm is now stamped into a
repo row (`tools/ralph_3ds_ab.sh` → `docs/gbi-free/ab/AB-3DS.md`, both md5s + the mask, and an `ARM_INERT`
refusal when the arms are identical); and **when the two ends of a luma split move in opposite directions you
have more than one mechanism** — the 3DS-6 band lifts its dark mass (+5.6/+10.1 over 12 693 px) while crushing
its 452 bright pixels (−24.9/−44.2, 92 % of them inside `x<48, y 280..320`), and no single `mix(t, c, f)`
fits both (the two-point solve gives `f ≈ 0.5` and then misses the ends), so report the two populations and
instrument them separately instead of fitting one constant a third time.

## 3DS-6 — choose the probe INTERVAL from the effect size, and never let a rect stand in for a mask (iter 159)

The 3DS-6 band's "crushed highlights" turned out to be two effects, and the larger one is not an intensity
difference at all: a 5×5 box peak puts the reference at `137.6 @ (20,303)` and the native arm at `120.1 @ (4,314)`
— **16.7 px away** — with the native only `75.8` *at the reference's peak*. So the mean-over-bright-pixels
statistic (−51) is dominated by **registration**, and the amplitude loss that survives registration is
**12.7 %**. Before fitting a curve to "the bright pixels got darker", ask where the bright pixels *are*: a peak
that moved reads as a missing peak in every per-pixel average. (This is the per-pixel sibling of the existing
"condition on the reference's own value" rule — conditioning fixes the DC story, not the positional one.)

Then the instrument lesson, which cost the boot anyway. Replacing one centre probe with a 6×4 lattice across the
rect **did** settle ownership: all 36 covering entries over 20 probes are materials `{29,30,31}` with **one**
combiner (`cc=13`) and `lit=1` everywhere, so the "another material draws over it" family is dead and the
residual is inside one shading path. But the lattice could not measure the displacement it found: probe spacing
is 8×12 px against a 6–16 px feature, so it **aliases** (at `x=20` the residual alternates +1.0 / −36.0 / −12.0 /
−10.7 at 12 px steps) and a ±3 px plane-gradient regression implies `(−3.1,+1.3)` at **R²=0.254**. Three rules
come out of it:

1. **The sampling interval is a measurement property, chosen from the effect size — not from the probe budget.**
   A 16 px displacement needs a ~1 px scan; 24 probes at 12 px spacing is not "more information", it is aliasing
   with a nicer name. When a lattice's own numbers alternate on adjacent probes, the lattice is below Nyquist for
   the feature and no larger *count* of the same probes helps.
2. **A rect is not a mask.** 4 of the 24 probes (`(44,308) (28,320) (36,320) (44,320)`) had **no covering draw** —
   they are outside the silhouette. Every statistic defined over `--region`/`x<48, y 280..320` therefore mixes
   background pixels in. The honest population is the one derived from a capture (the reference's bright set), and
   the instrument must print the per-probe cover count so an empty probe is visible as `cov`/no-line rather than
   as a zero.
3. **When the census's `pred` cannot be exact, make the tool say so.** All 36 owners were `lit=1`, and for a lit
   draw the shade is computed in the vertex shader, so the census's `cn` lane is the vertex *colour*: `pred` is
   then not a model of the pixel (mean `|pred−A|` 30.6 vs `|pred−B|` 38.4 — neither small, i.e. uninformative).
   `tools/ppm_ab.py --patch-log` refused to report either branch and printed `no unlit winner probes` for both
   groups. An instrument that averages an inapplicable column produces a confident wrong answer; one that reports
   the absence costs a column and saves an iteration.

Two engineering notes with it: a lattice costs `O(triangles × probes)` if you loop probes *outside* the vertex
loop (24× a 10⁴-triangle frame's transform work) — loop **triangle-then-probe with the triangle's own NDC bbox as
the prune**, which keeps the census at the vertex loop's cost; and a measurement-only change owes an **md5 on the
device pair**, not an inspection — here both arms reproduced the baseline captures byte-for-byte, which is what
makes "`mae` unchanged" a result instead of a coincidence.

## Iter 160 — turn the boolean into the quantity before you measure it, and report the population beside the metric

iter 160 named a falsifiable pair (raise the native texedge cutoff to the reference's `0xC0`; if the stripe does
not move, the mechanism is refuted) and this iteration ran it. The pair came back **negative**, and the reason it was
decisive in one turn rather than five is that the same edit that changed the rule also made the rule *countable*:

1. **A coverage/rule field stored as a boolean cannot answer "who does this affect?"** `C3dMatPlan.at_ref` held a
   second copy of the enable bit, so every threshold question was unaskable and the arm could only ever discard
   `alpha == 0`. Replacing it with the number it stands for (0..255, resolved at plan time, keyed in the dedup)
   cost a dozen lines and produced both the alignment with the reference arm **and** the new census line
   `natatc cut=… zc=… mask=… off=…`. The answer — 3 of 32 draws — is what refuted the hypothesis; a flat `mae`
   alone would have been ambiguous between "wrong mechanism" and "lever never taken".
2. **A render change and a residual change are two different measurements.** The arm md5 moved, so the change was
   live; `mae` did not move, so it was not a fix; the *count* of changed pixels (72 of 96 000, all in one band)
   said where it could and could not matter. Any two of those three without the third reads as either "no effect"
   or "the fix".
3. **A metric table must carry the rect it was measured over.** Two rows of the previous iteration's partition
   had a `mae` transposed from an adjacent rect (8.01/8.50 vs the rects' own 8.06/9.04). The conclusion they
   supported was right, which is precisely why nobody caught it: a correct conclusion is not evidence that the
   number under it was measured.
4. **When a region's statistics say "different content" and a crop says "same geometry, different colour", believe
   the crop and go find the state.** Correlation 0.22 with identity shift at the minimum is compatible with a
   dozen stories; the image narrowed it to colour-on-identical-geometry in one look. And the decisive structural
   fact was in the mask, not the pixels: the sky seam is **unmasked**, so the sky is drawn by the *same* Fast3D
   code in both arms, and a differing sky therefore cannot be a native shading rule — it is shared per-object GPU
   state (the native arm re-asserts texture wrap/filter/LOD per draw *because* the object is shared and Fast3D
   sets them at create time), or a translucent composite over different content. Check what each arm *draws*
   before attributing a difference to how it draws.

## Iter 161 — a superset relation plus an empty population is a proof; and say which draws an arm can even compare

The two lessons from one iteration, both cheaper than the boot they avoided.

**1. Check the rule's DIRECTION before you spend a boot on agreement.** The native fog-channel rule is
`rgb_uses_shade_alpha || (alpha_consumed && alpha_uses_shade)`; the Fast3D rule is
`alpha_used && alpha_uses_shade`. That is a superset relation, so a measured **empty** native per-draw
population proves the reference's per-draw population is empty too — no arm-A boot, no second counter. When
two implementations of a decision are about to be compared, write the two conditions side by side first: if
one is a subset of the other, an extreme population on the superset side settles the question by itself, and
only overlapping-but-not-nested rules need the second measurement.

**2. A parity metric over a frame where the two builds draw DISJOINT sets cannot be attributed per region
until it is decomposed by population.** With the world masked, arm B records **8** Fast3D cmds beside **32**
native draws. Two published readings died on that one line:

* "the interior is nearly exact (`mae 1.32`, `eq 58.7 %`)" was being read as *a quality statement about the
  native path*. Those pixels are drawn by the **same** code in both arms — they are exact because nothing
  differs there, not because the native path is nearly right.
* "the sky seam is unmasked, so a `mae 9.04` top band cannot be a native shading rule" (iter 160 §5) is
  wrong on its premise: the *sky* is Fast3D in both arms, but the **world geometry under it** is native, and a
  translucent sky composited over a differently-rendered world moves without any sky draw differing.

The derived limit is what makes this a rule and not a correction: **arm B has no in-frame reference for the
draws that carry the residual.** Attribution must come from the native side alone (`--owner`, `bandd`,
`patchc`); the reference is only ever the *other build's* pixels, and a whole-frame `mae` therefore mixes a
majority of identical code with a minority of compared code. State the population split beside the number, or
the number will be read as if the whole frame were compared.

**3. A hypothesis that dies in the code costs nothing.** iter 160 §7's probe (per-texture-object sampler
state) rested on the native and Fast3D arms sharing a `C3D_Tex`. Two separate arrays
(`port/src/tgfx_c3d.c:101` vs `port/fast3d/gfx_citro3d.cpp:2782`) settle it in one grep. A boot spent there
would have produced a null result that looked like evidence.

### 3DS-6 iter 162 — ablating a term both arms share buys a population, never a mechanism

The four-region fog ablation (`nativefog 0`) made **every** region worse — stripe 8.06→9.31, interior 1.32→13.31,
top band 9.04→15.99, bottom 9.11→18.57 — so the stage is load-bearing, and the "presence hurts" reading that
iter 161 was about to spend a placement boot on was one **rect** (the left column `0,0,39,400`) against the same
iteration's whole-frame number. Placement (`nativefogpre`) was therefore **not** indicated and not spent: a
decision tree whose condition fails should record the non-measurement, not run the arm anyway.

**The reusable part is what an ablation like this can and cannot say.** Removing a term the two arms *share*
guarantees the ablated arm gets worse if the term is needed at all; that is not evidence the term is implemented
correctly. What the ablation *does* buy is a **population**: the fog stage exists only on native draws, so the
45.3 % of interior pixels that are not bit-identical between the fog-on and fog-off native arms are native-drawn.
That refuted iter 161's "the interior is content both arms render with the same code" and replaced it with
"the native path is near-exact over that population" — turning the residual into a fog/depth-weighted quantity
(1.32 where the fog dominates, ≈ the unfogged-colour error where it does not) measured from artifacts already on
disk.

Two supporting habits landed here: **(1)** verify a stale arm before quoting it — a 21-iteration-old capture
reproduced to `mae 14.19 → 14.20` on one `--no-build` boot, which is what makes the offline measurement
quotable; **(2) put a repeated region definition in the tool** — `tools/ppm_ab.py --partition` now carries the
four named regions as fractions of the frame, so the next iteration cannot hand-type a rect differently.

### 3DS-6 iter 163 — predict the lever's whole family before booting it, and design the null into the instrument

Two habits, both learned from one offline iteration that retracted a prediction, closed a family and killed an
attribution method without spending a boot.

**(1) If the ablated term is a TERMINAL lerp stage, the whole lever family is arithmetic.** For the fog stage,
`B = T·(1−f) + F·f` and the ablation `C` *is* `T`, so the arm at any factor scale is exactly
`B(s) = B + (s−1)(B − C)`. `tools/ppm_ab.py --sweep-scale C.ppm` prints that family and its optimum. It was
validated against a **real device capture** of one member (predicted `mae 6.9020` vs measured 6.9632 on
`nativefogscale 85`; per pixel `0.2993` against an ablation effect of `1.4558`) — and then it showed the optimum
is `s = 1.05`, worth **0.65 %** of the error with `bad_pct` moving the wrong way. That is the difference between
"×0.85 loses, so maybe ×1.15 wins" (a boot per guess) and "the entire family spans 0.65 %, stop": *a lever whose
whole family can be predicted should be predicted before it is built.* The reason no scalar can win is visible in
the same iteration's data — `sdB/sdA` **crosses 1** between fog share 8–15 (0.82) and 16+ (1.28), so one region
wants less fog and another wants more, and the sweep's optimum is the collision.

**(2) A free parameter per pixel is not evidence — the null must be part of the measurement.** The natural next
question, "how much of the residual is aligned with `B − C`?", is a one-parameter per-pixel L1 fit and it reported
**79.7 % reachable**. The same fit with the direction taken from a **different pixel** reports **75.7 %**: three
channels against one free parameter is nearly free, so the fit mostly measures its own freedom. `--project` now
prints the null arms in the same table as the real one, so the mistake cannot be made by forgetting a control —
*when a control is essential, put it inside the instrument rather than in the analyst's habits.* (A population-level
`k`, one per material over many probes, is a different estimator and was unaffected.)

**(3) An ablation axis answers a question no reference-side axis can.** `--by-cond C.ppm` conditions the residual
on the third arm's own per-pixel share, which is how "is the residual where the term acts, or where it does
nothing?" became decidable at all: 73.6 % of pixels are fogged and carry **88.3 %** of the error budget, so the
mass IS in the term's population — but the top-share bucket is *not* the worst (`mae 5.78`, peak in the middle at
8.76), which refuted the prediction it had been built to test. And within that population the same fog share is
exact in one place and 4× worse at the frame's edges (interior 2.50, top band 11.18, bottom 9.86), which is a
**screen-position** fact rather than a magnitude one. *A conditioning axis that crosses the arms (rather than
staying inside the reference) is what turns "which mechanism" into "which population".*

### 3DS-6 iter 164 — one population can be two mechanisms; scope the instrument by (region × term-share) before believing a shared optimum

Three iterations treated the frame's two vertical bands as *one* heavy-fog population because they shared a
fog-share bucket and a similar `s`-sweep optimum (1.25 vs 1.30). Scoping the owner lattice by region **and**
by the ablated term's own share split them into different owners (bottom = `mat 10/8/22/23`, top = `mat 4/2/6`,
interior = `mat 15/6`) — and then a projection-with-nulls per region killed the "same mechanism" reading outright:
the **bottom** band's residual is on the fog axis (**+9.0 pp** over null), the **top** band's is not (**+1.7 pp
≈ null**), the interior's is anti-aligned (**−4.6 pp**). Same scalar optimum, two mechanisms, one of which is
not the term at all. *A shared sweep optimum is a collision, not a shared cause — read the lever per region and
per population, and give the attribution instrument the same region × share scoping the metric has.*

**(1) Separate amount from colour with a SIGNED `k`, and check its per-channel spread.** The sign-free projection
says "on the fog axis" but not "more or less". For a terminal lerp, `k = <A−B, B−C>/<B−C,B−C> = f_A/f_B − 1`; a
channel-consistent `k = +0.54` means the reference's fog factor is **1.54×** the native's (a pure AMOUNT
deficit), while a wide per-channel spread would instead mean the fog **constant/colour** is wrong. The distinction
selected the mechanism for free: amount, not colour.

**(2) ☒ REFUTED BY MEASUREMENT ONE ITERATION LATER (iter 165) — kept verbatim because the reasoning is the
trap, not the conclusion.** The behind-camera branch *is* part of the contract, and reproducing it was the
right next experiment; the *attribution* below was wrong. Booted: the rule fires on **1.3 % of vertices in 3 of
32 straddling draws** and biases **37 % of the frame +14 luma too bright**, making all four regions worse
(`mae 6.0475 → 8.4878`). The band it was supposed to fix is, in its untouched 62 %, zero-mean and
contrast-matched — a fetch/value difference — and is *darker* than a fully fog-ablated arm, which no fog amount
can produce. Read §iter 165 for the two rules this bought.**

**(2, original text) An attribute your shader computes at the vertex must match the CPU arm at the INVALID vertices too.**
The reference computes the fog factor on the CPU and has a deliberate special case the GPU path lacked:
`if (winv < 0) winv = INT16_MAX` ([`gfx_pc.cpp:1752`](../../port/fast3d/gfx_pc.cpp)) — a vertex **behind the
camera** is force-saturated. The native vertex shader computes `rcp(w)` on the negative `w` and under-fogs there.
The tell is *where* the error lives: near geometry at the frame's **bottom** has behind-camera vertices (its
triangles cross the near plane); distant geometry at the **top** does not and is exact. So "the same formula,
per-vertex, on both arms" is not enough — **the degenerate/behind-camera branch of that formula is part of the
contract**, and a GPU rewrite silently drops it. Bisect by the geometry class (near/far, straddling/not), not by
the term's magnitude. (Ruled out here by argument, not boot: the near-clip triangulation is
interpolation-invariant for per-vertex attributes, so only the `winv<0` substitution changes the field.)

### 3DS-6 iter 165 — a fitted `k` is a direction, never an amount; and audit an instrument's SKIP conditions

Iter 164 ended with a signed `k = +0.54` ("the reference's fog factor is 1.54× ours, a pure AMOUNT deficit") and a
prediction that reproducing the reference's `winv < 0 → INT16_MAX` branch would take the bottom band from
`mae 9.11` to `< 3`. The branch was implemented faithfully (raw clip z recovered by un-doing the depth remap, then
`z_clip*winv*fm + fo`), booted once frame-locked, and **it lost by 40 % on the whole frame and worse in the band
it targeted**: 1.3 % of vertices, three straddling draws, +14 luma bias on 37 % of the frame, `sdB/sdA 0.33`
there. Three transferable rules came out of it.

**(1) A fitted `k` selects a family, never a magnitude.** `k = ⟨A−B, B−C⟩/⟨B−C, B−C⟩` is one scalar over a
*per-pixel* vector field: the numerator is a projection whose null — same fit, direction taken from a different
pixel — reached 75.7 % in iter 163. Region-mean `k` therefore inherits the pixel-wise free parameter and reports
"the residual points along this term" as if it were "this term is mis-scaled by 1.54×". The two readings differ
here by 214 luma on the population the lever touched. **Print `k` beside its permuted-direction null before a
boot is spent on the lever**, exactly as `--project` already prints its own null; a channel-consistent `k` rules
out a *colour* error, it does not size an *amount*.

**(2) An instrument whose population EXCLUDES the effect cannot be exonerated by its silence.** 104 iterations of
census/owner rows scored triangles through `c3d_census_patch`, which skips any triangle with a vertex at
`cw <= 0` — the straddling class is *by construction* absent from every row, and its model of the reference's
fog lane was `z/w` with a floored `w`, i.e. the very substitution it was being used to argue about was missing
from both sides. So the k-fit read the excluded population's residual out of the pixels that remained. **When a
hypothesis is about a degenerate population (behind the eye, at the clip plane, alpha≈ref, one vertex of many),
first check the instrument's skip conditions — the model is the part you remember to inspect, the skip condition
is the part you forget.**

**(3) Re-derive the sign from an ablation before you spend the boot.** The band's residual pointed "on the fog
axis", and the arm assumed that meant *more* fog. The fog-ablated arm was already on disk: the band reads
74.1/73.5/52.2 unfogged, 73.8/73.3/53.6 shipped, 73.0/72.9/52.7 in the reference — the reference is **darker
than no fog at all**, against a fog colour of (80,80,64) that is *brighter* than the content. Two captures that
already exist falsified the sign of the lever before it was built; the check costs no boot and is the same
"derive the lever's whole family offline" rule iter 163 applied to magnitudes, applied here to sign.

## Iter 166 — a quality difference cannot ADD variance, and a conditioning table needs a near-exact control

The band's fog-inert population was carried from iter 165 as "a fetch/UV/sampling difference, the family iters
144/151 retired frame-wide and never scoped". Scoping it (`--cond-max`, the mask mirror of `--by-cond`) and running
the existing `--shift` / `--by-grad` produced the opposite answer, by two cheap steps.

**(1) Check the SIGN of the `sd` ratio before naming a filter.** Any filter — bilinear, point, mip, any kernel —
and any lerp toward a constant are **variance-reducing**: they mix neighbouring or reference values, and mixing
cannot add spread. The masked band population has equal means (to 0.2 luma), **1.0 % bit-identical** pixels and
`sdB/sdA` **1.14–1.27** in the low/mid gradient buckets. That sign alone retires the whole fetch-quality family,
and it names the surviving mechanism positively: per-pixel independent values, i.e. two samplers reading the same
texture at slightly different texel **positions**. Which in turn explains every prior negative in one line — a
position difference is mean-invariant, averages away under minification (the interior, 0.97–1.02), and is large
exactly at the band's measured max-magnification `tpp ≤ 1`.

**(2) Put a near-exact control population beside any conditioning table.** `--by-grad` on the band dropped to
0.85 in the top gradient bucket, which reads like a filter. The same table on the **interior** — `mae 1.32`,
58.7 % bit-identical, a population the two arms agree on — drops to **0.837** in that bucket (n=464). The top
bucket is therefore a metric artefact (a few hundred pixels where an edge lands a sub-pixel differently), and any
earlier "high-gradient ratio drop ⇒ filter" reading was measuring it. A conditioning table's SHAPE is only
interpretable against a population whose answer you already know.

Corollary kept from iter 162 and extended: an ablation shared by both arms can prove a term load-bearing, never
wrong. A conditioning table shared by two populations can prove a shape *belongs* to a mechanism, never that the
mechanism is at fault — unless a near-exact control is printed in the same table.

**(3) A translation preserves the distribution — a `sd` change names a MULTIPLICATIVE lane, never a sampling
position.** The device residual's remaining population was "per-pixel scatter with the mean preserved and
`sdB/sdA` above 1", and iter 166 read that as *two samplers at slightly different texel positions* — on the logic
that a filter (which mixes) can only reduce spread, so the excess must be position. Half of that is right (mixing
reduces spread) and the conclusion is wrong: a **translation** also leaves the distribution alone. Measured
directly by shifting one arm's whole uv grid by half a texel: 74.4 % of pixels move, `mae 2.6858` against itself,
and `sd` agrees to **three significant digits in every region** while means agree to 0.2. So `sdB > sdA` cannot
be a fetch-position difference; it is a lane that *scales* the sampled value (a gain, a different LOD, a
different combiner constant). Retire a family by measurement, not by elimination-of-the-alternatives.

**(4) Measure the retired family's effect size before spending a boot on one point of it.** The same run gave the
number that made a *single* arm decisive: half a texel of grid displacement is worth `mae 2.69` of self-difference.
The lever's effect on the distance to the reference was **+0.024** — 0.4 % of the axis it moved along, and in the
wrong direction. With the axis's own size known, one boot bounds the whole family (≲0.03 texel of residual
uv-position) instead of requiring a sweep; without it, a 0.4 % move is indistinguishable from noise and the
temptation is to sweep, then to re-sweep finer. Print the self-difference of an ablation arm beside its distance
to the reference: the ratio is the residual's projection onto the ablated axis, and that is the quantity a
mechanism claim is about.

**(5) A backup taken after the mutation restores the mutation.** The 3DS A/B harness promised "restore the guest
cfg on every exit path, never leave the SD in an experiment arm" and broke it for `--set`: the arm plan wrote its
keys into the cfg *before* `cp cfg cfg.orig`, so `restore` put the experiment arm back. The run measured correctly
(each arm sets its own keys before booting) but the **file left on the device** was an experiment arm — the next
boot, including whatever post-turn gate the loop runs, would have been a non-default arm with nothing on any log
line to say so, i.e. the "measured on a build that did not take the lever" trap one level up from the code. Fix
the *ordering* (backup + `trap restore` before the first mutation), assert it with a harness-only test that never
boots anything (arm the cfg, restore, grep that the key is gone), and after any experiment run re-read the
restored file rather than trusting the trap. Any earlier claim that an arm "restored the cfg byte-for-byte" is
unverified for exactly the keys that arm set.

**(6) "Compare the constant word" must first ask whether EITHER arm reads a constant.** 3DS-6's named next was
to print the band-owner materials' folded `C3D_TexEnvColor` word beside the constant the reference's own rule
(`recConst`) folds from the same 16 selectors. Done offline (both rules are pure functions of selectors +
prim/env): [`tools/cc_const_compare.py`](../../tools/cc_const_compare.py). The result is not "words differ" or
"words equal" — it is that **the constant lane is unused on both band owners in the arm the reference actually
runs** (the `env` TEV chain, `chainSel=0`; every const-capable operand there is `GPU_PRIMARY_COLOR`, so nothing
is folded). The two registers that *do* differ are the **operand sources**, not the constant: (a) cc=12 cycle-1
`COMBINED*SHADE` — native reads the interpolated shade (`PRIMARY`), the reference env chain reads `PREVIOUS`
(`COMBINED²`, the documented one-interpolant approximation); (b) cc=13 cycle-0 alpha `TEXEL0*PRIM.a` — native
folds the real `PRIM` constant, the reference reads the interpolated **shade alpha** because its per-pipe input
numbering makes `G_ACMUX_PRIMITIVE` `INPUT_1` and `tevSrc` is pipe-agnostic. Both divergences fold to the same
*value* on opaque, flat-lit geometry (prim.a = shade.a = 255; shade ≈ cycle-0 near flat lighting) and grow
exactly where the shade gradient is steep (the near-ground band) or on translucent draws — which is the residual's
shape. Two lessons: (i) a `*** DIFFER` on a stage's constant register can be entirely spurious when the divergent
arm routes the same selector to a non-constant source — read the operand **source per pipe**, and separate the
register from the value; (ii) `tevSrc` being pipe-agnostic while `shader_input_mapping` is per-pipe means the
reference can read the wrong register when a pipe's first input-numbered token is not the shade. Retire a
"folded constant" family by checking that the fold is *read* before blaming its value.

## A register-source A/B must name the arm the other side actually selects, not the branch its source shows

3DS-6's iter-168 note read the reference's `tevSrc(SHADER_INPUT_2)` and predicted that the native cycle-1
`SHADE` operand should be `GPU_PREVIOUS` (the "COMBINED²" approximation). Built as a lever and measured, it cost
**mae 6.05 → 13.58** — a *global multiplicative darkening* (region means 52.5/58.9/34.9 → 28.0/30.7/20.2), not a
band-shaped perturbation — which refuted the prediction outright. The cause is that `SHADER_INPUT_2` has three
branches in that file and a per-draw **selector two thousand lines below** (`gfx_citro3d.cpp:2151-2177`) chooses
which one runs; for a scene whose cycle-1 second input varies per vertex, it picks `envS`, i.e. `INPUT_2 →
GPU_PRIMARY_COLOR` — the very register the native planner already used. The sibling lever (`nativeaprimshade`)
came back *inert* (6.0475 → 6.0452), retiring a second axis.

Two rules follow, and both are cheap. **First: read the selector, not the branch.** When the other arm maps an
input through a mode flag (`sBuildI2Const`, `sBuildSwap`, `chainSel` in that file), a static quote of one branch
is a guess about hardware you cannot see; the prediction is only as good as naming which mode the draw is in.
**Second: make the lever's prediction DIRECTIONAL and large enough that one boot is decisive.** "A multiplicative
lane is a global darkening; a positional/filter lane is band-shaped; an empty axis moves nothing" distinguishes
all three outcomes in a single frame-locked pair, whereas a prediction whose magnitude sits near the run-to-run
noise floor costs two boots and returns an argument. A refuted lever that moves the frame a lot and one that moves
it not at all are *different answers* — the first says the reference is elsewhere, the second says the axis is
empty — and neither needs a second measurement to be believed.

## "Same bytes?" needs four channels, the same frame, and a look at what the counter *also* saw

3DS-6's iter-170 unit asked the last question the register work left: are the two arms even handing the GPU the
same texels? The answer came back clean — every shared content is byte-identical per channel, and the two
packers turn out to be the same code (`c3d_tile_order` ≡ `sTileOrder`, `c3d_rgba_to_abgr` ≡ `rgba_to_abgr`) —
so both the texel value and the "channel lane" hypotheses die on one boot pair. Three things made that decisive
rather than suggestive, and they generalize:

**Print a channel VECTOR, not a scalar.** A single rolling checksum would have "passed" here while a channel
permutation — exactly the failure mode the finding named — stayed invisible. Four sums cost four register adds
per texel and turn "the bytes match" into "the bytes match *and so does which of rgba sits in which PICA lane*".

**Read both arms at the same frame.** The first attempt let a readiness timeout stop the arms at frames 60 and
61; their texture populations differed and any diff would have been a diff of *timing*, not of code. The 3DS
instrument family already locks the capture frame for exactly this reason — the census must ride the same lock,
or it measures something else.

**Read the count, not only the verdict.** The unit's question was answered ("identical"), but the same lines
carried a bigger number nobody had asked about: the native arm creates **24 more distinct world textures** than
the reference at the same locked frame. A hypothesis-closing instrument that only reports its verdict throws
away the population it had to build to answer anything. When a census prints `n` as well as `sum`, the count is
free and it can re-open a question the whole iteration family had assumed away — here, whether the two arms
even draw the same scene.

### iter 171 — two instruments, two populations, and a hypothesis manufactured out of the difference

iter 170 closed the texel VALUE and the channel LANE, then read a 36-vs-28 distinct-content gap between the
arms as "the arms do not agree on which world textures are live", i.e. a scene-content question. One line in
code both arms run refutes it: `[gbitex]` at `CTextureLoader__LoadTexture`'s `if (loadBitmap || loadPalette)`
branch (`src/PR/tengine/textload.c:431-441`) logs a hash of the *portable* identity (format, dims, bitmap/
palette index, first 4 bytes of each block — never the cart POINTER, which differs between arms) plus a
cumulative FNV, on the engine's own DECISION rather than on either arm's consumption of it. Measured on one
frame-locked pair (`warp 2000`, frame 300): B's 751 lines are byte-equal to A's at every position, token AND
hash, and the `MEM frame=` heartbeats agree exactly (both arms at `i=46/1120/2200/3280/4360` for frames
0/60/120/180/240). Same sections, same order, ~18 texture changes per frame. The residual is shading, and
iter 170 §4's scene-mismatch reading is withdrawn.

Three transferable rules, all cheap:

1. **Two counters over two different events cannot be compared.** `[nattx]` counts engine texture-change
   events; `[gbitx]` counts Fast3D uploads, which are a *subset* (an interpreter texture-cache hit uploads
   nothing, and a natively drawn section never reaches the interpreter at all). Their difference measures the
   instruments, not the renderer. Put a census at the **deciding** code when you want to compare arms.
2. **Keep the cumulative hash, not only the verdict.** `h` agreeing at 751 checkpoints is what says "nothing
   was skipped early and re-joined later"; a count would have passed on a reordered stream.
3. **"The capture is frame N" does not mean "the run ended at frame N".** The guest keeps rendering until the
   harness kills it, so any *total* in this log family is wall-clock noise — A logged 881 lines against B's
   4733 while capturing the same frame. Lock the comparison at frame boundaries (`MEM frame=` heartbeats),
   never at the end of the log. This is the same trap as iter 170's frames-60-and-61 attempt, one level down.

## An instrument behind an empty-population early return cannot measure the arm that draws nothing (iter 172)

The `natfogref` line — the reference arm's own per-vertex/per-draw fog split — lived for eleven iterations inside
`c3d_census_report`, whose first statement is `if (!s_cen.draws) return;`. Arm A (`native 0`) stages no native
draw, so the line could never print on the only arm where it describes the **whole frame**; every reading of it
came from arm B, where the reference is left with the eight cmds the mask does not claim. Moving one call to the
frame boundary (`c3d_fogref_report`) turned an assumption into a measurement: on the same frame (`warp 2000`,
frame 300) the reference fogs **3 of its 15 world draws per-draw** while the native planner takes that branch
**0 times in 32**, and

* the three are enumerable — `[gbreffog]` prints lane + the decision's own predicates + the combiner id, and they
  decode to `G_CC_ROB_LIGHTED_TEXTURE` (native `cc=13`) on `blend=1 at=1/192`, i.e. **the translucent instances of
  one combiner**, while the same combiner's opaque instance is per-vertex on both arms;
* the mechanism is already documented elsewhere in this port: the reference's `alphaUsesShade` is the literal
  "`SHADER_INPUT_1` appears in the effective alpha pipe" test, and `gfx_pc` numbers the pipes separately, so the
  alpha pipe's `INPUT_1` is **PRIMITIVE**, not SHADE. It therefore drops to a flat factor *and* reads `shade.a`
  where the N64 reads `PRIM.a` — **the reference is the approximating arm**, and the native arm is faithful on
  both substitutions.

Two rules, both cheap:

1. **A census behind a `!population` return is a census for one arm only.** Check what the diagnostic is gated
   on before quoting it as "the other arm's choice" — an empty-population guard is invisible in a log where the
   line simply never appears.
2. **When two arms' counts disagree, print the PREDICATES, not more counts.** `au`/`ash` (reference) and `au`/`as`
   (native) on one line each located a divergence that four iterations of population arithmetic could not; the
   named predicate pair also says *which* of the two rules to change, and in which direction.
3. **A parity residual can be the reference's documented approximation.** Before spending a lever on matching it,
   check whether the N64 semantics are on your side: here they are, so the parity-maximising move is to *emulate*
   the approximation (both substitutions at once, since each half alone was measured inert).

### 3DS-6 iter 173 — when emulating the other arm's approximation, gate the lever twice

Item 3 above ("emulate the approximation, both substitutions at once") was **measured and refuted**: the union
lever (`nativefogref 1` = the reference's flat fog lane, verbatim, plus `nativeaprimshade 1`) engaged on exactly
the draws it was meant to claim — the frame-locked census went `natfogc perdraw 0 → 4 of 32`, with the two named
`cc=13` draws showing `fog=2` — and moved `mae` by **+0.0136** (`6.0475 → 6.0611`), i.e. nothing, in the *wrong*
direction. Detail: `docs/gbi-free/findings/3ds6-the-reference-fog-lane-can-be-mirrored-and-it-moves-no-pixel.md`.

The reusable part is the two-sided validation, because one side alone is indistinguishable from a bug:

1. **Prove the lever ENGAGED, from a counter, not from the code path.** A rule-difference that changes no pixel
   and a lever that never fired produce the same `mae`. The census (`perdraw 0 → 4`, the per-draw `fog=2` line)
   is what turns "the frame did not move" into a statement about the renderer.
2. **Prove the difference was large enough to observe.** Emulating another implementation's approximation only
   pays if the approximation's *magnitude* is material on that population. Here a small translucent instance spans
   almost no fog distance, so the per-draw average equals the per-vertex factor it replaced: the rules differ, the
   values agree. **Print a magnitude beside the decision** (the fog-factor spread, not just the lane) or you will
   keep re-testing a difference that cannot exist numerically.
3. **A refuted lever is still a result and belongs in the record with its counter**, because "the fog lane cannot
   own this residual" is what retires a branch of the hunt — the same value an empty region in a census has.

### 3DS-6 iter 174 — the magnitude was printed; it refuted iter 173's *reason* while confirming its *conclusion*

iter 173's item 2 asked for a magnitude beside the decision, and named the one to print: the per-draw fog
factor's **spread** (`max f − min f` over the draw's vertices). It was implemented (it falls out of the running
mean that lane already computes, so the census is free and inert) and read. Detail:
`docs/gbi-free/findings/3ds6-the-per-draw-fog-ramp-is-real-and-the-lane-touches-0-88-percent-of-the-frame.md`.

What it said, in one boot:

```
natfogspread f=300 perdraw=4 le1=1 le4=0 le16=0 le32=0 gt32=3 max=255
natfogd ord=3 alpha=127 spread= 72 nv=48     <- mid weight, 28 % of range
        ord=4 alpha=117 spread=123 nv=96     <- mid weight, 48 % of range
        ord=28 alpha=128 spread=255 nv=6     <- mid weight, FULL range
        ord=32 alpha=  0 spread=  0 nv=6     <- the only sub-1/255 draw is fog-free
```

1. **Both of iter 173's readings of "the frame did not move" were wrong, and it needed the one number that was
   absent.** iter 173 §2 guessed "a small translucent instance spans almost no fog distance, so the per-draw
   average equals the per-vertex factor it replaced". Measured: the ramp is 72/123/255 of the full factor range at
   ~50 % fog weight — the values emphatically do *not* agree. The conclusion (the lane is not the residual) still
   holds, for a completely different reason (§2 below). **A null has more than one possible mechanism, so the
   counter that distinguishes them is part of the refutation, not an optional extra.**
2. **A wide parameter ramp is not a wide image ramp.** The lane's whole on-screen effect is `diff_pct 0.8792 %`
   (843 px in two top-row cells, 2.7 luma per changed sample). The same boot's `bandd` lines explain why:
   those draws sit far outside the panel (`nx=1.84..4.98`, `-0.24..10.18`). **Print the population's SCREEN
   extent beside its parameter extent, or a ramp in a parameter reads as a ramp in the image and you rank a
   lever by its deltas instead of by its pixels.**
3. **A sub-threshold bucket is not evidence of neutrality when its only occupant is degenerate.** `le1=1` looked
   like "one draw where the lane is safe"; it was the `alpha=0` draw, where no factor exists to lose. Classify a
   bucket by whether the mechanism is *engaged* inside it, not by the bucket's width.
   (Vault: `30-architecture/patterns/a-census-on-the-arm-where-the-feature-is-disabled-measures-the-disable-not-the-population.md`.)
4. **Rank by `Δmae ÷ changed-samples`, computed from captures you already have.** No boot was needed to turn
   `6.0611 vs 6.0475` into "843 px at 2.7 luma": re-scoring the two existing PPMs against *each other* is the
   effect size of the lever, where scoring each against the reference only gives its distance to the answer.

### 3DS-6 iter 175 — a partition region has no owner until a census is scoped to its rect, and one draw family can wear four regional costumes

1. **A residual region named in a partition table has no owner until a census is scoped to its exact rect.** The
   loop had four named regions (`stripe`/`interior`/`topband`/`botband`) and a per-draw owner census (`bandc`/
   `bandd`), and had spent ~40 iterations attributing "the band's owners". But `bandc` selected on
   `|NDC view-vertical| >= 0.72`, which reaches `capture_x < 33.6` — **34 % of the stripe's `[0, 96)` width and
   none of its middle** — so the stripe's actual owners (mats 2/5/6/8/9/16) had never been printed. Scope the
   census to the **region rect in the partition's own space (capture px)**, not to an NDC component that only
   approximates it; an NDC threshold chosen for one band silently under-covers every other region.
2. **One draw family can wear four regional costumes — check the combiner class before believing a "region
   mechanism".** The stripe's owners are all `cc=12`/`cc=13`, byte-identical to the interior's and both bands'
   owners. So the residual is **one whole-world shading mechanism** seen through four regions whose optics differ
   only by how much fog/contrast each integrates, **not** four regional defects. The consequence is decisive for
   the programme: any lever must be tried **frame-wide on the `cc=12/13` chain**, and per-region tuning is dead.
   Before naming a region's mechanism, print that region's combiner population and diff it against the others'.
3. **Scope your attribution tool's flags, not just its main table.** `ppm_ab.py --owner-loser` builds its overdraw
   split from `owner_loser_split()`, which — unlike `owner_stats()` — never calls `owner_cell_in_scope`, so it
   ignored `--owner-rect` and printed the **frame-wide** coplanar/viewmodel pairs (`mat 10`→`mat 11`:98,
   `mat 31`) as if they were the stripe's. A rect that scopes one table and not its neighbour is a trap: read
   which tables honour the scope before quoting any of them.
4. **A single-probe outlier is a probe-window bleed until proven otherwise.** mat 31's `+38` residual at one
   lattice cell was the viewmodel's edge entering the ±2 px window around a cell at the rect's bottom border —
   its `ndc (-1.93..-0.63)` is the viewmodel's place, not the stripe's. Report a probe's geometry beside its
   residual or a boundary bleed reads as a mechanism.

### Rules from the chain-selection census (iter 178)

1. **Print a new census field at the point it is computed, at least once.** The first cut of `ref=` passed the
   planner's FLAG (`s_cycle_2cyc`, 0/1) where the function declared a cycle COUNT (`ncyc < 2`), so the guard fired
   on every draw and the field read `ref=0` — a perfectly legal reading for `env`, and therefore invisible. The
   one-line staging print (`refstage i=1 cc=12 ref=0 n=24 ncyc=2`) beside the raw selector row is what turned it
   into a two-boot fix instead of an iteration of wrong conclusions.
2. **A per-draw difference is not a defect until the VALUE side is checked.** The reference's `env/envC/envS`
   chain is chosen per BATCH, so the same `cc=12` combiner realizes through two different chains in one frame —
   which looks exactly like a state bug. It cannot be one, because `envC` is only reachable through the very
   `i2Varies` test that makes folding a constant lossless. Before levering "the two arms pick different state per
   draw", state the predicate that makes the two choices agree.
3. **A census field may not be narrower than its name.** `natdraw … unsup=0` counted only constant-register
   COLLISIONS, never the `C3D_S_UNSUP -> shade` substitution, which fires on 100 % of `cc=12` band-owner draws. Add
   the new number beside the old one (`sub=`) and leave the old one's meaning untouched, so recorded artifacts stay
   comparable and the distinction becomes visible from here on.

## iter 179 — a "value" comparison is the wrong shape when only one arm reads the register

The named NEXT from iter 178 was "compare `c3d_stage_const`'s folded constant against the value the reference
actually loads for the same stage". Written that way it is a trap, and the trap is worth naming because this loop
has now fallen into the same family three times (iter 177's wrong chain model, iter 178's count-vs-flag parameter):
**a comparison presupposes two sides.** The reference loads *nothing* into that register for the band-owner
combiner — `recConst` never runs on that pipe, `stageConst` is written white and is never read, and the value
arrives through the interpolated primary sample instead. So the naive comparison produces `ff000000` vs
`ffffffff`, a difference that looks exactly like a residual, is reported by any tool that just prints two words,
and cannot reach a single pixel.

1. **Split "what is read" from "what is in it", per arm.** `tools/cc_const_compare.py --const-values` asks the
   native plan which halves of the constant register it reads and the reference's own operand decode which halves
   it reads, then compares only those. Result: every READ half is bit-identical; the only differing halves are
   halves neither arm reads (native fills an unused half from the other pipe's class — `0x000000` for a black
   prim — while the reference leaves white). One tool change, no boot, and the last value lever inside iter 176's
   two-file bound is retired.
2. **A lane only one implementation has is still worth instrumenting, but it is a question about that
   implementation alone.** Once the reference turned out to read no constant here, "is `c3d_stage_const` right?"
   became answerable from the native side: it folds the per-draw register, and the register's provenance is the
   display list's own emit site (`s_turokSecPrim` is written by the `gDPSetPrimColor` wrappers and copied into the
   material at `src/PR/tengine/geometry.c:761`), which is the same `rdp.prim_color` the interpreter folds.
3. **Record the unreachable difference, loudly, in the artifact.** An unread half that differs will be
   rediscovered by the next reader as "the two arms disagree" — printing it as `UNUSED half differs: rgb` costs one
   line and prevents a repeated investigation.

### iter 181 — count a lever's population before you score it (`nativepoint`, `nativemip`)

The per-draw sampler filter was built exactly as iter 180 §5 asked (bind-site `C3D_TexSetFilter` keyed on
`TGFX_MF_TEX_POINT`, behind the default-off `nativepoint` key) and produced a frame **byte-identical** to the
standing native arm. The reason was in a dump that had been printed for three iterations: the same boot's
`ownmat` line prints `pt=%d`, and all 32 world materials read `pt=0` — `TGFX_MF_TEX_POINT` is published by
exactly one site in the tree (the HUD 2-D staging, `src/PR/tengine/onscrn.c:3675`), so no world section can ever
arm the lever. And the GL leg closes the question rather than leaving it open: `tgfx_gl.c` keys on the same bit
and realises the same frames at 0.95 mae, so the reference's world draws are bilinear on both legs and the
create-time `GPU_LINEAR` already matches them. The other member of the sampling family, the LOD ceiling, was then
measured for real (`nativemip 1`: `mae 6.0475 → 5.9146`, `bad_pct 27.3875 → 26.5135`) — real, but 2.2 % of the
residual.

Three transferable rules: (1) **an inert lever is not a neutral lever** — `mae unchanged` only means "this axis
does not own the residual" if the axis was exercised; check the population first, and report "inert (population
0)" as its own verdict. (2) The population question is usually answerable from an existing debug line, offline —
this one was, and reading it that way cost nothing. (3) A harness that guards against "A == B means the mask did
nothing" also needs "B == the standing B means the *lever* did nothing": `tools/ralph_3ds_ab.sh` now takes
`--baseline-b <md5>` and prints `★ LEVER INERT` when the arm reproduces it.

### iter 182 — ask what RELATIONSHIP the residual is in, and split it by band first

Twenty-five iterations of 3DS-6 ablated one axis at a time — combiner rule, chain selector, stage constant,
prim/env register, shade lane, fog lane, texedge, mip range, per-draw filter, half-texel uv — and every one came
back inert or worth ~1–2 %. The blind spot was structural: nothing in the record claimed the residual was **one**
mechanism, so each lever was being asked to explain the whole of `mae 6.0475` while owning at most a fraction of
it. A band split answered it in one instrument (`tools/ppm_scale_split.py`, no boot, no renderer change):

* a 17×17 low-pass of both arms is an **affine pair at gain 0.830 with `r² 0.887`** — 44 % of the raw mae, one
  pure coarse contrast deficit, i.e. a per-vertex mix lane (fog or shade) and not a sampling question at all;
* the remaining 56 % is fine detail the arms **do not share**: `luma − box(r=3)` correlation **0.222**, sd ratio
  0.751, and a ±4 px shift search that removes **0.0 %**. That kills both predictors of the sampling family
  (a filter/LOD/uv change preserves the fine pattern) and of the position family (a projection/zoom error is a
  shift) in two numbers;
* and a frame-wide affine between these two arms reads `slope 0.69, r² 0.63` — between the two bands, describing
  neither. **Fit a gain on the band that carries it.**

Three rules worth carrying: (1) **name the shape before ablating the axis** — position / resampling / content
are mutually exclusive, each is computable from the pair you already have, and the answer redirects the whole
queue. (2) **Every discriminator needs a self-test that reaches all of its verdicts.** The first cut of this
tool's `--selftest` FAILED two of three cases: it compared a low-band shift mae against the *raw* mae (so a pure
blur scored as a 93.7 % "shift win") and it built the `RESAMPLING` control out of *white* detail, which a second
blur necessarily changes into a different image. A control must be an input for which the property under test can
hold. (3) A "content" verdict is an *instrumented* claim, not a shrug: it says the next comparison has to be
per-draw **binding** (which content each arm binds to draw N), which is precisely what two whole-cache censuses
never compared.

### iter 186 — an exhaustive native census against a *capped* reference window manufactures "reference-only" hashes

The 3DS-6 binding diff compares two independent loaders by a bytes-only content hash (FNV-1a-64 over decoded
RGBA32). Before reading any "different content" verdict out of it, two checks are load-bearing:

1. **Prove the hash is actually shared, by finding an exact cross-arm match.** Zero matches can mean "the two
   loaders decode the same source differently" (a hash never agrees) OR "they genuinely bind different content";
   the two are indistinguishable without a positive control. Here six hashes match exactly (two world, four
   weapon) — that positive control is what licenses reading the *unequal* ones as different content. A
   bytes-only FNV is a fair identity **iff** at least one pair agrees; a key hash (folding source format, as the
   native `th=` does) is never comparable across loaders that received different metadata.
2. **Both censuses must be exhaustive, or the cap looks like an absent binding.** The reference `[gbdraw]`
   window is capped at 24 draws (`gfx_citro3d.cpp:2011`); the native census was capped at 15 until this
   iteration. Comparing an uncapped set to a capped one yields "reference-only" hashes that are really just
   beyond the cap. Cap the two arms at the *same* boundary, or make both exhaustive, before diffing.

And a coverage caveat that turns a population diff into a per-surface one: a native census that counts draws
whose triangles are all off-panel (`fullyOut`) includes bindings the reference's per-triangle clip never emits,
so partition by panel coverage before calling a population difference a substitution.

### iter 187 — partition a population before pricing it, and compare *ordered sequences*, not sets

Iter 186 had a correct multiset (6 native-only / 3 reference-only world hashes) it could not act on, because 13
of 32 native draws cannot produce a fragment. One return bit (`IN_PANEL` from the coverage walk the aggregate
already computed) plus one per-draw line (`natcov`, record-time, carrying `pan=` beside `thb`) split the
population, and the ambiguity evaporated: **3 of the 6 native-only hashes were merely off-panel** (exonerated —
the reference's per-triangle clip never emits them) and **3 were bound to on-screen draws** the reference does
not share. Two habits made the turn cheap and trustworthy:

1. **Prove the census is complete before reading its rows as a set.** The reference's per-draw print is capped
   at 24 lines/frame (`gfx_citro3d.cpp:2011`) and frame 300 recorded exactly 23 cmds, so "23 rows" is the tell
   that *looks* complete in either direction. Cross-checking against an independent uncapped counter
   (`natfogref … of N fast3d cmds`) took seconds and is the difference between a set and a truncated sample
   (vault: `30-architecture/patterns/a-capped-diagnostic-print-is-not-the-event-count.md`).
2. **Diff the ordered sequences, not just the sets.** "Three contents in, three out" could be read as three
   random wrong bindings. Lining the two first-appearance sequences up shows a *single bijection that preserves
   position*, with the two shared contents in the same slots — which excludes the entire binding-order family
   (latched-texture lag, stale handle, off-by-one in the texture-event seam) in one line of arithmetic, because
   any of those permutes the reference's contents instead of replacing them. A permutation test costs nothing
   and is the strongest cheap discriminator between "wrong order" and "wrong content".

And one that closes the *sources* question rather than leaving it as an alternative: the engine-side texture-
change census (`[gbitex]`, `src/PR/tengine/textload.c:439`) is code **both** arms run, so identical token
streams across the two boots (753 tokens here) prove the arms walked the same sections and the same texture
set/bitmap/palette sequence. That converts "different content bound" from "maybe they drew different geometry"
into "the same event produced two different bound contents" — which is a far smaller space.

## Price a difference before you name it: a uniform ratio across four channels is GEOMETRY (iter 188)

Iter 186/187 could only say two arms bound *different* contents (a hash proves differentness, never *how*).
The instant the four per-channel byte sums were printed **on the same line as the hash**, the fork "same image
through a different quantiser vs a different image" turned out to be a third thing neither arm could express:
**the same image at a different number of texels** (32x42 = 1344 vs 32x32 = 1024). The tell is a single
arithmetic property — the sums scale by the *texel-count* ratio in every channel, and in the alpha channel the
ratio is exact (`255*1344 / 255*1024 = 1.3125`) when both textures are fully opaque, while the per-texel means
agree to ~1 %. Anyone reading a "different content" verdict should ask for the price next, because the price
tells you which of the three it is:

- per-texel means equal, sums ratio = count ratio ⇒ **dimension/decode geometry** (look for a height)
- per-texel means equal, count equal ⇒ the same image, and the residual is not the texture at all
- per-texel means differ materially ⇒ a genuinely different image; go to the source-address question

Two supporting rules, both paid for here:

1. **Put the price and the identity on ONE line, where both exist.** Iter 187's sums were on the upload line
   (no identity) and its identity on the draw line (no sums) — a join that can only be done by hand and cannot
   be verified. One extra field per line replaced an entire experiment.
2. **Establish the currency with a control that must cancel.** Two *shared* draws whose dims and all four sums
   match exactly is what licenses reading the three that differ; without them a 1.31 ratio could just as well be
   an artefact of encoding order or of the instrument's scale.
3. **A non-power-of-two height can only come from a byte-span derivation.** When one arm shows `h=42` and the
   engine's own format struct holds only width/height *shifts* (`romstruc.h`), the height was invented by the
   arm that divides bytes by a line size — name that site (here `gfx_pc.cpp` `tex_size_bytes / line_size`)
   before suspecting the engine's data.

## Find the constant, not the formula: `h=42` was a hard-coded `gsDPLoadBlock(1372)` in a mip DL (iter 189)

Iter 188 proved the two arms upload the same engine texture event at different *texel counts* and named the only
site that could invent a non-power-of-two height: the interpreter's `size_bytes / line_size` quotient. Iter 189
added the import-state census `[gbimp]` (per `import_texture` call: `tile/ft/lod/fmt/siz/tsiz/orig/size/line/`
`tline/tw/th`, all under `debug 1`) and one device boot closed it — and the answer was neither of the two branches
iter 188 had offered (over-read past the block, or "the engine's height is not what it says").

The span is **2746 bytes**, and 2746 is a *constant*, not a computation:

- `src/PR/tengine/dlists.c:65` — `gsDPLoadBlock(G_TX_LOADTILE, 0, 0, 1372, 0)` inside `mip_map_dl[]`, a
  precompiled display list the engine runs for `TEXTURE_FORMAT_MM16RGBA`
  (`src/PR/tengine/textload.c:556`, with `gSPTexture(..., 5, ...)` at `:604-607` setting max LOD 5).
- `port/fast3d/gfx_pc.cpp:2771` — `orig_size_bytes = (lrs + 1) << rdp.texture_to_load.siz >> 1`; with
  `siz = 2` (`src/PR/tengine/u64inc/gbi.h:361-363`) that is `1373 * 2 = 2746` B, which is the **base level + five mip levels** laid
  contiguously in TMEM (343 words = 2744 B from the DL's own TMEM offsets `0/256/320/336/340/342`).
- `port/fast3d/gfx_pc.cpp:2106` — `tex_height[i] = tex_size_bytes / line_size` = `2746 / 64` = **42 rows**, so the
  RGBA16 importer reads `42 * 64 = 2688` of those bytes and paints rows 32…41 with mip data (picture-like rows,
  which is why iter 188's subtraction looked image-like).

Three things generalize:

1. **A non-power-of-two height is proof that the height was invented, and it names the lane.** On this one frame
   the reference uploaded four of them (`42, 22, 20, 11`); the engine's format struct holds only
   `1 << m_WidthShift` / `1 << m_HeightShift` (`src/PR/tengine/textload.c:239-240`). Any byte-span quotient is
   only a dimension when the load is exactly one level.
2. **When a measured span matches no legal dimension, grep the DISPLAY LISTS for a literal.** No arithmetic over
   the engine's declared dimensions can produce 1372 — it is baked into a precompiled DL. The C emitters
   (`gDPLoadTextureBlock` / `_4b` in `textload.c`) are not the whole story for every format.
3. **The same texture's other tile is the control.** 23 base-level imports read `32 x 42` while the 23 matching
   `tile=1` imports of the *same* textures read `32 x 32` — because that path takes the
   `!loaded_texture.addr` catch-all, which uses `rdp.texture_tile[tile].height` (`gfx_pc.cpp:1352-1357`). The
   correct value was present in the same frame, one line away: the bug is the quotient, not missing information.

Two instrument rules were paid for in the same boot, and both had already cost a boot each to discover:

- **Gate a creation-time probe on identity, never on the capture frame.** A texture is created at its *first
  bind* and the address cache serves every later frame, so a `renderFrame == capture_frame` gate prints nothing
  and reads as "the probe never ran". All 96 lines were `f == 1`.
- **On the 3DS, `fprintf(stderr)` is not the trace channel from a C++ TU.** Any TU that includes `<cstdio>` gets
  newlib's `stderr` macro, which does not carry the boot.log redirect installed by the port's
  `extern void *stderr` seam (`port/src/stderr_3ds.c`); the census compiled, ran, and logged zero lines while its
  neighbour `[gbitx]` logged normally. Use `plat3dsBootLog` (`port/include/turok_port.h:38`, defined at
  `port/src/sys_3ds.c:126`) — the *channel*, not the condition, was the defect.

**Consequence for 3DS-6:** the "three-way texture substitution" of iter 187 is retracted as a *native* defect.
The native arm decodes the engine's declared `32 x 32`; the reference compresses it into 76 % of its V extent and
fills the rest with mip rows. The pair's `mae 6.0475` is pricing a dimension mismatch, so the next unit is a
reference-side height fix (prefer the tile's declared height, fall back to the span quotient) with an A/A check on
both platforms before any sampler question is re-opened.

## Prefer the tile's declared height, not the load span — and make the repair provably inert (iter 190)

Iter 189 named the fix (prefer `rdp.texture_tile[tile].height` over `size_bytes / line_size`), and iter 190 shipped
it narrowly enough that it cannot move a normal texture. The whole change is one helper,
`port/fast3d/gfx_pc.cpp:1042` `tex_span_height()`, used at the two places the same quotient was derived:
`import_texture_rgba16` (`port/fast3d/gfx_pc.cpp:1082`, the upload dimensions) and the per-draw `tex_height[i]`
(`port/fast3d/gfx_pc.cpp:2141`, the shader's `v / tex_height[t]` divisor at `:2332`/`:2340`).

- **The gate is a data invariant, not a config flag:** return the declared tile height **only** when the span
  quotient is *non-power-of-two* (the signature of a multi-level load — no `1 << m_HeightShift` format can produce
  one, `src/PR/tengine/textload.c:239-240`) **and** the declared height is a clean POT. Every one-level 16b import
  returns the identical old value; every non-16b import is untouched (the guard is `siz == G_IM_SIZ_16b`). That is
  what makes it safe to land on the *reference* arm.
- **The census proves the override fires, without a second boot.** `[gbimp]` already prints the render tile's
  declared `th`, so the same arm-A boot that validated the fix answers "does `h_tile == 32`?": the mip lanes read
  `size=2746 line=2746 tline=64 tw=32 th=32` ⇒ span 42 (non-POT), tile 32 (POT) ⇒ the helper returns 32 on all 96
  rows' `size=2746` lanes. The control lane (`size=2048`, `line=64`) already yields 32 and stays 32.
- **Gate the platform, not the concept.** This repairs the 3DS Fast3D arm (the one 3DS-6 measures against) and is
  `PLATFORM_3DS`-gated, so the PC ground truth is byte-identical by construction — a device-side decode repair
  should not move every PC golden. Verify the PC side with a `-fsyntax-only` compile of the file before the 3DS
  build, not a full `golden_ab.sh`.
- **Do not bundle formats the census does not cover.** Iter 189 also saw non-POT heights `22, 20, 11`; those are
  other importers (CI4/CI8/32b) with no `siz == 2` census row here. Extending the same non-POT guard to them is a
  separate, evidence-first unit — bundling them would trade a provable fix for a guess.

Result: `VERDICT: BOOT_OK` on the device gate, `frame_capture.ppm` still renders (7,396 distinct colours), and the
next unit is the honest parity `mae` on the standing A/B pair now that the reference no longer uploads a 32×42 mip
pyramid as a texture.

## Equalize the suspected cause, then re-measure: a repair can be its own ablation (iter 191)

Iter 189/190 established that the reference arm uploaded a mip pyramid as a 32×42 texture, repaired it, and
predicted the parity number would finally price shading. Iter 191 ran the A/B and the prediction failed:
`mae 6.0475 → 6.0923`. That is not a setback — it is the cheapest possible elimination, and it should have been
the *first* move.

- **A repair of one arm is a natural experiment.** Post-fix A is a different oracle (`a1541468` vs `d1faf4ce`),
  B is unchanged (`9a9100fa`), and the repaired reference's own `[gbdraw]` census shows the substitution
  **gone**: 0 occurrences of the three arm-A-only hashes, and `915/610/1220` of the three arm-B hashes with
  iter 188's exact channel sums. Both arms now upload identical textures — and the metric did not move. A
  residual that survives equalization of its suspected cause is not owned by that cause.
- **Distinguish "the repair altered contrast" from "the residual is a contrast loss."** `pre-fix A vs post-fix
  A` is AC-neutral (`--by-grad` ratio 0.999…1.064 over 22.2 % of moved pixels), while `A vs B` is a
  luma-dependent, sign-flipping contrast loss (`--by-luma` `+8.44 … −44.19` through a pivot near luma 65). So
  the repair re-sampled content without losing contrast; the deficit belongs to the other arm's render stage.
- **A repaired oracle invalidates old rows.** Never score a new arm-B capture against a stored old arm-A
  capture: the reference's md5 changed, so the pre-fix `mae` is not the number this build produces. Record the
  A md5 in the same row as the `mae` (the AB tool already does) and re-run the pair, not half of it.
- **Keep identity in the census.** `thb=` (content hash) + per-channel sums is what makes "the substitution is
  gone" a counted fact instead of an assertion — three hashes at 0 and three at 915/610/1220 in one boot.
  An identity field costs nothing and turns a two-arm argument into a one-boot read.
- **State the region whenever you quote a `sdB/sdA` shape.** The same pair's ratio is *flat* on the viewmodel
  band (iter 144 retired the filter family there) and *falls* with gradient on the whole frame — the
  sampling/filter signature per `tools/ppm_ab.py`'s own definition. Both are true; neither generalizes.

Next unit: hold the texture constant (now true) and map *which texel each arm reads* at identical screen
positions for one shared on-panel content — a texel-offset map names sampling coordinates, identical reads with
different output name combiner/TEV/fog.

## A lever that is inert by clamping says nothing about a magnitude: retire it (iter 193)

The near band's residual looked like a fog *amount* error: `nativefog 0` restores the band's mean to within
`+0.1` luma of the reference, and the original `nativefogscale 85` arm had shown "the band is unchanged". Both
readings are wrong, and a single 4× arm shows why.

- **Take the lever past the clamp before quoting it as neutral.** `c3d_fog_factor` is
  `clamp(zw*fm + fo, 0, 255)/255`. Multiplying the pre-clamp value by 0.85 leaves every saturated vertex at
  the clamp, so an "unchanged" region may be *pinned*, not *insensitive*. `nativefogscale 25` answers it
  cleanly: the band is **bit-identical** (`0/16 000` px, `max|Δ| = 0`) while the same constant moves **56.8 %**
  of the frame. Inside `(0, 1020)` the lever acts; outside it, it cannot. A null from a clamped lever is
  evidence about a *pin*, never about a magnitude — and it retires the lever for that region.
- **Separate "the stage is wrong" from "the stage's amount is wrong" by ablation *and* scale.** Ablating the
  stage (`nativefog 0`) fixed the band's **bias** (`+6.24 → +1.33`) and left two thirds of its **detail**
  deficit (`6.71` vs `11.87`). So the band carries a fog bias *over* a contrast loss the fog does not own —
  and the contrast loss is the bigger, frame-wide term (iter 191's `B ≈ 0.71·A + 21`). Chasing the fog would
  have optimised 1/6 of the frame's smaller term.
- **A pinned per-vertex factor across a whole draw points at the interpolant, not the formula.** With the
  formula verified term-for-term against the reference, a clamp-saturated *interpolated* value means one
  vertex is poisoning the lane — the classic behind-camera (`w ≤ 0`) vertex, which the reference clips away
  and the native arm hands to the PICA unclipped. The cheap discriminator is not a constant but the existing
  per-draw lane (`fog_mode = 2`), which cannot be poisoned by one vertex.
- **Record the region's detail statistic with the bias.** `mean` and `mae` disagreed here for three
  iterations: removing fog moved the mean by 5 luma and the `mae` by 1. A local-gradient number on the same
  region is what turned "the band is fog" into "the band is a bias over a contrast loss".

Next unit: `nativeshade 1` on the standing arm, scored by `--by-grad` plus the band's local-detail measure —
either outcome names an owner for the contrast term (`TGFX_CC_*`'s light term vs `c3d_plan_build`'s stage
select for the LIGHTED family).

## An ablation prices the lane's SOURCE; split the population by the branch that feeds it before attributing it

`nativeshade 1` whites out a shader's shade lane **after** the lit/unlit branch, so on a frame where 7 of the
band's 11 draws are unlit (their shade is the baked vertex colour, not lighting) the ablation's effect is
dominated by the *source bytes*, not the lighting formula. The measured ratio (`native 0.76×` of the
texture-only arm where the reference reaches `0.89×`) was read for an iteration as "the lit lane
under-modulates"; the population census that came with the shade-input line — `natshade lit=4 of 32`, and those
four being exactly the `vm=1` draws — is what makes the difference visible. **Before attributing an ablation's
effect to a mechanism, count how many of the affected draws actually execute the branch the mechanism lives
in; a lane forced to a constant on N draws whose feeding branch differs prices N different sources.**

## Recompute the other side's formula on the *same* inputs and publish `dmax`/`ndiff`

Where two legs compute the same quantity by different arithmetic — here the interpreter's `int` accumulator
that truncates each light's contribution toward zero (`r += intensity * col`) against the shader's float
accumulate-and-clamp- once — the cheapest retirement of "it is the arithmetic" is not an ablation and not a
mean: it is one line per draw carrying **`dmax` (worst per-channel difference) and `ndiff` (vertices off by a
whole unit)**, computed on the identical stored inputs. `dmax = 1, ndiff = 0` retires the term outright *and*
records its sign and size (`≤ ndir` LSB, one-sided), which a mean cannot: `ref` and `shd` differing by
`0.0011` looks the same whether it is a rounding or a systematic bias. Print the inputs on the same line
(`nrm`, `i0`, `amb`, `L0C`, `L0K`) so "same inputs" is a measured claim, not an assumption — a degenerate mean
normal would have moved the suspect to the attribute decode in the same boot.

## 3DS-7a — the dynamic transport is the mesh transport with a float vertex source (iter 282)

On the record/replay Citro3D backend a per-frame **dynamic** draw needs no second renderer: expand the
float list into the same 10-float VBO layout the retained mesh writes, call the same
`c3d_native_stage_mat` (the plan/material/light-set freeze at the record-time marker), and queue the same
`NATF_WORLD` cmd — replay then has one path and the draw keeps DL stream order and per-eye correctness for
free. What has to be *checked* rather than assumed is the uv unit: Turok's sky stages the raw 10.5 texcoord
from the GBI fan, identical to a world section's `TGfxVtxN64.s`, so the existing
`tex_scale*(w/pw)+half-texel-bias+quantiser` serves both. What must NOT be assumed is the primitive: the
native replay draw is fixed at `GPU_TRIANGLES`, so a strip/quad/line list is a different transport shape and
its seam must stay unsupported (the stub's `(void)` becomes an explicit refusal) until it has its own
expansion. Measured: control arm reproduces the standing B md5 exactly, the S6 arm differs (transport ran)
and paints a sky (top-band luma 61.4 vs 60.2, 0 % black), whole-frame `mae 6.09 → 6.99` — a recorded
residual, not a blocked step, because this phase's gate is "transport exists + carries a measured row".
Finding: `docs/gbi-free/findings/3ds7a-the-dynamic-transport-is-the-mesh-transport-with-a-float-vertex-source.md`.

## 3DS-7b — a seam that stages the primitive an existing transport takes is a capability BIT (iter 283)

S8 (particles) and S9 (fx swoosh) needed **no transport**: both stage `TGFX_PRIM_TRIS`
(`particle.c:3030` = one 6-vert quad per particle under a per-particle LOAD matrix; `fx.c:847` = the
ribbon after its per-rung matrices are baked to world space), which is exactly what 3DS-7a's
`tgfx_draw_dyn_mvp` already accepts — so the code change is two `return 1` cases in
`tgfx_native_seam_supported()`. **Check the seam's own staging call's `prim` argument before writing any
transport code**; the urge to build "a particle path" is the mistake here. The measurement lesson is the
bigger one: on a backend where the A/B tool can only toggle the WHOLE native mask, one `A vs B` row
measures the whole native path, so a seam is attributed with a **control-B run of the same scene with
that seam's bit removed** — S8's control-B `cd0f233f` vs its seam-B `1db11100` (`mae 3.4190`, `bad 7.26 %`)
in two spatially-clustered blobs proves the draw entered the frame (an inert lever reproduces the control
md5); a frame-wide shading shift would instead have implicated the material plan. A seam's on-device
residual here inherits the parked 3DS-6 material residual (a particle is a translucent alpha-blended
depth-tested draw), so it is recorded, not chased: the phase gate is "transport exists + a measured row".
Finding: `docs/gbi-free/findings/3ds7b-particles-and-fx-ride-the-tris-dynamic-transport.md`.

## 3DS-7d — a seam that covers 0.5 % of the frame must be scored on its own footprint, not the frame's `mae` (iter 284)

The automap is `gspL3DEX` lines: each segment is a screen-space quad of width `1.5 + wd/2` N64 px,
expanded by the interpreter's own `gfx_sp_line3d` formula. The native transport
(`tgfx_draw_dyn_mvp`'s `TGFX_PRIM_LINES` branch → `c3d_expand_lines` → the shared `c3d_dyn_submit`
as a MONO-transform 2-D draw) reproduces it **exactly** on the device: on the map's own 498 pixels
the two arms are byte-identical (`mae 0.0`, `max_delta 0`), while the row's whole-frame `mae 8.803`
is the standing 3DS-6 world-shading residual (`mae 8.849` off-footprint). Whole-frame `mae` could
never have shown that — the seam is 0.5 % of the pixels and the residual owns the rest.

Three reusable pieces came out of it:

1. **A scene-lever instrument for a HID-less harness.** The device runs inject no input, so the map
   could not be opened at all. `turok.cfg forcemap 1` holds `MapToggle` in `CTMove__UpdateMap`
   (scene state only, never a render detail) and is set for **both** arms, so it cannot bias the
   diff. The map's footprint then comes from diffing two boots of the SAME arm (`forcemap 1` vs
   `0`): 498 px in a 193x122 bbox at 2.12 % fill — the thin-line signature, not a panel and not zero.
2. **Prove "both scopes", do not assume it.** `DoDrawMap` stages one LINES batch per matrix scope
   (`mMap`: region edges + player/enemy markers; `mIdent`: the compass). A single `QUEUED` line
   would be a half-transport. The boot log must show a per-frame PAIR with different segment counts
   (`segs=2` player marker + `segs=6` compass, later `segs=17` + `segs=6`).
3. **A preset is not reusable just because the names rhyme.** The map's reference render mode is
   `G_RM_AA_XLU_LINE`, whose net effect is "cut out at 0.19, then write the survivors OPAQUE".
   PICA's `TEX_EDGE_NODEPTH` is the HW-confirmed `0xC0` foliage cutout and does **not** force alpha
   to 1 — reusing it discards the map's dim regions (map.c authors opacity down to 75). Hence
   `TGFX_RM_TEX_EDGE_OPAQUE_NODEPTH`, realized in both backends in the same change
   (`tgfx_gl.c` cutout/no-blend; `tgfx_c3d.c` `at_ref 0x30` = `0.19*255` + blend off).

Also fixed a latent guard bug this seam exposed: `tgfx_draw_dyn_mvp` refused `nv < 3`, which
silently dropped a legal **single-segment** (2-vertex) LINES batch — the one primitive whose
minimum is a pair.

Finding: `docs/gbi-free/findings/3ds7d-the-automap-transport-is-pixel-exact-on-device-and-the-map-footprint-is-the-instrument.md`.

## 3DS-7e — pick the parameter value that removes the OTHER seams' residual from the measurement (iter 285)

The screen tint (S13) needed no new transport: `tgfx_native_stage_tint`
(`port/src/tgfx_common.c:820`) already stages a 4-vertex `TGFX_PRIM_QUADS_NDC` quad through the
`tgfx_draw_dyn_mvp` consumer 3DS-7c built, with a material (`TGFX_CC_PRIMITIVE` +
`TGFX_RM_PASS_CLD_SURF_2D`) whose C3D plan already existed. The landing was one `case` in
`tgfx_native_seam_supported()` plus a scene lever, because the device arm had no way to produce a
tint: `TUROK_QA_TINT` is `getenv`-based and `getenv` is NULL on 3DS. `turok.cfg forcetint r,g,b,a`
(`port/src/config.c`, consumed at `src/PR/tengine/tengine.c:1727` beside the env hook) is that
lever, alpha 0 = inert.

Two methodology pieces, both reusable:

1. **Choose the value that isolates the seam.** Forcing the tint at **alpha 255** makes it replace
   the frame instead of blending over it, so the A/B stops measuring the parked 3DS-6 world-shading
   residual and starts measuring the fill's coverage and colour. Measured: whole-frame `mae 0.6928`,
   but **outside the HUD bbox 93 941 px are byte-identical (`mae 0.0000`)** and every edge
   row/column pixel is tint-red in both arms (3840/3840) — full-panel coverage, matching the
   interpreter's broadening of a full-screen `gDPScisFillRectangle` to the whole output. The entire
   residual is the 2 059-px HUD box: S10's placement/AA, not S13.
2. **When the fallback renders the same picture, pixel equality is not attribution.** S13's unmigrated
   path is the GBI fill, and measured here the two arms are identical on the tint's surface — so the
   row's attribution comes from the POPULATION/ORDERING log: `[tgfx3ds] native dyn QUEUED nv=6
   mat=76 cc=25 2d` once per frame, emitted before the HUD glyph batches, and replayed as
   `[c3d] replay native idx=2 cmd=3 verts=6 flags=00000004` (`NATF_2D`) between the world draws
   (`idx=1`) and the HUD (`idx=3`). That ordering is the acceptance clause "staged at its DL marker,
   under the HUD, not appended at end-of-frame (the iter-127 trap)" — proved, not assumed.

Finding: `docs/gbi-free/findings/3ds7e-the-tint-is-exact-on-its-own-footprint-and-under-the-hud.md`.

## 3DS-7f — the gate is a truth claim, not a build step (iter 286)

After 3DS-7a..7e the C3D backend owned a transport for eleven of fourteen seams. The last three
needed **no new transport**: **S4** records projection/viewport/scissor/clear and its draw-time
consumer is the already-written `tgfx_draw_mesh_mvp` (the clear applicator is gated on
`tgfx_frame_owned()`, correctly 0 while Fast3D owns the frame); **S12** is the CPU region-graph ray
(`Sun__NativeOpacity`), and the only reason it was withheld — "the sky arm it describes must be
native first" — was satisfied by 3DS-7a; **S14** is S4+S10+S6 and nothing in the game consults the
bit. So the whole change is three `case` labels in `tgfx_native_seam_supported()`
(`port/src/tgfx_c3d.c`); `tgfx_native_draw_supported()` already returned
`tgfx_native_seam_supported(TGFX_SEAM_S2)` = 1 and needed no re-point.

**Measured, not assumed:** `tools/ralph_3ds_ab.sh --mask all` on the standard guest arm (`warp 2000`,
frame 300) — both arms `BOOT_OK`, row 14:53Z in `docs/gbi-free/ab/AB-3DS.md`, `mae 6.9673 / bad_pct 29.48 %`.
The attribution is the same-day control family sharing arm-A md5 `a1541468`: world-only `s1..s7`
`mae 6.0923`, world+sky `s1..s7,s6` `mae 6.9948`, `all` `6.9673` — the all-seam frame lands **on** the
sky row, so the newly-enabled seams add no measurable residual; the whole delta is the parked
3DS-6 world-shading residual that the sky/HUD surface. That is 3DS-7f's definition of done (every
transport exists, each carries a row), not a parity pass.

**Lesson for the next GBI-removal port:** classify each seam as *needs-a-new-GPU-transport* vs
*record-only* vs *CPU-only* vs *composition*. Only the first is work; the others are capability
claims, and leaving them at 0 makes a "native everything" arm silently measure a hybrid. Even then,
pay for the device row — the control comparison (world-only / +sky / all) is what proves the newly
enabled seams are inert rather than hidden in the residual.

Detail: [findings/3ds7f-the-last-three-capability-bits-need-no-new-transport.md](findings/3ds7f-the-last-three-capability-bits-need-no-new-transport.md).

## iter 287 — P5 is a COMPILE-TIME gate, the unit is the FILE, and the A/B needs a positive control at that frame

Phase 5 is "delete the GBI from the game path", and the runtime mask cannot do it — the mask is what keeps
the reference arm alive. So the delete is `TUROK_GBI_DL` (`port/include/turok_port.h`, defined
**unconditionally**: an undefined macro reads as `0` in `#if`, which would silently delete the *N64's only
renderer*), default `1` so every existing instrument still works, passed through both build systems.

`fx.c` (S9) is the pilot and it taught the shape of every remaining file: **an emit block has a decision
half and an emit half, and the native path usually depends on the decision half.** `CFxSystem__Draw`'s
prologue emits the FX render/combine mode *and* sets `current_render_mode`/`current_combine_mode`, which
`FxSwooshNative` copies straight into the native material (`fx.c:917-918`) — gating the whole prologue would
have changed the material to whatever the last world section left behind, with no compile error and no
visual alarm in a dark frame. Converted: keep the assignments, drop the emits, keep
`CTextureLoader__InvalidateTextureCache()`.

And the measurement lesson, which is the reason this iteration is worth more than its one file: the
"equivalence" run has to be at a frame where the seam owns pixels, and the cheapest way to know that is
**the seam's own census plus a positive control**. `TUROK_NATIVE_FXLOG` printed `verts=0` for warp 6000
frames 190-240 — so the previous turns' `fx6000 @ 200/240` captures were byte-identical for the *wrong*
reason (no live ribbon). `verts>0` starts at frame 170; at frame 175 `TUROK_NATIVE_FXTINT=1` moves
`mae 513.9` (the control), and only then does `TUROK_GBI_DL=1` vs `=0` reading `mae 0 (0)` mean anything.

Two rules for the rest of P5: (1) convert file by file in increasing risk (`particle.c`, `map.c`, `sun.c`,
the 2-D leaves, then `onscrn.c`, `geometry.c`, `tengine.c`/`scene.c`), never a seam at a time; (2) a
declined native path under `TUROK_GBI_DL=0` must draw **nothing** and say so in a comment at the gate site —
a P5 hole has to be a visible TODO, never a hidden dependency on Fast3D.

Detail: [findings/p5-the-gbi-delete-is-a-compile-time-gate-and-one-file-proves-the-method.md](findings/p5-the-gbi-delete-is-a-compile-time-gate-and-one-file-proves-the-method.md).

## iter 288 — P5 file 2 (`textload.c`, S2): an emit block with no decision half, and compiling BOTH gate values

`textload.c` is the easy conversion class `fx.c` was not: the decision (`loadBitmap || loadPalette`) is the
engine's own and is already shared (cache statics + the native decode); everything from `tileU` down is the RDP
upload only, and the native material takes its tile scale from the same `MultU/MultV` (`geometry.c:842-853`).
Gate the per-format `gDPLoadTextureBlock*` switch, the MM16RGBA mip-map `gSPDisplayList`, the `else gDPPipeSync`
and the trailing `gSPTexture`; keep the `CIndexedSet__Destruct` calls.

The trap worth carrying to the next 12 files: **a compile-time gate can absorb a closing brace.** The first cut
started the `#if` at the top of the emit half, which swallowed the `}` of `if (loadBitmap || loadPalette)` (its
`{` is outside the gate) — gate=1 compiled, gate=0 died with `expected declaration or statement at end of input`
at EOF. So **always compile both values**; a default-value build says nothing about the deletion. Start each
`#if` at a self-contained construct (a `switch`, a call group) whose braces are all inside it.

Verification got cheaper and stronger: a **deletion carries its own positive control**. Two binaries
(`TUROK_GBI_DL=1` vs `=0`), `GFX=egl`, f0/t0, 640x480: `TUROK_NATIVE=all` at w0@120 and w6000@120 both
`mae 0.00 / AE 0` (byte-identical — neutral where the native path draws the textures), while the arm the
deletion touches, `TUROK_NATIVE=0` at w0@120, moves `mae 48.11` between the two builds (textured 362 KB PNG vs
untextured 108 KB PNG). The third row is what proves the first two are not two copies of the same empty frame
(vault: `30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`).
Use `FxSwooshNative`'s tint lever only when a file's native path is invisible in every reachable frame; for a
plain emit deletion the differential arm is free.

Detail: [findings/p5-the-gbi-delete-is-a-compile-time-gate-and-one-file-proves-the-method.md](findings/p5-the-gbi-delete-is-a-compile-time-gate-and-one-file-proves-the-method.md).

## iter 289 — P5 file 3 (`particle.c`, S8): the emit that is also an INPUT, and the isolated-TU control

`particle.c` is a third conversion class: **an emit that is also an input to the native path**. `gSPMatrix`
at the top of `CParticle__Draw` writes the interpreter's live MP, and the S2 marker replays *with that live MP*
(`gfx_pc.cpp` `case G_NOOP`) — so gating it away would leave every particle at the previous object's matrix on
both arms, with no compile error and nothing visibly attached to this file. Keep it (and the `gDPNoOpTag`
marker) ungated; gate the rest: the system prologue/epilogue (pipe sync, dithers, cycle type,
`gSPClearGeometryMode`) and per particle `gSPTextureL`/`gDPSetEnvColor`/`gSPVertex`/`gDPSetPrimColor`/
`gSP2Triangles` — each recomputed by the native material from the same locals, which is the test for
"deletable". Computations that happen to live inside an emit block (the `mf_particle_facescreen` matrix builds)
stay outside the `#if`.

For causality, don't settle for the whole-tree pair (`textload.c`/`fx.c` are gated in both binaries anyway).
Build an **isolated-TU arm**: copy the `=1` object dir, recompile the single TU with `-DTUROK_GBI_DL=0`, relink
`obj/*.o`. On `pflame` (w6000 f64 — the S8-owning scene): whole tree `all`-arm `mae 0 / AE 0`; **particle.c-only**
at `TUROK_NATIVE=0` `mae 0.99 / AE 55` (the emits were live); particle.c-only at `TUROK_NATIVE=all` `0 / 0`.

The trap: the first isolated build wrote the object to `/tmp/tr_iso/particle.o` while the link consumed
`/tmp/tr_iso/obj/*.o`, so the "test" binary was byte-identical to the reference and both arms read `mae 0` —
an equivalence between a binary and itself. **`cmp` the isolated binary against the reference (must DIFFER)
before reading any number**, and write the object where the link glob actually looks. Also compile the ARM
`=0` object explicitly: the 3DS make keys objects by path, not by defines, so a stale `.o` hides a brace
error in the `=0` arm (PC `=0` whole-tree build + a hand-compiled ARM `=0` object + emu `BOOT_OK` this turn).

Detail: [findings/p5-the-gbi-delete-is-a-compile-time-gate-and-one-file-proves-the-method.md](findings/p5-the-gbi-delete-is-a-compile-time-gate-and-one-file-proves-the-method.md).

## iter 290 — P5 file 4 (`map.c`, S11): the MVP authority is a PROJECTION load, and the census that caught a vacuous golden scene

The automap's dynamic batches replay at their NOOP markers under the interpreter's **live MP**, which this file
sets with three matrix loads — `gSPMatrix(&mtx_map, G_MTX_PROJECTION)` in `CEngineApp__DrawMap` and two
`G_MTX_MODELVIEW` loads (`mMap`, `mIdent`) inside `DoDrawMap`, one per staging scope. **All three stay
ungated**: the modelview ones are the particle.c "emit that is also an INPUT"; the projection one is the same
hazard one level up (gate it and every map batch replays under the world's leftover projection). No native
material compensates — `MapNativeFlush` hard-codes its combine/render mode precisely because the map writes its
DL by hand. Everything else goes: the `DrawMap` prologue (`map.c:303-318`) and, at macro level, the
`gSPVertex`/`gSPLine3D` branches of `MAP_VTX`/`MAP_LINE`.

Measured with the isolated-TU control (`GFX=egl`, warp 0 frame 200, `turok.cfg forcemap 1`): `TUROK_NATIVE=0`
gate1-vs-gate0 **AE=2058 px / mae 0.706** (the emits painted the whole overlay), gate0 with the native seam off
draws **nothing** (the named hole is visible, not silent), `TUROK_NATIVE=all` gate1-vs-gate0 **AE=0 / mae 0.00**.
S11 parity on a frame that really contains the map: `mae 0.722`, visible coverage **0.0000 %** — PASS.

★ **The instrument found a defect in the harness, not just in the file.** The `map` scene
(`map|200|240|TUROK_FAKEINPUT=10`) contains **no automap**: the frame stages 31 dynamic draws and none is a
`TGFX_PRIM_LINES` batch, so every `map` A/B row recorded so far (including the PC `mae 0.82` quoted in the
3DS-7d box) was measuring the world. Force the overlay (`forcemap 1`) and the two scopes appear on every frame
(`nv=34`, `nv=12`, ortho `w=32`). The lesson generalises: a thin overlay owns <1 % of the frame, so whole-frame
`mae` cannot tell present from absent — census the scene at its capture frame, or force the feature and require
the frame to move. Re-pointing the golden row is open work
(`findings/the-golden-map-scene-does-not-contain-the-map.md`); next files in risk order: `sun.c` (S12) →
`pause.c` 2-D leaves → `onscrn.c` (S10) → `geometry.c` (S2) → `tengine.c`/`scene.c` (S4/S5).

## iter 291 — P5 file 5 (`sun.c`, S12): the block the port can never reach, and why the honest evidence is not a capture

`CSun__ReadZDepth`'s z-readback display list (`sun.c:409-441`) is the N64's colour-image redirect + `G_CYC_COPY`
texrect that copies an 8x1 z-block into `m_DepthData`. On the port it is unreachable **twice**: the S12 native arm
returns before it (`sun.c:371-387`, CPU ray via `Sun__NativeOpacity`) and the Fast3D arm returns before it too
(`sun.c:391-404` — Fast3D does not honour the redirect, so the readback would paint a black 8x1 rectangle into the
real frame buffer; the port marks the samples far instead). So its `#if TUROK_GBI_DL` conversion is neutral by
**reachability**, and the evidence is the pair of checks that would falsify the opposite claim rather than a pixel
A/B: `gcc -E` shows 5330 → 5299 preprocessed lines (the 33 emit lines really go), and the object file is
**byte-identical at both gate values on both targets** (PC 7392 B/-O0, 6752 B/-O1; ARM `-O2` 7304 B) — the
prediction of the reachability argument, since no compiler keeps code after an unconditional `return`. Running an
A/B here and reporting `mae 0` would be an instrument reading its own input
(`30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`), which
this turn deliberately did not do. `CTextureLoader__InvalidateTextureCache()` stays outside the gate (a cache
decision), and `alignedX`/`m_DepthPos` stay ungated (state the N64 arm's `RDPComplete` reads).

**Classification table now (record it before measuring):** live emit → isolated-TU/positive-control capture
(`particle.c`, `map.c`); emit + decision half → gate only the emits (`fx.c`); emit that is also an input / MVP
authority → keep it (`particle.c`'s orientation matrix, `map.c`'s three matrix loads); **unreachable on the port →
reachability + codegen identity only (`sun.c`)**. The measurement cost differs by an order of magnitude across
these, so classify first. Promoted:
`30-architecture/patterns/a-deletion-of-unreachable-code-is-proved-by-reachability-not-pixels.md`.

**★ Trap handed to the next turn:** `pause.c`'s `CPause__InitPolygon`/`CPause__DrawBar` (the animated selection
bar, also used by `cheats.c:816` / `options.c:917`) has **no native transport** —
`COnScreen__DrawBarGraphic` is recorded as "GBI, NOT staged" in
`s10-solid-2d-fills-staged-and-the-text-parity-was-vacuous.md`. Gating it blind would delete visible pixels from
the native arm. It needs its S10 leaf transport (or an explicitly documented hole) first. Finding:
`p5-the-gbi-delete-is-a-compile-time-gate-and-one-file-proves-the-method.md` §8.

### iter 292 — `pause.c` (P5 risk order #6): the first file whose delete needs a transport first

`pause.c`'s only GBI draw (`CPause__DrawBar`, the pause/options/cheats selection bar: 8 `G_CC_SHADE`
vertices → 3×6 `gSP2Triangles`) has **no native transport**, so gating it under `TUROK_GBI_DL` would
delete visible pixels on the native arm. The prologue (`CPause__InitPolygon`: pipe sync / XLU_SURF /
cycle type / geometry mode) **is** gated — both values compile (PC `=1` 141,100 B vs `=0` 139,868 B) —
while `CGeometry__SetCombineMode` (a decision) and **both `gSPMatrix` loads** (MVP authority) stay
ungated. A `TGFX_PRIM_TRIS` stage of the identical 18 triangles was written: it records correctly
(28 bars / 150 frames, `nv=54`), **but the interpreter never replays it** (no `nv=54` in the
`TUROK_NATIVE_DYNLOG` census, no `TUROK_NATIVE_INDEXLOG` desync), so the stage was backed out rather
than ship a bar that draws nothing. Two traps banked: (1) `tgfx_native_stage_dyn` **records only** —
the `gDPNoOpTag` the stager emits *is* the draw, and a stage without its tag is a silent no-op (the
first cut forgot it and the bar vanished); (2) a direct `gDPSetRenderMode` bypasses
`CGeometry__SetRenderMode`, so the engine's `current_render_mode` is **stale** here — a native material
must name `XLU_SURF` literally (the one place the "copy the mode globals" rule is wrong). Also
confirmed the `pause` golden scene does **not** contain the bar (its A/B row is byte-identical to the
standing one, `diff_pct` included) — same vacuity class as the automap scene.
Finding: [findings/p5-pause-c-is-the-first-file-that-needs-a-transport-before-the-delete.md](findings/p5-pause-c-is-the-first-file-that-needs-a-transport-before-the-delete.md)

### iter 293 — `scene.c` (P5 #7): 38 macro sites, 2 draw emits, and why the other 36 must NOT be gated

`scene.c` is the first P5 file where the work is CLASSIFICATION rather than a sweep: of 38 `gSP*`/`gDP*`
sites only two are draw emits — the S6 sky fan (`scene.c:4362-4367`) and its staging-failure fallback
(`:4429-4436`) — and both are now under `#if TUROK_GBI_DL`. The other 36 are the interpreter's **live
state** (clip ratio, `gSPClearGeometryMode(G_FOG)`, cycle type, texture filter/persp, env colour,
geometry mode, identity matrix, pipe syncs) which the native arm still reads back at its marker
(`port/fast3d/gfx_pc.cpp:3428` hands the native draw the interpreter's live light/fog/MP). Gating a
state emit therefore silently changes the NATIVE frame while deleting no triangle — the same failure
class as `pause.c`'s direct `gDPSetRenderMode` leaving `current_render_mode` stale. State emits leave
WITH the interpreter (P5 acceptance), not before it.

Evidence: whole-tree gate 1 vs 0 at `TUROK_NATIVE=all` on `w0` = `compare -metric MAE` **0**; the same
pair at `TUROK_NATIVE=0` = **48.5/255**, i.e. the deleted fan really was the sky (the positive control
that keeps the "identical" measurement from being vacuous). ARM TU compiles at both gates (55,144 →
54,984 B; PC 5,893,540 → 5,879,736 B). Also classified as no-gate-needed: `camera.c` (projection /
persp-normalize / viewport / scissor / lookat = authority) and `mantis.c` (`gSPSetLights1` = authority).
Finding: [findings/p5-scene-c-draw-emits-are-only-the-sky-the-rest-is-state-authority.md](findings/p5-scene-c-draw-emits-are-only-the-sky-the-rest-is-state-authority.md)

### iter 294 — `geometry.c` (P5 #8): "state emit" is too coarse — derive the gateable set from the marker's read set

`geometry.c` mixes three kinds of GBI site in one file, and the split is decided by WHAT THE NATIVE MARKER
READS. The handler (`port/fast3d/gfx_pc.cpp:3428-3518`) publishes seven facts from the interpreter's live
state to every native draw: lights + lookat axes, fog colour/mul/offset, `geometry_mode & G_FOG`, the two
`other_mode_l` draw-fog bits, the cycle type from `other_mode_h`, the depth state from
`geometry_mode`+ZMODE, and the aspect. So the rule is mechanical: **gate the emits that write none of those,
leave the rest.** Here that gated 35 `gDPSetCombineMode` sites (they write `rdp.combine_mode`, never
published) while `gDPSetRenderMode` (three of the seven facts) and `gSPClearGeometryMode`/
`gSPSetGeometryMode` (`G_FOG`, `G_ZBUFFER`) stay — the same conclusion `scene.c` reached from 38 sites of
mostly state, now with the read set written down as the test instead of case-by-case judgement.

Two traps, both measured. (1) The wrapper macro must expand straight to `gDPSetCombineLERP`: a combine half
is a comma list of eight mux tokens (`lib/ultralib/include/PR/gbi.h:535`, `defs.h:137`) and only the 17-arg LERP survives an extra
macro layer — forwarding through the 3-arg `gDPSetCombineMode` (`lib/ultralib/include/PR/gbi.h:3107` is a pure forwarder) yields
"passed 17 arguments, but takes just 3", and parenthesising the halves yields the mirror-image error. (2) Run
the neutrality pair AND both positive controls in one go: gate 1 vs 0 at `TUROK_NATIVE=all` on `w0` = MAE
**0**, gate 1 vs 0 at `TUROK_NATIVE=0` = **32.6/255**, gate 1 `native=0` vs `all` = **0.91/255** — without
the second number, "0" cannot be told from two dead arms. Code really leaves the TU (PC `geometry.o`
158,720→155,844 B; ARM 23,380→21,916 B). Finding:
[findings/p5-geometry-c-the-combine-emit-is-gateable-because-the-marker-never-reads-it.md](findings/p5-geometry-c-the-combine-emit-is-gateable-because-the-marker-never-reads-it.md)

### iter 295 — `onscrn.c` (P5 #9): on the biggest file the macro count is a red herring — only two texrect emitters are the deletable quarter

`onscrn.c` holds 93 GBI sites, and it is tempting to treat it as "the big one". It is not: most of them are
the ENV/prim latch the native HUD reads back at its marker (`s_on16_env`; `on16_hash` folds the live ENV into
the precombined texels) plus the setup pass and the `TGFX_NATIVE_TAG_MASK` markers themselves. The genuinely
dead-when-native set is small and findable by the **single-caller test**: `COnScreen__Draw16BitTexture`
(`onscrn.c:3853`) and `COnScreen__Draw16BitScaledTexture` (`:3904`) each have exactly one caller, the `else`
of the native `if (on16_native_on())` branch (`:4083` / `:4128`), and `on16_native_on()` (`:3270`) is 1
deterministically when S10 is on. Gate those two bodies; leave everything else. Same rule as `scene.c`:
count live callers behind a native branch, not macro sites. Both gate values link (gate 1 unchanged — only a
`#if 1` wrapper — gate 0 builds a no-op body that `(void)`s its params). The neutrality pair + positive
control (`GFX=egl`) remains the open A/B for this file. Finding:
[findings/p5-onscrn-c-the-texrect-emitters-are-the-gateable-quarter.md](findings/p5-onscrn-c-the-texrect-emitters-are-the-gateable-quarter.md)

### iter 296 — `options.c` (P5 #10): the first gate that is not a pure delete — an emit whose STATE HALF lives in another TU

Five sites, three classes: two `gDPNoOpTag` bottom-screen markers (the native 3DS protocol itself — they
leave with the interpreter, not before it), and the `gDPPipeSync` + two `gDPSetEnvColor` of `DrawLevelKeys`
(`src/PR/tengine/options.c`). The interesting part is what gating those two would have done alone: **the
native S10 arm reads a file-local latch, not the display list.** The ENV colour is folded into the
precombined texels and into the texture cache key by `s_on16_env`/`on16_hash`
(`src/PR/tengine/onscrn.c:221`, `:3290`), and every `gDPSetEnvColor` *inside* `onscrn.c` publishes its
state through `on16_env()` on the next line (`:1537`, `:1560`, `:1609`, `:1618`, `:3193`, `:3221`, `:3837`).
`DrawLevelKeys` is the one `gDPSetEnvColor` in the game that lives in **another translation unit**, so it
could not reach the static and had no pair: under `TUROK_NATIVE=all` the level-key screen drew every icon
untinted — the locked (blue) ones as white, at `200a` promoted to `255a`. Fix: an exported state setter
(`COnScreen__Set16BitEnv`, `src/PR/tengine/onscrn.c:238`, `src/PR/tengine/onscrn.h:346`) called **ungated** at the emit
site, with the emit itself inside `#if TUROK_GBI_DL`; the Fast3D arm is byte-identical (the added call only
writes a static the native arm reads). Both gates link, PC `options.o` text 9789→9630 B, and
`TUROK_GBI_DL=0` boots and renders (`rc=0`) on both the GBI and the all-native arm. **The rule this adds:
the "is this emit deletable?" test is not "does the native path read this state?" but "does something
publish it for the native path?" — a latch that is a `static` in the emitter's own file has a file-local
blast radius by construction, and the first emit from a different TU is where it fails silently.**
Promoted to the vault as `30-architecture/patterns/a-deletable-emit-needs-a-published-state-half-not-just-a-reader.md`.
Finding: [findings/p5-options-c-the-gate-carries-a-missing-state-half-and-the-file-local-latch-is-the-seam.md](findings/p5-options-c-the-gate-carries-a-missing-state-half-and-the-file-local-latch-is-the-seam.md)

## iter 297 — P5 file 11 (`camera.c`, S4 frame setup): the frame-level emit has a reader in the INTERPRETER's own draws

`CCamera__DisplayListSetup` (`src/PR/tengine/camera.c:1068`) emits five things and mirrors *three* of them into
the native HAL from the same game-computed source (projection → `tgfx_set_projection_n64mtx`, viewport/scissor →
`tgfx_set_viewport`/`tgfx_set_scissor`, all `#ifdef PLATFORM_PORT` in the same function). By the rule the last
ten files taught, that reads as "pure emit, delete it". It is not: **gating those three at `TUROK_NATIVE=all`
moved the whole frame** (mae 44.54, bad_pct 88.6%, a wholesale viewport/projection shift), because `P5` deletes
file by file and `tengine.c`'s 74 sites are still drawing through Fast3D in this same frame — the interpreter's
*own* draws read the frame-level state, and a native mirror does nothing for them. Isolating one variable (gate
only `gSPPerspNormalize`) restores neutrality: `TUROK_NATIVE=all` gate1-vs-gate0 **mae 0.0000 / bad_pct 0.000%**,
deterministic over repeats. So `camera.c` contributes exactly one deletable emit today;
`gSPMatrix(PROJECTION)`/`gSPViewport`/`gDPSetScissor` leave with the interpreter (after `tengine.c`), and
`gSPLookAt` is the marker's live-lookat source (the `mantis.c` `gSPSetLights1` class). `gSPPerspNormalize` is
dead for a source reason, not a lucky one: it is `G_MOVEWORD(G_MW_PERSPNORM)` and `gfx_sp_moveword`
(`port/fast3d/gfx_pc.cpp:2661-2678`) handles NUMLIGHT/FOG/SEGMENT only. **Two method corrections this file
adds: (1) the read set has a second half — the interpreter's remaining draws — so frame-level emits are the LAST
removal regardless of how faithfully the native path mirrors them; (2) decide gateability by ISOLATION (gate one
emit, re-measure), not by whole-tree differencing — and never read the cross-build GBI-arm mae as a per-file
signal, since `TUROK_GBI_DL=0` is a whole-tree gate (here the GBI pair's mae 32.57 is the accumulated delete of
ten other files, non-black coverage 95.8% vs 37.9%).** Code really leaves: PC `camera.o` text 8255→8241 B, ARM
(`arm-none-eabi-gcc -O2`) 10264→10224 B. Extended the vault pattern
`30-architecture/patterns/gate-a-gbi-emit-by-what-the-native-marker-reads.md` with a dated section.
Finding: [findings/p5-camera-c-frame-level-state-has-an-interpreter-side-reader.md](findings/p5-camera-c-frame-level-state-has-an-interpreter-side-reader.md)

## iter 298 — P5 file 12 (`romstruc.c`): all 9 real emits are the marker's MP/lights — 0 deletable, and that is structural

`romstruc.c`'s 24 `gS[PD]*` hits are **9 live emits** (17 more sit inside the `#ifdef BOUNDS_HULKS` probe block,
`romstruc.c:2426-2526`, and `BOUNDS_HULKS` is commented out at `romstruc.c:51`): the simple-instance orientation
(`romstruc.c:1726`), the animated-instance orientation (`romstruc.c:8916`), the two `gSPSetLights1`
(`romstruc.c:9210` glare, `romstruc.c:9276` actor), the four `CGameObjectInstance__DoDraw` node matrices
(`romstruc.c:10435`, `romstruc.c:10441`, `romstruc.c:10453`, `romstruc.c:10459`) and the matching pop
(`romstruc.c:10497`). None is deletable, for a *source-level* reason: **the native draw transforms with the interpreter's
live MP, not with the HAL matrix stack** — `port/fast3d/gfx_pc.cpp:3524` calls `tgfx_native_replay(idx,
rsp.MP_matrix)`, `port/src/tgfx_common.c:862` hands that `mp` straight to `tgfx_draw_mesh_mvp`, and
`tgfx_native_stage(TGfxMesh, const TGfxMaterial *)` (`port/include/turok_gfx.h:544`) has **no matrix field**.
So a `gSPMatrix` in the game is not a mirror of anything; it is the only thing that puts the modelview where the
native draw reads it, and the two `gSPSetLights1` are the same on the light channel (`tgfx_native_set_lights`,
`turok_gfx.h:558`, is fed by the interpreter from the state these emits set). Measured (`TUROK_NATIVE=all`, w0
frame 120, 640x480 headless EGL): gate all 9 → **mae 0.79, 8884 px (2.89%), max_delta 158**; gate only the 4
orientation/lights → identical; gate only the 5 `DoDraw` matrices → mae 0.80, 8914 px; gate **none** of them
(the eleven earlier files only) → **mae 0.0000, AE 0**, which is the control that proves the residual is this
file's; `fxglare` with all 9 gated → mae 2.05, max_delta 227 (the light channel). The three non-zero rows agree
because the viewmodel is drawn through `CGameObjectInstance__Draw` → `DoDraw`, so either half's removal leaves it
untransformed and removing both does not double the broken area. Code really leaves: `romstruc.o` `.text`
40139 → 39435 B (all 9), 39691 (4), 39883 (5), all four PC builds rc=0. **The consequence for P5: the remaining
draw-emit set is `tengine.c` alone (74 sites), and the ~83 sites left across `tengine.c`/`romstruc.c`/`camera.c`/
`mantis.c` are all blocked by the same structure — the delete needs a transport change first (carry the MP and
the light set in the staging record and consume it at `tgfx_native_replay` instead of its `mp` argument), which
is an S3 sub-step measurable with this same gate-vs-gate A/B.** Added the vault pattern
`30-architecture/patterns/a-native-draw-that-reads-the-interpreter-state-makes-the-emits-the-transport.md`
(the other direction of `a-native-object-must-leave-the-state-its-display-list-left.md`).
Finding: [findings/p5-romstruc-c-all-nine-real-emits-are-the-markers-mp-and-lights.md](findings/p5-romstruc-c-all-nine-real-emits-are-the-markers-mp-and-lights.md)

## iter 299 — P5 file 13 (`tengine.c`): 8 of 74 sites are gateable; the frame CLEARS are the transport P5 still owes

`tengine.c`'s 74 `gS[PD]*` hits are four classes plus a cheat-only fifth, and only one is safe to delete.
**Gateable (8):** `CEngineApp__RenderTint`'s GBI body (`tengine.c:2039`-`tengine.c:2062`) — the S13 native arm
returns before it and `tgfx_native_stage_tint` builds its own material, so no `current_*_mode` it sets is read.
**Never gate, state authority (9):** `CEngineApp__SetupDraw`'s fog emits (`tengine.c:1428`, `tengine.c:1431`,
`gDPSetFogColor`), the filter/dither other-mode words, and the `rspinit_dl`/`rdpinit_dl` pushes
(`tengine.c:3131`, `tengine.c:3136`) — the marker publishes `tgfx_set_fog`/`tgfx_set_geom_fog` out of exactly
that state (`port/fast3d/gfx_pc.cpp:3468`). **Never gate, DL framing:** `gDPFullSync`/`gSPEndDisplayList`
(`tengine.c:3371`, `tengine.c:3372`, `tengine.c:3405`, `tengine.c:3406`) and `gSPSegment` (`tengine.c:917`) — the
list still exists at `TUROK_GBI_DL=0`, it is what carries the markers. **Owed transport:** the frame CLEARS
(`CEngineApp__ClearBuffers` `tengine.c:940`-`tengine.c:1013`, `CEngineApp__ClearZBuffer` `tengine.c:1047`-
`tengine.c:1056`) record their intent through S4 (`tgfx_clear_depth_rect`, `tengine.c:1037`) but
`tgfx_frame_clear_apply` (`port/src/tgfx_gl.c:636`, `port/src/tgfx_c3d.c:341`) has **no caller** — gating the
fills without wiring the executor leaves every `TUROK_GBI_DL=0` frame uninitialised. Verified object-level
(not by a two-render diff): the `.text` section at `TUROK_GBI_DL=1` is byte-identical to `HEAD`, and
`CEngineApp__RenderTint` shrinks 0x119 → 0x6a at `TUROK_GBI_DL=0`; both builds link green.
**Trap:** `golden_ab.sh --no-build --bin <sdl2 build>` returns a vacuous `mae 0.00` (the tool builds `GFX=egl`
itself, `tools/golden_ab.sh:99`); that run's report was reverted, not filed.
Finding: [findings/p5-tengine-c-the-tint-fallback-is-pure-emit-and-the-clears-are-the-transport-owed.md](findings/p5-tengine-c-the-tint-fallback-is-pure-emit-and-the-clears-are-the-transport-owed.md)


## iter 300 — P5 file 13b (`tengine.c`, complete): 3 dead emits gated by READER ENUMERATION, and the file's 4 classes closed

`tengine.c` is now fully classified and the last file in the P5 series has no unexamined site left. ~64 live
emits fall into four classes and **exactly three are deletable today**, and they are deletable for a reason
stronger than every earlier file's: **no consumer anywhere in `port/` reads the state field they write.** (1)
`CEngineApp__SetupSegments`' `gSPSegment(dlp, 0, 0x0)` (`src/PR/tengine/tengine.c:927`) writes
`segmentPointers[0] = 0` (`port/fast3d/gfx_pc.cpp:2677`) — already that array's initial value
(`port/fast3d/gfx_pc.cpp:309`, zero-initialised), and nothing in the game ever sets segment 0 (`grep -rn
gSPSegment src/PR/tengine` matches that line alone). `seg_addr`'s identity fall-through
(`port/fast3d/gfx_pc.cpp:3340`) means a zeroed segment is also the *resolution* default, so the command neither
loads nor clears anything — **this refines the iter 299 entry above, which filed `gSPSegment` as "DL framing":
it is not framing, it is a no-op.** (2)+(3) `gDPSetColorDither`/`gDPSetAlphaDither`
(`src/PR/tengine/tengine.c:1468`) write the `other_mode_h` COLORDITHER (`lib/ultralib/include/PR/gbi.h:580`,
"unsupported in HW 2.0") and ALPHADITHER (`lib/ultralib/include/PR/gbi.h:569`) fields, and every
`other_mode_h` consumer in the port masks a different field (CYCLETYPE 20-21, TEXTFILT 12-13, TEXTLUT 14-15,
TEXTDETAIL 16-17, `G_TP_PERSP`, `G_TL_LOD`); the interpreter's only *dither* hit is `G_AC_DITHER`, an
ALPHACOMPARE value. The rest stay, and the file now says why at each site: the fog emits
(`src/PR/tengine/tengine.c:1479`) are the **input** the S2 marker publishes into the native fog; the texture
filter (`src/PR/tengine/tengine.c:1450`) is read by the interpreter's remaining draws; the `rspinit_dl`/
`rdpinit_dl` pushes are the frame's initial interpreter state; **25 clear emits** stay because
`tgfx_frame_clear_apply` still has no caller; and the two `CHEATFLAG_PENANDINKMODE` blocks + the 1px letterbox
row fix (`src/PR/tengine/tengine.c:1143`) are VISCVG/XLU_SURF passes with **no native transport at all** (the
interpreter is their transport at every `TUROK_NATIVE` mask). **Method this file adds: measure a cumulative
gate by CROSS-BUILD PIXEL IDENTITY on the native arm** — `TUROK_NATIVE=all` with `TUROK_GBI_DL=1` vs `=0`,
four scenes (`w0`, `pause`, `map`, `tint`) at 640x480 headless EGL → **identical pixel signature, mae 0** on all
four — instead of trying to bisect which already-converted file moved which pixel; and never read the GBI-arm
pair as a per-file signal (here it is mae 32.6/255, which is the whole-tree delete of thirteen files, a
structurally broken configuration by construction). Code really leaves: PC `tengine.o` `.text` 39382 → 39048 B;
ARM (`arm-none-eabi-gcc -O2`, `Makefile.3ds` flags) 78052 → 77604 B; both gate values compile and link.
**The remaining P5 work is not a file — it is the DL build, and its three prerequisites are now named: wire the
frame-clear executor, add the two missing 2D presets, then delete `BuildDispList`'s emits with the two
`gSPEndDisplayList` terminators.**
Finding: [findings/p5-tengine-c-the-frame-clear-has-no-executor-and-three-emits-are-dead.md](findings/p5-tengine-c-the-frame-clear-has-no-executor-and-three-emits-are-dead.md)

## iter 301 — P5 step 1: the frame-clear executor gets its call site, ownership becomes the build flag, and the five clear fill rects go

The last finding named the endgame blocker: `tgfx_frame_clear_apply()` existed in both backends and was called
from **nowhere**, so the clear had to stay in the display list. This turn closes that, for the GL leg: the
executor is now invoked at `port/fast3d/gfx_pc.cpp:4099`, inside the existing `#ifdef PLATFORM_PORT` frame-open
block — *after* Fast3D's own colour+depth clear and *before* the frame's first draw (both halves load-bearing:
earlier and the black clear erases the fog wash; later and the wash paints over the world). And the ownership
switch is now the build flag itself: `tgfx_frame_owned()` defaults to `TUROK_GBI_DL ? 0 : 1`
(`port/src/tgfx_common.c:576`), so compiling the rects out and taking ownership of the clear are **one act** —
an env-var switch that defaults to 0 is a feature nobody can reach.
`CEngineApp__ClearBuffers`' five fill rects are gated behind `turokFrameClearFill`
(`src/PR/tengine/tengine.c:957`; sites `src/PR/tengine/tengine.c:983`, `:1026`, `:1029`, `:1037`, `:1047`), while the
`gDPSetColorImage` redirects + `gDPSetCycleType` toggles stay (stream state the frame ends in) and
`CEngineApp__ClearZBuffer`'s fill stays because it is a *different seam*: a mid-frame z reset that the port
routes to `clear_framebuffer(false,true)` (`port/fast3d/gfx_pc.cpp:3213`) for the first-person weapon, with no
native executor yet (`tgfx_clear_depth_rect` is recorded, never called) — gating it would silently delete the
weapon's z reset. **Method this step adds: prove a deletion with a CONTROL ARM, not just an identity.**
`TUROK_NATIVE=all` with `TUROK_GBI_DL=1` vs `=0` is pixel-identical on `w0`/`pause`/`map`/`tint` (mae 0.00,
AE 0, signatures equal) — but that is also what you would see if the executor did nothing and the rects were
never needed. The control is the same `=0` binary with `TUROK_NATIVE_FRAMEOWN=0`: **7.1% of the frame (21,666
px) moves, mae 6.75**, frame mean 48.34 vs 54.61 — the missing fog wash. Also: the 3DS executor
(`port/src/tgfx_c3d.c:341`) is still a stub, so `TUROK_GBI_DL=0` loses the clear on C3D — stated as a known gap,
not a silent one, since the flag defaults to 1. Code really leaves: `tengine.o` `.text` 39,382 → 38,842 B.
Both build systems now pass the flag to the PORT TUs (`tools/build_port.sh:73`, `Makefile.3ds:101`), which do
not take the game force-include, with a `TUROK_GBI_DL 1` fallback at `port/src/tgfx_common.c:556`.
Finding: [findings/p5-the-frame-clear-executor-now-has-its-call-site-and-the-rects-are-gone.md](findings/p5-the-frame-clear-executor-now-has-its-call-site-and-the-rects-are-gone.md)

## iter 302 — P5 step 2: the mid-frame depth reset becomes a staged OP (and the parity scene set turns out to be too narrow)

Step 1 left one emit in `tengine.c` deliberately un-gated: `CEngineApp__ClearZBuffer`'s fill, the z reset that puts
the first-person weapon on top of the world. It cannot be a call from the build phase (that function runs while the
display list is being built, before `gfx_run` opens the frame — vault
`30-architecture/patterns/the-command-stream-is-the-ordering-authority.md`) and it should not be a second mechanism,
so it became **one more op in the existing marker/replay list**: `TGfxNativeDraw.kind` is `TGFX_STAGE_DRAW` or
`TGFX_STAGE_DEPTH_CLEAR` (`port/src/tgfx_common.c:532`), `tgfx_native_stage_depth_clear()` (`:846`) pushes it and
`tgfx_native_replay` (`:943`) dispatches to `tgfx_clear_depth_apply()` (`port/src/tgfx_gl.c:628`). The executor copies
the INTERPRETER's operation, not the game's request: the reference arm routes that fill to
`clear_framebuffer(false, true)` (`port/fast3d/gfx_pc.cpp:3226-3229`), i.e. a full-target depth clear, so the native
arm clears the whole depth buffer too — a "more faithful" scissored rect would have poisoned every A/B diff. Gating the
fill and staging the op are one act, only when the native path owns the frame
(`src/PR/tengine/tengine.c:1087`, fill at `:1114`).
**Method this step adds:** the control arm applied to a *positional* op — `TUROK_NATIVE_NODCLEAR=1`
(`port/src/tgfx_common.c:952`) suppresses only this executor. At spawn it moves **0 px** (the weapon is over open
ground, so a depth reset cannot change a pixel *by physics*); on `TUROK_FAKEINPUT=1` walk scenes it moves
**3,102–3,666 px, all inside the weapon region x 443..568 / y 381..479** — the documented weapon-wall-clip class.
**★ And the identity is scene-limited:** `TUROK_GBI_DL=1` vs `=0` is `AE 0` on
`w0`/`w0-nohud`/`particles`/`walk0`/`walk2000` but **`AE 3888` on `walk6000`**, one 216x18 rectangle at the top
centre (game space 108x9) that the `=0` build does not draw. It is *not* this seam: disabling the staged clear
(`TUROK_NATIVE_MASKED=s4`) leaves the band, and `TUROK_NATIVE_FRAMEOWN=0` renders it pure black while `=1` shows
terrain — so an element that `=1` draws is missing from `=0` and its region shows the clear. `warp 6000` is the
boss arena, so the suspect is an arena-HUD graphic dropped by the S10 texrect gate (iter 295/296), whose parity
evidence was the `pause`/HUD scenes only. **Named next step**, with the exact reproduce command in the finding; and
`walk6000` joins the A/B scene set so the class cannot recur silently (vault:
`50-tooling/a-pixel-parity-scene-set-must-include-a-walk-and-an-arena-scene.md`). The 3DS leg still owes both clear
executors (`C3D_Clear` per band + the depth-far quad) — `tgfx_clear_depth_apply` is a documented no-op at
`port/src/tgfx_c3d.c:328`, flag defaults to 1 so no shipped build is affected.
Finding: [findings/p5-the-mid-frame-depth-reset-is-a-staged-op-and-one-scene-is-not-neutral.md](findings/p5-the-mid-frame-depth-reset-is-a-staged-op-and-one-scene-is-not-neutral.md)

## iter 303 — P5: the emit a *surviving* GBI draw consumes is state authority (`walk6000` closed: AE 3888 → 0)

Iter 302's named next step is closed, and its **inference** was wrong while its observation stands. The observation:
`TUROK_GBI_DL=1` vs `=0` differs by a perfect 216x18 rectangle at (214,62) on `TUROK_WARP=6000 TUROK_FAKEINPUT=1`
frame 180, and disabling the staged depth clear or the frame owner does not remove it — so an element the `=1` build
draws is missing from `=0`. The guessed cause (the S10 texrect *gate* in `onscrn.c`) is refuted: those two emitter
bodies are only reachable from the native branch's `else`, so they are never called in either build. The real cause is
one level down: **`CGeometry__SetCombineMode`'s emit** (`src/PR/tengine/geometry.c:216`) had been gated by
`TUROK_GBI_DL`, on the true-but-insufficient argument that *the native marker never reads the interpreter's combine
word*. `COnScreen__DrawBarGraphic` (`src/PR/tengine/onscrn.c:2544`, texrect at `:2611`) is deliberately still a raw
`gSPTextureRectangle` — its native fold renders the `PRIM→ENV` ramp flat (see the note over it, `onscrn.c:2588`) — so
it DOES read that word. With the emit gone, the bar's `G_CC_MULTIBIT_ALPHA` pair never reached `rdp.combine_mode`, its
alpha came out 0, and the boss bar vanished. The rectangle is the bar's own: `BOSS_XPOS = 160-128/2 = 96`,
fill at `BOSS_XPOS+11 = 107 → x2 = 214`; `BOSS_YPOS+15 = 31 → y2 = 62`; `BAR_HEIGHT 9 → 18 px`;
`ACTUALBAR_WIDTH 108 → 216 px` at health 100 %. Sample (320,70): `=1` `(168,128,84)` = the `PRIM (139,78,59)` →
`ENV (193,172,106)` ramp, `=0` `(0,0,0)`.
**Fix + result:** the emit is un-gated (`geometry.c:197`, now the file's LAST delete, coupled to staging the bar or to
Fast3D's unlink). Rebuilt `TUROK_GBI_DL=0 GFX=egl` → `AE 0`/`MAE 0` vs the gate-1 binary on `walk6000`, and still
`AE 0` on `w0` and `w2000`. The default build cannot move (gate 1 expands the same `gDPSetCombineLERP`), and
`tools/ralph_emu_check.sh` is `BOOT_OK`.
**Rule for the rest of P5:** classify emits by **who reads the interpreter state**, not by which seam the emitting
file belongs to. Deleting an emit whose only *migrated* consumer ignores it is safe; deleting one that a *surviving*
GBI draw consumes re-serialises the interpreter's state and silently drops that draw. The leftover GBI draw carries
its whole state set with it (the bar also needs the render mode — already ungated — and
`COnScreen__Init16BitDraw`'s `G_TF_POINT`/`G_TP_NONE`), so those are off-limits too until the bar is staged.
Finding: [findings/p5-the-combine-emit-is-state-authority-for-the-last-gbi-draw.md](findings/p5-the-combine-emit-is-state-authority-for-the-last-gbi-draw.md)

## iter 304 — P5: the last raw-GBI 2-D draw is staged (and its 200-iteration failure was a missing state half)

`COnScreen__DrawBarGraphic` (`src/PR/tengine/onscrn.c:2544`) — the health/boss/air bar — was the last
2-D consumer still drawing with a raw `gSPTextureRectangle`, and iter 303 proved why that mattered: it
*consumed* the interpreter's combine word, so `CGeometry__SetCombineMode`'s emit could not be gated
without deleting the boss bar. It is now staged, and **no new machinery was needed**: the bar is the
same two-tile `G_CC_MULTIBIT_ALPHA` pair the font uses (`src/PR/tengine/geometry.h:102-104`), so it rides
the two-unit stager written for glyphs — `onfont_tex2` (`onscrn.c:3530`) for the texture pair,
`s_on16_tex1` (`onscrn.c:326`) for the pending tile 1, and `on16_stage_uv(..., u1 = width/BAR_WIDTH)`
(`onscrn.c:3594`) for the clipped-left rect, the `u1` contract that function already documented.
Which block is which tile is read off the DL, not guessed: `_gDPLoadTextureBlock_4b` takes the TMEM
address as its 4th argument (`lib/ultralib/include/PR/gbi.h:3762`) — BarGradient parks at 256, the manual
`gDPSetTile(…, tmem 256, tile 1, …)` (`onscrn.c:2611`) re-declares that tile, and the plain
`gDPLoadTextureBlock_4b` (TMEM 0) lands GradientOverlay in tile 0; Fast3D indexes loaded images by TMEM
address (`rdp.loaded_texture[tmem]`, `port/fast3d/gfx_pc.cpp:1384`), so TEXEL0 = the coverage,
TEXEL1 = the ramp.
**★ The lesson (and the reason this took 200 iterations):** iter 95's measurement ("the fold RUNS but the
quad is flat at ~40") was correct and its *inference* was wrong — the fold was fine, the bar simply never
published its own `gDPSetPrimColor`/`gDPSetEnvColor` pair to the native latches, so a staged bar inherited
`COnScreen__Init16BitDraw`'s white ramp (`onscrn.c:3897`) instead of PRIM→ENV. Staging a draw means
publishing every DL value the folded material reads, not just the texture (same class as
`p5-options-c-the-gate-carries-a-missing-state-half-and-the-file-local-latch-is-the-seam.md`). Latched at
`onscrn.c:2575`-`2576`, the staged bar is **pixel-identical** to the texrect it replaces
(`TUROK_NATIVE=all` vs `=all TUROK_NATIVE_FONT=0` → AE 0 on `w6000` frame 120, full frame), so the whole
2-D layer is now native and pixel-exact. Gate neutrality `TUROK_GBI_DL=1` vs `=0` at `TUROK_NATIVE=all`:
`w0` AE 0; `w6000` AE 65029 with **max_delta 1/255 and 0 px >10/255** — a global ±1 LSB residual from
emits gated in earlier iterations (named, imperceptible, not this seam: the bar is staged in both arms).
3DS `tools/ralph_emu_check.sh --shot` = BOOT_OK.
Finding: [findings/p5-the-bar-is-staged-and-the-gbi-2d-layer-is-complete.md](findings/p5-the-bar-is-staged-and-the-gbi-2d-layer-is-complete.md)

## iter 305 — P5: the two emitters that were waiting on the bar (and the no-op macro that must be variadic)

The combine-mode switch and the 2-D prologue were the residue iter 303 had to *un*-gate once it measured
that `COnScreen__DrawBarGraphic`'s texrect consumed the interpreter's combine word. Iter 304 staged that
bar, so both go now — and the shape of the gate is the lesson: **gate the EMIT, keep the DECISION.**
`CGeometry__SetCombineMode` (`src/PR/tengine/geometry.c:219`) loses its ~60-case
`turokEmitCombineMode` body under `TUROK_GBI_DL=0` but keeps `current_combine_mode = mode`
(`src/PR/tengine/geometry.c:236`), because that field IS the native material's input
(`src/PR/tengine/geometry.c:916`). `COnScreen__Init16BitDraw` (`src/PR/tengine/onscrn.c:3896`) loses
`gDPPipeSync`/`G_CYC_2CYCLE`/`gDPSetEnvColor`/`gSPTexture`/`G_TT_NONE`/`G_TP_NONE`/`G_TF_POINT` but keeps
both `CGeometry__Set*Mode` calls and both native latches (`on16_env`, `s_on16_tex_point`,
`src/PR/tengine/onscrn.c:3899`).
**★ The mechanical trap:** the no-op form of `turokEmitCombineMode` **must be variadic**
(`#define turokEmitCombineMode(...) ((void)0)`). A combine half is a comma list of eight mux tokens
(`G_CC_PASS2`, `lib/ultralib/include/PR/gbi.h:535`) that only reaches `gDPSetCombineLERP`'s 17 parameters
because those commas are *separators* (`lib/ultralib/include/PR/gbi.h:3107`), so a fixed 3-parameter no-op
fails to compile ("passed 17 arguments, but takes just 3") — the same failure iter 303 saw from the other
direction when forwarding *through* `gDPSetCombineMode`.
Gate neutrality (`TUROK_NATIVE=all`, `GFX=egl` 640x480, `TUROK_GBI_DL=1` vs `=0`): **AE 0** on `w0` (f120),
`pause` (f90), `map` (f200), `tint` (f60); `w6000` (f120) `AE 65029 / mae 0.071 / max_delta 1/255 / 0 px
>10/255`, i.e. the *pre-existing* ±1 LSB residual iter 304 named (unchanged, not this seam). 3DS
`tools/ralph_emu_check.sh --shot` = BOOT_OK. `=1` arms are byte-unchanged, so no A/B instrument moved.
Finding: [findings/p5-the-last-2d-prologue-and-the-combine-emit-are-gated.md](findings/p5-the-last-2d-prologue-and-the-combine-emit-are-gated.md)

## iter 306 — P5: the C3D z-reset executor, and why a banded clear cannot be a scissored clear

The P5 note had been carrying the same 3DS gap for three turns ("`tgfx_clear_depth_apply` is a stub, so a
`TUROK_GBI_DL=0` 3DS build loses the weapon z reset"). Half of it is now closed by **plumbing, not a new
mechanism**: the record/replay backend had already solved this effect for the Fast3D path
(`gfx_dp_fill_rectangle`'s `color_image == z_buf` branch → `clear_framebuffer(false, true)` →
`gfx_citro3d_clear_framebuffer`, `port/fast3d/gfx_citro3d.cpp:4058`, recording a depth-far quad with
`c->clearDepth = true` at `:4094`), it was simply unreachable from the HAL because it is `static` in a C++
TU. The change is `extern "C" void gfx_citro3d_native_depth_clear(void)`
(`port/fast3d/gfx_citro3d.cpp:4115`) plus the executor's body (`port/src/tgfx_c3d.c:341`), gated on
`tgfx_frame_owned()` and called from the marker replay (`port/src/tgfx_common.c:955`) so the quad lands in
stream order — after the world's native draws, before the weapon's. The game's rect is unused, as on GL
(`port/src/tgfx_gl.c:628`): the reference clears the whole depth buffer for this op.
**★ The colour-band half is blocked, and the blocker is now a measurement.** `C3D_FrameBufClear` — what
`C3D_RenderTargetClear` inlines — is a `GX_MemoryFill` over the framebuffer's **backing memory**
(`arm-none-eabi-objdump --section=.text.C3D_FrameBufClear` on `framebuffer.o` from `libcitro3d.a`), so it
ignores `C3D_SetScissor` and every raster state: it is the *right* primitive for a full-target clear (and
immune to the quad-emulated-clear class) and useless for a band. Banding therefore needs either an
8-row-aligned sub-rect memory fill (the letterbox animates, so rows are not aligned) or a `QUADS_NDC` band
transport with its own device acceptance — a unit, not a one-liner. Lesson worth carrying to the next port:
**read the symbol behind a "clear" API before designing a banded clear around it.**
Verified: PC `GFX=egl` build rc=0; 3DS `tools/ralph_emu_check.sh --shot` = BOOT_OK (boot.log ends in
`[gbdraw]`, the native path live). The executor itself is unexecuted on device until a `TUROK_GBI_DL=0` +
`native all` 3DS boot with the weapon out — stated as such.
Finding: [findings/p5-the-c3d-depth-reset-has-its-executor-and-the-band-clear-cannot-be-a-scissored-clear.md](findings/p5-the-c3d-depth-reset-has-its-executor-and-the-band-clear-cannot-be-a-scissored-clear.md)

**iter 307 — two facts that shrink that remaining unit, both read out of the code rather than guessed.**
(1) `TUROK_GBI_DL=0` is a *supported* build, not an aspiration: `TUROK_GBI_DL=0 tools/build_port.sh`
→ **rc=0**, all 77 game TUs + 105 libaudio TUs compile and link with every gated emit compiled out. So the
P5 endgame no longer has a missing-symbol class to discover on PC — what is left is behavioural, and the
gate is exercised by a build flag with no source edit (`tools/build_port.sh:50`).
(2) The `QUADS_NDC` band option is **not** the risky one the note above assumes. The vault's
`30-architecture/patterns/quad-emulated-clear-inherits-the-raster-pipeline.md` is about *Fast3D's*
quad-emulated clear inheriting the **interpreter's** raster state. A native draw through `c3d_dyn_submit`
(`port/src/tgfx_c3d.c:5564`) carries its own material, its own program and re-applies depth/blend/alpha per
cmd at replay (`applyCmdState`, `port/fast3d/gfx_citro3d.cpp:2737`) — it inherits nothing. And the transport
already exists: `c3d_2d_quad`/`tgfx_2d_fill` (`port/src/tgfx_c3d.c:5692`) emits a solid, untextured
`TGFX_CC_PRIMITIVE` screen-space quad, already used by S10/S13. The band fill is that call with the band
rect expressed in the 320x240 ortho. Two preconditions are on the record so they need not be re-derived:
`tgfx_draw_dyn_mvp` returns early on a NULL `mp` (`:5623`, pass an explicit identity), and `c3d_dyn_submit`
takes its clip rect from the *stored* `s_vp`/`s_sc` (`:5596-5600`), which at frame-open still hold the
previous frame's rect.

**Generalizable lesson: before classifying a primitive as "the risky one", check WHOSE state it inherits.**
A backend whose native draws re-apply their own state per command makes an emulated-by-quad clear safe,
while an interpreter whose quads ride the live raster state makes it unsafe — same primitive, opposite
verdict, and the difference is one `applyCmdState` call site.

## iter 308 — P5 step 3: the frame-COLOUR clear was a colour seam, not a clear seam (and the effect path cleared a second target)

The depth half landed last turn; the colour half turns out not to need a primitive at all. `tgfx_frame_clear_bands`
(`port/src/tgfx_common.c:624`) returns a **single full-screen band** on every non-letterboxed frame (`:633`), and the
3DS frame owner **already** issues that exact clear — `C3D_RenderTargetClear(left, C3D_CLEAR_ALL, BK_CLEAR_COLOR,
0xFFFFFFFF)` (`port/fast3d/gfx_citro3d.cpp:3908`). So the transport is one stored value plus one consumer: a door
`gfx_citro3d_native_frame_clear_color(uint32_t rgba8)` (`:4155`) stores the fog colour, `end_frame` consumes it **once**
(`:3903`) and hands it to the clear, and `tgfx_frame_clear_apply` calls the door at **record** time
(`port/src/tgfx_c3d.c:403`, reached from `port/fast3d/gfx_pc.cpp:4099`) only when the band is the whole 320x240.
`c3d_fill5551_to_rgba8` (`port/src/tgfx_c3d.c:380`) uses the same 5→8 expansion as the GL band loop
(`port/src/tgfx_gl.c:719`-`:721`), and RGBA8 is `R<<24|G<<16|B<<8|A` (why the existing opaque black `0x000000FF`
reads as it does).
**★ The interesting defect was one call down.** `end_frame` has two render shapes; on any frame carrying a
`copy_framebuffer` op / blur sample (`useIndirect`, `:3876` — lens flare, scope, motion blur) the scene goes through
`sGameFbRT` and the clears live inside `renderEyeIndirect`, which had `0x000000FF` hard-coded **twice** (`:3813`
sGameFbRT, `:3837` eye). The stored colour would have been consumed and then dropped on precisely the cinematic/effect
frames where the fog wash is most visible. Fix: the helper takes the colour as a parameter and both call sites
(`:3906`, `:3919`) pass the once-consumed value — passing it, rather than re-reading the stored intent, is what keeps
"one intent" meaning one consumer.
**Named residual (not silent):** 2-3 band letterbox clears still do not execute on C3D — that is the `QUADS_NDC` band
unit iter 307 costed out (`port/src/tgfx_c3d.c:5720` `c3d_2d_quad`, `:5751` `tgfx_2d_fill`), not a one-liner, and it is
the next unit. Also landed here: the `forcemap` on-device instrument (`src/PR/tengine/tmove.c:7481`) stops being an
uncommitted dependency of the 3DS-7d map A/B row (`docs/gbi-free/ab/AB-3DS.md`, row 14:38Z).
Verified: PC build rc=0 (the C3D TU is not in the PC build — `tools/build_port.sh:91`); 3DS
`tools/ralph_emu_check.sh --shot` → `BOOT_OK`, run both before and after the effect-path half. Runtime-unexercised on
device under the shipped `TUROK_GBI_DL=1` (the path is inert there); a `TUROK_GBI_DL=0` + `native all` fogged-level
boot is the device acceptance still owed.
Finding: [findings/p5-the-frame-colour-clear-rides-the-target-clear-and-the-effect-path-clears-a-second-target.md](findings/p5-the-frame-colour-clear-rides-the-target-clear-and-the-effect-path-clears-a-second-target.md)

## iter 309 — P5 step 6: the letterbox band clear reuses the 2-D fill transport (and the fill path was a silent no-op)

The last named P5 transport gap — the 2-3 band letterbox clear under `TUROK_GBI_DL=0` — closed without a
new mechanism. `C3D_FrameBufClear` is a `GX_MemoryFill` over the framebuffer backing store and cannot clear
a *band* (iter 306), but a native quad re-applies its own depth/blend/alpha per command (`applyCmdState`,
`port/fast3d/gfx_citro3d.cpp:2743`) and inherits nothing, so the bands are drawn as opaque screen-space
quads through the SAME dynamic transport S10/S13 use. `tgfx_frame_clear_apply`
(`port/src/tgfx_c3d.c:391`) already splits full-screen (one band → the iter-308 colour-door) from letterbox
(2-3 bands → `c3d_stage_frame_clear_bands`, `:5785`), staged at frame-open so the quads sit in `sCmds`
before the world's first draw — the position the reference arm's fill rects occupied.

**★ The honest surprise was one call down: `tgfx_2d_fill` had been a silent NO-OP on C3D the whole time.**
`c3d_2d_quad` passed `(const float *)0` as `mp` and `tgfx_draw_dyn_mvp` returns on `!mp`
(`port/src/tgfx_c3d.c:5659`); the `QUADS_NDC` branch substitutes its own identity, so the NULL was never
needed. Fixed to pass an explicit identity (`:5757`). Nothing in the shipped build called the immediate 2-D
path (the HUD stages through `tgfx_native_stage_dyn`; `tgfx_fullscreen_tint` is a stub on C3D), so this
changes no shipped rendering — it is what lets the band clear reuse the fill. **Lesson: a HAL "contract" path
with no shipped caller rots silently; reusing it for a real feature is when the rot surfaces, and a call that
does nothing looks implemented.**

**The second lesson is per-frame state at frame-open.** `c3d_native_stage_mat` freezes the plan from the
interpreter's LIVE word, but a frame-open call still reads the PREVIOUS frame's values: `s_dp_test` (the plan
would otherwise depth-test the band against a far-cleared buffer and drop it), `s_cycle_2cyc`, and the
stored `s_vp`/`s_sc` the clip rect comes from. All three are saved / set to what the draw needs / restored
(`:5793`) — the same discipline the probe already uses (`tgfx_set_depth_state(0,0,0,0,…)` at `:5123`). The
band is opaque (alpha 255), so `PASS_CLD_SURF_2D`'s blend is a mathematical no-op (`src_alpha·1 + dst·0`).

Verified: 3DS `make -f Makefile.3ds` links; `tools/ralph_emu_check.sh --shot` → `BOOT_OK`. The band path is
inert under the shipped `TUROK_GBI_DL=1` (`tgfx_frame_owned()==0`), so this proves compile/link, not the
letterbox render — a `TUROK_GBI_DL=0` + `native all` letterboxed-cinematic boot is the remaining device
acceptance (not a transport gap). The PC build is byte-identical (the C3D TU is guarded wholly behind
`PLATFORM_3DS`, `port/src/tgfx_c3d.c:28`-`:5822`).
Finding: [findings/p5-the-letterbox-band-clear-reuses-the-2d-fill-transport.md](findings/p5-the-letterbox-band-clear-reuses-the-2d-fill-transport.md)

## iter 310 — P5 step 7: the Decompress display-list BUILD is deleted, and the isolated TU refutes the residual it "caused"

`CGeometry__Decompress` was the last place in the game that *constructs* GBI (one `Gfx` command list per
section from the poly stream). It is now gated (`src/PR/tengine/geometry.c:2491`-`:2646`), together with the
one submit that would otherwise point the interpreter at unwritten memory (`:1598`). **The gating unit is the
builder, not the reservation:** the blob's byte plan is load-bearing on both arms — `CGeometry__Morph`
rewrites a destination section's vertex array in place every frame and reaches it through block 1's
`{nVertices, vertexPtr}` header (`:2832`) — so the size pass keeps reserving `dispListSize` and the header
writes stay ungated; reclaiming the bytes is a separate deletion (same call as the `textload.c` mip DLs).

**★ The measurement is the interesting half.** The whole-tree `TUROK_GBI_DL=1` vs `=0` pair is byte-identical
on `w0` but on `w6000` reads `mae 0.0706`, `max_delta 1`, 21.2 % of pixels moved, confined to rows 0-212 —
the sky/fog gradient, i.e. exactly the shape of "the sky lost a 1-LSB term". Two controls refuted it: forcing
the native frame clear on the `=1` build (`TUROK_NATIVE_FRAMEOWN=1`) reproduces the same numbers, and the
**isolated-TU arm** (copy the `=1` obj dir, recompile only `geometry.c` at `=0`, relink — `cmp` the binary
first, it must differ) is **byte-identical** at `w6000`. The ±1 belongs to another converted file. **Lesson:
a whole-tree gate pair is an accumulated claim; attributing a residual to the file you just touched needs the
isolated TU. A ±1-LSB residual with a large spatial population at one scene is a rounding signature, not
geometry.** The positive control still works the same way: on the `TUROK_NATIVE=0` arm this file's gate alone
removes the world (`mae 45.10`, 89.8 % of the frame).

Both gate values compile (PC links as `/tmp/tr_dl1` and `/tmp/tr_dl0`; ARM `geometry.c` compiled by hand at
both: 29 868 → 27 508 B, i.e. 2 360 B of builder really gone), and `tools/ralph_emu_check.sh` on the default
build is `BOOT_OK` (reached the game loop). Remaining P5 work is the "interpreter state authority" emit class
(the `DrawSection` state words the native material / C3D plan read back), which needs a direct state
publication before a gate — then P5 acceptance.
Finding: [findings/p5-the-decompress-dl-build-is-deleted-keep-the-layout-drop-the-build.md](findings/p5-the-decompress-dl-build-is-deleted-keep-the-layout-drop-the-build.md)

## iter 311 — P5: the "state authority" label is PER WORD, not per function (and one emit pair really is the boundary)

The iter-310 hand-off called `DrawSection`'s four RDP-state words (`gDPSetPrimColor`,
`gSPSetGeometryMode`, `gDPSetAlphaCompare`, `gSPTexture`) "interpreter state authority the native
material reads back". Tracing each word to a consumer splits the set in two: **five of six have no
native reader at all** — `tex_lod` is mirrored by `TGFX_MF_NO_MIP` (derived from the texture FORMAT),
texture-off by the material's `TGFX_NULL`, prim colour by the `turokRecord*` capture plus
`m_pFormat->m_Effect`, and blend colour by nothing — while `gDPSetAlphaCompare` already has a DIRECT
publication (`s_dl_ac_thresh`). Those are gated today through one-line wrappers
(`src/PR/tengine/geometry.c:254-266`), with the capture wrappers
(`turokEmitPrimColor`/`turokEmitEnvColor`, `:110-127`) keeping their record and dropping only the
`gDPSet*`. **The geometry-mode pair stays**: its word lands in `rsp.geometry_mode`, and the native
marker handler reads `G_FOG` (`tgfx_set_geom_fog`, `port/fast3d/gfx_pc.cpp:3492`) and
`G_TEXTURE_GEN` (`rsp.lookat_enabled`, `:3470`) on BOTH arms, so deleting it needs a direct
publication into the marker path — a `gfx_pc.cpp` change, not a seam gate.

Measured: `TUROK_NATIVE=all`, `GFX=egl` 640x480, `=1` vs `=0` → `w0`/`pause`/`map`/`tint` **mae 0.0000**
(`max_delta 0`), `w6000` = the known ±1 dither (`0.0706`, 0 px > 10/255). Controls keep the pair honest:
`TUROK_NATIVE=0` `w0` `=1` vs `=0` is **mae 52.93** (the gated emits were live) and the `=0` build's
`all` vs `0` arms differ by **53.03** (it really is the native arm drawing). ARM `geometry.o` compiles at
both values (16 656 → 14 046 B text); `tools/ralph_emu_check.sh` → `BOOT_OK`.

**Lesson (the transferable half): when a hand-off says "the native side reads this word back", resolve
the word to a `file:line` before deciding.** Two of four were read back; the rest were labelled by
association with the file. The publish-or-gate decision is per WORD. Also: `pause.c`'s
`CPause__DrawBar` is the one remaining `DrawSection`-era GBI emit in both arms, and it is blocked on a
diagnosis (its staged marker is never replayed), not on the gate.
Finding: [findings/p5-the-drawsections-rdp-state-emits-are-gated-and-the-geometry-mode-boundary.md](findings/p5-the-drawsections-rdp-state-emits-are-gated-and-the-geometry-mode-boundary.md)

### P5 — the `pause` golden scene was a world frame (iter 312)

`golden_capture.sh`'s `pause` row captured frame 90, which is **before** the overlay comes up: the
stored `golden/pause.png` was byte-identical (`mae 0.0000`, 0 differing pixels) to the same frame
with no fake input, so every `pause` A/B row measured the world. Row is now `pause|200|300|`
(menu is up: `mae 15.83` vs the no-input frame) and the golden was regenerated. This **withdraws the
iter-292 inference** that `CPause__DrawBar`'s staged NOOP marker never reaches the `G_NOOP` replay —
that measurement ran on a frame with no bar in it, so nothing was falsified. On the new pose the bar
provably owns pixels (`TUROK_BARALPHA=255` vs `0`: `mae 0.81 / bad_pct 2.33 %`), so gating its emit
blind would delete them. New capture-only levers in `pause.c`: `TUROK_BARALPHA`, `TUROK_BARLOG`.
Finding: [findings/the-pause-golden-scene-was-a-world-frame.md](findings/the-pause-golden-scene-was-a-world-frame.md).
**Rule:** a scene row is a claim that the feature is on screen — prove it by capturing the scene with
and WITHOUT the input that arms the feature and requiring them to differ (`sun` and `map` are the
next two rows to check).

### P5 — the pause selection bar is a `TGFX_PRIM_TRIS` draw and it is pixel-exact (iter 313)

`pause.c` is now fully converted. `CPause__DrawBar`'s 18 `G_CC_SHADE` triangles (54 vertices) stage
through the S8/S9 particle transport (`tgfx_native_stage_dyn`, `port/src/tgfx_common.c:818`) and its
`gSPVertex`/`gSP2Triangles` body is gone under `TUROK_GBI_DL=0` (`src/PR/tengine/pause.c:2013`). The
material NAMES its state (`TGFX_CC_SHADE` + `TGFX_RM_XLU_SURF`, no texture) because the prologue sets
the render mode with a **direct** `gDPSetRenderMode`, so `current_render_mode` is stale here — the
same trap `fx.c` documents, but the opposite resolution.
**Two measurements, and both are needed.** (1) The staged draw now REPLAYS on a frame that contains
the bar — `[dyn] f=200 nv=54 … wmin=32.0`, 80 stages/run, i.e. it inherited the pause ortho, not the
world's perspective — which retires iter 292's "the marker never replays" reading (that frame had no
overlay in it). (2) The native bar is **pixel-exact** against the GBI emit: `TUROK_NATIVE=all` vs the
same arm with `TUROK_PAUSEBAR_GBI=1` is `mae 0.0000 / 0 differing px`, and the same identity holds with
`TUROK_BARALPHA=255`, where the bar owns **2.33 %** of the frame — which is what makes the equality
an agreement about pixels rather than an equality about nothing. `TUROK_GBI_DL=1` vs `=0` is likewise
`mae 0.0000` at both alphas; ref-vs-native on the scene is `mae 0.7401 / bad_pct 0.235 %`; 3DS emu gate
`BOOT_OK`. **The P5 cleanup box's remaining half is the build flag — `Fast3D` is still compiled
unconditionally (`tools/build_port.sh:88-93`, `Makefile.3ds:136`), not more per-file work.**
Finding: [findings/p5-the-pause-bar-rides-the-particle-transport-and-is-pixel-exact.md](findings/p5-the-pause-bar-rides-the-particle-transport-and-is-pixel-exact.md).
**Tooling defect found while recording that row:** `tools/golden_ab.sh --only` rewrites
`AB-REPORT.md` from scratch (a one-scene run truncated a 16-row report to 1 row and still printed
`RESULT: PASS`) — the same subset-truncation bug `tools/golden_capture.sh:78-82` already fixed for its
manifest. Refresh with `--mask all` (no `--only`) until the merge is added. Finding:
[findings/golden-ab-only-truncates-the-report.md](findings/golden-ab-only-truncates-the-report.md).

## iter 314 — P5 tooling: `--only` now MERGES the A/B report (and the defect is reproduced against `HEAD` to prove it)

`tools/golden_ab.sh --only` rewrote `docs/gbi-free/ab/AB-REPORT.md` from scratch, so a one-scene
refresh left a one-row report and still printed `RESULT: PASS` (iter 313, reproduced 16 rows → 1).
It now snapshots the existing data rows (`tools/golden_ab.sh:120-130`), writes each captured scene's
row — **including `REF-FAILED`/`NATIVE-FAILED`** — to its own file (`:177`, `:182`, `:212`), and
assembles the table in scene-table order preferring the new row and falling back to the retained one
(`:222-242`), with a footer naming every retained scene and a log line that prints the retained list
(`:244-255`). Same pattern `tools/golden_capture.sh:78-82` already had for its manifest — the repo
contained the fix, it had not been applied to the second instrument.

**Both arms measured.** Positive: `--mask all --only pause` on the current `GFX=egl` tree left all 16
rows, `pause` refreshed to `mae 0.72 / bad_pct 0.0000 %`. Negative: the identical command against
`git show HEAD:tools/golden_ab.sh` reduced the same 16-row input to 1 row and still exited 0. Two
by-products: the shipped `pause` row had been `0.88` from an **older binary** (now measured on the
tree it describes), and a merged report is a **mixed-binary** artifact unless every row is refreshed
— hence the explicit retained list rather than a single `generated:` timestamp that implies one run.

P5 cleanup's remaining half is unchanged and is the *build flag*: Fast3D is still compiled
unconditionally (`tools/build_port.sh:88-93`, `Makefile.3ds:136`), not more per-file conversion.
Finding: [findings/golden-ab-only-truncates-the-report.md](findings/golden-ab-only-truncates-the-report.md).

## iter 315 — P5: the `=0` frame carries ZERO geometry commands, so "delete the interpreter" is "delete the walker's rasteriser half"

The build-flag half of P5 was an unmeasured statement ("Fast3D is still compiled"). Before writing a
link-level switch, measure what the interpreter still DOES at `TUROK_GBI_DL=0`. The existing census
instrument answers it with no new code: `TUROK_NATIVE=all TUROK_NATIVE_DLCOUNT=1` on the `=0` binary
(`port/fast3d/gfx_pc.cpp:4212` arms it, `:4223` prints the per-opcode histogram built at `:3413`).

`w0`, `GFX=egl` 640x480, `TICK=0`, 2146 commands/frame — and **`G_VTX` 0, `G_TRI1` 0, `G_TRI2` 0,
`G_CULLDL` 0, `G_LINE3D` 0, `G_TEXRECT` 0, `G_FILLRECT` 0**. What remains is 344 `G_NOOP` native
markers plus the state words those markers read back (geometry mode 361+362, `G_MTX` 287,
`G_POPMTX` 21, `G_MOVEMEM` 6 — the lookat axes) and ~110 rdp words with no consumer at all
(`fc`/`fa`/`fb`/`f5`/`f3`/`f2`/`fd`/`ff`/`fe`/`ed`/`f7`). The live-DL control (`=1`,
`TUROK_NATIVE=0`) is 15692 commands with `04:737 b1:5038 bf:250 be:145 e4:9 f6:3`, which is what
makes the zeros a measurement rather than an absence. Pause (2421 cmds, `c0:503`) and map (2380,
`c0:429`) split the same way — the class split is a property of the build, not of the scene.

**Consequences.** (1) The 15 692 → 2 146 drop says the Fast3D *rasteriser* is already unreachable
under `=0`; excluding the interpreter from the link therefore starts with a **state-only marker
walker** (matrices + geometry mode + lookat + `G_DL`/`G_ENDDL`/`G_NOOP`), not with an audit of
`gfx_pc.cpp`'s draw path. (2) The ~110 dead rdp words are the cheapest deletion left **but they do
not block the link** — do not tick this box on them. (3) Keep the control arm: an instrument that
reports 0 because it is broken and 0 because the thing is gone look identical. The gate's own doc
block now carries the numbers (`port/include/turok_port.h:55-66`).

Finding: [findings/p5-the-gbi-dl-zero-frame-carries-no-geometry-only-state-and-markers.md](findings/p5-the-gbi-dl-zero-frame-carries-no-geometry-only-state-and-markers.md)

## iter 316 — P5: the rasteriser dispatch is a compile-time gate (`TUROK_GBI_RASTER`), and the fast3d build was never seeing the flag

Iter 315 named the next step ("a state-only marker walker"). This turn takes the first concrete slice:
define `TUROK_GBI_RASTER` from `TUROK_GBI_DL` in `port/fast3d/gfx_pc.cpp:3379-3394` and gate the
**pure-geometry opcode bodies** (`G_VTX` `:3589`, `G_TRI1` `:3630`, `G_TRI2`+`G_LINE3D` `:3641`,
`G_TRI4` `:3655`) so a `TUROK_GBI_DL=0` build's switch contains only the marker + state half. The
state setters the marker reads back (`G_MTX`/`G_POPMTX`/`G_MOVEMEM`, geometry mode,
`G_SETOTHERMODE_*`, `G_SETFOGCOLOR`, `G_NOOP`) are **not** gated — gating a state setter would change
the shading the native path derives from live `rsp`/`rdp`, the exact regression the S2 marker contract
guards against. Behaviour-neutral by construction (those opcodes are zero-frequency at `=0` per iter
315), so the win is only that the bodies leave the object.

**The trap this step caught:** the fast3d C++ TUs were compiled **without** `TUROK_GBI_DL` — only the
port C TUs got it (`tools/build_port.sh:73`). So any `#if TUROK_GBI_DL` inside `gfx_pc.cpp` would have
read the macro as 0 (undefined) and silently built the `=0` path for the *default* build. Fixed by
threading `-DTUROK_GBI_DL=$GBI_DL` into `F3D_D` (`tools/build_port.sh:89`) and
`-DTUROK_GBI_DL=$(or $(TUROK_GBI_DL),1)` into `F3D_CFLAGS` (`Makefile.3ds:104`); `make -f
Makefile.3ds -n objects` now shows `TUROK_GBI_DL=1` on the `gfx_pc.cpp` line. Both PC arms (`=1`, `=0`)
build green and boot a warp-0 frame rc=0 (`TUROK_NATIVE=all`). **Still open:** gate the rasteriser
*function definitions* so they leave the link (dispatch is gated, bodies are still linked), then the P5
acceptance "Fast3D not linked into 3DS release build" half.

Finding: [findings/p5-the-rasteriser-half-of-the-walker-is-now-a-build-gate.md](findings/p5-the-rasteriser-half-of-the-walker-is-now-a-build-gate.md)

## iter 317 — P5: the rasteriser's DEFINITIONS leave the native-only build (the unused-function census)

Iter 316 gated the rasteriser's opcode **bodies**; the functions those bodies call were still compiled
into the object, so the flag was true of the *dispatch* and false of the *code*. This turn gates the
**definitions** under the same `TUROK_GBI_RASTER` flag, and the way to find them is the finding: the build
compiles with `-w`, so `-Wunused-function` was switched back on for `gfx_pc.cpp` and read as a census of
what the `=0` build has already orphaned. It cascaded through three rounds — 26 blocks (triangle path +
the RDP texture/combine/fill family) → 11 (`gfx_generate_cc`, the shader-program/combiner cache,
`gb_material_snapshot`, `ccmux/acmux_to_string`, `gfx_texture_cache_lookup`, `import_texture` + its nine
per-format decoders) → 2 (`tile_line_or_fallback`, `tex_span_height`). Gating the triangle path is what
orphans the **shader JIT** and the **texture import** family: nothing else in a native-only frame touches
them. Measured on one TU with identical flags: `text 48114 → 19048` bytes (≈60%), reference arm unchanged
(`=1` object identical to `HEAD`'s, and the `=1` preprocessed token stream diffs empty against `HEAD`).

**★ The trap that cost the first compile: the gate macro must be defined before its first use.** The
`TUROK_GBI_DL`/`TUROK_GBI_RASTER` block sat next to `gfx_run_dl` — *after* every definition it now gates —
so `#if TUROK_GBI_RASTER` read as 0 in **both** arms; the `=0` build stayed green while the `=1` build lost
the definitions and kept the calls ("`gfx_sp_vertex` was not declared in this scope"). The block now sits at
the top of the file (`port/fast3d/gfx_pc.cpp:38-70`). **Build both arms after touching a gate; the
reference arm is the one that catches a misplaced `#if`.**

**★ Dead inputs keep an alarm.** Ten raster-state opcodes (`ed f2 f3 f5 f7 fa fc fd fe ff`, ≈110 words per
frame) are still emitted by the game at `=0` — the "dead `rdp`-state class" iter 315 named. Their cases are
now a label-only chain ending in `gfx_dead_state_word()`, one warning **per distinct opcode** rather than
per occurrence, so a live emit stays visible (absence must not read as zero) and the residual count is a
measurement. Verified: both arms boot warp 0 with `TUROK_NATIVE=all` rc=0 and produce **byte-identical**
captures (`compare -metric MAE` → `0`); against the stored `golden/w0.png` both read `mae 0.90/255` (the
same value the reference arm reads), and the `=0` arm's `pause` scene reads `mae 0.72/255`, matching the
row already in `AB-REPORT.md`. What a native-only build still needs from Fast3D is now small and named:
the state+marker half of `gfx_run_dl` plus `gfx_start_frame`/`gfx_end_frame`.

Finding: [findings/p5-the-rasteriser-definitions-leave-the-native-only-build.md](findings/p5-the-rasteriser-definitions-leave-the-native-only-build.md)
Pattern (promoted): `50-tooling/the-unused-function-warning-is-the-link-exclusion-census.md`

## iter 318 — P5: who actually emits the ten dead state words (12 live sites + a static-DL class)

Iter 317's implication said the next deletion is "the *emitters* of the ten RDP state words". This turn
censused them, and the ordering is only half-achievable. **The instrument that fails:** a `backtrace()`
inside `gfx_dead_state_word()` (`port/fast3d/gfx_pc.cpp:53-68`). All ten words print the *identical* stack
below `gfx_run_dl` (`gfx_run → turokGfxRun → osSpTaskStartGo → scSendCommand →
CEngineApp__SendGraphicsTask → CEngineApp__UpdateGAME`) because the display list was **built earlier in
the frame**: the consumer of a word cannot name its producer. **The instrument that works:** preprocess
every game TU with the exact `=0` flag set and grep the *shifted opcode constant* the GBI macros expand to
(`((unsigned int)(0x<op>) … << 24)` on a `words.w0` line), using the `# <n> "<file>"` line markers for the
site. Exhaustive, ~seconds, no build — and it correctly counts macro *expansions* (one `gDPLoadTextureBlock`
line emits four words) while ignoring commented-out and `#if`-excluded sites, which `grep gDPSet*` does not.

Result: **12 live emit sites** survive `TUROK_GBI_DL=0` — `camera.c:1165` (scissor),
`tengine.c:962/992/1078/1119` (ClearBuffers/ClearZBuffer colour-image + fill + prim colour, i.e. the frame
clear's stream state whose *rects* were already gated in iter 301), `onscrn.c:2250/2674/2979/3229/4055`
(HUD box/text tile loads + prim), `geometry.c:1774` (the S7 shadow decal's texture block). Plus the class
no flag can reach: **two of the ten observed words have no live site at all** because they are baked into
`Gfx` **arrays** in `src/PR/tengine/dlists.c` — `:44`/`:55` inside `rdpinit_dl` (submitted at
`tengine.c:3245` and `map.c:322`) and `:64-79`/`:87-100` (`mip_map_dl`/`mip_map_mirror_dl`, submitted at
`textload.c:586`/`:591`). One `mip_map_dl` submission is ~15 words, which is why the frame's ~110-word
residual is far larger than 12 sites suggest — **a word count is not a site count.**

**The trap in this set:** `rdpinit_dl`'s submission must not be gated by function name. It sits one line
after `rspinit_dl`, whose `geometry_mode` bits the native marker reads (`tengine.c:3227-3231`); `rdpinit_dl`
alone is RDP-only and dead at `=0`. Gate by *symbol*, and leave `rspinit_dl` alone.

Finding: [findings/p5-the-dead-state-words-have-two-emitter-classes.md](findings/p5-the-dead-state-words-have-two-emitter-classes.md)
Pattern (promoted, add-only): `30-architecture/patterns/a-display-list-has-producers-its-consumer-stack-cannot-name.md`

## iter 319 — P5: the frame clear's stream state is gated, and the alarm says so

Iter 318 left an ordered list; this turn does its step (1). `CEngineApp__ClearBuffers` and
`CEngineApp__ClearZBuffer` now emit neither `G_SETCIMG` (`gDPSetColorImage`) nor `G_SETFILLCOLOR`
(`gDPSetFillColor`) under `TUROK_GBI_DL=0`: one macro pair (`src/PR/tengine/tengine.c:966-971`) covers
eight sites (`:986`, `:1004`, `:1114`, `:1131` colour-image; `:992`, `:1036`, `:1046`, `:1056`, `:1120`
fill colours). The justification is the iter-318 census — both words' only consumers are
`gfx_dp_set_color_image`/`gfx_dp_set_fill_color`, whose bodies the rasteriser gate compiles out — and the
proof is the walker's own alarm: a `=0` warp-0 frame printed **10** dead-word classes before the gate
(`ed fe ff f7 fd f5 f3 f2 fa fc`) and **8** after (`ff`, `f7` gone, nothing else moved), while the frame
stayed **byte-identical** (`compare -metric AE` = 0 at 320x240 *and* 640x480, old `=0` binary vs new, same
config). The `=1` reference arm is untouched by construction and its standing A/B numbers re-measured
(`title 0.27 / w0 0.91 / w2000 0.95`, `bad_pct 0.0000` → PASS).

**What was NOT gated, and why that matters:** the letterbox 2-px correction's `gDPSetPrimColor`
(`tengine.c:1185`) — a live 2D fill with no native transport, so its `0xfa` alarm firing forever is
*information, not debt*. **The rule this turn adds to the series:** a "this is stream state the
interpreter reads" defence has an expiry condition — the consumer being compiled out — and the expiry is
*checkable*: watch an alarm class disappear while the frame's md5 holds, instead of reasoning about what
the interpreter might still use.

Finding: [findings/p5-the-frame-clears-stream-state-is-gated-and-two-alarm-classes-vanish.md](findings/p5-the-frame-clears-stream-state-is-gated-and-two-alarm-classes-vanish.md)

### P5 — the shadow decal's state pair is pure emit (iter 320)

The iter-318 census ordered "gate the 12 live emit sites". This turn took the `geometry.c` one:
`CGeometry__DrawShadow` (`src/PR/tengine/geometry.c:1816`) opened with a `gDPLoadTextureBlock` +
`gDPSetPrimColor` pair emitted on **both** arms, while the native stage (`turokNativeStageShadow()`,
`geometry.c:1751-1786`) had already rebuilt every value it carries — texture handle (`:1775`), the two
CLAMP flags (`:1774`), the prim RGBA (`:1776-1777`) and the 0x8000 texture scale (`:1781-1783`). Under
`TUROK_GBI_DL=0` its eight words had no reader at all (the `gfx_dp_set_texture_image` /
`gfx_dp_set_prim_color` bodies are inside the iter-317 `TUROK_GBI_RASTER == 0` gate), so the pair is now
behind `#if TUROK_GBI_DL` (`:1818`-`:1842`). **The `gSPMatrix` at `:1844` stays** — that is state
authority: the S7 marker reads the interpreter's *live* modelview matrix as the shadow's MP.

**The rule this turn sharpens:** an emit is deletable when (a) no consumer body survives the build flag
**and** (b) the native path rebuilds its information from the same source constants. Write that table
field-by-field; "the native draw looks the same" is not evidence, because it hides values the native
material never had (here the material deliberately sets `TGFX_MF_FOG`, which the emit never carried).

**A measurement caution worth keeping:** the warp-0 frame-120 capture is not reproducible run-to-run in
the `=0` build (two runs of the same binary differed), so a PNG diff cannot be this gate's proof — the
proof is preprocessed-text equality at `=1` (blank-line-only diff), a compiling `=0` build, and a `=0`
render (`rc=0`, centre px `(83,91,109,255)`). After the edit the surviving `=0` dead words are
`f2/f3/f5/fd` (HUD tiles + the static `mip_map*_dl` ramps), `0xed` (camera scissor, measured-blocked),
`0xfc` and `0xfe` — five named classes instead of a smear.

Finding: [findings/p5-the-shadow-decals-state-pair-is-pure-emit.md](findings/p5-the-shadow-decals-state-pair-is-pure-emit.md)

## iter 321 — P5: `onscrn.c` reaches zero emitted opcodes (the per-file finish line is a count, not a judgement)

The iter-318/320 ordering's HUD family is closed: `src/PR/tengine/onscrn.c` now emits **no RDP raster
opcode** under `TUROK_GBI_DL=0`. Five families went — the font prologue `COnScreen__InitFontDraw`
(`onscrn.c:2784`-`:2839`, keeping the two `Set*Mode` decisions, the `s_on16_tex_point` latch and
`FontType`), the three `Prepare*Font` ramp reloads (`:2868`/`:2887`/`:2903`, reload gated, `FontType`
kept), the two glyph fall-back bodies plus the static `font_texture_load_16x16_dl[]` they submit
(`:2930`/`:2985`/`:3069`), the eight text/box colour emits (`:3305`/`:3315`/`:3337`/`:3347` and
`:2268`/`:2286` — every one already published its value to `on16_env`/`on16_prim`/the staged fill's
arguments on the next line) — and a fifth class that is **dead code, not dead emit**:
`Draw16BitScrollTexture` / `Draw16BitClipTexture` (`:4124`/`:4170`) have both callers inside `#if 0`
(the compass), so gating them deletes no reachable pixel and the comment says why.

**The finish line for a file is mechanical and cheap:** `gcc -E` the file at `=0` and count the shifted
opcode constants. Before → after: `0xfd` 10→0, `0xf5` 23→0, `0xf3` 10→0, `0xf2` 13→0, `0xe6` 10→0,
`0xe4` 4→0, `0xfa` 4→0; the `=0` object shrank 47060→43040 B. The `=1` arm is then proved unchanged by
`gcc -E -P` on `HEAD` vs the tree with whitespace normalised: **0 diff lines** — a stronger statement
than a pixel A/B, and it costs seconds instead of the ten-minute capture set (so the standing
`AB-REPORT.md` rows need no re-run). Two gates close it: a `=0` build that links, and a `=0` render
(w0 f120 `rc=0`, 17130 colours). The walker's dead-word alarm goes **8 → 3** classes and the three left
are exactly the named residue: `ed` (camera scissor, measured-blocked — the S4 marker reads the
interpreter's scissor as the native view's state), `fe` (the static `rdpinit_dl` depth image) and `fc`
(`geometry.c:488`'s combine table). The static-DL class is the one a preprocessor flag cannot reach,
because those display lists are DATA; `rspinit_dl` must never be touched.

**The generalisable pairing:** a "publish-first latch" design is what makes these gates safe — when a
texture/colour emit is always followed by its `on16_*` mirror, the emit is the reference arm's copy and
the latch is the native arm's input, so removing one cannot change the other arm. And a function whose
only callers are `#if 0` is a *dead-code* gate; the same gate on a reachable function is a pixel bug, so
label which one you are doing.

Finding: [findings/p5-onscrn-c-is-gbi-free-at-zero-the-font-and-box-colour-families.md](findings/p5-onscrn-c-is-gbi-free-at-zero-the-font-and-box-colour-families.md)

## iter 322 — P5: `onscrn.c` and `scene.c` reach zero raster-state emits, and a census correction

Two files closed this turn, and one prior claim had to be corrected. iter 321 declared `onscrn.c`
"GBI-free at `TUROK_GBI_DL=0`", but its census table enumerated only `fd/f5/f3/f2/e6/e4/fa` — it
never checked `0xfb` (`G_SETENVCOLOR`) or `0xf6` (`G_FILLRECT`), so four lens-flare / weapon-select
env emits and the box's GBI fallback fill survived. This turn gated them (they are the
**publish-first latch** class: each `gDPSetEnvColor` already had its `on16_env()` twin on the next
line, and `on16_tex` folds `s_on16_env` into the precombine), plus the sky's CI4_IA env emit in
`scene.c` (the S6 sky material rebuilds `mat.env` from the same `m_LevelInfo.m_WhiteColor[]`).

The census after the change emits exactly three raster-state classes at `=0`, all named residue:
`ed` (camera scissor — measured-blocked, the S4 marker reads the interpreter scissor as native
view state), `fe`/`fc` (the static `Gfx` arrays in `dlists.c`, which are data a preprocessor flag
cannot reach), and `tengine.c`'s letterbox 2px fill + pen-and-ink cheat + fog colour (no native
transport / state authority). So **P5's file-by-file emit work is complete**; the box stays open
only on the acceptance half (Fast3D not linked into the 3DS release build), which is a
build-flag + state-only-marker-walker decision.

**The lesson worth banking:** carry the FULL opcode table, not the last finding's subset — a
census is only as strong as the opcode set it enumerates, and omitting one row produced a
"GBI-free" claim that was false for five sites. And name the publish-first latch as a reusable
pattern: a file that mirrors every state emit into a file-local native latch on the adjacent line
is trivially gateable, because the emit is the reference arm's copy and the latch is the native
arm's input.

Finding: [findings/p5-onscrn-and-scene-finish-the-raster-emit-census.md](findings/p5-onscrn-and-scene-finish-the-raster-emit-census.md)

## iter 323 — P5: the native-only build renders itself (the mask is a build default)

The `TUROK_GBI_DL=0` tree compiled the emits and the rasteriser away and then chose its renderer
at runtime by initialising `g_turok_native` to `0` — i.e. to the one path the flag deletes. A
native-only artifact booted into a loop that drew nothing, and **silence was the symptom**: the
mask was announced only when `tgfx_native_set` was called, so "the arm never ran" and "the arm ran
and drew nothing" were indistinguishable. Fixing it is two lines of build plumb plus a target, and
the measurement that matters is a *pixel identity*, not a screenshot: `TUROK_GBI_DL=0` (mask from
the `#else` default) vs `TUROK_GBI_DL=1 TUROK_NATIVE=all` at 320×240/EGL/frame 120 is **mae 0.0000,
max_delta 0** — the native-only build is the same renderer, not a lookalike.

Two traps worth carrying:

1. **The device cfg already contains `native 0`** (the play build's default). The reason the device
   still rendered is that `tgfx_native_init` treats the string `"0"` as *no override* and keeps the
   build default. That guard looks like defensive noise; it is the difference between a native-only
   build that renders and one that is black on every console that has a cfg file. Do not "tidy" it.
2. **A `-D` that changes the object ABI needs a separate object dir or a forced clean.** The 3DS
   Makefile keys objects by source path only, so `native-only` force-cleans; the PC leg keys on
   `TUROK_OUT`, so a `TUROK_GBI_DL` flip in the loop's single `/tmp/turok_ralph` would link stale
   objects. The loop's own build after this turn must use a fresh `TUROK_OUT` if it changes the gate.

Also recorded: a plain `DISPLAY`-set headless capture is black for *both* arms — the golden env is
`env -u DISPLAY`, 320×240, `TUROK_FPS=0 TUROK_TICK_FPS=0`. A black capture here is a harness
artifact until proven otherwise.

Finding: [findings/p5-the-native-only-build-renders-itself-the-mask-must-be-a-build-default.md](findings/p5-the-native-only-build-renders-itself-the-mask-must-be-a-build-default.md)

## iter 324 — P5 acceptance: what `TUROK_GBI_DL=0` deletes, and what it cannot

The gate's reach is now measured by symbol census rather than assumed. `arm-none-eabi-nm` on
`build_3ds_native/turok.elf` (`BUILD=build_3ds_native TUROK_GBI_DL=0 all`) finds **no** rasteriser:
`gfx_sp_tri1`/`_vertex`/`_modify_vertex`/`_tri4`/`_line3d`, `gfx_dp_fill_rectangle`,
`gfx_dp_set_texture_image`, `gfx_dp_set_combine_mode`, `gfx_set_combine_mode`,
`gfx_import_texture`, `gfx_texture_cache_lookup`, `gfx_generate_cc`,
`gfx_lookup_or_create_shader_program`, `gfx_run_dl` — all absent. What *remains* is the
interpreter's frame + walker half: `gfx_run`, `gfx_init`, `gfx_start_frame`, `gfx_end_frame`,
`gfx_set_framebuffer`, `gfx_texture_cache_clear/delete` (54 `gfx_*` symbols; 31 are `gfx_3ds_*`
window-manager, 9 are `gfx_citro3d_*`).

**That residue is structural, not an unfinished `#if`.** Turok's native arm is driven by markers
(`G_NOOP`) that live *inside the display list*, and the state it reads back (lights, lookat,
scissor, frame-clear decisions) is published by the same walk. The DL is the transport, so
`gfx_run` has to keep walking it. The 9 `gfx_citro3d_*` symbols are not dead Fast3D either: the
native path stages `DrawCmd`s and this backend replays them (the shared record/replay seam), which
is why a `=0` device boot still prints the backend's `[gbdraw]` census. Unlinking the interpreter
therefore needs a design step — the game calling the native HAL directly instead of emitting
markers — not another compile-time gate. Until then "native-only" means *interpreter minus its
rasteriser*, and that is the honest label.

Conjunct 1 of the box is met and needs no re-measurement: `AB-REPORT.md` (`mask=all`) is 16/16
PASS, worst `mae 1.14`, worst `bad_pct 0.0010 %`. Conjunct 2's second half (`flip release`) is
blocked on 3DS-6, not on code: `release` builds `TUROK_GBI_DL=1`, and flipping it would ship the
parked residual (`AB-3DS.md` `all`: `mae 6.9673 / bad_pct 29.48 %`).

Shipped here: the instrument iter 323 named as owed — a native-only build **announces** its
build-time default instead of being silent. `tgfx_native_announce()` was split out of
`tgfx_native_set` (`port/src/tgfx_common.c:67`, public at `port/include/turok_gfx.h:60`) and
`tgfx_native_init` gained a `#if !TUROK_GBI_DL` epilogue (`:165`) that fires only when no lever
already spoke (`s_announced`), so the `=1` A/B instruments' logs are unchanged. On the booted
artifact (`tools/ralph_emu_check.sh --no-build --dsx build_3ds_native/turok.3dsx`, verdict
`BOOT_OK`) `boot.log` begins:

    [tgfx] native-only build (TUROK_GBI_DL=0): mask defaults to 0x7fffffff
    [tgfx] native mask = 0x7fffffff draw_supported=1 path_supported=0x00003fff nativemip=0

`path_supported=0x3fff` = all fourteen seams, with the staged cfg still holding `native 0` (the
`"0"`-is-not-an-override guard from iter 323 doing its job).

Finding: [findings/p5-acceptance-the-native-only-release-still-links-the-marker-walker.md](findings/p5-acceptance-the-native-only-release-still-links-the-marker-walker.md)

## iter 325 — P5 acceptance: the residue is a 12-function closure, and the number that matters is BSS

"Fast3D is not linked" is not a boolean you settle by reading `#if`s — you settle it with a symbol
intersection. `TUROK_GBI_DL=0` already removes 60.8 % of `gfx_pc.cpp`'s text (**40 840 → 15 904 B**
per object; whole ELF **950 468 → 909 668**, −40 800) and 41 of its 84 globals never enter the link.
What survives is exactly **12 functions + 17 data words**: `gfx_run`/`gfx_start_frame`/`gfx_end_frame`
(the marker tee — the one remaining architectural step), `gfx_init`/`gfx_set_framebuffer`/
`gfx_set_mipmap_filter`/`gfx_copy_framebuffer` (plumbing the native path itself reuses),
`gfx_texture_cache_clear`/`_delete`/`reset_texture_state`, `turok_gfx_scissor_rect`/
`turok_gfx_viewport_rect`.

**The lesson is the second measurement, not the first: text shrank, BSS did not** (`130 544 → 130 774`)
— `.bss._ZL3rdp` 21 352 + `.bss._ZL3rsp` 8 776 B of interpreter state stay resident, and
`rsp.loaded_vertices[136]` (~4.3 KB) is rasteriser-only. A "GBI-free" build that keeps the state it
used to rasterise with is a link-level fiction; any walker split must shrink `rsp` in the same commit,
or report itself as "interpreter minus its rasteriser", which is what this artifact honestly is.

Method, reusable and two commands: intersect `nm --defined-only <obj>`'s `[TDBR]` symbols with
`nm --defined-only <elf>` (small only because `--gc-sections` runs), then read `.bss._ZL3*` lines out
of the `-Wl,-Map` file. Both halves are needed: the intersection proves *reachability*, the map proves
*residency*, and a deletion claim needs both.

Finding: [findings/p5-acceptance-the-link-residue-is-12-functions-not-the-interpreter.md](findings/p5-acceptance-the-link-residue-is-12-functions-not-the-interpreter.md)

## iter 326 — P5 acceptance: resident state must be censused against the deleting macro, not "looks raster-y"

The previous entry's own prescription ("the walker split has to shrink `rsp` too — drop
`loaded_vertices`, `P_matrix`, texture-scaling residue") was half wrong, and the census that fixed it
is the transferable part: **for each member of the interpreter's state struct, name the macro that
deletes its consumers, then check that no state-half reader survives that macro.** Done that way,
`rsp.loaded_vertices[MAX_VERTICES + 8]` (`port/fast3d/gfx_pc.cpp:195`) is the one member whose every
reader is already inside `TUROK_GBI_RASTER` (`gfx_sp_vertex`, `tri1`, `tri4`, `line3d`, both texrect
emitters), so guarding the member itself is a two-line change worth **exactly 4352 B** of the
native-only artifact (136 × `sizeof(LoadedVertex)` = 32): object BSS `130 774 → 126 422`, ELF BSS
`23 616 564 → 23 612 212`, text +40 from the shifted offsets. `P_matrix` must NOT be dropped —
`gfx_sp_matrix` (never gated) publishes the rotation-invariant 2-D classification from it
(`gfx_pc.cpp:1686`), and that bit is what the 3DS backend uses to flatten UI under stereo — and the
texture-scaling word is read by the frame-flush census. The remaining `rsp` BSS (matrix stack, lights,
lookat, texture cache) is all genuine state half, so **"shrink `rsp`" is exhausted short of the walker
split**; conjunct (a)'s remainder stays architectural (marker staging + state publication off the DL),
and conjunct (b) stays a product decision blocked on the 3DS-6 verdict.

Finding: [findings/p5-acceptance-the-rasteriser-scratch-array-leaves-the-native-only-state.md](findings/p5-acceptance-the-rasteriser-scratch-array-leaves-the-native-only-state.md)

## iter 328 — P5 acceptance: size a planned refactor with a census BEFORE moving code

The prescription two entries up ("move the state-only walker into its own TU and drop
`gfx_pc.cpp` from the native-only link") reads like a cut along an existing seam, so the tempting
move is to start moving lines. The cheap check that stopped it: **strip the config's dead text
first, then intersect the file-scope objects the region under discussion touches against those the
remainder touches.** At `TUROK_GBI_RASTER == 0` (2 116 of 4 584 lines survive), the
`gfx_run_dl`+frame region touches **18 of 20** file-scope objects and **17 are shared** with the
remaining plumbing — `gfx_wapi`/`gfx_rapi`, `active_fb`/`fbActive`/`game_framebuffer*`,
`segmentPointers`, `tex_upload_buffer`, `color_combiner_pool`, … Exactly one object
(`s_bk_frame_clear_pending`) moves for free. That is not a seam, it is a weld: the marker tee *is*
the frame driver (it opens/closes the backend frame and owns the framebuffer selection the native arm
replays into), which is precisely what the vault's Seam-3 pattern says a capture TEE must be. So the
honest plan is a packaging refactor with an internal header for 17 objects — multi-turn, and
dangerous to start half-way (a partial move links two copies of the state). The transferable rule:
**when a plan item says "move X into its own file", measure X's file-scope dependency closure in the
configuration that will actually build, and let the count decide — a region that touches ~90 % of its
file's state is a rename, not a split.**

Finding: [findings/p5-acceptance-the-walker-split-is-not-a-clean-cut-17-shared-statics.md](findings/p5-acceptance-the-walker-split-is-not-a-clean-cut-17-shared-statics.md)

## iter 328 (cont.) — turn a repeated hand-census into a gate, then try to make the gate fail

Conjunct 2 of P5 acceptance had been "measured by hand" (`nm | grep`) in four separate turns, so the
gate lived in prose. Encoding it (`tools/check_no_fast3d.sh`) exposed two defects that only a
deliberate control reveals: (a) the natural anchored patterns matched **nothing** on the `=1`
control ELF because the interpreter's functions are C++ statics and `nm` shows them mangled
(`_ZL11gfx_sp_tri1hhhb`) — a pattern that matches nothing passes everything; (b) the corrected
substring pattern over-matched the *tee's own* functions (`gfx_run_dl`, `gfx_sp_matrix`,
`gfx_flush`), which would make the gate unfalsifiable-by-construction. The rule: **after writing a
gate, run it against the artifact that MUST fail and read the count.** A zero from a control that
possesses the property is a bug in the pattern, not a pass.

## iter 329 — P5 acceptance: prove the artifact isn't stale, make the control fail, then boot it

Conjunct 2 ("Fast3D not linked into the 3DS release build") got its two halves separated. **Census:**
`tools/check_no_fast3d.sh build_3ds_native/turok.elf` → **PASS** (0 rasteriser symbols, 12/12 residue
inside the declared contract, 0 undeclared `gfx_*`), while the `TUROK_GBI_DL=1` control → **FAIL** with
**11** rasteriser symbols — the direction that makes the gate falsifiable. The measurement only counts
because the ELF was proven newer than its sources first: `build_3ds_native/turok.elf` (13:06:54) >
`build_3ds_native/obj/port/fast3d/gfx_pc.cpp.o` (13:06:45) > the newest source in `src/`+`port/`
(`port/fast3d/gfx_pc.cpp`, 13:06:35). **Artifact:** the `=0` `.3dsx` **boots**
(`tools/ralph_emu_check.sh --no-build --dsx build_3ds_native/turok.3dsx` → `BOOT_OK`, boot.log last line
`[tgfx3ds] vmd #3 …` = the tee replayed a native record, 8.9 % of the capture above near-black), so the
configuration is runtime-viable, not a link-map trophy. **The gap that remains is not code:**
`Makefile.3ds:276` `release` / `:292` `archive-upload` still build the default `=1`, and `=0` is not a
cosmetic flag — `port/src/tgfx_common.c:38` starts `=0` at `g_turok_native = TGFX_SEAM_ALL` (`:36` `=1`
starts at 0, GBI renders), so a native-only release swaps the console's renderer and ships the parked
3DS-6 residual (`docs/gbi-free/ab/AB-3DS.md:525`, `mae 6.9673 / bad_pct 29.48 %`; frozen in `HANDOFF-3DS6.md`). Box left open with a `BLOCKED:` line naming the device
verdict / product call that would close it. Transferable rule: **a "prove X is gone by configuring a
build" acceptance needs (i) a census on an artifact proven newer than its sources and (ii) a control
that must fail, and (iii) the artifact must still do its job (boot + a non-empty frame)** — otherwise the
census describes a binary nobody would run.

Finding: [findings/p5-acceptance-the-walker-split-is-not-a-clean-cut-17-shared-statics.md](findings/p5-acceptance-the-walker-split-is-not-a-clean-cut-17-shared-statics.md)

## iter 329b — Phase 5b: the bake key must be an INPUT identity, and the mesh half bakes runtime light

Phase 5b's spec sentence — "keyed by the runtime content hash" — was measured before writing the tool,
and it names an impossible key. Both runtime content hashes are computed **after** the work the bake
exists to skip: the mesh hash over the decoded, byte-swapped, light-baked `newVertices`
(`src/PR/tengine/geometry.c:2003`, after the de-interleave at `:2475-2491` and the light bake at
`:2495-2556`), the texture hash over the decoded RGBA8 (`src/PR/tengine/textload.c:317-326`, while the
raw `pFormat`/`pBitmap`/`pPalette` are in hand at `:212-233`). Keying on a post-decode hash to *skip the
decode* is circular; the key must be FNV over the **raw block bytes**, which is also the more
relocation-stable identity (RNC decode is a pure function of the compressed source, so the bytes hash
the same every time the cart re-decompresses a block at a new address).

The second, independent problem is that the decoded mesh is **not** a pure function of those bytes: the
shade `v.cn` is baked from `m_Scene.m_LightDirection` rotated by the cache-block version
(`CACHE_BLOCK_GETVERSION(addr) = addr>>30`, `src/PR/tengine/cart.h:251`; four 90° cases at
`geometry.c:2497-2530`) and skipped entirely under `CHEATFLAG_PURDYCOLORS` (toggled live at
`cheats.c:537`; `geometry.c:2497-2498`). `Vtx_t.cn[4]` (`lib/ultralib/include/PR/gbi.h:1071-1078`) is
inside `sizeof(Vtx)`, so it is inside both the hash and any blob. A raw-byte-keyed mesh blob is
therefore wrong whenever the light direction, the block rotation, or the cheat differs.

Two consequences, both cheap to act on: **implement the texture half first** (its decode is a pure
function of raw bytes — `textload.c:186-193` documents the exact mapping — so its key is safe and its
A/B is the ordinary golden diff); and for the mesh half decide between extending the key with
`(lightDirection, cacheBlockVersion, purdyColors)` (making the bake per-level-instance) and moving shade
to draw time as its own rendering change. The payload side is free: the HAL vertex **is** the N64 `Vtx`
(16 B, same fields; `port/include/turok_gfx.h:71-78`), so a section blob is `16·nVtx + 2·nIdx` and is
byte-identical to what `tgfx_mesh_create` already receives — "byte-for-byte" is a property of the
payload, not something the tool engineers. Whole-cartridge population (`python3
tools/section_census.py --json`, retail ROM): 674 geometries / 3670 sections / 105 036 vertices /
99 381 facets ⇒ **≈ 2.17 MiB of blobs**, additive to the 6.49 MB cart blob (the `=0` build still reserves
each section's DL space, `geometry.c:2661-2676`, so the cart does not shrink). Morph sections
(`nParts >= 3`, `geometry.c:2689-2706`) are never bakeable and that population is still unmeasured — the
honest denominator is not 3670.

Transferable rule: **a bake/cache key must be computable strictly before the work it replaces** — if the
key is the dedup hash you already have at the create call, it is defined on the far side of the work, and
the "hit" can never skip anything.

Finding: [findings/phase5b-the-bake-key-cannot-be-the-content-hash-and-the-mesh-blob-bakes-runtime-light.md](findings/phase5b-the-bake-key-cannot-be-the-content-hash-and-the-mesh-blob-bakes-runtime-light.md)

## iter 330 — Phase 5b: the texture bake, measured (4745 pairs, 4723 keys, 34.6 MiB)

`tools/bake_3ds.py` is the first half of the Phase 5b tool: it walks the cart's `isTextureSets`
root (1033 sets, every one RNC method 2), enumerates every (bitmap, palette) pair the runtime can
decode (**4745**), and keys each one by an **input identity** — FNV-1a 64 over the
`CROMTextureFormat` word plus the exact raw bitmap and palette bytes the decoder reads, per the
iter-329 measurement that the runtime content hash is post-decode and therefore unusable as a key.
`--verify` decodes every pair (0 errors, deterministic, key-unique), `--emit PREFIX` writes
`PREFIX.idx` (`key / fmt / w / h / off / len`) + `PREFIX.bin` (the RGBA8 payload, deduped to
**4723** unique blobs, **34.63 MiB**).

Three numbers that change the plan rather than decorate it:

1. **The palette record size is per-format.** 32 B (16 entries) for CI4_RGBA / CI4_IA but **512 B
   (256 entries) for CI8_RGBA**; those are the only two sizes in the cart, measured as
   `(fmt, bytes) = {(0,32):40, (0,512):288, (1,32):932, (3,32):105}`. A "palette is 16 entries"
   assumption silently corrupts all 1591 CI8 pairs. Read the block, don't assume the struct.
2. **Input-key dedup is 0.5 %** (4723/4745) — the flash cost is the sum over pairs, and the
   runtime's own content-hash dedup is what collapses the rest, so the two keys must stay separate.
3. **The baked RGBA8 is bigger than the cart it comes from** (34.6 MiB vs 6.49 MB; ≈17 MiB even at
   16-bit 3DS formats, against the `=0` mesh half's ≈2.17 MiB). So "bake everything" is a product
   decision about flash, and belongs with the T1 format lever or a per-level scope — not a free win.

**What this does NOT prove, and the named next gate:** a Python mirror cannot assert the acceptance
sentence "byte-for-byte with the PC runtime path". The cheap closure is a `TUROK_BAKE_DUMP=<dir>`
one-liner at `src/PR/tengine/textload.c:317` (where the runtime already computes its content hash)
that writes `rgba[]` under the same input-key name, then one `cmp` over the 4723 files. Transferable
rule: **a bake tool's equality gate must be the runtime's own output, not a re-implementation's
agreement with a comment.**

Finding: [findings/phase5b-the-texture-bake-ships-keyed-on-raw-inputs-34mb.md](findings/phase5b-the-texture-bake-ships-keyed-on-raw-inputs-34mb.md)

## iter 331 — Phase 5b: the bake equality gate, run (292/295 byte-identical, 0 mismatches)

The iter-330 note named the next gate precisely: a Python mirror cannot assert "byte-for-byte with
the runtime", so dump the runtime's own `rgba[]` under the bake's key and compare. That is now a
committed instrument plus a gate, not a paragraph:

- `src/PR/tengine/textload.c` — `TUROK_BAKE_DUMP=<dir>` writes `<dir>/<key>.bin` (RGBA8) from
  `turokNativeDecodeTexture`, keyed by the **same input-identity FNV** as `tools/bake_3ds.py`
  (6-byte format word → raw bitmap slice → palette block); `TUROK_BAKE_DUMP_RAW=1` also writes the
  raw inputs so a disagreement can be located in the cartridge by byte search.
- `tools/bake_check.py <dumpdir> <prefix>` — the gate. It reports `matched / mismatch /
  not-in-bake` **separately**: a mismatch is a decoder disagreement (the bake is wrong), a miss is
  inputs the bake's walk never visits (the *runtime* is reading something else).

Result over warps 0/2000/3000/6000/8000 (retail ROM, `TUROK_NATIVE=all`, 50 frames each):
**295 textures decoded, 292 byte-identical, 0 mismatches, formats 0/1/3/4**. The mirror is
therefore validated against the runtime on essentially the whole population, including the two
easiest-to-invert details (`(v*255)/31`, and the CI4 nibble order `(i&1) ? low : high`).

The 3 misses are **not** interpretation differences: their bitmap content is absent at every
8-byte shift inside every decompressed root-3 set, and absent from all 11 decompressed roots of
the cart. Each is an early-in-the-level-load decode of an otherwise normal set (`nb=1 np=1`, sane
`fmt`/dims, 32 B palette) — the signature of a **transient/stale texture-set block pointer** during
level construction, i.e. one wasted upload that is never sampled (the golden A/B is 16/16 PASS).
Named next probe: check `pThis->m_pceTextureSet` against the cart cache's current address at the
decode site; until then the bake lookup must treat them as ordinary misses.

Transferable rule, and it is the iter-330 rule's second half: **name the runtime dump with the
same key the bake indexes, and keep "missing from the bake" distinct from "byte mismatch" in the
gate — they mean opposite things and only one of them is a bug in the bake.**

Finding: [findings/phase5b-the-texture-bake-matches-the-runtime-byte-for-byte-except-three-stale-decodes.md](findings/phase5b-the-texture-bake-matches-the-runtime-byte-for-byte-except-three-stale-decodes.md)

## iter 332 — Phase 5b: the bake lookup is wired, pixel-identical, and the decode turns out to be per-FRAME

The runtime half of the texture bake exists and is gated. `port/src/tgfx_texbake.c` (+
`port/include/tgfx_texbake.h`) reads the `<prefix>.idx`/`<prefix>.bin` pair `tools/bake_3ds.py
--emit` writes, sorts the rows and answers a hit with one `fseek`+`fread`; the 34.6 MiB payload
stays on disk (the index is 75 KiB). `src/PR/tengine/textload.c:400-440` computes the
input-identity key through one helper shared with the dump (`turokNativeTexKey`, `:275`) and reads
the bake into the `rgba[]` the decode already allocates, falling through to the C switch on a miss.
Lever: `bake_textures` (`port/src/config.c:72`), default 0 — the flash-size decision is still open,
so this is a dev/host lever; `$TUROK_BAKE_TEXTURES` / `$TUROK_BAKE_TEXTEX` override from the
environment (the port's env-over-config idiom, which also means the golden A/B can exercise it
without a config file).

The gate is **by pixels, not by dump**: same binary, `TUROK_NATIVE=all`, same frame, bake off vs on
→ `mae 0.0000`, 0 differing pixels on `w0`, `w2000`, `particles`. That is strictly stronger than
iter-331's key-by-key comparison, because a miss falls back to the C decode: the three stale-block
keys cannot perturb the frame, so every `AB-REPORT.md` row applies unchanged to the bake arm.

**★ The measurement that re-frames the phase: the decode is not rare.** Counting it (the bake logs
its hit/miss totals) gives **~4 000 decodes in 20 frames and >32 000 in 120 at warp 0** (~200 per
rendered frame), ~50/frame at warp 6000. The engine's change gate (`textload.c:594-603`) is a
last-used cache of ONE — `rp_current_textureset`/`currentBitmap`/tile flags — so a world pass that
alternates textures re-decodes on nearly every section draw. The seam's own comment ("once per
texture change, not per section per frame") was true of the *gate* and false of the *frame*. And
this cost exists **only on the native arm** (the decode is inside `TGFX_SEAM_TEXTURE_USERS`), so
the bake is an Old-3DS frame-time lever, not the I/O saving the item's wording implies.

Corollary that also raises the stale-block probe's value: the 117 misses in a 120-frame run are the
same one or two keys re-decoded every frame, not 3 one-off decodes — the iter-331 census counted
distinct *keys* (deduped by the dump file's existence), not decode *calls*.

Transferable rules: (1) **measure a bake's call rate before sizing it** — a decode behind a
one-entry change cache is per-draw work, and that inverts the cost model; (2) **gate a lookup by
pixels against the decode**, because a miss must fall back and a `mae 0` result proves the fallback
path too; (3) **keep the payload on disk** when it is tens of MiB but consulted a few hundred times
a second.

Still open in the box: the flash-size decision (34.6 MiB RGBA8 / ~17 MiB 16-bit / a per-level
subset), the device-side ms figure (PC 4.03 s vs 3.99 s over 400 frames = noise; P0.2 PROF, blocked
on hardware), and the mesh half (blocked on the iter-329 light-state decision).

Finding: [findings/phase5b-the-runtime-bake-lookup-is-pixel-identical-and-the-decode-runs-200-times-per-frame.md](findings/phase5b-the-runtime-bake-lookup-is-pixel-identical-and-the-decode-runs-200-times-per-frame.md)

## iter 333 — P5 acceptance: attach the link gate to the target that BUILDS the artifact

The census that decides conjunct 2 ("Fast3D not linked") had been re-run **by hand** in at least
three turns (iter 324/326/329), which is a measurement, not a gate: it lapses the moment someone adds
one Fast3D call to make a fix compile. This turn moved the assertion into the recipe that produces
the artifact — `Makefile.3ds`'s `native-only` target now runs
`NM=$(PREFIX)nm tools/check_no_fast3d.sh $(OUTPUT).elf` after the link. Two details are load-bearing:
`NM` must be passed because devkitARM is not on `PATH` (the toolchain is `$(PREFIX)`-qualified, and the
gate exits 2 otherwise, which invites a future reader to delete the line), and the gate already fails
on a **new undeclared `gfx_*` symbol**, not only on the known rasteriser family — that second half is
what stops gradual re-entry.

Re-ran the whole chain from HEAD as one command (30 s): clean → `TUROK_GBI_DL=0` link → gate **PASS
(0 rasteriser symbols, 12/12 residue inside the declared contract)** → `ralph_emu_check.sh --no-build`
→ **BOOT_OK**, with **1052 `[tgfx3ds]` native draw records** in `boot.log` and a non-black capture.
The draw census matters: a link map alone cannot distinguish "native renderer" from "links nothing,
draws nothing", and the rasteriser is absent, so those records can only be the native arm.

**The box stays open, and the reason is now precise.** iter 329 already booted a `=0` artifact and
left it open because `make`/`release` build `=1` — and at `=1` the runtime mask starts at `0`, i.e.
**the shipped CIA renders through Fast3D**. Flipping release to `=0` is one flag but it swaps the
console's renderer and ships the parked 3DS-6 residual (`AB-3DS.md` standing `mae 6.9673 /
bad_pct 29.48 %`), while retiring the reference arm `tools/ralph_3ds_ab.sh` depends on (it needs both
arms from ONE 3dsx). That is a product decision, so it is recorded as `BLOCKED:` under the box rather
than taken by the loop.

Transferable rule: **an acceptance predicate that names a build configuration belongs in that build
target's recipe, and it must fail on new dependencies as well as known-bad symbols** — plus, when the
remaining gap is "which configuration ships", say so in the tracking item instead of converting a
measurement into a tick.

Finding: [findings/p5-acceptance-the-native-only-artifact-is-built-gated-and-boots.md](findings/p5-acceptance-the-native-only-artifact-is-built-gated-and-boots.md)

## iter 334 — Phase 5b: the three bake misses are coherent TEXTURE data, which refutes the stale-pointer story

Iter 331 named the three decodes the bake cannot account for and inferred a *transient/stale
texture-set block pointer during level construction*. The observation stands; **the mechanism does
not**, and this turn measured the residue inputs instead of reasoning about them — no rebuild, using
the `<key>.raw` files the `TUROK_BAKE_DUMP_RAW` instrument (`textload.c:346`) had already written to
`/tmp/bd2`.

Four measurements, each of which the stale-pointer story predicts differently:

1. **The full bitmap is in neither cart, searched at *every* byte offset.** Iter 331 searched
   `0/8/16/32/64` inside each decompressed root-3 set; over the whole 6.49 MB cart slice
   (`tools/section_census.py:508`) all three bitmaps (2048/2048/512 B) have **0 hits**, and so does
   the **whole 8 MB ROM** — which matters because the slice ends at `0x6323F8`, leaving ~1.8 MB of
   ROM that every census in `tools/` never looks at — and the v49 `src/PR/cartdata.dat`.
2. **They are not garbage.** Nibble entropy **3.77 / 2.71 / 2.24** of 4, high-nibble adjacency
   coherence **0.17 / 0.35 / 0.39**, zero-byte fraction **2 % / 0 % / 18 %** — against a real fmt-3
   64×64 cart bitmap at 3.67 / 0.19 / 3 %. Stale pool memory or a freed struct reads zero-heavy and
   clustered; this reads as a dithered CI4 image.
3. **The palette IS cart data.** Residue 1's 32-byte palette occurs at 6 cart offsets; residues 2
   and 3's palettes match **323** bake records (set 1's shared CI4_IA ramp). So the runtime held a
   structurally perfect set — right block counts, right block sizes, a genuine palette.
4. **Not a 4-bit or read-offset shift either:** zero matches against all 757 fmt-3 records at a
   nibble left/right shift, longest in-cart common prefix 18 B / 0 B / 13 B of 2048 / 512.

**A wrong pointer cannot produce (2)+(3)+(1) at once** — it gives non-texture bytes *or* a wrong
structure. The surviving reading is the inverse: the set and palette were right and the **bitmap
buffer's contents were produced at runtime**, which is what a *silently dropped block load* looks
like in this engine (`CCartCache__Alloc` returns NULL under pool pressure and `RequestBlock`'s
`if (pData || alreadyRetreiving)` guard discards the notify — the mechanism `CLAUDE.md` §10 already
records for level-2 invisible enemies).

Transferable rules: (1) **"absent from the asset" must be searched exhaustively over every slice
and every offset the runtime can read** — an 8-byte-shift search is sparse, and the bytes past the
last slice your tools load are still readable by a mis-offset block pointer; (2) **characterise the
mystery bytes before naming a mechanism** — a nibble histogram, an adjacency coherence and a
zero-byte fraction cost four lines and separate "foreign asset" from "stale memory"; (3) **a
structurally perfect record is evidence** — good set + good palette + absent bitmap points at a bad
*buffer* behind a good *set*, so the probe is `RequestBlock`'s drop, not a pointer re-acquire guard.

Next probe (named): on a miss, compare the decoded buffer against **all** bitmaps of
`pThis->m_pceTextureSet` and against every texture the run already decoded — a hit proves a prior
occupant (dropped load / reused allocation); a miss leaves runtime synthesis, whose probe is to feed
one residue block through `tools/bake_3ds.py:decode_rgba` and diff it against the runtime `<key>.bin`.

Finding: [findings/phase5b-the-three-bake-miss-inputs-are-coherent-texture-data-not-stale-pointers.md](findings/phase5b-the-three-bake-miss-inputs-are-coherent-texture-data-not-stale-pointers.md)

## iter 335 — Phase 5b: the "absent from the cart" negative was a search of COMPRESSED bytes; the bitmaps are in the LEVEL blocks

Iter 334's mechanism (dropped block load leaving a prior occupant's bytes) died by re-running its
own decisive measurement under the right transform. `section_census.load_cart_blob` returns the ROM
cart slice **as stored** — RNC-compressed — and all 1033 texture-set blocks are method 2, so
"searched every byte offset of the cart slice, and the whole 8 MB ROM" was a search of ciphertext
for plaintext: it can only return 0, and the exhaustive offset count made the vacuity look like
rigour. Over **every decompressed block reachable from the cart root** (20380 nodes, 39,049,354 B)
all three residue bitmaps appear immediately at `root/6/<level>/5/1` — i.e. inside the **texture set
each LEVEL block embeds at child index 5**, a population `tools/bake_3ds.py` never walked (it walked
asset root 3 only; its docstring said so). Landed: `texture_set_payloads` enumerates both
populations, every record carries `site` (`"global"` / `"level:<n>"`), and `--verify` prints per-site
pair/new-key counts — 4745 pairs/4723 keys → **4782/4728** (37 embedded sets, 5 new keys, exactly the
3 residues among them), `--emit` 34.69 MiB, 0 errors.

Transferable rules: (1) **a search claim must name the transform it searched under**, not just the
offsets — "every offset of the slice" is vacuous when the reader sees a different representation of
those bytes; (2) **enumerate the consumer's population, not your tool's** — a miss counter with no
coverage model is not evidence about the runtime, and the first miss should ask *"which enumeration
produced a key my tool cannot name?"*; (3) **retract the inference, keep the observation** — the
entropy/adjacency/palette statistics that excluded "stale memory" were valid and survive, the
mechanism they were used to support does not.

Finding: [findings/phase5b-the-levels-embed-their-own-texture-sets.md](findings/phase5b-the-levels-embed-their-own-texture-sets.md)
(+ the addendum in [findings/phase5b-the-three-bake-miss-inputs-are-coherent-texture-data-not-stale-pointers.md](findings/phase5b-the-three-bake-miss-inputs-are-coherent-texture-data-not-stale-pointers.md)).
Next probe (named): re-dump (`TUROK_BAKE_DUMP=/tmp/bd3`) and re-run `tools/bake_check.py` against the
extended bake — expect 295/295 matched, 0 not-in-bake; a surviving residue re-opens "which
enumeration", not "what did the runtime do wrong".

## iter 336 — Phase 5b: the texture bake's equality sentence is closed, and the gate that could not fail is the third defect

The named next probe ran and came back clean: a fresh `--emit` (4728 keys, 34.69 MiB) against a
fresh five-warp dump (warps 0/2000/3000/6000/8000, 50 frames each, `TUROK_NATIVE=all`, retail ROM)
is **dumped 328 / matched 328 / mismatch 0 / not-in-bake 0**, formats `[0,1,3,4]`. The enumeration
gap was the entire residual, exactly as iter 335 predicted.

What this turn actually changed is the *check*, not the bake. `tools/bake_check.py` printed
`WARN: N dumped texture(s) are not in the bake` and **exited 0** — so the equality gate reported
success on the one state its own acceptance sentence ("must match the PC runtime path byte for
byte") rejects, which is why a three-key coverage gap survived three turns as a mystery instead of
failing on the first run. `not-in-bake` is now exit 1; `--allow-missing` is the only, explicit,
opt-out and it says so in the output. Falsified by replaying the pre-fix (global-only) bake through
the new gate: same dump → `matched 325 / not-in-bake 3`, listing the exact three keys, exit 1.

`tools/bake_gate.sh` (new) collapses bake → dump N warps → compare into one ~30 s command that
fails on either defect class. Same lesson as the Fast3D link census
([findings/p5-acceptance-the-native-only-artifact-is-built-gated-and-boots.md](findings/p5-acceptance-the-native-only-artifact-is-built-gated-and-boots.md)):
a recipe in prose is a measurement, a gate is something a build/CI step runs.

Transferable rules: (1) **ask what a gate's ABSENT case does** — here "the bake has no entry" and
"the bytes differ" are the same claim and must have the same exit code; a WARN path makes a checker
unfalsifiable by construction. (2) **Extend/abstain must be visible**: an opt-out flag is fine, a
silent one is not. (3) A bake keyed on an input identity is verifiable only against the consumer's
own dump — and that dump must not be served *by* the bake (this run left `TUROK_BAKE_TEXTURES` off,
so the dump is the C decode, not the bake echoed back).

Remaining in the box, and both are decisions rather than measurements: the **mesh half**
(per-section vertex/index blobs — bakes runtime light) and the literal **pre-swizzled
RGBA5551/RGB565** payload (the bake ships RGBA8; the 16-bit repack + Morton swizzle still happens at
upload).

Finding: [findings/phase5b-the-levels-embed-their-own-texture-sets.md](findings/phase5b-the-levels-embed-their-own-texture-sets.md) (addendum, iter 336).
(iter 336, second half) The same gate had one more unfalsifiable case *below* `not-in-bake`: an
**empty dump** — `dumped 0 / matched 0 / mismatch 0 / not-in-bake 0` → exit 0, i.e. "the instrument
never fired" (`TUROK_NATIVE=all` off, `TUROK_BAKE_DUMP` unset, run died pre-texture) read as a pass.
Now exit 1 with the reason. Verified: `python3 tools/bake_check.py /tmp/emptydump <bake>` → FAIL.
Rule of thumb: a comparison gate needs **three** non-zero guards — non-empty input, no missing
keys, no differing bytes — and only the third is usually there.
**Vault-hygiene trap found the hard way this turn:** the obsidian `read_note` tool returns the note
wrapped in its own `{"fm":…,"content":"…"}` envelope, so feeding `read_note`'s text straight back
into `write_note` double-encodes the file (the on-disk note becomes one JSON string). `write_note`
itself is faithful with plain markdown — write the authored text, never a read_note round-trip.

## iter 337 — Phase 5b: the mesh-bake decision (bake the Vtx array UNLIT; the shade stays at load)

The mesh half was recorded as "a decision, not code". Made it, with the two measurements that decide
it. **(1) The cache-block version is authored instance data, not a placement artifact:** the bits come
from `m_dwFlags & STATIC_INSTANCE_GEOMVER_MASK` OR'd into the *requested ROM address*
(`romstruc.c:2405`, mask/shift at `cart.h:249-251`), so a section's 90°/180°/270° lighting rotation is
deterministic game data (the texture path pins version 1 the same way, `particle.c:1555`). **(2) The
shade and the normal are the SAME FOUR BYTES** — `Vtx_t.v.cn[4]` ≡ `Vtx_tn.n[3]+a`
(`lib/ultralib/include/PR/gbi.h:1071-1086`) — and the bake reads the normal and overwrites it with the
colour (`geometry.c:2551-2556`). So a shade-baked blob has destroyed the channel that would let it be
re-lit: it is valid for exactly one `(dir, version)` pair, costs ≈5× flash to cover
version×purdy×level-light (≈10.9 MiB, on a cart blob that does not shrink —
`geometry.c:2661-2676`), and buys only a per-vertex table lookup.

**Decision: bake the section Vtx array unlit, keyed on the raw input bytes only, and leave the light
bake at load time** (`geometry.c:2497-2556`, untouched — so per-instance rotation, per-level light and
the live `purdycolors` cheat all keep working). Payload is then exactly what `tgfx_mesh_create` gets
today minus the shade (≈2.17 MiB, census unchanged), and the win is the real one: transpose + `6·n`
swaps + content hash skipped on every re-load, a per-frame cost class the texture half already proved
(`phase5b-the-runtime-bake-lookup-...-decode-runs-200-times-per-frame.md`). The offline walk needs no
new decoder (`tools/section_census.py:430/:459` already yields `vert_raw` + `facets`). The remaining
Phase 5b half that wants code is the **pre-swizzled RGBA5551/RGB565** payload — that repack is
non-destructive (pure function of the RGBA8), which is exactly the test this finding applies.

Finding: [findings/phase5b-the-mesh-blob-keeps-shade-at-load-time.md](findings/phase5b-the-mesh-blob-keeps-shade-at-load-time.md).

### iter 338 — Phase 5b mesh emit: 3482/3670 sections, 1.95 MiB deduped, and the 188 gap is a rule not a bug

The mesh half's emit landed (`tools/bake_3ds.py --emit-mesh`). Measured on the retail ROM:
**3670 sections walked, 3482 baked, 188 morph-skipped, 0 empty; 3345 unique keys; 97 616 vertices;
266 856 indices (88 952 tris); 2.00 MiB payload, 1.95 MiB deduped.** The 188 are exactly the
`nParts >= 3` nodes the runtime itself refuses to bake (`geometry.c:2686-2702`, `CGeometry__Morph`
rewrites their Vtx array in place every frame), and they are reported per `(object, node, part,
section)` so the count cannot drift into "a parser gap". The index builder mirrors the 32-entry
vertex-cache slot map and **refuses** a section whose index count is not `3 * n_facets` rather than
silently baking the fewer triangles the runtime's drop-path would produce — all 3482 pass, a second
independent confirmation of the "0 uninitialised slots" census. Structural check over the emitted
files: unique intervals tile `mesh.bin` exactly, every index `< nv`, no key maps to two payloads,
key sequence identical across two walks. The iter-337 sizing estimate (≈2.17 MiB) was conservative —
morph exclusion + dedupe brings it to 1.95 MiB, decision unchanged. Remaining: a `tgfx_meshbake`
runtime reader + vertex dump so "byte-for-byte" is a comparison, and the checker must **mask the
shade bytes** (the runtime overwrites `cn[0..2]` on PRELIT sections, so an unmasked compare fails on
exactly the sections the bake helps).

Finding: [findings/phase5b-the-mesh-emit-is-2-mib-and-188-sections-cannot-be-baked.md](findings/phase5b-the-mesh-emit-is-2-mib-and-188-sections-cannot-be-baked.md).

### iter 339 — Phase 5b mesh bake: the runtime reader + dump close the equality sentence (504/504), and the gate needed a falsifier

The mesh half's runtime side landed: `port/src/tgfx_meshbake.c` (+ its header) mirrors the texture
bake's open/active/read/close over `PREFIX.idx`/`PREFIX.bin`, with `TUROK_BAKE_MESH` /
`$TUROK_BAKE_MESHPFX` arming it (default OFF — the flash decision is unchanged) and
`geometry.c:2533-2551` attempting the lookup **before** the byte-plane transpose, so a hit skips the
transpose, the `6·n` s16 swaps and the slot-map index build while the load-time light bake still
runs. `TUROK_BAKE_MESH_DUMP` writes `<key>.mesh` (vertices then indices — the bake's own layout),
`tools/bake_check.py --mesh` compares it with `cn[0..2]` masked (the three bytes the PRELIT light
bake owns), and `tools/bake_gate.sh --mesh` is the one-command gate. **Measured: 504 sections across
warps 0/2000/3000/6000/8000, 504 byte-identical, 0 mismatch, 0 not-in-bake; and a bake-ON vs bake-OFF
capture at w0/120 is mae 0.0000.**

Two things worth carrying forward. (1) The key's facet half had to move from the cart's big-endian
bytes to the **host-order WORDs**: `CGeometry__Decompress` swaps the facet array in place in the size
pass (`geometry.c:2200`) before the build pass can compute a key, so the raw bytes no longer exist
there; the tool hashes `struct.pack("<%dH", *facets)` and the reader hashes the same slice. (2) ★ The
green gate could NOT see the one real bug it existed to catch: the reader compared the row's index
**byte** length against the caller's index **count** capacity, so every row was refused and the C
path silently rebuilt every mesh — indistinguishable in the numbers, because the reference dump is
itself the C path's output. Corrupting the bake (XOR `0x40` into every vertex's x low byte) and
re-running exposed it (mae 0), after which the fix turned 147/147 dumps into mismatches (falsified)
and the clean bake into 147/147 matches. Both halves of `bake_gate.sh` keep iter 336's three
non-zero guards. Still open in the box: the pre-swizzled RGBA5551/RGB565 texture payload, the
flash-size decision, on-device perf, and the 188 morph nodes that fall back by rule.

Findings: [findings/phase5b-the-mesh-bake-reader-and-the-gate-that-could-not-see-a-dead-lookup.md](findings/phase5b-the-mesh-bake-reader-and-the-gate-that-could-not-see-a-dead-lookup.md),
vault `50-tooling/an-equality-gate-over-a-cache-proves-the-cached-bytes-not-that-the-cache-is-read.md`.

## iter 340 — Phase 5b: the pre-swizzled payload's price is +64 KiB, and the 16-bit tier halves it

The last two Phase 5b items ("pre-swizzled RGBA5551/RGB565", "flash-size decision") were gated on a
size question, so this turn measured the cart before writing a line of code. Over 4782 (bitmap,
palette) pairs / 4728 unique keys: linear RGBA8 **34.69 MiB**, PICA-tiled RGBA8 (`c3d_tile_rgba8`'s
POT-padded layout, `port/src/tgfx_c3d.c:590`) **34.76 MiB** — a **+64 KiB** premium, because only
256 of 4728 keys are non-POT — and PICA-tiled 16-bit **17.38 MiB**, i.e. **−16.6 MiB**. Alpha split:
3492 keys fully opaque (→ RGB565, no banding) vs 1236 with alpha (→ RGBA4), the same rule
`scratchToLo16` already applies (`port/fast3d/gfx_citro3d.cpp:1123`).

The generalisable half: **a bake's flash cost is the POT-padded, post-swizzle size — and since the
runtime path is already padding to POT, that number is usually within rounding of the payload you
already ship.** The expensive-looking variant here is the 16-bit one, and it *shrinks* the bake while
removing the OG-3DS repack. So a "we need to decide whether we can afford this" gate on a derived
payload should be answered by measuring the padded size, not by intuition about swizzle overhead.

Nothing was wired: the remaining work is a five-item list, and one item is a trap worth naming — the
fast path cannot live in `c3d_tex_upload` (`port/src/tgfx_c3d.c:803`), because that function receives
decoded linear pixels and never sees the bake key; the seam belongs at the caller
(`src/PR/tengine/textload.c:436`), which is where the key is computed. The 3DS-6 texel probe
(`c3d_texel_word`, `:651`) reads 4-byte words and must learn the 16-bit layout in the same change, or
it reports on an image layout the GPU is not sampling.

Finding: [findings/phase5b-the-preswizzled-payload-costs-64-kib-and-the-16-bit-tier-halves-it.md](findings/phase5b-the-preswizzled-payload-costs-64-kib-and-the-16-bit-tier-halves-it.md)

## iter 341 — Phase 5b: the tiled payload is emitted (34.76 / 17.38 MiB), and the two arms pad differently

Wiring-list step 1 landed: `tools/bake_3ds.py --emit-swz PREFIX [--swz16]` writes
`PREFIX.tswz.idx`/`.tswz.bin` — the same 4728 input-identity keys, payload already in
`C3D_TexInit`'s layout, so the eventual upload is `C3D_TexInit(fmt)` + `memcpy(t->tex.data, row,
len)` instead of `c3d_tex_upload`'s per-texel tile + ABGR shuffle (`port/src/tgfx_c3d.c:803`).
Both tiers reproduce iter 340's independent census **exactly**: tiled RGBA8 36 445 184 B (34.76 MiB,
RGBA8 4728) and the 16-bit tier 18 222 592 B (17.38 MiB, RGB565 3492 / RGBA4 1236), 0 keys skipped
for exceeding PICA's 1024 cap. Per key the tool proves its own packing (the tile plan must cover
every real texel and repeat only edge texels — a broken order table is refused at plan build — and
the un-tiled payload must byte-match the linear decode). It **cannot** prove the tile order against
the PICA; that stays wiring-list step 5's runtime dump.

Two premises moved. (1) The index carries `pw ph fmt`, not the sketch's `key off len`: the key pins
`(w,h)` but **not the tier** — `--swz16` is a payload choice made at bake time — and a reader
inferring the tier from `len` could memcpy 2-byte texels into a 4-byte allocation. (2) ★ **The two
render arms pad a non-POT texture differently** — the native `c3d_tile_rgba8` CLAMPS the pad reads
(`port/src/tgfx_c3d.c:605`), the Fast3D `swizzleTexture` WRAPS them (`port/fast3d/gfx_citro3d.cpp:1701`)
— so the bake mirrors the consumer's clamp, and 256 of 4728 non-POT keys are a divergence the 3DS-6
residual should account for rather than a bake bug.

Also a tooling defect worth the line: the first 16-bit run took **7 min 6 s** for 22 s of work
because the alpha test sat inside the per-texel verify loop. An instrument on the inner loop of a
one-shot tool only shows its cost on the whole population.

Findings: [findings/phase5b-the-preswizzled-payload-costs-64-kib-and-the-16-bit-tier-halves-it.md](findings/phase5b-the-preswizzled-payload-costs-64-kib-and-the-16-bit-tier-halves-it.md) (§Update iter 341),
vault `30-architecture/patterns/an-offline-bake-must-mirror-the-consumers-rule-not-the-reference-arms.md`.

## iter 342 — Phase 5b: the pre-swizzled reader lands with a contract gate, not a promise

Wiring-list step 2: `tgfx_bake_textures_open_swz` / `read_swz` / `close_swz`
(`port/include/tgfx_texbake.h:58-78`, `port/src/tgfx_texbake.c:245-371`) read
`PREFIX.tswz.idx`/`.tswz.bin` and return the three things a consumer cannot infer from the key —
`pw`/`ph` for `C3D_TexInit`, the payload `fmt`, and the bytes. The row carries them by necessity:
the key hashes the *cart's* format word, while the tier is a bake-time choice (`--swz16`), and
padding is per-key (256 of 4728 non-POT). The reader therefore validates `len == pw*ph*bpp(fmt)`,
POT dims and a known format name **at open**, counts and prints refusals (`tgfx_texbake.c:274,282,316`)
— a row it cannot honour must not read as a miss at 60 Hz — and enforces the caller's capacity as
the payload's exact BYTE length (`:337`), the iter-338 unit-mismatch class. It is a second table and
file from the linear bake, since both may be open at once (the linear payload is what the decoder
hashes/dumps, the tiled one is what a GPU upload consumes).

★ The gate is a **contract test**: `tools/bake_swz_gate.sh` compiles the reader with its own `main`
(`-DTGFX_TEXBAKE_SELFTEST`, `tgfx_texbake.c:392`), bakes both tiers, and compares **every** index
row against a direct `fseek`/`fread` at the offset the index itself names, then asserts the two
refusal paths and the vault-required falsifier (same key from a corrupted copy must come back
corrupted). Result: 4782/4782 rows × 2 tiers, 0 refused, 44 s wall. Falsified the same turn — a
hand-written index with a wrong length / non-POT width / unknown format yields `3 row(s) refused`
and exit 1; an all-unusable index fails to open (absence is not a pass). The script's header states
what it cannot prove: PICA's agreement with the baked tile order (a wrong permutation round-trips
through its own inverse → needs the runtime `t->tex.data` dump, step 5), and that any consumer is
wired at all (step 3).

Why a second gate and not just the runtime one: the runtime dump gate only exercises the keys the
game loads — 328 of 4728 in the iter-336 census — while the contract gate covers the whole
population in under a minute. The two answer different questions.

Findings: [findings/phase5b-the-swizzled-reader-ships-with-its-contract-gate.md](findings/phase5b-the-swizzled-reader-ships-with-its-contract-gate.md),
vault `50-tooling/a-writer-and-a-reader-of-one-file-format-need-a-cross-check-gate.md`.

## iter 343 — Phase 5b: the swz CONSUMER is wired, and its blocker was the key, not the C3D calls

Wiring steps 3 + 4. A pre-swizzled hit is now `C3D_TexInit(pw, ph, fmt)` + one `memcpy` into
`t->tex.data` (`port/src/tgfx_c3d.c:866`), and the 3DS-6 texel probe decodes the resident 16-bit
layout instead of assuming 32-bit words (`port/src/tgfx_c3d.c:670`, selected by the new
`C3dTex.swzfmt` at `:116`).

★ **The step was blocked on a KEY, and the obvious one is wrong.** `c3d_tex_upload` is reached from
`tgfx_tex_create`, which is handed the *content hash* (FNV over the decoded RGBA8,
`src/PR/tengine/textload.c:552`) while the bake index is keyed by the *input identity* (FNV over the
raw cart bytes, `tools/bake_3ds.py:91`). Iter 329 already proved the two are not derivable — the
content hash is computed after the decode the bake exists to skip — so a lookup keyed on what the
create site has would have missed every row while looking finished. The key is handed over instead:
`CTextureLoader__Load` arms `g_tgfx_pending_bake_key` immediately around the create
(`textload.c:564`, defined `port/src/tgfx_texbake.c:321`, declared with the rationale at
`port/include/tgfx_texbake.h:94`), and both sides clear it so a create that never uploads cannot
leak a stale key into the next one (a stale key is a *wrong texture*, not a miss).

The row's metadata is asked for before anything is allocated: `tgfx_bake_textures_swz_info`
(`port/src/tgfx_texbake.c:323`) returns `pw ph fmt len` without copying, because `read_swz`'s
capacity contract is an exact byte equality and the consumer cannot know the tier (`--swz16`) or the
padding until it has asked — otherwise every 16-bit hit would `C3D_TexInit` on a guess and
`C3D_TexDelete` it. A row that announces itself but cannot be read deletes the allocation and falls
back to decode→tile, **counted and logged** (`port/src/tgfx_c3d.c:899`), the countermeasure to the
silent-fallback class that hid the mesh bake's defect. The lever is `bake_swz` / `$TUROK_BAKE_SWZ`
(`port/src/config.c:74`, `:618`), default off (flash-size decision), and deliberately incompatible
with `nativemip 1`: a payload is level 0 only, so a hit keeps a single level.

Verified this turn: `tools/build_port.sh` green, `make -f Makefile.3ds` links, and
`tools/bake_swz_gate.sh` still PASS on both tiers (4782/4782 rows, capacity in bytes, corrupt
payload visible). **Still open:** wiring step 5 (PICA's agreement with the baked tile order — needs a
runtime `t->tex.data` dump at a known texel), the flash-size decision, and a boot with a bake
installed on the device (nothing here is a rendered-frame claim).

Finding: [findings/phase5b-the-swz-consumer-rides-a-key-the-create-site-does-not-have.md](findings/phase5b-the-swz-consumer-rides-a-key-the-create-site-does-not-have.md).

#### Phase 5b — wiring step 5: the tile order is now a differential test, and it closed the last host-side unknown

The pre-swizzled payload is consumed with a bare `memcpy` (`port/src/tgfx_c3d.c:829-860`), so the
order `tools/bake_3ds.py` bakes IS the order the PICA reads — and until this turn nothing measured
that the tool and the C agreed. **Neither existing check could have**: the payload-length check
counts bytes, and `_verify_payload` un-tiles with the *same* plan, so a wrong Morton order
round-trips through its own inverse and un-tiles perfectly. Only executing two independent
implementations against each other can answer it, which required the C tiler to be runnable off the
3DS — so `c3d_next_pot` / `c3d_tile_order` / `c3d_rgba_to_abgr` / `c3d_tile_rgba8` /
`c3d_untile_rgba8` moved verbatim out of `port/src/tgfx_c3d.c` into
`port/include/tgfx_pica_tile.h` (plain C99, no citro3d), joined by `c3d_pack16`/`c3d_tile16` for
the 16-bit tier the backend repacks in place but the tool emits from linear. A test that compiles a
copy of the function under test proves nothing about the shipped one, which is why the gate
`#include`s the header the backend includes.

`tools/bake_tile_gate.sh` (~0.2 s) compares the two on a POT image and a padded non-POT one, both
tiers — **1024/512/8192/4096 B byte-identical** — asserts the inverse is a bijection, and includes
the falsifier (one flipped C byte must fail the compare). It caught its own author first: the initial
driver compared the tiled ABGR word against a raw RGBA texel and failed on a *correct* tiler, the
same "instrument answers a different question" class one level up.

Refactor verified behaviour-neutral: 3DS rebuild + `tools/ralph_emu_check.sh` → `BOOT_OK`, PC build
green. ★ The chain is now *tool == shipped C* (this gate) and *C == PICA* (the Fast3D route has
uploaded through this order on real hardware in every shipped build) — so what remains for a device
is the flash-size decision and a boot with the bake installed, not the bytes.

Finding: [findings/phase5b-the-tile-order-gate-compares-the-tool-to-the-shipped-c.md](findings/phase5b-the-tile-order-gate-compares-the-tool-to-the-shipped-c.md).
